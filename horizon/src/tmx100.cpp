// 100% TMX: is the running map still open on TMX, what is it worth, who finished it, and who else drives it right now.
// Plus the weekly bingo board of 100tmx.com. The status comes from the site (/api/game/now-playing).
//
// Signing in, the board and starting maps are the Bingo plugin's (bingo_logic, token_store and the parts below named so);
// both use the same key, so connecting once is enough. TMX requests and pictures are the TMX Browser's.
//
// Alone only: on a server nothing is asked and nothing is sent. The player is listed as driving a map only with "Share".
#define HORIZON_PLUGIN_BUILD
#define IMGUI_DEFINE_MATH_OPERATORS
#include <windows.h>

#include <shellapi.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "imgui.h"
#include "horizon_imgui.h"
#include "horizon_plugin.h"
#include "ckui.h"
#include "common/json.h"
#include "bingo_logic.h"
#include "tmx100_logic.h"
#include "tmx_logic.h"
#include "tmx_net.h"
#include "token_store.h"

using tmx::Track;

namespace {

constexpr char kVersion[] = "0.1.0";
constexpr char kSiteHost[] = "100tmx.com";
constexpr char kSite[] = "https://100tmx.com";
// The site takes tiles only from programs that know a finish from a pause (its own mod learned that in 0.8.1).
constexpr char kSiteHeader[] = "x-tmx-mod: 1.0.0\r\n";
constexpr size_t kMaxTextures = 110; // a 10x10 board
constexpr int kMaxThumbsInFlight = 6;
constexpr size_t kThumbCacheFiles = 400;
constexpr uint64_t kBoardRefreshMs = 45000; // while the board is on screen
constexpr uint64_t kUploadLookMs = 10000; // TM Horizon's upload switch, while the page is open
constexpr uint64_t kReportMs = 60000; // the running map again: still open, who is here (the site forgets a mark after 4 min)

const HorizonHostApi* g_host = nullptr;
bool g_enabled = false;
bool g_forever = true;
unsigned g_gen = 1;
std::string g_gameSite;
std::vector<std::string> g_sites;
tmx::Net g_net;     // the exchanges
tmx::Net g_siteNet; // 100tmx.com (requests at least 2.1 s apart, the site asks for 2 s)
std::string g_thumbDir;
bool g_openLinks = true; // off in tests

enum Kind { kThumb, kMap, kPlayLink, kSendLink, kDevice, kPoll, kBoards, kBoard, kCheck, kStatus, kRelease };
struct Pending {
    Kind kind = kThumb;
    unsigned gen = 0;
    int id = 0;
    std::string site, name, key; // key: board id, map uid
    bool later = false;
    unsigned serial = 0;
};
std::unordered_map<uint64_t, Pending> g_pending;
uint64_t g_nextReq = 1;

struct Msg {
    std::string text;
    int kind = 0; // 0 info, 1 ok, 2 warn
    uint64_t at = 0;
} g_msg;

// ---- maps: download, start, "in the main menu"
bool g_mapBusy = false;
struct Later {
    bool active = false, ready = false, leave = false, left = false;
    std::string site;
    Track t;
    std::string file;
} g_later;
struct Start {
    int frames = 0;
    std::string file, name;
} g_start;
int g_links = 0;
std::string g_lastFile, g_lastUrl;

// ---- the running map
std::string g_uid, g_mapName;
tmx100::Status g_status;
std::string g_statusUid; // the map g_status is of
uint64_t g_reportAt = 0; // not before
int g_reportTries = 0;   // without an answer
bool g_share = false, g_marked = false; // marked: the site may list this player
int g_finishMs = -1;     // the last finish on the running map
std::string g_statusErr;

// ---- TM Horizon's autosave upload for this game (over the host's bridge)
enum UploadState { kUploadUnknown = 0, kUploadOff, kUploadOn }; // unknown: TM Horizon not there, or too old to say
int g_upload = kUploadUnknown;
uint64_t g_uploadAt = 0;
int g_uploadSerial = 0; // answers to older requests do not count
bool g_uploadBusy = false;
// ---- the TMX Upload module, which the browser extension talks to (and TM Horizon too)
typedef int(__cdecl* SwitchPluginFn)(const char* id, int on);                 // host 0.4.7
typedef int(__cdecl* ShowWidgetFn)(const char* plugin, const char* key, int on); // host 0.4.7
typedef uint32_t(HORIZON_CALL* UploadStateFn)(void);
SwitchPluginFn g_switchPlugin = nullptr;
ShowWidgetFn g_showWidget = nullptr;
int g_fakeModule = -9;      // tests: the module's state instead of the host's
uint32_t g_fakeUploader = 0; // tests: TmxUpload_State's bits
// ---- what the player wants to see
bool g_showOthers = true, g_tellOthers = true, g_tellFinished = true;

// ---- 100tmx.com
std::string g_token;
struct Connecting {
    bool active = false;
    bingo::Device d;
    uint64_t nextPoll = 0, until = 0;
} g_conn;
bool g_boardsKnown = false, g_haveBoard = false, g_boardForce = false;
uint64_t g_boardAt = 0, g_drawnBoard = 0;
std::string g_boardId, g_onlineErr;
bingo::Board g_board;
int g_selBoard = -1;
int g_checking = -1; // the tile the site looks for a replay of

// ---- thumbnails (key: site + id)
struct Thumb {
    uint64_t tex = 0;
    int w = 0, h = 0;
};
tmx::Lru<Thumb> g_thumbs(kMaxTextures);
std::unordered_set<int> g_noThumb, g_thumbInflight;
struct Wanted {
    int key;
    std::string site;
    Track t;
};
std::vector<Wanted> g_wanted;
std::vector<uint64_t> g_deferred;
int g_frame = -1;
uint64_t g_thumbPause = 0;

// ---------------------------------------------------------------- helpers
uint64_t tickMs() { return GetTickCount64(); }
int64_t unixNow() { return static_cast<int64_t>(time(nullptr)); }

void logf(int level, const char* fmt, ...) {
    if (!g_host || !g_host->log) return;
    char buf[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_host->log(g_host->plugin, level, "%s", buf);
}

void setMsg(const std::string& text, int kind) {
    g_msg.text = text;
    g_msg.kind = kind;
    g_msg.at = tickMs();
}

int thumbKey(const std::string& site, int id) {
    const int s = site == "tmnf" ? 0 : site == "tmuf" ? 1 : site == "tmn" ? 2 : site == "tms" ? 3 : 4;
    return id * 8 + s;
}
bool playable(const std::string& site) { return std::find(g_sites.begin(), g_sites.end(), site) != g_sites.end(); }
bool linked() { return !g_token.empty(); }
bool g_keyStored = false; // the key is in the file, so its end there ends it here
uint64_t g_keyAt = 0;

void openLink(const std::string& url) {
    if (!bingo::webLinkOk(url)) return;
    g_lastUrl = url;
    if (!g_openLinks) return;
    const std::wstring w(url.begin(), url.end()); // webLinkOk: plain ASCII or percent codes
    ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

uint64_t send(tmx::Net& net, Pending p, tmx::NetJob job) {
    const uint64_t key = g_nextReq++;
    p.gen = g_gen;
    g_pending[key] = p;
    job.id = key;
    net.submit(job);
    return key;
}
tmx::NetJob apiJob(const std::string& url, size_t maxBytes, bool follow = true) {
    tmx::NetJob j;
    j.url = url;
    j.maxBytes = maxBytes;
    j.follow = follow;
    return j;
}

// ---------------------------------------------------------------- starting maps (as in the TMX Browser)
std::string playBlock() {
    if (!g_host) return "Not ready";
    if (g_host->is_online && g_host->is_online()) return "Leave the server first";
    const int st = g_host->get_game_state ? g_host->get_game_state() : HORIZON_STATE_UNKNOWN;
    if (st == HORIZON_STATE_NET_RACE) return "Leave the server first";
    if (st == HORIZON_STATE_SOLO_RACE || st == HORIZON_STATE_END_RACE) return "Leave the race first";
    if (g_host->actions_allowed && !g_host->actions_allowed(g_host->plugin)) return "Run in progress";
    if (st != HORIZON_STATE_MAIN_MENU) return "Main menu only";
    return "";
}
bool canLeaveRace() {
    if (!g_host || !g_host->return_to_menu) return false;
    if (g_host->is_online && g_host->is_online()) return false;
    const int st = g_host->get_game_state ? g_host->get_game_state() : HORIZON_STATE_UNKNOWN;
    if (st != HORIZON_STATE_SOLO_RACE && st != HORIZON_STATE_END_RACE) return false;
    return !g_host->actions_allowed || g_host->actions_allowed(g_host->plugin);
}

void askPlayLink(const std::string& site, const Track& t) {
    Pending p;
    p.kind = kPlayLink;
    p.id = t.id;
    p.name = t.name;
    g_mapBusy = true;
    setMsg("Opening...", 0);
    send(g_net, p, apiJob(tmx::playUrl(site, t.id), 64 * 1024, false));
}

void download(const std::string& site, const Track& t, bool later) {
    Pending p;
    p.kind = kMap;
    p.id = t.id;
    p.site = site;
    p.name = t.name;
    p.later = later;
    g_mapBusy = true;
    setMsg("Downloading...", 0);
    send(g_net, p, apiJob(tmx::gbxUrl(site, t.id), tmx::kMaxMapBytes));
}

// Play now, out of the running solo race, or as soon as the player is in the main menu.
void play(const std::string& site, const Track& t) {
    if (!playable(site)) {
        setMsg("Not a map for this game", 2);
        return;
    }
    if (g_mapBusy) {
        setMsg("Busy", 2);
        return;
    }
    if (playBlock().empty()) {
        g_later = Later();
        if (g_forever) askPlayLink(site, t);
        else download(site, t, false);
        return;
    }
    g_later = Later();
    g_later.active = true;
    g_later.site = site;
    g_later.t = t;
    g_later.leave = canLeaveRace();
    if (g_forever) {
        g_later.ready = true;
        setMsg("", 0);
    } else {
        download(site, t, true);
    }
}

void scheduleStart(const std::string& file, const std::string& name) {
    g_start.frames = 2; // "Loading map" is on screen first: the game rescans its map list
    g_start.file = file;
    g_start.name = name;
    setMsg("Loading map...", 0);
}
void runStart() {
    const std::string file = g_start.file, name = g_start.name;
    g_start = Start();
    const std::string block = playBlock();
    if (!block.empty()) {
        setMsg(block, 2);
        return;
    }
    const HorizonResult r = g_host->play_map_file(g_host->plugin, file.c_str(), 0);
    logf(HORIZON_LOG_INFO, "play_map_file -> %d", r);
    const std::string text = tmx::playResultText(r);
    setMsg(text, r == HORIZON_OK ? 1 : 2);
    if (r != HORIZON_OK) ck::toast(g_host, HORIZON_TOAST_WARN, "Map not started", text.c_str());
}

void handleMap(const Pending& p, const tmx::NetResult& res) {
    g_mapBusy = false;
    std::string err = tmx::netErrorText(res.r.status);
    if (err.empty()) tmx::checkMapFile(res.r.body.data(), res.r.body.size(), err);
    std::string path;
    if (err.empty()) {
        const HorizonGameInfo* gi = g_host->game_info();
        path = tmx::downloadFolder(g_forever, gi && gi->user_folder ? gi->user_folder : "", gi && gi->game_folder ? gi->game_folder : "") +
               tmx::mapFileName(p.name, p.id);
        if (!tmx::createDirs(path) || !tmx::writeFile(path, res.r.body.data(), res.r.body.size())) err = "Could not save the map";
    }
    if (!err.empty()) {
        setMsg(err, 2);
        if (p.later) g_later = Later();
        return;
    }
    g_lastFile = path;
    if (p.later) {
        if (g_later.active && g_later.t.id == p.id) {
            g_later.file = path;
            g_later.ready = true;
            setMsg("", 0);
        }
        return;
    }
    const std::string block = playBlock();
    if (!block.empty()) setMsg(block, 2);
    else scheduleStart(path, p.name);
}

void handlePlayLink(const Pending& p, const tmx::NetResult& res) {
    g_mapBusy = false;
    const int st = res.r.status;
    if ((st == 301 || st == 302 || st == 303 || st == 307) && tmx::tmtpLinkOk(res.r.location)) {
        const std::string block = playBlock();
        if (!block.empty()) {
            setMsg(block, 2);
            return;
        }
        Pending q;
        q.kind = kSendLink;
        q.name = p.name;
        tmx::NetJob j;
        j.sendLink = res.r.location;
        j.window = tmx::gameWindow(g_host->device ? g_host->device() : nullptr);
        g_mapBusy = true;
        send(g_net, q, j);
        return;
    }
    const std::string err = tmx::netErrorText(st);
    setMsg(err.empty() || st < 300 ? std::string("No play link from TMX") : err, 2);
}

uint64_t g_menuSince = 0;
constexpr uint64_t kMenuSettleMs = 600;
void pumpStart() {
    if (g_start.frames > 0 && --g_start.frames == 0) runStart();
    if (!g_later.active || !g_later.ready) return;
    if (g_later.leave && !g_later.left && canLeaveRace()) {
        g_later.left = true;
        const HorizonResult r = g_host->return_to_menu(g_host->plugin);
        logf(HORIZON_LOG_INFO, "leaving the race for the next map -> %d", r);
        setMsg(r == HORIZON_OK ? "Leaving the race..." : "Leave the race first", r == HORIZON_OK ? 0 : 2);
    }
    if (!playBlock().empty()) g_menuSince = tickMs();
    if (g_forever && g_later.left && tickMs() - g_menuSince < kMenuSettleMs) return; // the menu opens first
    if (!g_mapBusy && g_start.frames == 0 && playBlock().empty()) {
        const Later l = g_later;
        g_later = Later();
        if (g_forever) askPlayLink(l.site, l.t);
        else scheduleStart(l.file, l.t.name);
    }
}

// ---------------------------------------------------------------- online
void siteSend(Pending p, const std::string& path, const std::string& body, bool withToken = true) {
    tmx::NetJob j;
    j.site = true;
    j.url = std::string(kSite) + path;
    j.maxBytes = tmx::kMaxJsonBytes;
    j.body = body;
    j.headers = kSiteHeader;
    if (withToken) j.headers += "Authorization: Bearer " + g_token + "\r\n";
    send(g_siteNet, p, j);
}
std::string quoted(const std::string& s) {
    std::string o;
    horizon::jsonQuote(o, s);
    return o;
}
bool inFlight(Kind k) {
    for (const auto& kv : g_pending)
        if (kv.second.kind == k) return true;
    return false;
}

void clearOnline() {
    g_boardsKnown = g_haveBoard = g_boardForce = false;
    g_boardAt = 0;
    g_boardId.clear();
    g_board = bingo::Board();
    g_selBoard = g_checking = -1;
    g_onlineErr.clear();
    g_status = tmx100::Status();
    g_statusUid.clear();
    g_statusErr.clear();
    g_reportAt = 0;
    g_reportTries = 0;
    g_marked = false;
}
void unlinkSite(const char* why) {
    if (bingo::loadToken() == g_token) bingo::forgetToken(); // not a newer one from the other module
    g_token.clear();
    g_keyStored = false;
    clearOnline();
    g_onlineErr = why;
    logf(HORIZON_LOG_INFO, "100tmx.com: not connected any more");
}
// The site no longer knows the key (removed on the website): forget it, ask the player to connect again.
bool refused(const tmx::NetResult& res) {
    if (res.r.status != 401) return false;
    if (linked()) {
        unlinkSite("Connect again");
        ck::toast(g_host, HORIZON_TOAST_WARN, "100% TMX", "Connect again");
    }
    return true;
}
std::string siteText(const tmx::NetResult& res) {
    std::string t = res.r.status > 0 ? bingo::siteError(res.r.body) : std::string();
    if (t.empty()) t = tmx::netErrorText(res.r.status);
    return t.empty() ? std::string("No answer from 100tmx.com") : t;
}

void connect() {
    if (g_conn.active || inFlight(kDevice)) return;
    g_onlineErr.clear();
    Pending p;
    p.kind = kDevice;
    const HorizonGameInfo* gi = g_host->game_info();
    siteSend(p, "/api/game/device", "{\"label\":" + quoted(std::string("Horizon Client") + (gi && gi->game_name ? std::string(", ") + gi->game_name : std::string())) + "}", false);
}
void askBoards() {
    if (!linked() || inFlight(kBoards)) return;
    Pending p;
    p.kind = kBoards;
    siteSend(p, "/api/game/bingo", "");
    g_boardAt = tickMs();
}
void askBoard() {
    if (!linked() || g_boardId.empty() || inFlight(kBoard)) return;
    Pending p;
    p.kind = kBoard;
    p.key = g_boardId;
    g_boardForce = false;
    g_boardAt = tickMs();
    siteSend(p, "/api/game/bingo?board=" + ck::urlEscape(g_boardId), "");
}
void checkTile(int idx) {
    if (!linked() || g_checking >= 0) return;
    Pending p;
    p.kind = kCheck;
    p.key = g_boardId;
    p.id = idx;
    g_checking = idx;
    siteSend(p, "/api/game/bingo", "{\"action\":\"check\",\"board\":" + quoted(g_boardId) + ",\"idx\":" + std::to_string(idx) + "}");
}
void askStatus() {
    if (!linked() || !bingo::uidOk(g_uid) || inFlight(kStatus)) return;
    Pending p;
    p.kind = kStatus;
    p.key = g_uid;
    g_reportAt = tickMs() + kReportMs;
    g_marked = g_marked || g_share;
    siteSend(p, "/api/game/now-playing", tmx100::nowPlayingBody(g_uid, g_gameSite, "driving", g_share));
}
// Not driving (or not sharing) any more: the site takes the player off the map at once.
void releaseMark() {
    if (!g_marked || !linked()) return;
    g_marked = false;
    g_status.marked = false;
    Pending p;
    p.kind = kRelease;
    siteSend(p, "/api/game/now-playing", tmx100::nowPlayingBody("", g_gameSite, "menu", false));
}

void handleStatus(const Pending& p, const tmx::NetResult& res) {
    if (p.key != g_uid) {
        g_reportAt = 0;
        return;
    }
    tmx100::Status s;
    if (res.r.status != 200 || !tmx100::parseStatus(res.r.body, s)) {
        g_statusErr = siteText(res);
        g_reportAt = tickMs() + (++g_reportTries < 4 ? 10000 : kReportMs);
        return;
    }
    g_reportTries = 0;
    g_statusErr.clear();
    const bool same = g_statusUid == p.key;
    const std::vector<std::string> in = tmx100::arrived(same ? g_status : tmx100::Status(), s);
    if (!in.empty() && g_tellOthers) ck::toast(g_host, HORIZON_TOAST_INFO, (in[0] + (in.size() > 1 ? " and " + std::to_string(in.size() - 1) + " more drive" : std::string(" drives")) + " this map too").c_str(), "100% TMX");
    if (same && g_tellFinished && g_status.open == 1 && s.open == 0) ck::toast(g_host, HORIZON_TOAST_WARN, "Map finished", s.finishedBy.empty() ? "Somebody was faster" : ("by " + s.finishedBy).c_str());
    g_status = s;
    g_statusUid = p.key;
}

void handleSite(const Pending& p, const tmx::NetResult& res) {
    const int st = res.r.status;
    if (p.kind == kDevice) {
        if (st == 200 && bingo::parseDevice(res.r.body, g_conn.d)) {
            g_conn.active = true;
            g_conn.nextPoll = tickMs() + static_cast<uint64_t>(g_conn.d.interval) * 1000;
            g_conn.until = tickMs() + static_cast<uint64_t>(g_conn.d.expiresIn) * 1000;
        } else {
            g_onlineErr = siteText(res);
        }
        return;
    }
    if (p.kind == kPoll) {
        if (!g_conn.active || p.key != g_conn.d.deviceCode) return;
        g_conn.nextPoll = tickMs() + static_cast<uint64_t>(g_conn.d.interval) * 1000;
        std::string token;
        const std::string s = st == 200 ? bingo::parsePoll(res.r.body, token) : std::string();
        if (s == "approved") {
            g_conn = Connecting();
            g_token = token;
            g_keyStored = bingo::saveToken(token);
            if (!g_keyStored) logf(HORIZON_LOG_WARN, "could not save the 100tmx.com key, connected for this session only");
            clearOnline();
            ck::toast(g_host, HORIZON_TOAST_OK, "Connected", kSiteHost);
        } else if (!s.empty() && s != "pending") {
            g_conn = Connecting();
            g_onlineErr = "The code has expired";
        }
        return;
    }
    if (refused(res)) {
        g_checking = -1;
        return;
    }
    if (p.kind == kStatus) {
        handleStatus(p, res);
    } else if (p.kind == kBoards) {
        std::vector<bingo::BoardInfo> all;
        if (st != 200 || !bingo::parseBoards(res.r.body, all)) {
            g_onlineErr = siteText(res);
            return;
        }
        g_boardsKnown = true;
        g_onlineErr.clear();
        std::string id;
        for (const bingo::BoardInfo& b : all)
            if (b.weekly && id.empty()) id = b.id;
        if (id != g_boardId) {
            g_boardId = id;
            g_haveBoard = false;
            g_selBoard = -1;
        }
        askBoard();
    } else if (p.kind == kBoard) {
        bingo::Board b;
        if (p.key != g_boardId) return;
        if (st != 200 || !bingo::parseBoard(res.r.body, b)) {
            g_onlineErr = siteText(res);
            return;
        }
        g_onlineErr.clear();
        g_board = b;
        g_haveBoard = true;
    } else if (p.kind == kCheck) {
        g_checking = -1;
        const bingo::CheckAnswer a = bingo::parseCheck(st, res.r.body);
        setMsg(a.text, a.captured ? 1 : 2);
        g_boardForce = a.ok;
    }
}

void tickOnline() {
    const uint64_t now = tickMs();
    if (g_conn.active) {
        if (now > g_conn.until) {
            g_conn = Connecting();
            g_onlineErr = "The code has expired";
        } else if (now >= g_conn.nextPoll && !inFlight(kPoll)) {
            Pending p;
            p.kind = kPoll;
            p.key = g_conn.d.deviceCode;
            siteSend(p, "/api/game/device/poll", "{\"deviceCode\":" + quoted(g_conn.d.deviceCode) + "}", false);
        }
    }
    if (!linked()) return;
    if (!g_share) releaseMark();
    if (!g_uid.empty() && now >= g_reportAt) askStatus();
    const bool shown = g_drawnBoard && now - g_drawnBoard < 3000;
    if (shown && !inFlight(kBoards) && !inFlight(kBoard)) {
        if (g_boardForce && g_haveBoard) askBoard();
        else if (!g_boardAt || now - g_boardAt > kBoardRefreshMs) askBoards(); // the list too: a new week has a new board
    }
}

// ---------------------------------------------------------------- answers, once a frame
void handleThumb(const Pending& p, tmx::NetResult& res) {
    g_thumbInflight.erase(p.id);
    if (res.r.status == 429 || res.r.status == -2) {
        g_thumbPause = tickMs() + 3000;
        return;
    }
    const uint64_t tex = res.decoded ? g_host->create_texture_rgba(g_host->plugin, static_cast<uint32_t>(res.w), static_cast<uint32_t>(res.h), res.rgba.data()) : 0;
    if (!tex) {
        g_noThumb.insert(p.id);
        return;
    }
    std::vector<Thumb> evicted;
    g_thumbs.put(p.id, Thumb{tex, res.w, res.h}, &evicted);
    for (const Thumb& e : evicted) g_deferred.push_back(e.tex);
}
// Bingo and 100% TMX share the key: connected or disconnected in one of them (or in another game), the other follows.
void syncKey() {
    if (tickMs() < g_keyAt) return;
    g_keyAt = tickMs() + 2000;
    if (linked()) {
        if (g_keyStored && !bingo::tokenStored()) unlinkSite("");
        return;
    }
    const std::string token = bingo::loadToken();
    if (token.empty()) return;
    g_token = token;
    g_keyStored = true;
    g_conn = Connecting();
    clearOnline();
    g_onlineErr.clear();
    logf(HORIZON_LOG_INFO, "100tmx.com: connected, with the key that is already on this PC");
}
void pump() {
    if (!g_host || !g_enabled) return;
    syncKey();
    for (tmx::Net* net : {&g_net, &g_siteNet}) {
        tmx::NetResult res;
        while (net->poll(res)) {
            auto it = g_pending.find(res.id);
            if (it == g_pending.end()) continue;
            const Pending p = std::move(it->second);
            g_pending.erase(it);
            if (p.gen != g_gen) continue;
            switch (p.kind) {
            case kThumb: handleThumb(p, res); break;
            case kMap: handleMap(p, res); break;
            case kPlayLink: handlePlayLink(p, res); break;
            case kSendLink:
                g_mapBusy = false;
                if (res.r.status == 200) {
                    g_links++;
                    setMsg("Opened in the game", 1);
                } else {
                    setMsg("Game did not answer", 2);
                }
                break;
            default: handleSite(p, res); break;
            }
        }
    }
    pumpStart();
    tickOnline();
}

// ---------------------------------------------------------------- pictures
void releaseTex(uint64_t tex) {
    if (tex && g_host && g_host->release_texture) g_host->release_texture(g_host->plugin, tex);
}
void beginFrame() {
    const int f = ImGui::GetFrameCount();
    if (f == g_frame) return;
    g_frame = f;
    for (uint64_t t : g_deferred) releaseTex(t);
    g_deferred.clear();
    g_wanted.clear();
}
void pumpThumbs() {
    if (tickMs() < g_thumbPause) return;
    for (const Wanted& w : g_wanted) {
        if (static_cast<int>(g_thumbInflight.size()) >= kMaxThumbsInFlight) break;
        if (g_thumbInflight.count(w.key) || g_thumbs.peek(w.key) || g_noThumb.count(w.key)) continue;
        Pending p;
        p.kind = kThumb;
        p.id = w.key;
        tmx::NetJob j;
        j.lane = tmx::Lane::Image;
        j.url = tmx::imageUrl(w.site, w.t);
        j.maxBytes = tmx::kMaxThumbBytes;
        j.decode = true;
        if (!g_thumbDir.empty()) j.cacheFile = g_thumbDir + tmx::thumbCacheName(w.site, w.t.id);
        send(g_net, p, j);
        g_thumbInflight.insert(w.key);
    }
    g_wanted.clear();
}

// ---------------------------------------------------------------- drawing
float S() { return ck::uiScale(g_host); }

ImU32 rgb(int64_t c, float a) {
    return ImGui::GetColorU32(ImVec4(static_cast<float>(c >> 16 & 255) / 255.0f, static_cast<float>(c >> 8 & 255) / 255.0f, static_cast<float>(c & 255) / 255.0f, a));
}
ImVec4 holderColour(const ck::Palette& pal, const bingo::Holder& h) {
    if (h.colour < 0) return h.ours ? pal.ok : pal.warn;
    return ImVec4(static_cast<float>(h.colour >> 16 & 255) / 255.0f, static_cast<float>(h.colour >> 8 & 255) / 255.0f, static_cast<float>(h.colour & 255) / 255.0f, 1.0f);
}

std::string fitText(ImFont* f, float fs, const std::string& text, float maxW) {
    if (ck::textSize(f, fs, text).x <= maxW) return text;
    std::string t = text;
    while (!t.empty()) {
        do t.pop_back();
        while (!t.empty() && (static_cast<unsigned char>(t.back()) & 0xC0) == 0x80);
        if (ck::textSize(f, fs, t + "..").x <= maxW) return t + "..";
    }
    return std::string();
}

struct Cell {
    const Track* t = nullptr;
    const std::string* site = nullptr;
    bool held = false, current = false, faint = false; // faint: not a map for this game
    ImVec4 colour;
    std::string foot; // the time under the name
};

void drawPicture(ImDrawList* dl, const Cell& c, ImVec2 p, ImVec2 size) {
    const int key = thumbKey(*c.site, c.t->id);
    if (const Thumb* th = g_thumbs.get(key)) {
        const float aspect = static_cast<float>(th->w) / static_cast<float>(th->h), target = size.x / size.y;
        ImVec2 a(0, 0), b(1, 1);
        if (aspect > target) {
            a.x = (1.0f - target / aspect) * 0.5f;
            b.x = 1.0f - a.x;
        } else {
            a.y = (1.0f - aspect / target) * 0.5f;
            b.y = 1.0f - a.y;
        }
        dl->AddImage(static_cast<ImTextureID>(th->tex), p, p + size, a, b, c.faint ? IM_COL32(110, 110, 110, 255) : IM_COL32_WHITE);
        return;
    }
    if (tmx::knownSite(*c.site) && c.t->thumbnail && !g_noThumb.count(key) && !g_thumbInflight.count(key)) g_wanted.push_back(Wanted{key, *c.site, *c.t});
}

// The card. Returns the clicked tile or -1. pictures off: the small widget (colours only).
int drawCells(const ck::Palette& pal, const std::vector<Cell>& cells, int size, const std::vector<bingo::Line>& lines, float side, int selected, bool pictures) {
    const float s = S();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float gap = std::max(1.0f, (pictures ? (size > 6 ? 3.0f : 5.0f) : 2.0f) * s);
    const float cw = std::floor((side - gap * static_cast<float>(size - 1)) / static_cast<float>(size));
    ImFont* f = ck::font(g_host, ck::kFontSmall);
    const float fs = ImGui::GetFontSize() * (size > 6 ? 0.72f : 0.82f);
    int clicked = -1;
    for (size_t i = 0; i < cells.size(); i++) {
        const Cell& c = cells[i];
        const ImVec2 p(p0.x + static_cast<float>(static_cast<int>(i) % size) * (cw + gap), p0.y + static_cast<float>(static_cast<int>(i) / size) * (cw + gap));
        const ImVec2 q = p + ImVec2(cw, cw);
        bool hot = false;
        if (pictures) {
            ImGui::SetCursorScreenPos(p);
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::InvisibleButton("tile", ImVec2(cw, cw))) clicked = static_cast<int>(i);
            hot = ImGui::IsItemHovered();
            if (hot && ImGui::BeginTooltip()) {
                ImGui::TextUnformatted(c.t->name.c_str());
                if (!c.foot.empty()) ImGui::TextUnformatted(c.foot.c_str());
                ImGui::EndTooltip();
            }
            ImGui::PopID();
        }
        dl->AddRectFilled(p, q, ck::u32(pictures ? pal.bg2 : pal.surface3));
        if (pictures) {
            dl->PushClipRect(p, q, true);
            drawPicture(dl, c, p, ImVec2(cw, cw));
            if (c.held) dl->AddRectFilled(p, q, ck::u32(c.colour, 0.38f));
            const float pad = 4.0f * s, lh = fs * 1.2f;
            const bool two = !c.foot.empty() && cw >= 66.0f * s;
            const float bar = pad * 1.5f + lh * (two ? 2.0f : 1.0f);
            if (cw >= 40.0f * s) {
                dl->AddRectFilledMultiColor(ImVec2(p.x, q.y - bar - 14.0f * s), ImVec2(q.x, q.y - bar), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 165), IM_COL32(0, 0, 0, 165));
                dl->AddRectFilled(ImVec2(p.x, q.y - bar), q, IM_COL32(0, 0, 0, 165));
                ck::text(dl, f, fs, ImVec2(p.x + pad, q.y - bar + pad * 0.5f), IM_COL32(255, 255, 255, c.faint ? 150 : 255), fitText(f, fs, c.t->name, cw - pad * 2.0f));
                if (two) ck::text(dl, f, fs, ImVec2(p.x + pad, q.y - bar + pad * 0.5f + lh), IM_COL32(210, 210, 210, 230), fitText(f, fs, c.foot, cw - pad * 2.0f));
            }
            dl->PopClipRect();
        } else if (c.held) {
            dl->AddRectFilled(p, q, ck::u32(c.colour));
        }
        if (c.held && pictures) dl->AddRect(p, q, ck::u32(c.colour), 0.0f, 0, 2.5f * s);
        if (c.current) dl->AddRect(p, q, IM_COL32(255, 255, 255, 255), 0.0f, 0, std::max(1.5f, 2.0f * s));
        if (hot || selected == static_cast<int>(i)) dl->AddRect(p, q, ck::u32(pal.accent), 0.0f, 0, 2.0f * s);
    }
    for (const bingo::Line& l : lines) {
        const auto centre = [&](int i) {
            return ImVec2(p0.x + static_cast<float>(i % size) * (cw + gap) + cw * 0.5f, p0.y + static_cast<float>(i / size) * (cw + gap) + cw * 0.5f);
        };
        ImVec2 a = centre(l.cells.front()), b = centre(l.cells.back());
        const ImVec2 d((b.x - a.x) * 0.5f / static_cast<float>(l.cells.size() - 1), (b.y - a.y) * 0.5f / static_cast<float>(l.cells.size() - 1));
        a = a - d * 0.7f;
        b = b + d * 0.7f;
        const float w = (pictures ? 5.0f : 3.0f) * s;
        dl->AddLine(a, b, IM_COL32(0, 0, 0, 120), w + 2.0f * s);
        dl->AddLine(a, b, l.colour >= 0 ? rgb(l.colour, 0.95f) : pictures ? ck::u32(pal.ok, 0.95f) : IM_COL32(255, 255, 255, 220), w);
    }
    ImGui::SetCursorScreenPos(p0);
    const float full = cw * static_cast<float>(size) + gap * static_cast<float>(size - 1);
    ImGui::Dummy(ImVec2(full, full));
    return clicked;
}

void infoRow(const ck::Palette& pal, const char* label, const std::string& value) {
    ImGui::PushStyleColor(ImGuiCol_Text, pal.muted);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::SameLine(110.0f * S());
    ImGui::TextUnformatted(value.c_str());
}
void colouredText(const ImVec4& c, const std::string& t) {
    ImGui::PushStyleColor(ImGuiCol_Text, c);
    ImGui::TextWrapped("%s", t.c_str());
    ImGui::PopStyleColor();
}
void msgLine(const ck::Palette& pal) {
    if (g_msg.text.empty() || (tickMs() - g_msg.at > 20000 && g_msg.kind != 0)) return;
    colouredText(g_msg.kind == 1 ? pal.ok : g_msg.kind == 2 ? pal.warn : pal.muted, g_msg.text);
}

void playButton(const ck::Look& L, const ck::Palette& pal, const std::string& site, const Track& t) {
    const float w = 120.0f * S();
    if (!playable(site)) {
        colouredText(pal.muted, "Plays in " + tmx::siteHost(site));
        return;
    }
    if (g_later.active && g_later.t.id == t.id) {
        if (ck::button(L, "Cancel", ImVec2(w, 0))) {
            g_later = Later();
            setMsg("", 0);
        }
        return;
    }
    const std::string off = playBlock();
    const bool leave = !off.empty() && canLeaveRace();
    ImGui::BeginDisabled(g_mapBusy);
    if (ck::button(L, off.empty() || leave ? "Play" : "Play later", ImVec2(w, 0), true)) play(site, t);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (leave) ImGui::SetTooltip("Leaves the race.");
        else if (!off.empty()) ImGui::SetTooltip("Starts in the main menu.");
    }
}
void playState(const ck::Palette& pal, const Track& t) {
    if (g_later.active && g_later.t.id == t.id) colouredText(pal.muted, g_later.leave ? "Starting..." : "Plays in the main menu");
    msgLine(pal);
}

