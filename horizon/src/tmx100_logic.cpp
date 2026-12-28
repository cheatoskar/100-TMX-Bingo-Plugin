// 100% TMX: the site's answers. See tmx100_logic.h.
#include "tmx100_logic.h"

#include <algorithm>

#include "common/json.h"

using horizon::Json;

namespace tmx100 {
namespace {
std::string str(const Json& j, const char* key) {
    const Json* v = j.get(key);
    return v ? v->asString() : std::string();
}
int num(const Json& j, const char* key, int fallback) {
    const Json* v = j.get(key);
    return v && v->isNumber() ? static_cast<int>(v->asInt()) : fallback;
}
// The site sends 1/0 or true/false.
int truth(const Json& j, const char* key) {
    const Json* v = j.get(key);
    if (!v) return -1;
    if (v->type == Json::Bool) return v->b ? 1 : 0;
    return v->isNumber() ? (v->asInt() != 0 ? 1 : 0) : -1;
}
} // namespace

bool parseStatus(const std::string& body, Status& out) {
    Json j;
    std::string err;
    if (!horizon::JsonParser::parse(body, j, err) || j.type != Json::Object || truth(j, "ok") != 1) return false;
    out = Status();
    const Json* m = j.get("map");
    if (m && m->type == Json::Object) {
        out.onExchange = true;
        out.known = truth(*m, "known") == 1;
        out.open = truth(*m, "open");
        out.excluded = truth(*m, "excluded") == 1;
        out.score = num(*m, "score", 0);
        out.trackId = num(*m, "trackId", 0);
        out.site = str(*m, "site");
        out.exchange = str(*m, "exchange");
        out.name = str(*m, "name");
        out.url = str(*m, "url");
        out.uploadUrl = str(*m, "uploadUrl");
        out.finishedBy = str(*m, "finishedBy");
        out.finishedAt = str(*m, "finishedAt").substr(0, 10);
    }
    const Json* c = j.get("claim");
    out.marked = c && c->type == Json::Object;
    const Json* a = j.get("alsoHere");
    if (a && a->type == Json::Array)
        for (const Json& e : a->arr) {
            const std::string n = str(e, "name");
            if (!n.empty() && out.alsoHere.size() < 50) out.alsoHere.push_back(n.substr(0, 60));
        }
    return true;
}

Text statusLine(const Status& s) {
    if (!s.onExchange) return {"Not on TMX", kMuted};
    if (!s.known || s.open < 0) return {"Not in the 100% list yet", kMuted};
    if (s.open == 1 && s.excluded) return {"Excluded from the project", kMuted};
    if (s.open == 1) return {s.score > 0 ? "Open, " + std::to_string(s.score) + " points" : std::string("Open"), kGood};
    std::string t = s.finishedBy.empty() ? std::string("Finished") : "Finished by " + s.finishedBy;
    if (!s.finishedAt.empty()) t += ", " + s.finishedAt;
    return {t, kPlain};
}

std::string alsoLine(const Status& s) {
    if (s.alsoHere.empty()) return std::string();
    std::string t = "Also here: " + s.alsoHere[0];
    if (s.alsoHere.size() == 2) return t + " and " + s.alsoHere[1];
    if (s.alsoHere.size() > 2) t += ", " + s.alsoHere[1] + " and " + std::to_string(s.alsoHere.size() - 2) + " more";
    return t;
}

std::string nowPlayingBody(const std::string& uid, const std::string& game, const char* state, bool share) {
    std::string o = "{\"uid\":";
    horizon::jsonQuote(o, uid);
    o += ",\"game\":";
    horizon::jsonQuote(o, game);
    return o + ",\"state\":\"" + state + "\",\"track\":" + (share ? "true" : "false") + "}";
}

int uploading(const std::string& body) {
    Json j;
    std::string err;
    return horizon::JsonParser::parse(body, j, err) && truth(j, "ok") == 1 ? truth(j, "uploading") : -1;
}

std::vector<std::string> arrived(const Status& before, const Status& now) {
    std::vector<std::string> v;
    for (const std::string& n : now.alsoHere)
        if (std::find(before.alsoHere.begin(), before.alsoHere.end(), n) == before.alsoHere.end()) v.push_back(n);
    return v;
}

} // namespace tmx100
