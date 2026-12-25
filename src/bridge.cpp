#define _CRT_RAND_S
#include "bridge.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "json.h"
#include "log.h"
#include "state.h"
#include "tmx_version.h"

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "shell32.lib")

namespace tmx {
namespace bridge {
namespace {

/**
 * The port, and the four after it.
 *
 * A fixed port means the extension does not have to be told one, and the
 * fallbacks mean a second TrackMania - or anything else that happened to take
 * 27311 - does not leave the bridge silently dead. The extension probes the
 * same five in the same order, which is the whole protocol for finding us.
 */
constexpr int kBasePort = 27311;
constexpr int kPortTries = 5;

/** A replay never waits long for collection; a queue this size is already a bug. */
constexpr size_t kMaxQueue = 8;

/**
 * How recent an autosave has to be to be the run just driven.
 *
 * TrackMania writes it as the finish screen appears, and this is called from
 * the worker's next tick, so the real gap is under a second. Ninety is for a
 * machine under load, and short enough that yesterday's file can never be
 * mistaken for today's.
 */
constexpr int kAutosaveAgeSeconds = 90;

struct Pending {
  std::string id;
  std::string path;
  std::string fileName;
  std::string site;
  int trackId = 0;
  std::string mapName;
  int timeMs = 0;
  /** The map's UID was found inside the file, so this is certainly its replay. */
  bool verified = false;
};

std::mutex g_lock;
std::deque<Pending> g_queue;
std::atomic<bool> g_running{false};
std::atomic<bool> g_paired{false};
std::atomic<int> g_port{0};
std::atomic<int> g_handlers{0};
SOCKET g_listener = INVALID_SOCKET;
std::thread g_thread;
std::string g_lastResult;
unsigned long long g_counter = 0;

/** A browser is asking to be let in, and when it asked. */
std::atomic<bool> g_pairAsked{false};
std::atomic<bool> g_pairApproved{false};
std::atomic<double> g_pairAskedAt{0};

/**
 * How long an unanswered request to connect stands.
 *
 * Long enough to alt-tab back into the game and find the button, short enough
 * that a prompt nobody answered is not still sitting there an hour later
 * waiting to be clicked by accident.
 */
constexpr double kPairWindowSeconds = 180;

double nowSeconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ---------------------------------------------------------------- the key

std::string randomKey() {
  static const char* kHex = "0123456789abcdef";
  std::string out;
  out.reserve(32);
  for (int i = 0; i < 32; i++) {
    unsigned int v = 0;
    // rand_s is the CryptGenRandom-backed one. This is a pairing secret for a
    // loopback socket rather than a credential, but "good enough" and "from
    // the OS" cost the same here.
    if (rand_s(&v) != 0) v = static_cast<unsigned int>(GetTickCount()) + i;
    out.push_back(kHex[v & 0xF]);
  }
  return out;
}

// ------------------------------------------------------- finding a replay

// Paths are kept as UTF-8 here and widened at the file system, never handed to
// the ANSI functions: those read UTF-8 bytes in the system code page, and a
// Documents folder under a user name with an umlaut was simply never found.
std::wstring widen(const std::string& text) {
  if (text.empty()) return std::wstring();
  const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  std::wstring out(static_cast<size_t>(size > 0 ? size - 1 : 0), L'\0');
  if (size > 1) MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &out[0], size);
  return out;
}

std::string narrow(const wchar_t* text) {
  const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(size > 0 ? size - 1 : 0), '\0');
  if (size > 1) WideCharToMultiByte(CP_UTF8, 0, text, -1, &out[0], size, nullptr, nullptr);
  return out;
}

std::string documentsPath() {
  wchar_t buffer[MAX_PATH] = {0};
  if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, buffer))) return "";
  char narrow[MAX_PATH * 2] = {0};
  WideCharToMultiByte(CP_UTF8, 0, buffer, -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
  return narrow;
}

/**
 * Where TrackMania puts the replay it saved for you.
 *
 * There is more than one answer, which is the bug this list exists to fix. The
 * user directory is named after the *game*, not after the executable: Nations
 * Forever writes to `Documents\\TrackMania`, United Forever to
 * `Documents\\TmForever`, and a machine with both games installed has both
 * folders - so checking only one of them finds an old folder sitting there,
 * empty of anything recent, and reports "no autosave" while the file is being
 * written a directory away. Reported by the first person to try it.
 *
 * So all of them are searched, and `replay_dir` in the ini still wins outright
 * for a `-userdir` or a redirected Documents that nothing here could guess.
 */
