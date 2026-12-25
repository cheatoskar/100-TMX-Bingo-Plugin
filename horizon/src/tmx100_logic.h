// 100% TMX: what 100tmx.com says about the running map. No ImGui, no network.
#pragma once

#include <string>
#include <vector>

namespace tmx100 {

struct Status {
    bool onExchange = false;
    bool known = false;    // in the project's list
    int open = -1;         // 1 nobody has finished it, 0 finished, -1 unknown
    bool excluded = false; // on the community's exclusion list
    int score = 0;
    int trackId = 0;
    std::string site, exchange, name, url, uploadUrl;
    std::string finishedBy, finishedAt; // date: YYYY-MM-DD
    bool marked = false;                // this player shows up on the site as driving it
    std::vector<std::string> alsoHere;  // others who drive it right now (and share it)
};
bool parseStatus(const std::string& body, Status& out);

enum Tone { kPlain = 0, kGood, kWarn, kMuted };
struct Text {
    std::string text;
    int tone = kPlain;
};
Text statusLine(const Status& s);               // "Open, 412 points", "Finished by X, 2025-09-16", "Not on TMX", ...
std::string alsoLine(const Status& s);          // "Also here: A, B and 2 more", "" nobody
std::string nowPlayingBody(const std::string& uid, const std::string& game, const char* state, bool share);
int uploading(const std::string& body); // TM Horizon's answer about its upload switch: 1 on, 0 off, -1 no answer
// Names in now that were not in before.
std::vector<std::string> arrived(const Status& before, const Status& now);

} // namespace tmx100
