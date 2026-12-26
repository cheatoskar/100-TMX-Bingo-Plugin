// 100% TMX against the fake host (client-common\tests\client_host): the real DLL with a fake TMX and a fake 100tmx.com.
// Exit code = failures. Usage: tmx100_fakehost.exe [game ...]
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "client_host.h"
#include "fake_site.h"
#include "imgui.h"
#include "tmx_logic.h"

typedef int32_t(__cdecl* HookFn)(const char*, char*, int32_t);
typedef const HorizonPluginInfo*(__cdecl* InfoFn)(void);
typedef int32_t(__cdecl* InitFn)(const HorizonHostApi*);
typedef void(__cdecl* VoidFn)(void);
typedef void(__cdecl* IntFn)(int32_t);
typedef void(__cdecl* EventFn)(const HorizonEvent*);
typedef void(__cdecl* FolderFn)(const char*);

static int g_fail = 0, g_pass = 0;
static std::string g_game;
static HookFn pHook;
static EventFn pEvent;
static void check(bool ok, const std::string& name) {
    printf("%s [%s] %s\n", ok ? "PASS" : "FAIL", g_game.c_str(), name.c_str());
    if (ok) g_pass++;
    else g_fail++;
}
static std::string hook(const std::string& cmd) {
    char buf[2048] = "";
    pHook(cmd.c_str(), buf, sizeof(buf));
    return buf;
}
static int field(const std::string& st, const char* key) {
    const std::string k = std::string(" ") + key + "=";
    const size_t p = (" " + st).find(k);
    return p == std::string::npos ? -9999 : atoi(st.c_str() + p + k.size() - 1);
}
static std::string strField(const std::string& st, const char* key) {
    const std::string k = std::string(key) + "=\"";
    const size_t p = st.find(k);
    if (p == std::string::npos) return "";
    const size_t e = st.find('"', p + k.size());
    return st.substr(p + k.size(), e - p - k.size());
}
static void frame(const char* key, int times = 1) {
    for (int i = 0; i < times; i++) {
        ImGui::GetIO().DisplaySize = ImVec2(1600, 900);
        ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        ImGui::SetNextWindowSize(ImVec2(1200, 800));
        ImGui::Begin("100% TMX test", nullptr, ImGuiWindowFlags_NoSavedSettings);
        for (const chost::Panel& p : chost::panels)
            if (p.key == key) p.draw(p.user);
        ImGui::End();
        ImGui::Render();
        chost::endFrame();
    }
}
static void mapLoaded(const std::string& uid, uint32_t mode = HORIZON_MODE_SOLO) {
    static HorizonMapInfo mi;
    static std::string u;
    u = uid;
    mi = chost::mapInfo("Test map", u.c_str(), 20000);
    mi.gold_time = 22000;
    mi.play_mode = mode;
    HorizonEvent e = chost::event(HORIZON_EVENT_MAP_LOADED);
    e.map = &mi;
    e.play_mode = mode;
    e.is_online = mode == HORIZON_MODE_NET;
    chost::gameState = mode == HORIZON_MODE_NET ? HORIZON_STATE_NET_RACE : HORIZON_STATE_SOLO_RACE;
    pEvent(&e);
}
static void finish(int ms, uint32_t mode = HORIZON_MODE_SOLO) {
    HorizonEvent e = chost::event(HORIZON_EVENT_FINISH);
    e.play_mode = mode;
    e.time_ms = ms;
    e.is_local_player = 1;
    e.is_online = mode == HORIZON_MODE_NET;
    pEvent(&e);
}
static void menu() {
    HorizonEvent e = chost::event(HORIZON_EVENT_MENU_ENTERED);
    chost::gameState = HORIZON_STATE_MAIN_MENU;
    pEvent(&e);
}