// Grid left, the picked tile right; one below the other on a narrow page.
struct Layout {
    bool wide;
    float side;
};
Layout layout() {
    const float s = S();
    const ImVec2 a = ImGui::GetContentRegionAvail();
    Layout l;
    l.wide = a.x > 500.0f * s;
    l.side = l.wide ? std::min(a.x - 240.0f * s, std::max(300.0f * s, a.y - 4.0f * s)) : a.x;
    l.side = std::max(120.0f * s, std::min(l.side, 900.0f * s));
    return l;
}

// The next button stays in this row if it fits.
void sameRow(const char* label) {
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(label).x + 44.0f * S()) ImGui::NewLine();
}

void boardCells(const ck::Palette& pal, std::vector<Cell>& v) {
    for (const bingo::Tile& t : g_board.tiles) {
        Cell c;
        c.t = &t.t;
        c.site = &t.site;
        c.held = t.holder.held;
        c.colour = holderColour(pal, t.holder);
        c.faint = !playable(t.site);
        c.foot = t.holder.held ? ck::fmtTime(t.holder.time) + "  " + t.holder.name : t.t.authorTime > 0 ? ck::fmtTime(t.t.authorTime) : std::string();
        v.push_back(c);
    }
    if (g_statusUid == g_uid && g_status.trackId > 0)
        for (size_t i = 0; i < v.size(); i++) v[i].current = g_board.tiles[i].site == g_status.site && g_board.tiles[i].t.id == g_status.trackId;
}

