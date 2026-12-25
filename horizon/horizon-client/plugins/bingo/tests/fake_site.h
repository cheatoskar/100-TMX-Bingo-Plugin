// A fake 100tmx.com for the Bingo tests and the previews: sign-in by code, two boards, tiles taken by "check".
// Requests arrive as "GET <url>\n<headers>\n<body>" (HorizonClient_TestNet). Anything else goes to the fake TMX.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "../../tmx-browser/tests/fake_tmx.h"

namespace fakesite {

struct State {
    std::vector<std::string> requests; // to 100tmx.com, whole
    int polls = 0;                     // approved at the second poll
    int forceStatus = 0;               // every site request answers this
    std::string token = "key-1";
    std::string verify = "game";
    std::map<int, int> mine;           // tiles taken by "check": idx -> time
    bool thief = false;                // somebody else holds tile 0 now
    int hitIdx = 3;                    // the tile the running map is; -1 none
    std::vector<std::string> entered;  // boards made or joined in the game, listed after the two others
    bool earlier = false;              // earlier runs count on the boards
    int open = 1;                      // the running map: 1 unfinished, 0 finished by riolu
    std::vector<std::string> here;     // others who drive it
    bool oldSite = false;              // knows neither "create" nor "join"
};
inline State& state() {
    static State s;
    return s;
}
inline int count(const char* part) {
    int n = 0;
    for (const std::string& r : state().requests) n += r.find(part) != std::string::npos ? 1 : 0;
    return n;
}

inline std::string holder(int idx) {
    State& s = state();
    const auto m = s.mine.find(idx);
    if (idx == 0 && s.thief) return "{\"name\":\"Hefest\",\"replayTime\":20500,\"mine\":false,\"team\":null,\"myTeam\":false,\"color\":\"#c98500\"}";
    if (m != s.mine.end())
        return "{\"name\":\"me\",\"replayTime\":" + std::to_string(m->second) + ",\"mine\":true,\"team\":null,\"myTeam\":false,\"color\":\"#3987e5\"}";
    if (idx == 0 || idx == 6 || idx == 12 || idx == 7) return "{\"name\":\"me\",\"replayTime\":" + std::to_string(24500 + idx * 900) + ",\"mine\":true,\"team\":null,\"myTeam\":false,\"color\":\"#3987e5\"}";
    if (idx >= 20) return "{\"name\":\"riolu\",\"replayTime\":" + std::to_string(18000 + idx * 700) + ",\"mine\":false,\"team\":null,\"myTeam\":false,\"color\":\"#c98500\"}";
    return "null";
}

inline std::string board(const std::string& id, const std::string& site) {
    std::string t;
    for (int i = 0; i < 25; i++) {
        const std::string sc = i == 24 ? (site == "tmo" ? "tms" : "tmo") : site; // one map of another game
        t += (i ? "," : "") + std::string("{\"idx\":") + std::to_string(i) + ",\"site\":\"" + sc + "\",\"exchange\":\"x\",\"trackId\":" + std::to_string(1000 + i) + ",\"name\":\"" +
             faketmx::names()[i % 12] + "\",\"url\":\"https://tmnf.exchange/trackshow/1\",\"playUrl\":null,\"difficulty\":\"Expert\",\"authorTime\":" + std::to_string(21000 + i * 1310) +
             ",\"hasRecord\":true,\"imageUrl\":\"\",\"uploadUrl\":\"https://tmnf.exchange/replayupload/" + std::to_string(1000 + i) + "\",\"holder\":" + holder(i) + "}";
    }
    return "{\"ok\":true,\"board\":{\"id\":\"" + id + "\",\"kind\":\"private\",\"title\":\"" + (id == "b1" ? "Friday bingo" : "Second board") +
           "\",\"size\":5,\"startsAt\":\"2026-12-01T00:00:00.000Z\",\"endsAt\":\"2099-01-01T00:00:00.000Z\",\"joined\":true,\"teamCount\":0,\"teamSize\":0,\"verify\":\"" + state().verify +
           "\",\"earlier\":" + (state().earlier ? "true" : "false") + ",\"myTeam\":null},\"tiles\":[" + t + "],\"lines\":[{\"kind\":\"row\",\"n\":4,\"block\":0,\"indices\":[20,21,22,23,24],\"color\":\"#c98500\",\"mine\":false}],"
           "\"ladder\":[{\"place\":1,\"name\":\"riolu\",\"color\":\"#c98500\",\"tiles\":5,\"lines\":1,\"points\":10,\"mine\":false},"
           "{\"place\":2,\"name\":\"me\",\"color\":\"#3987e5\",\"tiles\":4,\"lines\":0,\"points\":4,\"mine\":true}],\"teams\":[]}";
}

inline int32_t __cdecl fetch(const char* urlC, int32_t follow, faketmx::PutFn put, void* ctx) {
    const std::string r = urlC ? urlC : "";
    if (r.compare(0, 4, "GET ") != 0 && r.compare(0, 5, "POST ") != 0) return faketmx::fetch(urlC, follow, put, ctx);
    State& s = state();
    s.requests.push_back(r);
    const auto answer = [&](int status, const std::string& b) {
        put(ctx, "application/json", "", b.data(), static_cast<int32_t>(b.size()));
        return status;
    };
    if (s.forceStatus) return answer(s.forceStatus, s.forceStatus == 401 ? "{\"error\":\"not linked\"}" : "{\"error\":\"too fast\",\"detail\":\"Slow down.\"}");
    if (r.find("/api/game/device/poll") != std::string::npos)
        return answer(200, ++s.polls < 2 ? std::string("{\"status\":\"pending\",\"interval\":5}") : "{\"status\":\"approved\",\"token\":\"" + s.token + "\"}");
    if (r.find("/api/game/device") != std::string::npos)
        return answer(200, "{\"deviceCode\":\"dev\",\"userCode\":\"K7QX-M2PA\",\"verifyUrl\":\"https://100tmx.com/link\",\"expiresIn\":600,\"interval\":5}");
    if (r.find("Authorization: Bearer " + s.token + "\r\n") == std::string::npos) return answer(401, "{\"error\":\"not linked\"}");
    const size_t gp = r.find("\"game\":\"");
    static std::string site = "tmnf";
    if (gp != std::string::npos) site = r.substr(gp + 8, r.find('"', gp + 8) - gp - 8);
    if (r.find("/api/game/now-playing") != std::string::npos) {
        if (s.hitIdx < 0) return answer(200, "{\"ok\":true,\"map\":null,\"claim\":null}");
        if (r.find("\"state\":\"menu\"") != std::string::npos) return answer(200, "{\"ok\":true,\"map\":null,\"claim\":null,\"released\":1}");
        std::string also;
        for (const std::string& n : s.here) also += (also.empty() ? "" : ",") + std::string("{\"name\":\"") + n + "\",\"since\":\"2026-12-26T00:00:00.000Z\"}";
        const std::string map = std::string("{\"site\":\"") + site + "\",\"exchange\":\"TMNF-X\",\"trackId\":1003,\"name\":\"Test map\",\"url\":\"https://tmnf.exchange/trackshow/1003\",\"uploadUrl\":\"https://tmnf.exchange/replayupload/1003\",\"open\":" +
                                std::to_string(s.open) + ",\"excluded\":0,\"score\":412,\"finishedBy\":" + (s.open ? "null" : "\"riolu\"") + ",\"finishedAt\":" + (s.open ? "null" : "\"2026-12-25T10:00:00Z\"") + ",\"known\":true}";
        const std::string claim = r.find("\"track\":true") != std::string::npos ? "{\"source\":\"game\"}" : "null";
        return answer(200, "{\"ok\":true,\"map\":" + map + ",\"claim\":" + claim + ",\"alsoHere\":[" + also + "],\"boards\":[{\"boardId\":\"b1\",\"title\":\"Friday bingo\",\"kind\":\"private\",\"size\":5,\"endsAt\":\"2099-01-01T00:00:00.000Z\",\"idx\":" +
                               std::to_string(s.hitIdx) + ",\"teams\":0,\"myTeam\":null,\"verify\":\"" + s.verify + "\",\"holder\":" + holder(s.hitIdx) + "}]}");
    }
    if (r.find("\"action\":\"check\"") != std::string::npos) {
        const size_t ip = r.find("\"idx\":"), tp = r.find("\"time\":");
        const int idx = atoi(r.c_str() + ip + 6), t = tp == std::string::npos ? 0 : atoi(r.c_str() + tp + 7);
        if (t <= 0) return answer(200, "{\"ok\":true,\"captured\":false,\"reason\":\"no-replay\",\"best\":null}");
        s.mine[idx] = t;
        return answer(200, "{\"ok\":true,\"captured\":true,\"replayTime\":" + std::to_string(t) + ",\"previous\":null,\"team\":null}");
    }
    const bool create = r.find("\"action\":\"create\"") != std::string::npos;
    if (create || r.find("\"action\":\"join\"") != std::string::npos) {
        if (s.oldSite) return answer(400, "{\"error\":\"unknown action\"}");
        const char* const sides = "\"sides\":[{\"team\":1,\"name\":\"Red\",\"color\":\"#e34948\",\"players\":1,\"full\":false},{\"team\":2,\"name\":\"Blue\",\"color\":\"#3987e5\",\"players\":2,\"full\":true}]";
        if (create) {
            const bool teams = r.find("\"teams\":0") == std::string::npos;
            s.entered.push_back("p-new"); // its maker's, in or not
            return answer(200, teams ? std::string("{\"ok\":true,\"board\":\"p-new\",\"joined\":false,\"team\":null,") + sides + "}"
                                     : std::string("{\"ok\":true,\"board\":\"p-new\",\"joined\":true,\"team\":null,\"sides\":[]}"));
        }
        if (r.find("\"board\":\"p-gone\"") != std::string::npos) return answer(404, "{\"error\":\"That board does not exist.\",\"reason\":\"unknown-board\"}");
        if (r.find("\"board\":\"p-teams\"") != std::string::npos && r.find("\"team\":") == std::string::npos)
            return answer(400, std::string("{\"error\":\"Pick a team to join.\",\"reason\":\"pick-a-team\",\"board\":\"p-teams\",\"title\":\"Teams\",") + sides + "}");
        s.entered.push_back(r.find("p-teams") != std::string::npos ? "p-teams" : "p-friend");
        return answer(200, r.find("p-teams") != std::string::npos ? "{\"ok\":true,\"board\":\"p-teams\",\"team\":1}" : "{\"ok\":true,\"board\":\"p-friend\",\"team\":null}");
    }
    const size_t bp = r.find("?board=");
    if (bp != std::string::npos) return answer(200, board(r.substr(bp + 7, r.find('\n') - bp - 7), site));
    std::string more;
    for (const std::string& e : s.entered) more += ",{\"id\":\"" + e + "\",\"kind\":\"private\",\"title\":\"" + e + "\",\"size\":5,\"endsAt\":\"2099-01-01T00:00:00.000Z\",\"teams\":0,\"myTeam\":null}";
    if (r.find("/api/game/bingo") != std::string::npos)
        return answer(200, "{\"ok\":true,\"boards\":[{\"id\":\"b1\",\"kind\":\"private\",\"title\":\"Friday bingo\",\"size\":5,\"endsAt\":\"2099-01-01T00:00:00.000Z\",\"teams\":0,\"myTeam\":null},"
                           "{\"id\":\"b2\",\"kind\":\"weekly\",\"title\":null,\"size\":5,\"endsAt\":\"2099-01-01T00:00:00.000Z\",\"teams\":0,\"myTeam\":null}" + more + "]}");
    return answer(404, "{}");
}

} // namespace fakesite