std::vector<std::string> autosaveDirs() {
  std::vector<std::string> out;
  // A copy under the config's lock: the settings window edits this string on
  // the render thread while this runs on the bridge's.
  const std::string custom = config().copy(config().replayDir);
  if (!custom.empty()) {
    out.push_back(custom);
    return out;
  }
  const std::string docs = documentsPath();
  if (docs.empty()) return out;
  for (const char* game : {"TrackMania", "TmForever"}) {
    out.push_back(docs + "\\" + game + "\\Tracks\\Replays\\Autosaves");
  }
  return out;
}

/** Does this file carry that map's UID? The UID sits in the header as plain text. */
bool fileMentions(const std::string& path, const std::string& uid) {
  if (uid.empty()) return false;
  std::ifstream in(widen(path).c_str(), std::ios::binary);
  if (!in) return false;
  // The header is the first few kilobytes; a megabyte is far past generous and
  // still nothing next to reading the whole body.
  std::vector<char> buffer(64 * 1024);
  in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
  const size_t read = static_cast<size_t>(in.gcount());
  if (read == 0) return false;
  const std::string haystack(buffer.data(), read);
  return haystack.find(uid) != std::string::npos;
}

struct Found {
  std::string path;
  std::string name;
  bool verified = false;
};

/**
 * The newest autosave written in the last minute and a half.
 *
 * Walked rather than guessed from the map's name: TrackMania sanitises the
 * name into the filename in ways that are tedious to reproduce exactly, while
 * "the file that appeared when you crossed the line" needs no reproduction at
 * all. Where the UID can be confirmed inside the file, that candidate wins
 * over a merely newer one - which is what stops the wrong replay being
 * uploaded under somebody's name after an alt-tab.
 */