void drawConnect(const ck::Palette& pal, const ck::Look& L) {
    const float s = S();
    if (!g_conn.active) {
        ImGui::TextWrapped("Shows whether a map is still unfinished on TMX. Needs an account on 100tmx.com.");
        ImGui::Dummy(ImVec2(0, 4.0f * s));
        ImGui::BeginDisabled(inFlight(kDevice));
        if (ck::button(L, "Connect", ImVec2(120.0f * s, 0), true)) connect();
        ImGui::EndDisabled();
        if (!g_onlineErr.empty()) colouredText(pal.warn, g_onlineErr);
        return;
    }
    ImGui::TextWrapped("Enter this code on 100tmx.com/link:");
    ImFont* f = ck::font(L, ck::kFontDisplay);
    const float fs = ImGui::GetFontSize() * 2.6f;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const ImVec2 ts = ck::textSize(f, fs, g_conn.d.userCode);
    ck::text(ImGui::GetWindowDrawList(), f, fs, p, ck::u32(pal.text), g_conn.d.userCode);
    ImGui::Dummy(ImVec2(ts.x, ts.y + 6.0f * s));
    if (ck::button(L, "Open", ImVec2(90.0f * s, 0), true)) openLink(g_conn.d.verifyUrl);
    ImGui::SameLine();
    if (ck::button(L, "Copy", ImVec2(90.0f * s, 0))) ImGui::SetClipboardText(g_conn.d.userCode.c_str());
    ImGui::SameLine();
    if (ck::button(L, "Cancel", ImVec2(90.0f * s, 0))) g_conn = Connecting();
    ck::hint(pal, "Waiting for the website...");
}

