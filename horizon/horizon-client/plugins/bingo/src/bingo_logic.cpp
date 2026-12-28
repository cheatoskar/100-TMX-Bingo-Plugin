// Bingo: see bingo_logic.h.
#include "bingo_logic.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "common/json.h"

namespace bingo {

using horizon::Json;

const char* const kGoals[kGoalCount] = {"Finish", "Bronze", "Silver", "Gold", "Author"};

namespace {

std::string str(const Json& j, const char* key) {
    const Json* v = j.get(key);
    return v ? v->asString() : std::string();
}
int num(const Json& j, const char* key, int fallback) {
    const Json* v = j.get(key);
    return v && v->isNumber() ? static_cast<int>(v->asInt()) : fallback;
}
bool flag(const Json& j, const char* key) {
    const Json* v = j.get(key);
    return v && v->type == Json::Bool && v->b;
}
const Json* list(const Json& j, const char* key) {
    const Json* v = j.get(key);
    return v && v->type == Json::Array ? v : nullptr;
}
bool parse(const std::string& body, Json& out) {
    std::string err;
    return horizon::JsonParser::parse(body, out, err) && out.type == Json::Object;
}

Holder parseHolder(const Json* h, int myTeam) {
    Holder o;
    if (!h || h->type != Json::Object) return o;
    o.held = true;
    o.name = str(*h, "name");
    o.time = num(*h, "replayTime", -1);
    o.mine = flag(*h, "mine");
    const int team = num(*h, "team", -1);
    o.ours = o.mine || flag(*h, "myTeam") || (myTeam >= 0 && team == myTeam);
    o.colour = parseColour(str(*h, "color"));
    return o;
}

bool parseInfo(const Json& j, BoardInfo& o) {
    if (j.type != Json::Object) return false;
    o.id = str(j, "id");
    o.weekly = str(j, "kind") == "weekly";
    o.title = str(j, "title");
    if (o.title.empty()) o.title = o.weekly ? "Weekly board" : "Board";
    o.size = num(j, "size", 0);
    o.teams = num(j, "teams", 0);
    o.endsAt = parseIsoTime(str(j, "endsAt"));
    return !o.id.empty() && o.size >= 1 && o.size <= 20;
}

std::vector<Standing> parseStandings(const Json* a) {
    std::vector<Standing> v;
    if (!a) return v;
    for (const Json& e : a->arr) {
        if (e.type != Json::Object) continue;
        Standing s;
        s.place = num(e, "place", static_cast<int>(v.size()) + 1);
        s.name = str(e, "name");
        if (s.name.empty()) s.name = "?";
        s.colour = parseColour(str(e, "color"));
        s.tiles = num(e, "tiles", 0);
        s.lines = num(e, "lines", 0);
        s.points = num(e, "points", 0);
        s.mine = flag(e, "mine");
        v.push_back(s);
    }
    return v;
}

Json jn(double n) {
    Json j;
    j.type = Json::Number;
    j.num = n;
    return j;
}
Json js(const std::string& s) {
    Json j;
    j.type = Json::String;
    j.str = s;
    return j;
}
Json jb(bool b) {
    Json j;
    j.type = Json::Bool;
    j.b = b;
    return j;
}

Json trackJson(const tmx::Track& t) {
    Json o;
    o.type = Json::Object;
    o.obj = {{"id", jn(t.id)}, {"name", js(t.name)}, {"author", js(t.author)}, {"uid", js(t.uid)}, {"authorTime", jn(t.authorTime)},
             {"difficulty", js(t.difficulty)}, {"environment", js(t.environment)}, {"thumbnail", jb(t.thumbnail)}, {"thumbKind", jn(t.thumbKind)}};
    return o;
}
bool trackFrom(const Json& j, tmx::Track& t) {
    if (j.type != Json::Object) return false;
    t.id = num(j, "id", 0);
    t.name = str(j, "name");
    t.author = str(j, "author");
    t.uid = str(j, "uid");
    t.authorTime = num(j, "authorTime", -1);
    t.difficulty = str(j, "difficulty");
    t.environment = str(j, "environment");
    t.thumbnail = flag(j, "thumbnail");
    t.thumbKind = num(j, "thumbKind", 0);
    return t.id > 0 && !t.uid.empty();
}

} // namespace

// ---------------------------------------------------------------- lines
std::vector<Line> linesOf(int size) {
    std::vector<Line> v;
    for (int r = 0; r < size; r++) {
        Line l;
        for (int c = 0; c < size; c++) l.cells.push_back(r * size + c);
        v.push_back(l);
    }
    for (int c = 0; c < size; c++) {
        Line l;
        for (int r = 0; r < size; r++) l.cells.push_back(r * size + c);
        v.push_back(l);
    }
    Line d, a;
    for (int i = 0; i < size; i++) {
        d.cells.push_back(i * size + i);
        a.cells.push_back(i * size + size - 1 - i);
    }
    v.push_back(d);
    v.push_back(a);
    return v;
}

std::string siteKey(const std::string& site, int trackId) { return site + "/" + std::to_string(trackId); }

// ---------------------------------------------------------------- own card
int goalTime(int goal, const Medals& m) {
    switch (goal) {
    case kBronze: return m.bronze;
    case kSilver: return m.silver;
    case kGold: return m.gold;
    case kAuthor: return m.author;
    default: return -1;
    }
}

bool goalMet(int goal, const Medals& m, int timeMs) {
    if (timeMs <= 0) return false;
    const int t = goalTime(goal, m);
    return t <= 0 || timeMs <= t;
}

std::vector<Line> fullLines(const SoloCard& c) {
    std::vector<Line> v;
    for (Line& l : linesOf(c.size)) {
        bool all = true;
        for (int i : l.cells) all = all && static_cast<size_t>(i) < c.tiles.size() && c.tiles[static_cast<size_t>(i)].done;
        if (!all) continue;
        l.mine = true;
        v.push_back(l);
    }
    return v;
}

SoloScore score(const SoloCard& c) {
    SoloScore s;
    for (const SoloTile& t : c.tiles) s.tiles += t.done ? 1 : 0;
    s.lines = static_cast<int>(fullLines(c).size());
    s.points = s.tiles * kTilePoints + s.lines * kLinePoints;
    return s;
}

int tileByUid(const SoloCard& c, const std::string& uid) {
    if (!c.active || uid.empty()) return -1;
    for (size_t i = 0; i < c.tiles.size(); i++)
        if (c.tiles[i].t.uid == uid) return static_cast<int>(i);
    return -1;
}

SoloHit finishSolo(SoloCard& c, const std::string& uid, const Medals& m, int timeMs) {
    SoloHit h;
    h.idx = tileByUid(c, uid);
    if (h.idx < 0 || !goalMet(c.goal, m, timeMs)) return h;
    SoloTile& t = c.tiles[static_cast<size_t>(h.idx)];
    if (t.done) {
        if (t.time < 0 || timeMs < t.time) {
            t.time = timeMs;
            h.better = true;
        }
        return h;
    }
    const size_t before = fullLines(c).size();
    t.done = true;
    t.time = timeMs;
    h.taken = true;
    h.newLines = static_cast<int>(fullLines(c).size() - before);
    if (h.newLines > 0 && c.bingoAtMs < 0) {
        c.bingoAtMs = c.drivenMs;
        h.firstBingo = true;
    }
    if (score(c).tiles == static_cast<int>(c.tiles.size())) {
        c.fullAtMs = c.drivenMs;
        h.full = true;
    }
    return h;
}

std::vector<tmx::Track> pickMaps(const std::vector<std::vector<tmx::Track>>& pools, size_t count, Rng& rng, const std::vector<int>& without) {
    std::set<int> used(without.begin(), without.end());
    std::set<std::string> uids;
    std::vector<std::vector<const tmx::Track*>> left;
    for (const auto& p : pools) {
        std::vector<const tmx::Track*> v;
        for (const tmx::Track& t : p)
            if (t.id > 0 && !t.uid.empty() && !t.name.empty()) v.push_back(&t);
        left.push_back(v);
    }
    std::vector<tmx::Track> out;
    // one from each pool in turn, so every stretch of time gives about as many maps
    bool any = true;
    while (out.size() < count && any) {
        any = false;
        for (auto& v : left) {
            while (!v.empty() && out.size() < count) {
                const size_t k = rng.below(static_cast<uint32_t>(v.size()));
                const tmx::Track* t = v[k];
                v[k] = v.back();
                v.pop_back();
                if (used.count(t->id) || uids.count(t->uid)) continue;
                used.insert(t->id);
                uids.insert(t->uid);
                out.push_back(*t);
                any = true;
                break;
            }
        }
    }
    for (size_t i = out.size(); i > 1; i--) std::swap(out[i - 1], out[rng.below(static_cast<uint32_t>(i))]);
    return out;
}

std::string soloToJson(const SoloCard& c) {
    Json o;
    o.type = Json::Object;
    Json tiles, spares;
    tiles.type = spares.type = Json::Array;
    for (const SoloTile& t : c.tiles) {
        Json e = trackJson(t.t);
        e.obj.emplace_back("done", jb(t.done));
        e.obj.emplace_back("time", jn(t.time));
        tiles.arr.push_back(e);
    }
    for (const tmx::Track& t : c.spares) spares.arr.push_back(trackJson(t));
    o.obj = {{"format", jn(1)}, {"site", js(c.site)}, {"size", jn(c.size)}, {"goal", jn(c.goal)}, {"drivenMs", jn(static_cast<double>(c.drivenMs))},
             {"bingoAtMs", jn(static_cast<double>(c.bingoAtMs))}, {"fullAtMs", jn(static_cast<double>(c.fullAtMs))}, {"tiles", tiles}, {"spares", spares}};
    std::string s;
    horizon::jsonWrite(s, o);
    return s + "\n";
}

bool soloFromJson(const std::string& text, SoloCard& out) {
    Json j;
    if (!parse(text, j)) return false;
    SoloCard c;
    c.site = str(j, "site");
    c.size = num(j, "size", 0);
    c.goal = num(j, "goal", 0);
    if (!tmx::knownSite(c.site) || c.size < 2 || c.size > 10 || c.goal < 0 || c.goal >= kGoalCount) return false;
    const auto ms = [&](const char* k, int64_t f) {
        const Json* v = j.get(k);
        return v && v->isNumber() ? static_cast<int64_t>(v->asInt()) : f;
    };
    c.drivenMs = std::max<int64_t>(0, ms("drivenMs", 0));
    c.bingoAtMs = ms("bingoAtMs", -1);
    c.fullAtMs = ms("fullAtMs", -1);
    const Json* tiles = list(j, "tiles");
    if (!tiles || tiles->arr.size() != static_cast<size_t>(c.size) * static_cast<size_t>(c.size)) return false;
    for (const Json& e : tiles->arr) {
        SoloTile t;
        if (!trackFrom(e, t.t)) return false;
        t.done = flag(e, "done");
        t.time = num(e, "time", -1);
        c.tiles.push_back(t);
    }
    if (const Json* sp = list(j, "spares"))
        for (const Json& e : sp->arr) {
            tmx::Track t;
            if (trackFrom(e, t)) c.spares.push_back(t);
        }
    c.active = true;
    out = c;
    return true;
}

// ---------------------------------------------------------------- the site
int64_t parseIsoTime(const std::string& s) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
    if (sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &se) < 5 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    const int64_t yy = y - (mo <= 2 ? 1 : 0), era = yy / 400, yoe = yy - era * 400;
    const int64_t doy = (153 * (mo > 2 ? mo - 3 : mo + 9) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (era * 146097 + doe - 719468) * 86400 + h * 3600 + mi * 60 + se;
}

int64_t parseColour(const std::string& s) {
    if (s.size() != 7 || s[0] != '#') return -1;
    char* end = nullptr;
    const long v = strtol(s.c_str() + 1, &end, 16);
    return end && !*end && v >= 0 ? v : -1;
}

std::string timeLeft(int64_t s) {
    if (s <= 0) return "closed";
    const int64_t d = s / 86400, h = s / 3600 % 24, m = s / 60 % 60;
    if (d > 0) return std::to_string(d) + " d " + std::to_string(h) + " h";
    if (h > 0) return std::to_string(h) + " h " + std::to_string(m) + " min";
    return std::to_string(m > 0 ? m : 1) + " min";
}

std::string driven(int64_t ms) {
    const int64_t s = (ms < 0 ? 0 : ms) / 1000;
    char b[48];
    if (s >= 3600) snprintf(b, sizeof(b), "%d:%02d:%02d", static_cast<int>(s / 3600), static_cast<int>(s / 60 % 60), static_cast<int>(s % 60));
    else snprintf(b, sizeof(b), "%d:%02d", static_cast<int>(s / 60), static_cast<int>(s % 60));
    return b;
}

bool parseDevice(const std::string& body, Device& out) {
    Json j;
    if (!parse(body, j)) return false;
    out.deviceCode = str(j, "deviceCode");
    out.userCode = str(j, "userCode");
    out.verifyUrl = str(j, "verifyUrl");
    out.expiresIn = std::max(30, num(j, "expiresIn", 600));
    out.interval = std::max(2, num(j, "interval", 5));
    if (!webLinkOk(out.verifyUrl)) out.verifyUrl = "https://100tmx.com/link";
    return !out.deviceCode.empty() && !out.userCode.empty();
}

std::string parsePoll(const std::string& body, std::string& token) {
    Json j;
    if (!parse(body, j)) return std::string();
    const std::string s = str(j, "status");
    if (s == "approved") token = str(j, "token");
    return s == "approved" && token.empty() ? std::string() : s;
}

bool parseBoards(const std::string& body, std::vector<BoardInfo>& out) {
    Json j;
    if (!parse(body, j)) return false;
    const Json* a = list(j, "boards");
    if (!a) return false;
    out.clear();
    for (const Json& e : a->arr) {
        BoardInfo b;
        if (parseInfo(e, b)) out.push_back(b);
    }
    return true;
}

bool parseBoard(const std::string& body, Board& out) {
    Json j;
    if (!parse(body, j)) return false;
    const Json* bj = j.get("board");
    Board b;
    if (!bj || !parseInfo(*bj, b.info)) return false;
    b.info.teams = num(*bj, "teamCount", 0);
    b.verify = str(*bj, "verify");
    b.earlier = flag(*bj, "earlier");
    b.myTeam = num(*bj, "myTeam", -1);
    const Json* tiles = list(j, "tiles");
    if (!tiles) return false;
    const int cells = b.info.size * b.info.size;
    b.tiles.resize(static_cast<size_t>(cells));
    for (int i = 0; i < cells; i++) b.tiles[static_cast<size_t>(i)].idx = i;
    for (const Json& e : tiles->arr) {
        if (e.type != Json::Object) continue;
        const int idx = num(e, "idx", -1);
        if (idx < 0 || idx >= cells) continue;
        Tile& t = b.tiles[static_cast<size_t>(idx)];
        t.site = str(e, "site");
        if (!tmx::knownSite(t.site)) t.site.clear();
        t.t.id = num(e, "trackId", 0);
        t.t.name = str(e, "name");
        if (t.t.name.empty()) t.t.name = "#" + std::to_string(t.t.id);
        t.t.authorTime = num(e, "authorTime", -1);
        t.t.difficulty = str(e, "difficulty");
        t.t.thumbKind = tmx::siteForever(t.site) ? 1 : 2;
        t.url = str(e, "url");
        t.uploadUrl = str(e, "uploadUrl");
        t.holder = parseHolder(e.get("holder"), b.myTeam);
    }
    if (const Json* ls = list(j, "lines"))
        for (const Json& e : ls->arr) {
            const Json* in = e.type == Json::Object ? list(e, "indices") : nullptr;
            if (!in || in->arr.size() < 2) continue;
            Line l;
            for (const Json& n : in->arr)
                if (n.isNumber() && n.asInt() >= 0 && n.asInt() < cells) l.cells.push_back(static_cast<int>(n.asInt()));
            l.colour = parseColour(str(e, "color"));
            l.mine = flag(e, "mine");
            if (l.cells.size() >= 2) b.lines.push_back(l);
        }
    b.players = parseStandings(list(j, "ladder"));
    b.teams = parseStandings(list(j, "teams"));
    out = b;
    return true;
}

bool parseHits(const std::string& body, std::vector<Hit>& out) {
    Json j;
    if (!parse(body, j)) return false;
    out.clear();
    const Json* a = list(j, "boards");
    if (!a) return !j.get("error"); // a map that is on no exchange: no boards
    for (const Json& e : a->arr) {
        if (e.type != Json::Object) continue;
        Hit h;
        h.board = str(e, "boardId");
        h.title = str(e, "title");
        if (h.title.empty()) h.title = str(e, "kind") == "weekly" ? "Weekly board" : "Board";
        h.idx = num(e, "idx", -1);
        const std::string v = str(e, "verify");
        h.takesTimes = v == "trust" || v == "game";
        h.holder = parseHolder(e.get("holder"), num(e, "myTeam", -1));
        if (!h.board.empty() && h.idx >= 0) out.push_back(h);
    }
    return true;
}

std::string siteError(const std::string& body) {
    Json j;
    if (!parse(body, j)) return std::string();
    const std::string d = str(j, "detail");
    return (d.empty() ? str(j, "error") : d).substr(0, 200);
}

CheckAnswer parseCheck(int status, const std::string& body) {
    CheckAnswer a;
    Json j;
    if (status != 200 || !parse(body, j) || !flag(j, "ok")) {
        a.text = status > 0 ? siteError(body) : std::string();
        if (a.text.empty()) a.text = tmx::netErrorText(status);
        if (a.text.empty()) a.text = "No answer";
        return a;
    }
    a.ok = true;
    a.captured = flag(j, "captured");
    if (a.captured) {
        a.time = num(j, "replayTime", -1);
        a.text = "Tile taken";
        return a;
    }
    a.time = num(j, "best", -1);
    const std::string r = str(j, "reason");
    a.text = r == "too-slow" ? "Not faster" : r == "before-board" ? "Replay is older than the board" : r == "no-replay" ? "No replay on TMX yet" : "Not taken";
    return a;
}

std::vector<int> lostTiles(const Board& before, const Board& now) {
    std::vector<int> v;
    if (before.info.id != now.info.id || before.tiles.size() != now.tiles.size()) return v;
    for (size_t i = 0; i < now.tiles.size(); i++)
        if (before.tiles[i].holder.ours && now.tiles[i].holder.held && !now.tiles[i].holder.ours) v.push_back(static_cast<int>(i));
    return v;
}

bool webLinkOk(const std::string& url) {
    if (url.compare(0, 8, "https://") != 0) return false;
    for (char c : url)
        if (static_cast<unsigned char>(c) <= 0x20 || c == '"' || c == '\\' || c == '<' || c == '>') return false;
    const size_t e = url.find_first_of("/?#", 8);
    const std::string host = url.substr(8, e == std::string::npos ? std::string::npos : e - 8);
    return host == "100tmx.com" || tmx::allowedHost(host);
}

const LengthChoice kBoardLengths[] = {{"Any length", -1}, {"Up to 37 s", 1}, {"Up to 1:06", 3}, {"Up to 2:10", 7}};
const int kBoardLengthCount = static_cast<int>(sizeof(kBoardLengths) / sizeof(kBoardLengths[0]));

namespace {
std::string quote(const std::string& s) {
    std::string o;
    horizon::jsonQuote(o, s);
    return o;
}
} // namespace

std::string createBody(const NewBoard& b) {
    std::string sites;
    for (const std::string& s : b.sites) sites += (sites.empty() ? "" : ",") + quote(s) + ":100";
    const int len = b.length > 0 && b.length < kBoardLengthCount ? kBoardLengths[b.length].maxBucket : -1;
    return "{\"action\":\"create\",\"title\":" + quote(b.title) + ",\"hours\":" + std::to_string(b.hours) + ",\"config\":{\"size\":" + std::to_string(b.size) + ",\"sites\":{" +
           sites + "},\"difficulties\":[" + (b.difficulty >= 0 ? std::to_string(b.difficulty) : std::string()) + "],\"maxLength\":" + (len >= 0 ? std::to_string(len) : std::string("null")) +
           ",\"teams\":" + std::to_string(b.teams) + ",\"verify\":\"" + (b.gameTimes ? "game" : "any") + "\",\"earlier\":" + (b.gameTimes && b.earlier ? "true" : "false") + "}}";
}

std::string joinBody(const std::string& board, int team) {
    return "{\"action\":\"join\",\"board\":" + quote(board) + (team > 0 ? ",\"team\":" + std::to_string(team) : std::string()) + "}";
}

std::string boardIdFrom(const std::string& text) {
    size_t a = 0, e = text.size();
    while (a < e && static_cast<unsigned char>(text[a]) <= 0x20) a++;
    while (e > a && static_cast<unsigned char>(text[e - 1]) <= 0x20) e--;
    std::string t = text.substr(a, e - a);
    if (t.find('/') != std::string::npos) {
        static const char kPath[] = "/events/bingo/";
        const size_t p = t.find(kPath);
        if (p == std::string::npos) return std::string();
        std::string host = t.substr(0, p);
        if (host.compare(0, 8, "https://") == 0) host.erase(0, 8);
        if (host != "100tmx.com" && host != "www.100tmx.com") return std::string();
        t = t.substr(p + sizeof(kPath) - 1);
        t = t.substr(0, t.find_first_of("/?#"));
        if (t == "new" || t == "history") return std::string(); // pages of the site, not boards
    }
    if (t.size() < 2 || t.size() > 64) return std::string();
    for (char c : t)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return std::string();
    return t;
}

std::string boardLink(const std::string& id) { return "https://100tmx.com/events/bingo/" + id; }

Entered parseEntered(int status, const std::string& body) {
    Entered r;
    Json j;
    if (!parse(body, j)) return r;
    r.board = str(j, "board");
    r.reason = str(j, "reason");
    if (boardIdFrom(r.board) != r.board) r.board.clear();
    if (const Json* a = list(j, "sides"))
        for (const Json& e : a->arr) {
            if (e.type != Json::Object) continue;
            Side s;
            s.team = num(e, "team", 0);
            s.name = str(e, "name");
            s.players = num(e, "players", 0);
            s.colour = parseColour(str(e, "color"));
            s.full = flag(e, "full");
            if (s.name.empty()) s.name = "Team " + std::to_string(s.team);
            if (s.team > 0) r.sides.push_back(s);
        }
    r.ok = !r.board.empty() && (status == 200 || !r.sides.empty());
    const Json* joined = j.get("joined"); // a join says nothing, a new board says whether its maker is in
    r.joined = r.ok && status == 200 && (!joined || flag(j, "joined"));
    return r;
}

bool uidOk(const std::string& uid) {
    if (uid.empty() || uid.size() > 64) return false;
    for (char c : uid)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '+' || c == '.')) return false;
    return true;
}

} // namespace bingo