bool findAutosave(const std::string& uid, Found& out, unsigned long long notBefore = 0) {
  FILETIME now{};
  GetSystemTimeAsFileTime(&now);
  const unsigned long long nowTicks =
      (static_cast<unsigned long long>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
  const unsigned long long window = static_cast<unsigned long long>(kAutosaveAgeSeconds) * 10000000ULL;

  unsigned long long best = 0;
  bool bestVerified = false;
  std::string searched;

  for (const std::string& dir : autosaveDirs()) {
    searched += (searched.empty() ? "" : ", ") + dir;

    WIN32_FIND_DATAW find{};
    // Case-insensitive on Windows, which matters: the game writes ".Replay.gbx"
    // with a small g.
    const std::string pattern = dir + "\\*.Replay.Gbx";
    HANDLE handle = FindFirstFileW(widen(pattern).c_str(), &find);
    if (handle == INVALID_HANDLE_VALUE) continue;

    do {
      if (find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
      const unsigned long long written =
          (static_cast<unsigned long long>(find.ftLastWriteTime.dwHighDateTime) << 32) |
          find.ftLastWriteTime.dwLowDateTime;
      if (written + window < nowTicks) continue;
      if (written < notBefore) continue;

      const std::string fileName = narrow(find.cFileName);
      const std::string path = dir + "\\" + fileName;
      const bool verified = fileMentions(path, uid);
      // A confirmed file always beats an unconfirmed one, however new - and
      // across folders that is the whole point: two games can both have
      // written something in the last minute.
      if (bestVerified && !verified) continue;
      if (verified == bestVerified && written <= best) continue;

      best = written;
      bestVerified = verified;
      out.path = path;
      out.name = fileName;
      out.verified = verified;
    } while (FindNextFileW(handle, &find));
    FindClose(handle);
  }

  if (best == 0) {
    log::once("autosave-scan", "bridge: nothing written in the last %ds under %s", kAutosaveAgeSeconds,
              searched.empty() ? "(no replay folder found)" : searched.c_str());
  }
  return best != 0;
}

// ------------------------------------------------------------ the answers

std::string httpResponse(int status, const std::string& contentType, const std::string& body) {
  const char* reason = status == 200 ? "OK" : status == 204 ? "No Content"
                       : status == 400 ? "Bad Request" : status == 401 ? "Unauthorized"
                       : status == 404 ? "Not Found" : "Error";
  std::string head = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n";
  head += "Content-Type: " + contentType + "\r\n";
  head += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  // No Access-Control-Allow-Origin, deliberately. The extension reaches us
  // through a host permission, which is not subject to CORS; a page in a
  // browser tab is, and there is no reason for one to read this.
  head += "Cache-Control: no-store\r\nConnection: close\r\n\r\n";
  return head + body;
}

std::string jsonResponse(int status, const std::string& body) {
  return httpResponse(status, "application/json", body);
}

std::string queryValue(const std::string& query, const std::string& key) {
  size_t at = 0;
  while (at < query.size()) {
    const size_t end = query.find('&', at);
    const std::string pair = query.substr(at, end == std::string::npos ? std::string::npos : end - at);
    const size_t eq = pair.find('=');
    if (eq != std::string::npos && pair.substr(0, eq) == key) return pair.substr(eq + 1);
    if (end == std::string::npos) break;
    at = end + 1;
  }
  return "";
}

std::string describe(const Pending& p) {
  return std::string("{\"id\":") + Json::quote(p.id) +
         ",\"site\":" + Json::quote(p.site) +
         ",\"trackId\":" + std::to_string(p.trackId) +
         ",\"mapName\":" + Json::quote(p.mapName) +
         ",\"fileName\":" + Json::quote(p.fileName) +
         ",\"timeMs\":" + std::to_string(p.timeMs) +
         ",\"verified\":" + (p.verified ? "true" : "false") + "}";
}

std::string readFile(const std::string& path) {
  std::ifstream in(widen(path).c_str(), std::ios::binary);
  if (!in) return "";
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void toast(const std::string& text, double seconds = 12.0) {
  shared().write([&](State& s) {
    s.toast = text;
    s.toastUntil = nowSeconds() + seconds;
  });
}

void popup(const std::string& text, const std::string& map, State::News kind, double seconds) {
  shared().write([&](State& s) {
    s.popup = text;
    s.popupMap = map;
    s.popupKind = kind;
    s.popupUntil = nowSeconds() + seconds;
  });
}

// -------------------------------------------------------------- one client

std::string handleRequest(const std::string& method,
                          const std::string& path,
                          const std::string& query,
                          const std::string& key,
                          bool launcher,
                          const std::string& body) {
  // Two requests take no key, because they are how a browser comes to have
  // one. Neither gives anything away: the first says a mod is here, the second
  // asks a question that only the player, in the game, can answer yes to.
  if (method == "GET" && path == "/v1/ping") {
    return jsonResponse(200, std::string("{\"ok\":true,\"mod\":") + Json::quote(TMX_VERSION_A) + "}");
  }

  // TM Horizon is a program of the player's own, installed by them, and it has
  // its own switch for uploads: no second question for it here.
  if (method == "POST" && path == "/v1/pair" && launcher) {
    log::line("bridge: TM Horizon is connected");
    return jsonResponse(200, std::string("{\"ok\":true,\"key\":") + Json::quote(config().copy(config().bridgeKey)) + "}");
  }

  if (method == "POST" && path == "/v1/pair") {
    if (g_pairApproved.exchange(false)) {
      g_pairAsked = false;
      log::line("bridge: handed the key to a browser that was allowed in");
      return jsonResponse(200, std::string("{\"ok\":true,\"key\":") + Json::quote(config().copy(config().bridgeKey)) +
                                   "}");
    }
    const bool fresh = !g_pairAsked.exchange(true);
    g_pairAskedAt = nowSeconds();
    if (fresh) {
      log::line("bridge: a browser is asking to connect");
      toast("A browser wants to connect - allow it in the mod window (F9).", 30.0);
    }
    return jsonResponse(200, "{\"ok\":false,\"status\":\"pending\"}");
  }

  if (key.empty() || key != config().copy(config().bridgeKey)) {
    return jsonResponse(401, "{\"ok\":false,\"error\":\"pair this browser with the key the mod shows\"}");
  }
  g_paired = true;

  if (method == "GET" && path == "/v1/hello") {
    const State view = shared().read();
    return jsonResponse(200, std::string("{\"ok\":true,\"mod\":") + Json::quote(TMX_VERSION_A) +
                                 ",\"game\":" + Json::quote(view.variant) +
                                 ",\"linked\":" + (view.linked ? "true" : "false") + "}");
  }

  if (method == "GET" && path == "/v1/next") {
    // A long poll rather than a fast one. The browser's worker stays alive
    // while a request is open, so this costs one parked connection instead of
    // a wake-up every second - and a finish reaches the extension in the time
    // it takes to answer, not on the next tick.
    int wait = atoi(queryValue(query, "wait").c_str());
    wait = std::max(0, std::min(wait, 55));
    const double deadline = nowSeconds() + wait;
    for (;;) {
      {
        std::lock_guard<std::mutex> guard(g_lock);
        if (!g_queue.empty()) {
          return jsonResponse(200, "{\"ok\":true,\"upload\":" + describe(g_queue.front()) + "}");
        }
      }
      if (!g_running || nowSeconds() >= deadline) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    return jsonResponse(200, "{\"ok\":true,\"upload\":null}");
  }

  if (method == "GET" && path == "/v1/file") {
    const std::string id = queryValue(query, "id");
    std::string file;
    {
      std::lock_guard<std::mutex> guard(g_lock);
      for (const Pending& p : g_queue) {
        if (p.id == id) {
          file = p.path;
          break;
        }
      }
    }
    if (file.empty()) return jsonResponse(404, "{\"ok\":false,\"error\":\"no such replay\"}");
    const std::string bytes = readFile(file);
    if (bytes.empty()) return jsonResponse(404, "{\"ok\":false,\"error\":\"the file has gone\"}");
    return httpResponse(200, "application/octet-stream", bytes);
  }

  if (method == "POST" && path == "/v1/result") {
    const Json data = Json::parse(body);
    const std::string id = data.str("id");
    const bool ok = data.flag("ok");
    const std::string detail = data.str("detail");

    Pending done;
    bool found = false;
    {
      std::lock_guard<std::mutex> guard(g_lock);
      for (auto it = g_queue.begin(); it != g_queue.end(); ++it) {
        if (it->id != id) continue;
        done = *it;
        g_queue.erase(it);
        found = true;
        break;
      }
    }
    if (!found) return jsonResponse(404, "{\"ok\":false,\"error\":\"no such replay\"}");

    // Said in the overlay, because the player is in the game, not in the
    // browser. "Not faster than your own record" is TMX's ordinary answer on a
    // map they have already beaten and is not a failure of anything.
    const std::string what = ok ? "Replay uploaded to TMX." : (detail.empty() ? "TMX refused the replay." : detail);
    {
      std::lock_guard<std::mutex> guard(g_lock);
      g_lastResult = what;
    }
    toast(what);
    popup(ok ? "Replay uploaded" : what, done.mapName, ok ? State::News::Good : State::News::Bad, 7.0);
    log::line("bridge: %s (%s)", what.c_str(), done.fileName.c_str());
    return jsonResponse(200, "{\"ok\":true}");
  }

  return jsonResponse(404, "{\"ok\":false,\"error\":\"unknown request\"}");
}

void serve(SOCKET client) {
  // Every read and write is bounded: a client that connects and says nothing
  // must not hold a thread for the life of the game.
  DWORD timeout = 60000;
  setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
  setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));

  std::string request;
  char buffer[4096];
  size_t headerEnd = std::string::npos;
  while (request.size() < 32 * 1024) {
    const int got = recv(client, buffer, sizeof(buffer), 0);
    if (got <= 0) break;
    request.append(buffer, static_cast<size_t>(got));
    headerEnd = request.find("\r\n\r\n");
    if (headerEnd != std::string::npos) break;
  }

  if (headerEnd != std::string::npos) {
    const std::string head = request.substr(0, headerEnd);
    std::string body = request.substr(headerEnd + 4);

    // The request line.
    const size_t firstSpace = head.find(' ');
    const size_t secondSpace = head.find(' ', firstSpace + 1);
    std::string method, target;
    if (firstSpace != std::string::npos && secondSpace != std::string::npos) {
      method = head.substr(0, firstSpace);
      target = head.substr(firstSpace + 1, secondSpace - firstSpace - 1);
    }

    // The two headers this speaks: the key, and how much body to wait for.
    std::string key;
    std::string host;
    bool horizon = false;  // the launcher says so in a header no web page can send here
    bool origin = false;   // and a browser always gives itself away on a POST
    size_t contentLength = 0;
    size_t at = head.find("\r\n");
    while (at != std::string::npos) {
      const size_t end = head.find("\r\n", at + 2);
      const std::string line = head.substr(at + 2, end == std::string::npos ? std::string::npos : end - at - 2);
      const size_t colon = line.find(':');
      if (colon != std::string::npos) {
        std::string name = line.substr(0, colon);
        std::string value = line.substr(colon + 1);
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.erase(value.begin());
        for (char& c : name) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        if (name == "x-tmx-key") key = value;
        else if (name == "host") host = value;
        else if (name == "x-tmx-client") horizon = value == "tm-horizon";
        else if (name == "origin") origin = true;
        else if (name == "content-length") contentLength = static_cast<size_t>(atoi(value.c_str()));
      }
      at = end;
    }

    while (body.size() < contentLength && body.size() < 1024 * 1024) {
      const int got = recv(client, buffer, sizeof(buffer), 0);
      if (got <= 0) break;
      body.append(buffer, static_cast<size_t>(got));
    }

    const size_t mark = target.find('?');
    const std::string path = mark == std::string::npos ? target : target.substr(0, mark);
    const std::string query = mark == std::string::npos ? "" : target.substr(mark + 1);

    // Loopback is not the same as "only this machine's programs". A web page
    // can rebind its own domain to 127.0.0.1 and talk to this socket from a
    // browser tab - and could then read the answers, the pairing key among
    // them, because to the browser it is the page's own origin. Such a request
    // still carries the page's domain in Host, which is what gives it away.
    // (Origin is not checked: whether the extension asks from its background
    // or from a content script on a TMX page is its business, and a plain page
    // that is not rebound cannot read anything we answer.)
    const bool localHost = host.rfind("127.0.0.1:", 0) == 0 || host.rfind("localhost:", 0) == 0 ||
                           host == "127.0.0.1" || host == "localhost";
    const std::string answer =
        localHost ? handleRequest(method, path, query, key, horizon && !origin, body)
                  : jsonResponse(403, "{\"ok\":false,\"error\":\"only the extension may talk to the mod\"}");
    if (!localHost) log::once("bridge-refused", "bridge: refused a request for host '%s'", host.c_str());
    size_t sent = 0;
    while (sent < answer.size()) {
      const int wrote = send(client, answer.data() + sent, static_cast<int>(answer.size() - sent), 0);
      if (wrote <= 0) break;
      sent += static_cast<size_t>(wrote);
    }
  }

  shutdown(client, SD_BOTH);
  closesocket(client);
  g_handlers--;
}

void listen_loop() {
  WSADATA wsa{};
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    log::line("bridge: winsock would not start");
    g_running = false;
    return;
  }

  SOCKET listener = INVALID_SOCKET;
  int port = 0;
  for (int i = 0; i < kPortTries; i++) {
    listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == INVALID_SOCKET) break;

    sockaddr_in address{};
    address.sin_family = AF_INET;
    // Loopback only. Not INADDR_ANY: this hands out a file from the player's
    // disk, and the machine next to them on the wifi has no business asking.
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(static_cast<unsigned short>(kBasePort + i));

    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
        listen(listener, 4) == 0) {
      port = kBasePort + i;
      break;
    }
    closesocket(listener);
    listener = INVALID_SOCKET;
  }

  if (listener == INVALID_SOCKET) {
    log::line("bridge: no free port in %d..%d", kBasePort, kBasePort + kPortTries - 1);
    g_running = false;
    WSACleanup();
    return;
  }

  g_listener = listener;
  g_port = port;
  log::line("bridge: listening on 127.0.0.1:%d", port);

  while (g_running) {
    const SOCKET client = accept(listener, nullptr, nullptr);
    if (client == INVALID_SOCKET) break;  // closed on the way out, or a real error
    if (g_handlers.load() >= 4) {
      closesocket(client);
      continue;
    }
    g_handlers++;
    std::thread(serve, client).detach();
  }

  closesocket(listener);
  g_listener = INVALID_SOCKET;
  g_port = 0;
  WSACleanup();
  log::line("bridge: stopped");
}

}  // namespace