bool bridgeThere() {
    return ck::abiAtLeast(g_host, 3) && g_host->bridge_request && g_host->bridge_state && g_host->bridge_state() == HORIZON_BRIDGE_CONNECTED;
}
void HORIZON_CALL uploadAnswer(void* user, int32_t status, const char*, const void* body, uint32_t len) {
    if (static_cast<int>(reinterpret_cast<intptr_t>(user)) != g_uploadSerial || !g_host) return;
    const bool pressed = g_uploadBusy;
    g_uploadBusy = false;
    const int v = status == 200 && body ? tmx100::uploading(std::string(static_cast<const char*>(body), len)) : -1;
    g_upload = v < 0 ? kUploadUnknown : v ? kUploadOn : kUploadOff;
    if (!pressed) return;
    logf(HORIZON_LOG_INFO, "autosave upload activated: %s", g_upload == kUploadOn ? "on" : "failed");
    if (g_upload != kUploadOn) ck::toast(g_host, HORIZON_TOAST_WARN, "Not activated", "Try it in TM Horizon");
}
void askUpload(bool enable) {
    if (!bridgeThere() || g_uploadBusy) return;
    g_uploadAt = tickMs();
    g_uploadBusy = enable;
    void* const serial = reinterpret_cast<void*>(static_cast<intptr_t>(++g_uploadSerial));
    const std::string body = "{\"site\":" + quoted(g_gameSite) + ",\"confirmed\":true}";
    const HorizonResult r = enable ? g_host->bridge_request(g_host->plugin, "POST", "/v1/upload/enable", body.data(), static_cast<uint32_t>(body.size()), &uploadAnswer, serial)
                                   : g_host->bridge_request(g_host->plugin, "GET", ("/v1/upload/state?site=" + g_gameSite).c_str(), nullptr, 0, &uploadAnswer, serial);
    if (r != HORIZON_OK) g_uploadBusy = false;
}
// -1 not in this client, 0 off, 1 running, 2 in a moment or after a restart
int uploadModule(int on = -1) {
    if (g_fakeModule != -9) {
        if (on >= 0) g_fakeModule = on;
        return g_fakeModule;
    }
    return g_switchPlugin ? g_switchPlugin("tmx-upload", on) : -1;
}
FARPROC uploadExport(const char* name) {
    const HMODULE m = GetModuleHandleW(L"tmx-upload.dll");
    return m ? GetProcAddress(m, name) : nullptr;
}
uint32_t uploaderBits() {
    if (g_fakeModule != -9) return g_fakeUploader;
    const auto f = reinterpret_cast<UploadStateFn>(uploadExport("TmxUpload_State"));
    return f ? f() : 0;
}
// A button at the right end of the open row.
bool rowButton(const ck::Look& L, const char* label, float width, bool primary = false, float right = 0.0f) {
    const float h = ImGui::GetFrameHeight();
    ck::rowControl(width + right, h);
    return ck::button(L, label, ImVec2(width, h), primary);
}
// The project lives from replays on TMX. Two ways to get the autosaves there: TM Horizon, or the browser extension
// through the TMX Upload module. One is enough; both are switched on here, after a press.
void drawUpload(const ck::Look& L) {
    const float s = S();
    ck::sectionHeading(g_host, "Autosave upload");
    // TM Horizon
    const bool there = bridgeThere();
    if (!there) g_upload = kUploadUnknown;
    else if (!g_uploadAt || tickMs() - g_uploadAt > kUploadLookMs) askUpload(false);
    const char* st = !there ? "Not running"
                     : g_upload == kUploadOn ? "Uploads this game's new autosaves"
                     : g_upload == kUploadOff ? "Connected, upload is off"
                                              : "Connected";
    ck::rowBegin(g_host, "TM Horizon", "Uploads new autosaves with your TMX account.", st);
    if (there && g_upload == kUploadOff) {
        ImGui::BeginDisabled(g_uploadBusy);
        if (rowButton(L, "Activate", 100.0f * s, true)) askUpload(true);
        ImGui::EndDisabled();
    }
    ck::rowEnd(g_host);
    // the browser extension
    const int mod = uploadModule();
    const uint32_t bits = mod == 1 ? uploaderBits() : 0;
    st = mod < 0 ? "Needs the TMX Upload module"
         : mod == 0 ? "Off"
         : mod == 2 ? "Starting..."
         : (bits & 4u) ? "Connected"
         : (bits & 1u) ? "Waiting for the browser" : "Not available, see TMX Upload";
    ck::rowBegin(g_host, "Browser extension", "The TMX extension from 100tmx.com, without TM Horizon. Needs a browser signed in to TMX.", st);
    if (mod == 0) {
        if (rowButton(L, "Activate", 100.0f * s, true)) uploadModule(1);
    } else if (mod == 1) {
        if (rowButton(L, "Off", 60.0f * s)) uploadModule(0);
    }
    ck::rowEnd(g_host);
}

