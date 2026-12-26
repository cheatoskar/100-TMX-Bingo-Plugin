// Bingo: the key 100tmx.com gives this PC after "Connect". Encrypted for the Windows user (DPAPI), in
// %APPDATA%\Horizon Client\bingo.dat, so connecting once is enough for every game. It never goes into the settings
// (those can be exported) and never into a log.
#pragma once

#include <string>

namespace bingo {

// Tests: keep it in this folder (trailing backslash) instead of AppData. "" = AppData.
void setTokenFolder(const std::string& folderUtf8);
std::string loadToken();
bool saveToken(const std::string& token);
void forgetToken();
bool tokenStored(); // the file is there

} // namespace bingo