void start() {
  if (!config().bridge || g_running) return;
  if (config().copy(config().bridgeKey).empty()) {
    config().edit([](Config& c) { c.bridgeKey = randomKey(); });
  }
  // A thread from an earlier start that gave up - no free port, winsock would
  // not start - has ended, but it is still joinable, and assigning a new
  // thread over a joinable one is std::terminate: the whole game, gone, for
  // switching the bridge off and on again.
  if (g_thread.joinable()) g_thread.join();
  g_running = true;
  g_thread = std::thread(listen_loop);
}

void stop() {
  if (!g_running) {
    if (g_thread.joinable()) g_thread.join();  // ended by itself; see start()
    return;
  }
  g_running = false;
  // Closing the listening socket is what wakes `accept`; there is no portable
  // way to interrupt it otherwise, and a thread parked in accept would keep
  // the process alive after the game has gone.
  if (g_listener != INVALID_SOCKET) closesocket(g_listener);
  if (g_thread.joinable()) g_thread.join();
  std::lock_guard<std::mutex> guard(g_lock);
  g_queue.clear();
}

void detach() {
  g_running = false;
  if (g_listener != INVALID_SOCKET) closesocket(g_listener);
  // A joinable std::thread still standing when the DLL's statics are torn down
  // calls std::terminate - a crash box every time the game closed with the
  // bridge on. Process exit is the one place not to wait for it.
  if (g_thread.joinable()) g_thread.detach();
}