ImVec4 toneColour(const ck::Palette& pal, int tone) { return tone == tmx100::kGood ? pal.ok : tone == tmx100::kWarn ? pal.warn : tone == tmx100::kMuted ? pal.muted : pal.text; }
void statusLines(const ck::Palette& pal) {
    if (g_uid.empty()) {
        ck::hint(pal, "Load a map");
        return;
    }
    if (g_statusUid != g_uid) {
        ck::hint(pal, !bingo::uidOk(g_uid) ? "Not on TMX" : g_statusErr.empty() ? "Asking 100tmx.com..." : g_statusErr.c_str());
        return;
    }
    const tmx100::Text t = tmx100::statusLine(g_status);
    colouredText(toneColour(pal, t.tone), t.text);
    const std::string also = tmx100::alsoLine(g_status);
    if (!also.empty() && g_showOthers) colouredText(pal.warn, also);
    if (g_finishMs > 0 && g_status.open == 1 && !g_status.excluded) colouredText(pal.ok, "Finished in " + ck::fmtTime(g_finishMs) + ", upload the replay");
}

void shareRow() {
    const bool known = !g_uid.empty() && g_statusUid == g_uid;
    const char* st = !g_share || !known ? nullptr
                     : g_status.marked ? "100tmx.com shows you on this map"
                     : !g_status.onExchange ? "Not shown: this map is not on TMX"
                     : g_status.excluded || g_status.open != 1 ? "Not shown: only unfinished maps are listed" : nullptr;
    if (ck::switchRow(g_host, "Share", &g_share, "Others see on 100tmx.com that you drive this map.", st)) {
        g_host->set_int(g_host->plugin, "Share", g_share ? 1 : 0);
        g_reportAt = 0;
    }
}

