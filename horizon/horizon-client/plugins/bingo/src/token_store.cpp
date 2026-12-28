// Bingo: see token_store.h.
#include "token_store.h"

#include <windows.h>

#include <dpapi.h>
#include <shlobj.h>

#include "tmx_logic.h"

namespace bingo {

namespace {
std::string g_folder;

std::wstring widen(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

std::string path() {
    if (!g_folder.empty()) return g_folder + "bingo.dat";
    wchar_t buf[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf)) || !buf[0]) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, buf, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, buf, -1, &s[0], n, nullptr, nullptr);
    return s + "\\Horizon Client\\bingo.dat";
}
} // namespace

void setTokenFolder(const std::string& folderUtf8) { g_folder = folderUtf8; }

std::string loadToken() {
    const std::string p = path();
    std::string raw;
    if (p.empty() || !tmx::readFile(p, raw) || raw.empty() || raw.size() > 8192) return std::string();
    DATA_BLOB in = {static_cast<DWORD>(raw.size()), reinterpret_cast<BYTE*>(&raw[0])}, out = {};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return std::string();
    std::string token(reinterpret_cast<const char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    for (char c : token)
        if (static_cast<unsigned char>(c) <= 0x20 || static_cast<unsigned char>(c) >= 0x7f) return std::string(); // it goes into a header line
    return token;
}

bool saveToken(const std::string& token) {
    const std::string p = path();
    if (p.empty() || token.empty()) return false;
    std::string t = token;
    DATA_BLOB in = {static_cast<DWORD>(t.size()), reinterpret_cast<BYTE*>(&t[0])}, out = {};
    if (!CryptProtectData(&in, L"100tmx.com", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    const bool ok = tmx::createDirs(p) && tmx::writeFile(p, out.pbData, out.cbData);
    LocalFree(out.pbData);
    return ok;
}

void forgetToken() {
    const std::string p = path();
    if (!p.empty()) DeleteFileW(widen(p).c_str());
}

bool tokenStored() {
    const std::string p = path();
    return !p.empty() && GetFileAttributesW(widen(p).c_str()) != INVALID_FILE_ATTRIBUTES;
}

} // namespace bingo