void setEnabled(bool on) {
  config().edit([on](Config& c) { c.bridge = on; });
  if (on) start();
  else stop();
}

Status status() {
  // A request nobody answered lapses here rather than in a timer of its own:
  // this is called every frame the window is open, which is exactly when it
  // matters whether the prompt is still live.
  if (g_pairAsked && nowSeconds() - g_pairAskedAt > kPairWindowSeconds) {
    g_pairAsked = false;
    g_pairApproved = false;
  }

  Status out;
  out.running = g_running;
  out.port = g_port;
  out.paired = g_paired;
  out.pairing = g_pairAsked;
  std::lock_guard<std::mutex> guard(g_lock);
  out.queued = static_cast<int>(g_queue.size());
  out.lastResult = g_lastResult;
  return out;
}

void approvePairing() {
  if (config().copy(config().bridgeKey).empty()) {
    config().edit([](Config& c) { c.bridgeKey = randomKey(); });
  }
  g_pairApproved = true;
  log::line("bridge: pairing allowed - waiting for the browser to collect the key");
  toast("Allowed. The browser picks the key up within a couple of seconds.", 10.0);
}

void refusePairing() {
  g_pairAsked = false;
  g_pairApproved = false;
  log::line("bridge: pairing refused");
}

bool sawFreshReplay(const std::string& uid, unsigned long long notBefore) {
  Found found;
  // Proof means *this* map's replay, written *since this run stopped*. Any
  // autosave from the last ninety seconds used to do: set a record, restart,
  // press Escape thirty seconds in, and the record's replay "proved" the pause
  // a finish - which put thirty seconds nobody drove on a bingo tile.
  return findAutosave(uid, found, notBefore) && found.verified;
}