// ---- the running map
void HORIZON_CALL drawMapPage(void*) {
    if (!g_enabled || !g_host) return;
    beginFrame();
    const float s = S();
    const ck::Palette pal = ck::palette(g_host);
    const ck::Look L = ck::look(g_host);
    if (!linked()) {
        drawConnect(pal, L);
        drawUpload(L);
        return;
    }
    ck::titleItem(L, g_uid.empty() ? "No map" : g_mapName.empty() ? "Map" : g_mapName.c_str());
    statusLines(pal);
    if (!g_uid.empty() && g_statusUid == g_uid && g_status.onExchange) {
        ImGui::Dummy(ImVec2(0, 4.0f * s));
        if (g_status.trackId > 0) infoRow(pal, "Exchange", g_status.exchange + " #" + std::to_string(g_status.trackId));
        ImGui::Dummy(ImVec2(0, 4.0f * s));
        if (ck::button(L, "TMX page", ImVec2(110.0f * s, 0))) openLink(g_status.url);
        ImGui::SameLine();
        if (ck::button(L, "Upload", ImVec2(110.0f * s, 0), g_finishMs > 0)) openLink(g_status.uploadUrl);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Opens TMX in the browser.");
    }
    ImGui::Dummy(ImVec2(0, 10.0f * s));
    shareRow();
    drawUpload(L);
}

// ---- settings: the window on screen, the messages, the upload, the connection
void drawSettings() {
    beginFrame();
    const float s = S();
    const ck::Look L = ck::look(g_host);
    const auto row = [](const char* label, bool* v, const char* key, const char* help) {
        if (ck::switchRow(g_host, label, v, help)) g_host->set_int(g_host->plugin, key, *v ? 1 : 0);
    };
    ck::sectionHeading(g_host, "While driving", true);
    if (g_showWidget) {
        const int shown = g_showWidget("tmx100", "status", -1);
        bool on = shown == 1;
        if (shown >= 0 && ck::switchRow(g_host, "Map window", &on, "Says whether the map is still open or who finished it. Move it with Layout.")) g_showWidget("tmx100", "status", on ? 1 : 0);
    }
    row("Other drivers", &g_showOthers, "ShowOthers", "The window names who else drives this map.");
    ck::sectionHeading(g_host, "Messages");
    row("Somebody joins", &g_tellOthers, "TellOthers", "When another driver starts on your map.");
    row("Map finished", &g_tellFinished, "TellFinished", "When somebody finishes your map before you.");
    drawUpload(L);
    ck::sectionHeading(g_host, "100tmx.com");
    if (linked()) {
        shareRow();
        ck::rowBegin(g_host, "Connection", "Bingo uses the same one.", "Connected");
        if (rowButton(L, "Disconnect", 110.0f * s)) unlinkSite("");
        ck::rowEnd(g_host);
    } else {
        drawConnect(ck::palette(g_host), L);
    }
}

// ---- the weekly board
void HORIZON_CALL drawWeeklyPage(void*) {
    if (!g_enabled || !g_host) return;
    beginFrame();
    const float s = S();
    const ck::Palette pal = ck::palette(g_host);
    const ck::Look L = ck::look(g_host);
    if (!linked()) {
        drawConnect(pal, L);
        return;
    }
    g_drawnBoard = tickMs();
    if (!g_haveBoard) {
        if (!g_onlineErr.empty()) colouredText(pal.warn, g_onlineErr);
        else if (g_boardsKnown && g_boardId.empty()) ImGui::TextWrapped("You are not on this week's board yet.");
        else ck::hint(pal, "Loading...");
        if (g_boardsKnown && g_boardId.empty() && ck::button(L, "Website", ImVec2(110.0f * s, 0), true)) openLink(std::string(kSite) + "/events/bingo");
        return;
    }
    const Layout l = layout();
    std::vector<Cell> cells;
    boardCells(pal, cells);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::BeginGroup();
    const int hit = drawCells(pal, cells, g_board.info.size, g_board.lines, l.side, g_selBoard, true);
    ImGui::EndGroup();
    if (hit >= 0) g_selBoard = hit;
    pumpThumbs();
    if (l.wide) ImGui::SetCursorScreenPos(ImVec2(p0.x + l.side + 16.0f * s, p0.y));
    ImGui::BeginGroup();
    if (g_selBoard >= 0 && static_cast<size_t>(g_selBoard) < g_board.tiles.size()) {
        const bingo::Tile& t = g_board.tiles[static_cast<size_t>(g_selBoard)];
        ck::titleItem(L, t.t.name.c_str());
        infoRow(pal, "Exchange", tmx::knownSite(t.site) ? tmx::siteLabel(t.site) : "?");
        if (t.t.authorTime > 0) infoRow(pal, "Author time", ck::fmtTime(t.t.authorTime));
        infoRow(pal, "Held by", t.holder.held ? t.holder.name : std::string("nobody"));
        if (t.holder.held && t.holder.time > 0) infoRow(pal, "Time", ck::fmtTime(t.holder.time));
        ImGui::Dummy(ImVec2(0, 4.0f * s));
        playButton(L, pal, t.site, t.t);
        ImGui::BeginDisabled(g_checking >= 0);
        if (ck::button(L, "Check", ImVec2(95.0f * s, 0))) checkTile(t.idx);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Looks for your replay on TMX.");
        ImGui::SameLine();
        if (ck::button(L, "Upload", ImVec2(85.0f * s, 0))) openLink(t.uploadUrl);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Opens TMX in the browser.");
        playState(pal, t.t);
    } else {
        ck::hint(pal, "Pick a tile");
    }
    ImGui::EndGroup();
}

