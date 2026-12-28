// The mod's side of a replay upload, over its real socket: who gets the key,
// what is handed out, and what the player is told. A folder of its own and a
// config that is never saved, so nothing of the player's is touched.
// Usage: tmx_bridge_test <empty folder>. Exit code = failures.
#include <winsock2.h>
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "bridge.h"
#include "config.h"
#include "log.h"
#include "state.h"

namespace tmx {
Shared& shared() {
  static Shared instance;
  return instance;
}
Config& config() {
  static Config instance;
  return instance;
}
std::string Config::path() const { return std::string(); }
void Config::load() {}
void Config::save() const {}
namespace log {
void line(const char*, ...) {}
void once(const char*, const char*, ...) {}
}  // namespace log
}  // namespace tmx

using namespace tmx;

namespace {
int g_failed = 0;
void check(bool ok, const char* name) {
  printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  if (!ok) g_failed++;
}
std::string ask(const std::string& line, const std::string& headers, const std::string& body = "") {
  const int port = bridge::status().port;
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port = htons(static_cast<unsigned short>(port));
  if (connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)) != 0) return "";
  const std::string request = line + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) + "\r\n" + headers +
                              "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
  send(s, request.data(), static_cast<int>(request.size()), 0);
  std::string answer;
  char buffer[4096];
  for (int got; (got = recv(s, buffer, sizeof(buffer), 0)) > 0;) answer.append(buffer, static_cast<size_t>(got));
  closesocket(s);
  return answer;
}
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return 1;
  WSADATA wsa{};
  WSAStartup(MAKEWORD(2, 2), &wsa);
  const std::string folder = argv[1];
  config().replayDir = folder;
  config().bridge = true;
  bridge::start();
  for (int i = 0; i < 100 && !bridge::status().port; i++) Sleep(20);
  check(bridge::status().port != 0, "listens");

  const std::string launcher = "X-TMX-Client: tm-horizon\r\n";
  // Nobody is asked. A web page gets nothing, also when it poses as TM Horizon.
  check(!has(ask("POST /v1/pair", "Origin: https://evil.example\r\n"), "\"key\""), "a web page gets no key");
  check(!has(ask("POST /v1/pair", "Origin: null\r\n"), "\"key\""), "nor does one without a name");
  check(!has(ask("POST /v1/pair", launcher + "Origin: https://evil.example\r\n"), "\"key\""), "nor one posing as TM Horizon");
  check(has(ask("POST /v1/pair", "Origin: chrome-extension://abcdefghijklmnop\r\n"), "\"key\""), "the browser extension gets the key at once");
  const std::string answer = ask("POST /v1/pair", launcher);
  const std::string key = config().bridgeKey;
  check(!key.empty() && has(answer, key), "so does TM Horizon");
  check(has(ask("GET /v1/next?wait=0", "X-TMX-Key: wrong\r\n"), " 401"), "a wrong key gets nothing");
  const std::string header = "X-TMX-Key: " + key + "\r\n";
  check(has(ask("GET /v1/next?wait=0", header), "\"upload\":null"), "nothing to upload yet");

  const std::string uid = "TestUid0000000000000000001";
  std::ofstream(folder + "\\Player_Test map.Replay.Gbx", std::ios::binary) << "GBX....<header><challenge uid=\"" << uid << "\"/></header>";
  check(bridge::offerFinish("tmnf.exchange", 1003, "Test map", uid, 23450), "a finish finds its autosave");
  check(shared().read().popup == "Uploading replay..." && shared().read().popupMap == "Test map", "the pop-up says it is on its way");
  const std::string next = ask("GET /v1/next?wait=0", header);
  check(has(next, "\"trackId\":1003") && has(next, "\"verified\":true"), "handed over");
  const size_t at = next.find("\"id\":\"") + 6;
  const std::string id = next.substr(at, next.find('"', at) - at);
  check(has(ask("GET /v1/file?id=" + id, header), uid), "the replay itself");
  check(has(ask("POST /v1/result", header, "{\"id\":\"" + id + "\",\"ok\":true}"), "\"ok\":true"), "the result");
  const State good = shared().read();
  check(good.popup == "Replay uploaded" && good.popupKind == State::News::Good && good.popupMap == "Test map", "the pop-up says it is up");
  check(has(ask("GET /v1/next?wait=0", header), "\"upload\":null"), "once");
  bridge::stop();
  printf("%d failed\n", g_failed);
  return g_failed;
}