bool offerFinish(const std::string& site, int trackId, const std::string& mapName, const std::string& uid,
                 int timeMs) {
  if (!g_running || site.empty() || trackId <= 0) return false;

  Found found;
  if (!findAutosave(uid, found)) {
    log::once("autosave-offer", "bridge: no autosave written in the last %ds - is autosaving on?", kAutosaveAgeSeconds);
    return false;
  }

  Pending pending;
  pending.id = std::to_string(++g_counter) + "-" + std::to_string(trackId);
  pending.path = found.path;
  pending.fileName = found.name;
  pending.site = site;
  pending.trackId = trackId;
  pending.mapName = mapName;
  pending.timeMs = timeMs;
  pending.verified = found.verified;

  {
    std::lock_guard<std::mutex> guard(g_lock);
    // The same file twice is the same finish reported twice; the queue is the
    // wrong place to notice that, but it is a cheap place to stop it.
    for (const Pending& p : g_queue) {
      if (p.path == pending.path) return false;
    }
    while (g_queue.size() >= kMaxQueue) g_queue.pop_front();
    g_queue.push_back(pending);
  }

  log::line("bridge: queued %s for upload (%s, %s)", found.name.c_str(), site.c_str(),
            found.verified ? "uid confirmed" : "uid not confirmed");
  toast(g_paired ? "Uploading your replay..." : "Replay ready - start TM Horizon, or open a TMX tab with the extension.");
  if (g_paired) popup("Uploading replay...", pending.mapName, State::News::Busy, 20.0);
  return true;
}

}  // namespace bridge
}  // namespace tmx