// ---- widget
void HORIZON_CALL drawWidget(void*) {
    if (!g_enabled || !g_host) return;
    const HorizonImGuiFrame frame(g_host); // draws into a video's frame too
    const ck::Palette pal = ck::palette(g_host);
    const ck::Look L = ck::look(g_host);
    const float s = S(), fs = ImGui::GetFontSize(), small = fs * 0.88f, w = 210.0f * s;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* body = ck::font(L, ck::kFontBody);
    // the state as a word in its colour, the points on the right, then the map and who finished it
    std::string head = "100% TMX", right, line;
    ImVec4 tone = pal.muted;
    const tmx100::Status& st = g_status;
    if (!linked()) line = "Not connected";
    else if (g_uid.empty()) line = "No map";
    else if (g_statusUid != g_uid) line = !bingo::uidOk(g_uid) ? "Not on TMX" : g_statusErr.empty() ? "Asking 100tmx.com..." : g_statusErr;
    else if (!st.onExchange || !st.known || st.open < 0 || (st.open == 1 && st.excluded)) line = tmx100::statusLine(st).text;
    else if (st.open == 1) {
        head = "Open";
        tone = pal.ok;
        if (st.score > 0) right = std::to_string(st.score) + (st.score == 1 ? " point" : " points");
        line = g_finishMs > 0 ? "Finished in " + ck::fmtTime(g_finishMs) + ", upload it" : "Nobody has finished it";
    } else {
        head = "Finished";
        tone = pal.text;
        right = st.finishedAt;
        line = st.finishedBy.empty() ? std::string() : "by " + st.finishedBy;
    }
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float titleH = ck::drawWidgetTitle(L, dl, p0, w, head.c_str(), fs * 1.25f, ck::u32(st.open == 1 && head == "Open" ? pal.ok : pal.text));
    if (!right.empty()) {
        const ImVec2 ts = ck::textSize(body, small, right);
        ck::text(dl, body, small, ImVec2(p0.x + w - ts.x, p0.y + std::max(0.0f, (fs * 1.25f - ts.y) * 0.5f)), ck::u32(pal.muted), right);
    }
    float y = p0.y + titleH + 2.0f * s;
    const auto put = [&](const std::string& t, float size, const ImVec4& c) {
        if (t.empty()) return;
        ck::text(dl, body, size, ImVec2(p0.x, y), ck::u32(c), fitText(body, size, t, w));
        y += size * 1.3f;
    };
    if (!g_uid.empty()) put(g_mapName, fs, pal.text);
    put(line, small, head == "Open" && g_finishMs > 0 ? pal.ok : pal.muted);
    if (linked() && !g_uid.empty() && g_statusUid == g_uid && g_showOthers) put(tmx100::alsoLine(st), small, pal.warn);
    ImGui::Dummy(ImVec2(w, y - p0.y));
}

// ---------------------------------------------------------------- lifetime
void releaseAllTextures() {
    std::vector<Thumb> all;
    g_thumbs.clear(&all);
    for (const Thumb& t : all) releaseTex(t.tex);
    for (uint64_t t : g_deferred) releaseTex(t);
    g_deferred.clear();
    g_thumbInflight.clear();
    g_noThumb.clear();
    g_wanted.clear();
}
void resetState() {
    g_net.cancelAll();
    g_siteNet.cancelAll();
    g_pending.clear();
    g_gen++;
    g_later = Later();
    g_start = Start();
    g_conn = Connecting();
    g_mapBusy = false;
    g_msg = Msg();
    g_frame = -1;
    g_thumbPause = 0;
    g_drawnBoard = 0;
    g_upload = kUploadUnknown;
    g_uploadAt = 0;
    g_uploadSerial++;
    g_uploadBusy = false;
    clearOnline();
    releaseAllTextures();
}
void begin() { // switched on, or the game started
    g_share = g_host->get_int(g_host->plugin, "Share", 0) == 1;
    g_showOthers = g_host->get_int(g_host->plugin, "ShowOthers", 1) != 0;
    g_tellOthers = g_host->get_int(g_host->plugin, "TellOthers", 1) != 0;
    g_tellFinished = g_host->get_int(g_host->plugin, "TellFinished", 1) != 0;
    g_token = bingo::loadToken();
    g_keyStored = linked();
    g_keyAt = 0;
}
void leaveMap() {
    releaseMark();
    g_uid.clear();
    g_mapName.clear();
    g_statusUid.clear(); // loaded again: ask again, it may be finished by now
    g_statusErr.clear();
    g_finishMs = -1;
}

int hookOut(char* out, int32_t outSize, const std::string& text, int code) {
    if (out && outSize > 0) {
        const size_t n = std::min(text.size(), static_cast<size_t>(outSize - 1));
        memcpy(out, text.data(), n);
        out[n] = 0;
    }
    return code;
}
std::string stateText() {
    char b[1200];
    snprintf(b, sizeof(b), "upload=%d module=%d linked=%d connecting=%d share=%d marked=%d known=%d open=%d score=%d also=%d board=%d tiles=%d checking=%d links=%d map=\"%s\" line=\"%s\" msg=\"%s\" err=\"%s\" file=\"%s\" url=\"%s\"",
             g_upload, uploadModule(), linked() ? 1 : 0, g_conn.active ? 1 : 0, g_share ? 1 : 0, g_marked ? 1 : 0, !g_uid.empty() && g_statusUid == g_uid ? 1 : 0, g_status.open, g_status.score, static_cast<int>(g_status.alsoHere.size()),
             g_haveBoard ? 1 : 0, static_cast<int>(g_board.tiles.size()), g_checking, g_links, g_uid.c_str(), tmx100::statusLine(g_status).text.c_str(), g_msg.text.c_str(),
             (g_onlineErr.empty() ? g_statusErr : g_onlineErr).c_str(), g_lastFile.c_str(), g_lastUrl.c_str());
    return b;
}

} // namespace

// ---------------------------------------------------------------- exports -----------------------
static const HorizonPluginInfo kInfo = {
    HORIZON_ABI,
    "tmx100",
    "100% TMX",
    kVersion,
    HORIZON_GAME_ALL,
    HORIZON_CAP_MENU | HORIZON_CAP_GAME_CONTROL | HORIZON_CAP_OVERLAY | HORIZON_CAP_GAME_EVENTS,
    HORIZON_FLAG_ONLINE_OK | HORIZON_FLAG_LIVE_TOGGLE,
    "cheatoskar",
    "Is this map still unfinished on TMX, and who else drives it.",
    HORIZON_ABI_MINOR,
};

extern "C" {

HORIZON_EXPORT const HorizonPluginInfo* HORIZON_CALL HorizonPlugin_Info(void) { return &kInfo; }

HORIZON_EXPORT int32_t HORIZON_CALL HorizonPlugin_Init(const HorizonHostApi* host) {
    if (!host || host->abi != HORIZON_ABI) return 1;
    if (!ck::abiAtLeast(host, 3) || !host->register_panel) {
        if (host->log) host->log(host->plugin, HORIZON_LOG_WARN, "needs a host with ABI 1.3 (panels, toasts)");
        return 1;
    }
    if (!horizon_imgui_attach(host)) {
        host->log(host->plugin, HORIZON_LOG_WARN, "ImGui attach failed, no panels");
        return 1;
    }
    g_gameSite = ck::siteCode(host);
    if (g_gameSite.empty()) return 1;
    g_host = host;
    g_forever = ck::isForever(host);
    g_sites = tmx::sitesFor(g_gameSite);
    const HorizonGameInfo* gi = host->game_info ? host->game_info() : nullptr;
    const std::string ver = gi && gi->host_version && *gi->host_version ? gi->host_version : "0.4.0";
    const std::string ua = "TM-Horizon/" + ver + " (+https://tm-horizon.com)";
    g_net.configure(ua, 1000, 250);
    g_siteNet.configure(ua, 2100, 250);
    g_siteNet.setSite(kSiteHost);
    g_thumbDir = std::string(host->data_folder(host->plugin)) + "thumbs\\";
    tmx::pruneCache(g_thumbDir, kThumbCacheFiles);
    resetState();
    g_uid.clear();
    HMODULE h = nullptr; // the client itself: host.dll in the old games, HorizonHost.dll in the ModLoader
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(host->notify), &h) && h) {
        g_switchPlugin = reinterpret_cast<SwitchPluginFn>(GetProcAddress(h, "HorizonHost_SwitchPlugin"));
        g_showWidget = reinterpret_cast<ShowWidgetFn>(GetProcAddress(h, "HorizonHost_ShowWidget"));
    }
    g_enabled = true;
    begin();
    host->subscribe(host->plugin, HORIZON_EVENT_BIT(HORIZON_EVENT_MAP_LOADED) | HORIZON_EVENT_BIT(HORIZON_EVENT_GAME_STATE) | HORIZON_EVENT_BIT(HORIZON_EVENT_RACE_START) | HORIZON_EVENT_BIT(HORIZON_EVENT_FINISH) | HORIZON_EVENT_BIT(HORIZON_EVENT_MENU_ENTERED));

    HorizonPanelDef d = {};
    d.size = sizeof(d);
    d.key = "map";
    d.title = "Map";
    d.icon = HZ_ICON_CHECK;
    d.flags = HORIZON_PANEL_MENU_PAGE;
    d.draw = &drawMapPage;
    d.default_x = 0.15f;
    d.default_y = 0.10f;
    d.default_w = 0.60f;
    d.default_h = 0.75f;
    host->register_panel(host->plugin, &d);
    d.key = "weekly";
    d.title = "Weekly bingo";
    d.icon = HZ_ICON_LAYOUT_GRID;
    d.draw = &drawWeeklyPage;
    host->register_panel(host->plugin, &d);
    d = HorizonPanelDef();
    d.size = sizeof(d);
    d.key = "status";
    d.title = "Map window";
    d.icon = HZ_ICON_CHECK;
    d.flags = HORIZON_PANEL_HUD | HORIZON_PANEL_ON_MAP | HORIZON_PANEL_IN_RACE;
    d.draw = &drawWidget;
    d.default_x = 0.88f;
    d.default_y = 0.30f;
    d.default_bg = 80;
    host->register_panel(host->plugin, &d);
    host->log(host->plugin, HORIZON_LOG_INFO, "---- 100%% TMX %s start (%s, 100tmx.com: %s) ----", kVersion, tmx::siteHost(g_gameSite).c_str(), linked() ? "connected" : "not connected");
    return 0;
}

HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_DrawMenu(void) {
    if (g_enabled && g_host) drawSettings();
}

HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_Shutdown(void) {
    if (g_host) {
        if (g_host->unregister_panel)
            for (const char* k : {"map", "weekly", "status"}) g_host->unregister_panel(g_host->plugin, k);
        g_enabled = false;
        g_net.stop();
        g_siteNet.stop();
        resetState();
    }
    g_token.clear();
    g_host = nullptr;
    g_enabled = false;
}

HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_SetEnabled(int32_t enabled) {
    if (!g_host || (enabled != 0) == g_enabled) return;
    if (enabled) {
        g_enabled = true;
        begin();
    } else {
        g_enabled = false;
        resetState();
    }
}

HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_OnEvent(const HorizonEvent* e) {
    if (!e || !g_host) return;
    switch (e->type) {
    case HORIZON_EVENT_MAP_LOADED:
    case HORIZON_EVENT_GAME_STATE:
    case HORIZON_EVENT_RACE_START: {
        // TMNF/TMUF load the map before there is a race: only the next game state says that it is a solo run
        const bool load = e->type == HORIZON_EVENT_MAP_LOADED;
        const bool solo = e->type == HORIZON_EVENT_GAME_STATE ? e->game_state == HORIZON_STATE_SOLO_RACE : e->play_mode == HORIZON_MODE_SOLO;
        const bool mine = solo && !e->is_online && e->map && e->map->uid && *e->map->uid;
        if (load && (!mine || g_uid != e->map->uid)) leaveMap();
        if (!mine || (!load && g_uid == e->map->uid)) break;
        if (!load) leaveMap();
        g_uid = e->map->uid;
        g_mapName = ck::stripCodes(e->map->name ? e->map->name : "");
        g_finishMs = -1;
        g_reportAt = 0;
        g_reportTries = 0;
        break;
    }
    case HORIZON_EVENT_FINISH:
        if (!g_enabled || !e->is_local_player || e->is_online || e->play_mode != HORIZON_MODE_SOLO || e->time_ms <= 0 || g_uid.empty()) break;
        g_finishMs = g_finishMs > 0 ? std::min(g_finishMs, static_cast<int>(e->time_ms)) : static_cast<int>(e->time_ms);
        break;
    case HORIZON_EVENT_MENU_ENTERED: leaveMap(); break;
    default: break;
    }
}

// Once a frame while on: answers and downloads go on with the menu closed too.
HORIZON_EXPORT void HORIZON_CALL HorizonPlugin_DrawOverlay(void) { pump(); }

// Test seam (fake-host test, previews): a fetcher and a link sender instead of WinHTTP and the game window; requests
// run at once. A request to 100tmx.com reaches the fetcher as "GET <url>\n<headers>\n<body>" (or POST).
typedef void(HORIZON_CALL* TmxPutFn)(void* ctx, const char* type, const char* location, const void* body, int32_t len);
typedef int32_t(HORIZON_CALL* TmxFetchFn)(const char* url, int32_t follow, TmxPutFn put, void* ctx);
typedef int32_t(HORIZON_CALL* TmxLinkFn)(const char* link);
static void HORIZON_CALL testPut(void* ctx, const char* type, const char* location, const void* body, int32_t len) {
    tmx::NetResponse* r = static_cast<tmx::NetResponse*>(ctx);
    r->type = type ? type : "";
    r->location = location ? location : "";
    if (body && len > 0) r->body.assign(static_cast<const char*>(body), static_cast<size_t>(len));
}
HORIZON_EXPORT void HORIZON_CALL HorizonClient_TestNet(TmxFetchFn fetch, TmxLinkFn link) {
    if (!fetch) return;
    for (tmx::Net* n : {&g_net, &g_siteNet}) {
        n->stop();
        n->setSync(true);
        n->setFetcher([fetch](const std::string& url, size_t, bool follow) {
            tmx::NetResponse r;
            r.status = fetch(url.c_str(), follow ? 1 : 0, &testPut, &r);
            return r;
        });
        n->setSiteFetcher([fetch](const tmx::NetJob& j) {
            tmx::NetResponse r;
            r.status = fetch(((j.body.empty() ? "GET " : "POST ") + j.url + "\n" + j.headers + "\n" + j.body).c_str(), 0, &testPut, &r);
            return r;
        });
        if (link) n->setLinkSender([link](const std::string& l) { return link(l.c_str()) != 0; });
    }
    g_openLinks = false;
    if (g_host) { // the preview: after Init
        bingo::setTokenFolder(g_host->data_folder(g_host->plugin));
        g_token = bingo::loadToken();
    }
}
HORIZON_EXPORT void HORIZON_CALL HorizonClient_TestFolder(const char* folder) { bingo::setTokenFolder(folder ? folder : ""); }

// Test hook. token X | connect | pollnow | share N | again (ask for the map now) | board | sel N | play N | check N | activate N | module N BITS | tell N | unlink | pump | state
HORIZON_EXPORT int32_t HORIZON_CALL HorizonClient_TestHook(const char* cmd, char* out, int32_t outSize) {
    if (!cmd) return hookOut(out, outSize, "error: no command", -1);
    const std::string line = cmd;
    const size_t sp = line.find(' ');
    const std::string c = line.substr(0, sp), arg = sp == std::string::npos ? std::string() : line.substr(sp + 1);
    if (!g_host) return hookOut(out, outSize, c == "state" ? stateText() : std::string("error: not running"), c == "state" ? 0 : -1);
    pump();
    const int n = atoi(arg.c_str());
    if (c == "token") {
        g_token = arg;
    } else if (c == "key") { // look at the key file now
        g_keyAt = 0;
    } else if (c == "connect") {
        connect();
    } else if (c == "pollnow") {
        g_conn.nextPoll = 0;
    } else if (c == "share") {
        g_share = n != 0;
        g_reportAt = 0;
    } else if (c == "again") {
        g_reportAt = 0;
    } else if (c == "board") {
        askBoards();
    } else if (c == "sel") {
        g_selBoard = n;
    } else if (c == "play") {
        if (n < 0 || static_cast<size_t>(n) >= g_board.tiles.size()) return hookOut(out, outSize, "error: no such tile", -1);
        play(g_board.tiles[static_cast<size_t>(n)].site, g_board.tiles[static_cast<size_t>(n)].t);
    } else if (c == "check") {
        checkTile(n);
    } else if (c == "activate") {
        askUpload(true);
    } else if (c == "module") { // the TMX Upload module: its state, then TmxUpload_State's bits
        g_fakeModule = n;
        const size_t q = arg.find(' ');
        g_fakeUploader = q == std::string::npos ? 0u : static_cast<uint32_t>(atoi(arg.c_str() + q + 1));
    } else if (c == "tell") { // bit 1: other drivers, 2: map finished
        g_tellOthers = (n & 1) != 0;
        g_tellFinished = (n & 2) != 0;
    } else if (c == "map") { // previews: UID NAME, a map without an event
        const size_t q = arg.find(' ');
        g_uid = arg.substr(0, q);
        g_mapName = q == std::string::npos ? std::string() : arg.substr(q + 1);
        g_reportAt = 0;
    } else if (c == "unlink") {
        unlinkSite("");
    } else if (c != "state" && c != "pump") {
        return hookOut(out, outSize, "error: unknown command", -1);
    }
    pump();
    pump();
    return hookOut(out, outSize, stateText(), 0);
}

} // extern "C"
