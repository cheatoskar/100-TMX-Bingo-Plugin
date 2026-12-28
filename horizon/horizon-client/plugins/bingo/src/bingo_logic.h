// Bingo: the logic without ImGui and without network. Boards of 100tmx.com (parsing its answers) and the player's
// own cards (picking maps, goals, lines, points, saving).
//
// The site's rules (score.ts there) are the rules here too: a tile is 1 point, a full row, column or diagonal 5 more.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "tmx_logic.h"

namespace bingo {

constexpr int kTilePoints = 1;
constexpr int kLinePoints = 5;

// ---------------------------------------------------------------- shared
struct Line {
    std::vector<int> cells; // first to last
    int64_t colour = -1;    // 0xRRGGBB, -1 none
    bool mine = false;
};
// Every row, column and both diagonals of a size x size card.
std::vector<Line> linesOf(int size);

std::string siteKey(const std::string& site, int trackId); // "tmnf/123"

// ---------------------------------------------------------------- the player's own card
enum Goal { kFinish = 0, kBronze, kSilver, kGold, kAuthor, kGoalCount };
extern const char* const kGoals[kGoalCount];

struct Medals {
    int author = -1, gold = -1, silver = -1, bronze = -1;
};
int goalTime(int goal, const Medals& m); // ms, -1: any finish counts (Finish, or the map has no such time)
bool goalMet(int goal, const Medals& m, int timeMs);

struct SoloTile {
    tmx::Track t;
    bool done = false;
    int time = -1; // best time that met the goal
};
struct SoloCard {
    bool active = false;
    std::string site;    // the exchange of its maps
    int size = 5;
    int goal = kFinish;
    int64_t drivenMs = 0;    // time in races since the card was made
    int64_t bingoAtMs = -1;  // drivenMs at the first full line
    int64_t fullAtMs = -1;   // drivenMs at the full card
    std::vector<SoloTile> tiles;
    std::vector<tmx::Track> spares; // for "Swap"
};
struct SoloScore {
    int tiles = 0, lines = 0, points = 0;
};
std::vector<Line> fullLines(const SoloCard& c);
SoloScore score(const SoloCard& c);
int tileByUid(const SoloCard& c, const std::string& uid); // -1 none

struct SoloHit {
    int idx = -1;
    bool taken = false;   // the tile is new
    bool better = false;  // a faster time on a tile already taken
    int newLines = 0;
    bool firstBingo = false, full = false;
};
// A finish on the running map: takes its tile when the goal is met.
SoloHit finishSolo(SoloCard& c, const std::string& uid, const Medals& m, int timeMs);

// Picks count different maps, evenly from the pools (each pool: the maps of one request, i.e. one stretch of time).
// Maps without a name or a uid are left out. rnd: any 32-bit generator.
struct Rng {
    uint32_t s = 1;
    uint32_t next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    uint32_t below(uint32_t n) { return n ? next() % n : 0; }
};
std::vector<tmx::Track> pickMaps(const std::vector<std::vector<tmx::Track>>& pools, size_t count, Rng& rng, const std::vector<int>& without = {});

std::string soloToJson(const SoloCard& c);
bool soloFromJson(const std::string& text, SoloCard& out);

// ---------------------------------------------------------------- 100tmx.com
struct BoardInfo {
    std::string id, title;
    bool weekly = false;
    int size = 5, teams = 0;
    int64_t endsAt = 0; // unix, 0 unknown
};
struct Holder {
    bool held = false, mine = false, ours = false; // ours: mine, or my team's
    std::string name;
    int time = -1;
    int64_t colour = -1;
};
struct Tile {
    int idx = 0;
    std::string site;
    tmx::Track t; // id, name, author time, difficulty
    std::string url, uploadUrl;
    Holder holder;
};
struct Standing {
    int place = 0, tiles = 0, lines = 0, points = 0;
    std::string name;
    int64_t colour = -1;
    bool mine = false;
};
struct Board {
    BoardInfo info;
    std::string verify; // board | any | trust | game
    bool earlier = false; // runs from before the board count
    int myTeam = -1;
    std::vector<Tile> tiles;
    std::vector<Line> lines;
    std::vector<Standing> players, teams;
    bool takesTimes() const { return verify == "trust" || verify == "game"; }
};
struct Hit { // the running map is a tile of a board
    std::string board, title;
    int idx = -1;
    bool takesTimes = false;
    Holder holder;
};

int64_t parseIsoTime(const std::string& s);     // "2026-12-28T00:00:00.000Z" -> unix, 0 bad
int64_t parseColour(const std::string& s);      // "#3987e5" -> 0x3987e5, -1 bad
std::string timeLeft(int64_t seconds);          // "3 d 4 h", "2 h 10 min", "5 min", "closed"
std::string driven(int64_t ms);                 // "12:05", "1:02:33"

struct Device {
    std::string deviceCode, userCode, verifyUrl;
    int expiresIn = 600, interval = 5;
};
bool parseDevice(const std::string& body, Device& out);
// "pending", "approved" (token set), "expired" or whatever the site says; "" for no answer it could read
std::string parsePoll(const std::string& body, std::string& token);
bool parseBoards(const std::string& body, std::vector<BoardInfo>& out);
bool parseBoard(const std::string& body, Board& out);
bool parseHits(const std::string& body, std::vector<Hit>& out);
// The site's own words for a refusal ("detail" or "error"), "" if there are none.
std::string siteError(const std::string& body);
struct CheckAnswer {
    bool ok = false, captured = false;
    int time = -1;       // the time that counts, or the best one found
    std::string text;    // one short line for the player
};
CheckAnswer parseCheck(int status, const std::string& body);

// ---- a new board, and entering one
struct NewBoard {
    int size = 5;
    std::vector<std::string> sites; // exchanges, the same share each
    int difficulty = -1;            // -1 any, else TMX's id
    int length = 0;                 // kBoardLengths
    int teams = 0;                  // 0, or 2..4 sides the players pick
    bool earlier = true;            // with gameTimes: runs from before the board count
    bool gameTimes = true;          // the game's time takes a tile; false: a replay on TMX
    int hours = 24;
    std::string title;
};
struct LengthChoice {
    const char* label;
    int maxBucket; // the site's length bucket, -1 any
};
extern const LengthChoice kBoardLengths[];
extern const int kBoardLengthCount;
std::string createBody(const NewBoard& b);
std::string joinBody(const std::string& board, int team); // team 0: none picked
// The board's id out of its link or typed as it is; "" if it is neither.
std::string boardIdFrom(const std::string& text);
std::string boardLink(const std::string& id);
struct Side {
    int team = 0, players = 0;
    std::string name;
    int64_t colour = -1;
    bool full = false;
};
struct Entered {
    bool ok = false;         // the board is there
    bool joined = false;     // and the player is in
    std::string board, reason;
    std::vector<Side> sides; // to pick from if not
};
Entered parseEntered(int status, const std::string& body);

// Tiles of mine (or my team's) in before that somebody else holds in now.
std::vector<int> lostTiles(const Board& before, const Board& now);
// Only pages of these sites are opened in the browser.
bool webLinkOk(const std::string& url);
// 22-character map ids as the site takes them
bool uidOk(const std::string& uid);

} // namespace bingo