int main(int argc, char** argv) {
    char cwd[MAX_PATH];
    GetCurrentDirectoryA(MAX_PATH, cwd);
    HMODULE dll = LoadLibraryA((std::string(cwd) + "\\plugin\\tmx100.dll").c_str());
    if (!dll) {
        printf("FAIL cannot load tmx100.dll (error %lu)\n", GetLastError());
        return 1;
    }
    const InfoFn pInfo = reinterpret_cast<InfoFn>(GetProcAddress(dll, "HorizonPlugin_Info"));
    const InitFn pInit = reinterpret_cast<InitFn>(GetProcAddress(dll, "HorizonPlugin_Init"));
    const VoidFn pShutdown = reinterpret_cast<VoidFn>(GetProcAddress(dll, "HorizonPlugin_Shutdown"));
    const VoidFn pDrawMenu = reinterpret_cast<VoidFn>(GetProcAddress(dll, "HorizonPlugin_DrawMenu"));
    const IntFn pSetEnabled = reinterpret_cast<IntFn>(GetProcAddress(dll, "HorizonPlugin_SetEnabled"));
    const FolderFn pFolder = reinterpret_cast<FolderFn>(GetProcAddress(dll, "HorizonClient_TestFolder"));
    pEvent = reinterpret_cast<EventFn>(GetProcAddress(dll, "HorizonPlugin_OnEvent"));
    pHook = reinterpret_cast<HookFn>(GetProcAddress(dll, "HorizonClient_TestHook"));
    const faketmx::TestNetFn pNet = reinterpret_cast<faketmx::TestNetFn>(GetProcAddress(dll, "HorizonClient_TestNet"));
    if (!pInfo || !pInit || !pShutdown || !pSetEnabled || !pFolder || !pDrawMenu || !pEvent || !pHook || !pNet) {
        printf("FAIL missing exports\n");
        return 1;
    }
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().DisplaySize = ImVec2(1600, 900);
    ImGui::GetIO().Fonts->AddFontDefault();
    unsigned char* px = nullptr;
    int fw = 0, fh = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&px, &fw, &fh);

    const struct {
        uint32_t game;
        const char* code;
        const char* site;
    } games[] = {{HORIZON_GAME_ESWC, "eswc", "tmn"}, {HORIZON_GAME_SUNRISE, "sunrise", "tms"}, {HORIZON_GAME_ORIGINAL, "original", "tmo"}, {HORIZON_GAME_TMNF, "tmnf", "tmnf"}, {HORIZON_GAME_TMUF, "tmuf", "tmuf"}};
    for (const auto& g : games) {
        bool wanted = argc < 2;
        for (int i = 1; i < argc; i++) wanted = wanted || !strcmp(argv[i], g.code);
        if (!wanted) continue;
        g_game = g.code;
        const bool forever = (g.game & HORIZON_GAME_FOREVER) != 0;
        const std::string root = std::string(cwd) + "\\test-data\\" + g.code + "\\", data = root + "tmx100\\";
        system(("rd /s /q \"" + root + "\" 2>nul").c_str());
        tmx::createDirs(data);
        chost::setup(g.game, root, "tmx100");
        faketmx::state() = faketmx::State();
        fakesite::state() = fakesite::State();
        HorizonHostApi api = chost::api();
        pFolder(data.c_str()); // the key never goes near the real AppData
        pNet(&fakesite::fetch, &faketmx::link);
        check(pInfo()->abi == HORIZON_ABI && !strcmp(pInfo()->id, "tmx100"), "info");
        check(pInit(&api) == 0 && chost::panels.size() == 3, "starts with two pages and a widget");
        const std::string uid = "FakeUid00000000000000001003";
        menu();
        frame("map");
        frame("weekly");
        frame("status");
        check(fakesite::state().requests.empty(), "not connected: nothing is asked");
        mapLoaded(uid);
        hook("pump");
        check(fakesite::state().requests.empty(), "nor for a map");
        // sign in
        std::string st = hook("connect");
        check(field(st, "connecting") == 1, "a code");
        frame("map", 2);
        hook("pollnow");
        st = hook("pollnow");
        check(field(st, "linked") == 1, "connected");
        // the key both modules share: connected or disconnected in the other one
        hook("token ");
        check(field(hook("key"), "linked") == 1, "connected in Bingo: connected here too");
        const std::string keyFile = data + "bingo.dat", away = data + "bingo.away";
        MoveFileA(keyFile.c_str(), away.c_str());
        check(field(hook("key"), "linked") == 0, "disconnected there: here too");
        MoveFileA(away.c_str(), keyFile.c_str());
        check(field(hook("key"), "linked") == 1, "and back");
        // the running map
        st = hook("pump");
        check(field(st, "known") == 1 && strField(st, "line") == "Open, 412 points" && field(st, "marked") == 0, "the map's status: " + st);
        check(fakesite::count("\"track\":true") == 0 && fakesite::count((std::string("\"game\":\"") + g.site).c_str()) >= 1, "not shared unless asked for");
        const int asked = fakesite::count("now-playing");
        for (int i = 0; i < 20; i++) hook("pump");
        check(fakesite::count("now-playing") == asked, "asked once, not every frame");
        frame("map", 2);
        frame("status", 2);
        // TMNF/TMUF: the map comes while the game still loads, the race a moment later
        const auto loading = [&](int state) {
            mapLoaded(uid, HORIZON_MODE_UNKNOWN);
            HorizonEvent e = chost::event(HORIZON_EVENT_GAME_STATE);
            static HorizonMapInfo mi;
            static std::string u;
            u = uid;
            mi = chost::mapInfo("Test map", u.c_str(), 20000);
            e.map = &mi;
            e.game_state = static_cast<uint32_t>(state);
            chost::gameState = state;
            pEvent(&e);
            return strField(hook("state"), "map");
        };
        check(loading(HORIZON_STATE_REPLAY).empty(), "a replay's map is not mine");
        check(loading(HORIZON_STATE_SOLO_RACE) == uid, "a map picked in the game's menu is known once the race is there");
        menu();
        mapLoaded(uid);
        hook("pump");
        // somebody comes
        const size_t toasts = chost::toasts.size();
        fakesite::state().here = {"riolu"};
        st = hook("again");
        check(field(st, "also") == 1 && chost::toasts.size() == toasts + 1 && chost::toasts.back().title == "riolu drives this map too", "somebody else on the map is told");
        hook("again");
        check(chost::toasts.size() == toasts + 1, "once");
        // sharing
        st = hook("share 1");
        check(field(st, "marked") == 1 && fakesite::count("\"track\":true") == 1, "shared");
        finish(23000);
        frame("map");
        frame("status");
        fakesite::state().open = 0;
        st = hook("again");
        check(strField(st, "line") == "Finished by riolu, 2026-12-25" && chost::toasts.back().title == "Map finished", "finished by somebody meanwhile");
        menu();
        st = hook("pump");
        check(field(st, "marked") == 0 && fakesite::count("\"state\":\"menu\"") == 1 && strField(st, "map").empty(), "back in the menu: the mark goes");
        mapLoaded(uid);
        hook("pump");
        check(field(hook("state"), "marked") == 1, "and comes back");
        st = hook("share 0");
        check(field(st, "marked") == 0 && fakesite::count("\"state\":\"menu\"") == 2, "sharing off: the mark goes at once");
        menu();
        // TM Horizon's autosave upload
        static bool on;
        static int enables;
        on = false;
        enables = 0;
        chost::bridgeHandler = [](const std::string& method, const std::string& path, std::string* type, std::string* body) {
            if (path.rfind("/v1/upload/", 0) != 0) return 404;
            if (method == "POST" && path == "/v1/upload/enable") {
                on = true;
                enables++;
            }
            *type = "application/json";
            *body = std::string("{\"ok\":true,\"uploading\":") + (on ? "true" : "false") + "}";
            return 200;
        };
        pSetEnabled(0);
        pSetEnabled(1);
        hook("token key-1");
        chost::bridgeCalls.clear();
        frame("map", 30);
        check(field(hook("state"), "upload") == 1 && chost::bridgeCalls.size() == 1 && chost::bridgeCalls[0].path == std::string("/v1/upload/state?site=") + g.site, "upload off: looked at once");
        hook("activate 0");
        frame("map", 3);
        check(enables == 0, "Activate asks first");
        hook("activate 1");
        frame("map", 3);
        check(enables == 1 && field(hook("state"), "upload") == 2, "yes switches it on");
        chost::bridgeStateValue = HORIZON_BRIDGE_SEARCHING;
        frame("map", 3);
        check(field(hook("state"), "upload") == 0, "TM Horizon gone: only the hint");
        chost::bridgeStateValue = HORIZON_BRIDGE_CONNECTED;
        chost::bridgeHandler = nullptr;
        // the settings page: with and without TM Horizon, every state of the TMX Upload module, before and after signing in
        const auto settings = [&](int times) {
            for (int i = 0; i < times; i++) {
                ImGui::NewFrame();
                ImGui::SetNextWindowSize(ImVec2(1200, 800));
                ImGui::Begin("100% TMX settings", nullptr, ImGuiWindowFlags_NoSavedSettings);
                pDrawMenu();
                ImGui::End();
                ImGui::Render();
                chost::endFrame();
            }
        };
        settings(2);
        for (const char* m : {"module -1", "module 0", "module 2", "module 1 0", "module 1 1", "module 1 5", "module 1 25"}) {
            hook(m);
            settings(2);
            frame("map", 2);
        }
        hook("module 0");
        check(field(hook("state"), "module") == 0, "the page alone never switches the upload module on");
        hook("module -9");
        // messages can be switched off
        fakesite::state().here.clear();
        fakesite::state().open = 1;
        mapLoaded(uid);
        hook("pump");
        hook("tell 0");
        const size_t quiet = chost::toasts.size();
        fakesite::state().here = {"riolu"};
        fakesite::state().open = 0;
        hook("again");
        check(chost::toasts.size() == quiet && field(hook("state"), "also") == 1, "messages off: nothing pops up");
        hook("tell 3");
        menu();
        // a server
        size_t before = fakesite::state().requests.size();
        mapLoaded(uid, HORIZON_MODE_NET);
        for (int i = 0; i < 5; i++) hook("pump");
        frame("status");
        check(fakesite::state().requests.size() == before && strField(hook("state"), "map").empty(), "nothing on a server");
        menu();
        // the site away
        fakesite::state().forceStatus = 500;
        mapLoaded(uid);
        for (int i = 0; i < 5; i++) hook("pump");
        st = hook("state");
        check(field(st, "known") == 0 && !strField(st, "err").empty(), "the site away: said, not asked again at once");
        frame("status");
        fakesite::state().forceStatus = 0;
        menu();
        // the weekly board
        frame("weekly", 2);
        for (int i = 0; i < 4; i++) hook("pump");
        st = hook("state");
        check(field(st, "board") == 1 && field(st, "tiles") == 25 && fakesite::count("?board=b2") >= 1 && fakesite::count("?board=b1") == 0, "the weekly board, not a private one: " + st);
        hook("sel 3");
        frame("weekly", 3);
        st = hook("play 3");
        for (int i = 0; i < 8; i++) hook("pump");
        st = hook("state");
        check(forever ? field(st, "links") == 1 : strField(st, "file").find("(1003)") != std::string::npos, "starts a tile's map: " + st);
        st = hook("check 3");
        check(fakesite::count("\"action\":\"check\"") == 1 && fakesite::count("\"time\":") == 0 && field(st, "checking") == -1 && !strField(st, "msg").empty(), "looks for a replay, never sends a time");
        // the key was removed on the website
        fakesite::state().token = "other";
        mapLoaded(uid);
        hook("pump");
        st = hook("pump");
        check(field(st, "linked") == 0 && strField(st, "err") == "Connect again", "a refused key is forgotten");
        frame("map");
        frame("status");
        pSetEnabled(0);
        before = fakesite::state().requests.size();
        hook("pump");
        check(fakesite::state().requests.size() == before, "off: quiet");
        pSetEnabled(1);
        frame("map");
        menu();
        pShutdown();
        check(chost::panels.empty(), "cleans up");
    }
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail;
}
