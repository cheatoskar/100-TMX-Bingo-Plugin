// 100% TMX's logic: the site's answers and the lines made of them. Exit code = failures.
#include <cstdio>
#include <string>

#include "tmx100_logic.h"

using namespace tmx100;

static int g_pass = 0, g_fail = 0;
static void check(bool ok, const char* name) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (ok) g_pass++;
    else g_fail++;
}

int main() {
    Status s;
    check(parseStatus("{\"ok\":true,\"uid\":\"x\",\"map\":{\"site\":\"tmnf\",\"exchange\":\"TMNF-X\",\"trackId\":5,\"name\":\"A\",\"url\":\"u\",\"uploadUrl\":\"v\",\"open\":1,\"excluded\":0,\"score\":412,"
                      "\"finishedBy\":null,\"finishedAt\":null,\"known\":true},\"claim\":{\"id\":1},\"boards\":[],\"alsoHere\":[{\"name\":\"Ann\",\"since\":\"x\"},{\"name\":\"\"},{\"name\":\"Ben\"}]}", s) &&
              s.onExchange && s.known && s.open == 1 && !s.excluded && s.score == 412 && s.trackId == 5 && s.site == "tmnf" && s.marked && s.alsoHere.size() == 2,
          "an open map with others on it");
    check(statusLine(s).text == "Open, 412 points" && statusLine(s).tone == kGood && alsoLine(s) == "Also here: Ann and Ben", "its lines");
    Status before = s;
    s.alsoHere = {"Ben", "Cleo", "Ann", "Dan"};
    check(alsoLine(s) == "Also here: Ben, Cleo and 2 more" && arrived(before, s).size() == 2 && arrived(before, s)[0] == "Cleo" && arrived(s, before).empty(), "who came since");
    s.excluded = true;
    check(statusLine(s).text == "Excluded from the project", "excluded");
    check(parseStatus("{\"ok\":true,\"map\":{\"open\":false,\"excluded\":false,\"known\":true,\"finishedBy\":\"riolu\",\"finishedAt\":\"2026-12-25T10:00:00Z\"},\"claim\":null}", s) &&
              statusLine(s).text == "Finished by riolu, 2026-12-25" && !s.marked && alsoLine(s).empty(), "a finished map");
    check(parseStatus("{\"ok\":true,\"map\":{\"open\":null,\"known\":false}}", s) && statusLine(s).text == "Not in the 100% list yet", "not in the list");
    check(parseStatus("{\"ok\":true,\"map\":null,\"claim\":null}", s) && statusLine(s).text == "Not on TMX", "on no exchange");
    check(!parseStatus("{\"ok\":false,\"error\":\"x\",\"map\":null}", s) && !parseStatus("<html>", s) && !parseStatus("", s) && !parseStatus("[]", s), "no answer it can use");
    check(nowPlayingBody("ab\"c", "tmo", "driving", true) == "{\"uid\":\"ab\\\"c\",\"game\":\"tmo\",\"state\":\"driving\",\"track\":true}", "the question");
    check(uploading("{\"ok\":true,\"uploading\":true}") == 1 && uploading("{\"ok\":true,\"uploading\":false}") == 0 && uploading("{\"error\":\"x\"}") == -1 && uploading("") == -1, "TM Horizon's upload switch");
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail;
}
