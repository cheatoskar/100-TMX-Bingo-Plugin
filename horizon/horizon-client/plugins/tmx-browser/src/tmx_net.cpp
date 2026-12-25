// TMX Browser: HTTP client (WinHTTP) with two lanes, a thumbnail disk cache and decoding off the game thread.
// See tmx_net.h. Built for OpenTMF (HZ_OPENTMF) the requests go through the host's http_request_sync instead of
// WinHTTP (the only HTTP path on Linux/Android; the host keeps the allow list and its budget), images on its media
// lane, and there is no tmtp link to hand over (OpenTMF downloads the map and starts it with play_map_file).
#include "tmx_net.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#endif
#ifdef HZ_OPENTMF
#include "horizon_on_opentmf.h"
#else
#include <winhttp.h>

#include <d3d9.h>
#endif

#include "common/exit_safe_thread.h" // processExiting

#include <algorithm>
#include <chrono>

#include "tmx_logic.h"

namespace tmx {

namespace {

#ifdef _WIN32
uint64_t nowMs() { return GetTickCount64(); }
#else
uint64_t nowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
#endif

#ifdef _WIN32

std::wstring widen(const std::string& s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
    return w;
}
#ifndef HZ_OPENTMF
std::string narrow(const std::wstring& w) {
    if (w.empty()) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
    return s;
}
#endif

#endif

#ifndef HZ_OPENTMF
std::wstring queryHeader(HINTERNET req, DWORD what) {
    DWORD len = 0;
    WinHttpQueryHeaders(req, what, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &len, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0 || len > 8192) return std::wstring();
    std::wstring v(len / sizeof(wchar_t) + 1, L'\0');
    if (!WinHttpQueryHeaders(req, what, WINHTTP_HEADER_NAME_BY_INDEX, &v[0], &len, WINHTTP_NO_HEADER_INDEX)) return std::wstring();
    v.resize(len / sizeof(wchar_t));
    return v;
}

bool hostOfUrl(const std::wstring& url, std::wstring& host, bool& https) {
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    wchar_t h[256] = {};
    uc.lpszHostName = h;
    uc.dwHostNameLength = 255;
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) return false;
    host.assign(h, uc.dwHostNameLength);
    https = uc.nScheme == INTERNET_SCHEME_HTTPS;
    return true;
}

#endif

#ifdef _WIN32
bool readFileBytes(const std::string& path, std::string& out, size_t maxBytes) {
    HANDLE f = CreateFileW(widen(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    bool ok = GetFileSizeEx(f, &sz) && sz.QuadPart > 0 && static_cast<unsigned long long>(sz.QuadPart) <= maxBytes;
    if (ok) {
        out.resize(static_cast<size_t>(sz.QuadPart));
        DWORD n = 0;
        ok = ReadFile(f, &out[0], static_cast<DWORD>(out.size()), &n, nullptr) && n == out.size();
    }
    CloseHandle(f);
    return ok;
}

// Written to <file>.tmp first, then renamed: a half-written cache file never counts.
void writeCache(const std::string& path, const std::string& bytes) {
    const std::string tmp = path + ".tmp";
    if (!createDirs(path) || !writeFile(tmp, bytes.data(), bytes.size())) return;
    if (!MoveFileExW(widen(tmp).c_str(), widen(path).c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(widen(tmp).c_str());
}

void deleteFile(const std::string& path) { DeleteFileW(widen(path).c_str()); }
#else
std::string osPath(std::string p) { // the plugin builds Windows paths: backslashes become '/'
    for (char& c : p)
        if (c == '\\') c = '/';
    return p;
}

bool readFileBytes(const std::string& path, std::string& out, size_t maxBytes) {
    FILE* f = fopen(osPath(path).c_str(), "rb");
    if (!f) return false;
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) size = ftell(f);
    bool ok = size > 0 && static_cast<unsigned long>(size) <= maxBytes && fseek(f, 0, SEEK_SET) == 0;
    if (ok) {
        out.resize(static_cast<size_t>(size));
        ok = fread(&out[0], 1, out.size(), f) == out.size();
    }
    fclose(f);
    return ok;
}

void writeCache(const std::string& path, const std::string& bytes) {
    const std::string tmp = path + ".tmp";
    if (!createDirs(path) || !writeFile(tmp, bytes.data(), bytes.size())) return;
    if (rename(osPath(tmp).c_str(), osPath(path).c_str()) != 0) unlink(osPath(tmp).c_str());
}

void deleteFile(const std::string& path) { unlink(osPath(path).c_str()); }
#endif

} // namespace

void Net::configure(const std::string& userAgent, int apiGapMs, int imageGapMs) {
    std::lock_guard<std::mutex> lock(m_);
    ua_ = userAgent;
    gapMs_[0] = apiGapMs < 0 ? 0 : apiGapMs;
    gapMs_[1] = imageGapMs < 0 ? 0 : imageGapMs;
}

void Net::submit(const NetJob& job) {
    if (sync_) {
        NetResult r = run(job);
        std::lock_guard<std::mutex> lock(m_);
        done_.push_back(std::move(r));
        return;
    }
    std::lock_guard<std::mutex> lock(m_);
    if (threads_.empty()) {
        stopping_ = false;
#ifndef HZ_OPENTMF
        if (!session_) {
            const std::wstring ua = widen(ua_);
            HINTERNET s = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (!s) s = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (s) {
                WinHttpSetTimeouts(s, 10000, 10000, 15000, 30000);
                DWORD prot = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
                if (!WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &prot, sizeof(prot))) {
                    prot = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
                    WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &prot, sizeof(prot));
                }
            }
            session_ = s;
        }
#endif
#ifdef HZ_OPENTMF
        alive_ = 4;
#endif
        threads_.emplace_back(&Net::worker, this, Lane::Api);
        for (int i = 0; i < 3; i++) threads_.emplace_back(&Net::worker, this, Lane::Image);
    }
    NetJob j = job;
    (void)j;
    q_[static_cast<int>(job.lane)].push_back(job);
    cv_.notify_all();
}

bool Net::poll(NetResult& out) {
    std::lock_guard<std::mutex> lock(m_);
    if (done_.empty()) return false;
    out = std::move(done_.front());
    done_.pop_front();
    return true;
}

void Net::cancelAll() {
    std::lock_guard<std::mutex> lock(m_);
    q_[0].clear();
    q_[1].clear();
    done_.clear();
    gen_++;
}

size_t Net::queued() const {
    std::lock_guard<std::mutex> lock(m_);
    return q_[0].size() + q_[1].size();
}

Net::~Net() {
    if (horizon::processExiting()) {
        for (std::thread& t : threads_)
            if (t.joinable()) t.detach();
        session_ = nullptr; // leaked on purpose
        return;
    }
    stop();
}

void Net::stop() {
    std::vector<std::thread> threads;
    {
        std::lock_guard<std::mutex> lock(m_);
        stopping_ = true;
        q_[0].clear();
        q_[1].clear();
        gen_++;
        threads.swap(threads_);
        // closing the session makes the running requests fail at once
#ifndef HZ_OPENTMF
        if (session_) {
            WinHttpCloseHandle(static_cast<HINTERNET>(session_));
            session_ = nullptr;
        }
#endif
    }
    cv_.notify_all();
#ifdef HZ_OPENTMF
    // again until every worker is back: one may be on its way into http_request_sync, after the cancel
    while (!threads.empty() && hzot::host() && hzot::host()->http_cancel_all) {
        hzot::host()->http_cancel_all(hzot::plugin());
        std::unique_lock<std::mutex> lock(m_);
        if (cv_.wait_for(lock, std::chrono::milliseconds(20), [this] { return alive_ == 0; })) break;
    }
#endif
    for (std::thread& t : threads)
        if (t.joinable()) t.join();
    std::lock_guard<std::mutex> lock(m_);
    done_.clear();
}

void Net::worker(Lane lane) {
    const int li = static_cast<int>(lane);
    for (;;) {
        NetJob job;
        unsigned gen = 0;
        {
            std::unique_lock<std::mutex> lock(m_);
            for (;;) {
                if (stopping_) {
#ifdef HZ_OPENTMF
                    alive_--;
                    cv_.notify_all();
#endif
                    return;
                }
                if (!q_[li].empty()) {
                    const uint64_t now = nowMs();
                    if (now >= nextStart_[li]) break;
                    cv_.wait_for(lock, std::chrono::milliseconds(nextStart_[li] - now));
                    continue;
                }
                cv_.wait(lock);
            }
            job = std::move(q_[li].front());
            q_[li].pop_front();
            gen = gen_;
            // a cache hit is not a request: the next start is moved on only when the network was used (run())
        }
        NetResult r = run(job);
        std::lock_guard<std::mutex> lock(m_);
        if (gen == gen_ && !stopping_) done_.push_back(std::move(r));
    }
}

NetResult Net::run(const NetJob& job) {
    NetResult res;
    res.id = job.id;
    if (!job.sendLink.empty()) {
        res.r.status = sendLink(job.sendLink, job.window) ? 200 : 0;
        return res;
    }
    std::string bytes;
    if (job.decode && !job.cacheFile.empty() && readFileBytes(job.cacheFile, bytes, job.maxBytes)) {
        res.fromCache = true;
        res.r.status = 200;
    } else {
        if (!sync_) {
            std::lock_guard<std::mutex> lock(m_);
            const int li = static_cast<int>(job.lane);
            const uint64_t now = nowMs();
            nextStart_[li] = std::max(nextStart_[li], now) + static_cast<uint64_t>(gapMs_[li]);
        }
        res.r = job.site ? fetchSite(job) : fetch(job.url, job.maxBytes, job.follow, job.lane);
        bytes = std::move(res.r.body);
        res.r.body.clear();
    }
    if (job.decode) {
        if (res.r.status == 200 && isPlaceholderImage(bytes.data(), bytes.size())) {
            res.placeholder = true;
        } else if (res.r.status == 200 && decodeThumb(bytes.data(), bytes.size(), res.rgba, res.w, res.h, 256)) {
            res.decoded = true;
            if (!res.fromCache && !job.cacheFile.empty()) writeCache(job.cacheFile, bytes);
        } else if (res.fromCache) {
            deleteFile(job.cacheFile); // unreadable cache file: fetched again next time
        }
    } else {
        res.r.body = std::move(bytes);
    }
    return res;
}

#ifdef HZ_OPENTMF
namespace {
// "https://host/..." -> "host"; "" for anything else (only https is asked for).
std::string hostOf(const std::string& url) {
    if (url.compare(0, 8, "https://") != 0) return std::string();
    const size_t end = url.find_first_of("/?#:", 8);
    return url.substr(8, end == std::string::npos ? std::string::npos : end - 8);
}
} // namespace

// OpenTMF: http_request_sync on this worker thread. The host checks https and the hosts of plugin.json (also after
// redirects) and keeps the per-host budget; the gaps of this class stay on top of it.
NetResponse Net::fetch(const std::string& url, size_t maxBytes, bool follow, Lane lane) {
    if (fetcher_) return fetcher_(url, maxBytes, follow);
    NetResponse out;
    if (!allowedHost(hostOf(url))) {
        out.status = -3;
        return out;
    }
    const OtmfHostApi* h = hzot::host();
    if (!h || !h->http_request_sync || !h->http_free_response) return out;
    OtmfHttpHeader accept = {"Accept", lane == Lane::Image ? "image/*" : "application/json, */*"};
    OtmfHttpRequest req = {};
    req.size = sizeof(req);
    req.method = "GET";
    req.url = url.c_str();
    req.headers = &accept;
    req.header_count = 1;
    req.flags = (follow ? OTMF_HTTP_FOLLOW_REDIRECTS : 0u) | (lane == Lane::Image ? OTMF_HTTP_LANE_MEDIA : 0u);
    req.timeout_ms = 30000;
    req.max_body = static_cast<uint32_t>(std::min<size_t>(maxBytes, 64u << 20));
    OtmfHttpResponse* r = nullptr;
    if (h->http_request_sync(hzot::plugin(), &req, &r) != OTMF_OK || !r) return out;
    if (r->status >= 0) out.status = r->status;
    else out.status = r->status == OTMF_HTTP_ERR_TIMEOUT ? -2 : (r->status == OTMF_HTTP_ERR_TOO_LARGE || r->status == OTMF_HTTP_ERR_NOT_ALLOWED) ? -3 : 0;
    for (uint32_t i = 0; i < r->header_count && r->headers; i++) {
        const std::string name = r->headers[i].name ? r->headers[i].name : "";
        const std::string value = r->headers[i].value ? r->headers[i].value : "";
        if (name == "content-type") out.type = value.substr(0, value.find(';'));
        else if (name == "location") out.location = value;
    }
    if (out.status == 200 && r->body && r->body_len) {
        if (r->body_len > maxBytes) out.status = -3;
        else out.body.assign(static_cast<const char*>(r->body), r->body_len);
    }
    h->http_free_response(hzot::plugin(), r);
    return out;
}

// The Bingo plugin is not built for OpenTMF yet.
NetResponse Net::fetchSite(const NetJob& job) {
    if (siteFetcher_) return siteFetcher_(job);
    NetResponse out;
    out.status = -3;
    return out;
}

bool Net::sendLink(const std::string& link, void*) {
    if (linkSender_) return linkSender_(link);
    return false; // no tmtp links on OpenTMF: maps are downloaded and started with play_map_file
}

void* gameWindow(void*) { return nullptr; }
#else
NetResponse Net::fetch(const std::string& url, size_t maxBytes, bool follow, Lane) {
    if (fetcher_) return fetcher_(url, maxBytes, follow);
    return request(url, maxBytes, follow, nullptr);
}

NetResponse Net::fetchSite(const NetJob& job) {
    if (siteFetcher_) return siteFetcher_(job);
    return request(job.url, job.maxBytes, false, &job);
}

NetResponse Net::request(const std::string& url, size_t maxBytes, bool follow, const NetJob* site) {
    const auto hostOk = [&](const std::string& h) { return site ? !siteHost_.empty() && h == siteHost_ : allowedHost(h); };
    NetResponse out;
    const std::wstring wurl = widen(url);
    std::wstring host;
    bool https = false;
    if (!hostOfUrl(wurl, host, https) || !https || !hostOk(narrow(host))) {
        out.status = -3;
        return out;
    }
    HINTERNET session = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_);
        session = static_cast<HINTERNET>(session_);
    }
    if (!session) return out;
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) return out;
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo) path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    HINTERNET con = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    const bool post = site && !site->body.empty();
    HINTERNET req = con ? WinHttpOpenRequest(con, post ? L"POST" : L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                        : nullptr;
    if (req) {
        DWORD policy = follow ? WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP : WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
        std::wstring headers = site ? widen(site->headers) : std::wstring();
        if (post) headers += L"Content-Type: application/json\r\n";
        const DWORD blen = post ? static_cast<DWORD>(site->body.size()) : 0;
        if (WinHttpSendRequest(req, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(), headers.empty() ? 0 : static_cast<DWORD>(-1),
                               post ? const_cast<char*>(site->body.data()) : WINHTTP_NO_REQUEST_DATA, blen, blen, 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
            DWORD status = 0, len = sizeof(status);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
            out.status = static_cast<int>(status);
            std::string type = narrow(queryHeader(req, WINHTTP_QUERY_CONTENT_TYPE));
            const size_t semi = type.find(';');
            if (semi != std::string::npos) type.resize(semi);
            out.type = type;
            out.location = narrow(queryHeader(req, WINHTTP_QUERY_LOCATION));
            // after redirects the final host must still be an exchange
            DWORD ulen = 0;
            WinHttpQueryOption(req, WINHTTP_OPTION_URL, nullptr, &ulen);
            if (ulen > 0 && ulen < 8192) {
                std::wstring fin(ulen / sizeof(wchar_t) + 1, L'\0');
                if (WinHttpQueryOption(req, WINHTTP_OPTION_URL, &fin[0], &ulen)) {
                    fin.resize(ulen / sizeof(wchar_t));
                    std::wstring fh;
                    bool fs = false;
                    if (!hostOfUrl(fin, fh, fs) || !fs || !hostOk(narrow(fh))) out.status = -3;
                }
            }
            if (out.status == 200 || (site && out.status > 0)) {
                const int answered = out.status;
                char buf[16384];
                for (;;) {
                    DWORD n = 0;
                    if (!WinHttpReadData(req, buf, sizeof(buf), &n)) {
                        out.status = GetLastError() == ERROR_WINHTTP_TIMEOUT ? -2 : 0;
                        break;
                    }
                    if (n == 0) break;
                    if (out.body.size() + n > maxBytes) {
                        out.status = -3;
                        break;
                    }
                    out.body.append(buf, n);
                }
                if (out.status != answered) out.body.clear();
            }
        } else {
            out.status = GetLastError() == ERROR_WINHTTP_TIMEOUT ? -2 : 0;
        }
        WinHttpCloseHandle(req);
    }
    if (con) WinHttpCloseHandle(con);
    return out;
}

// Hands a tmtp:// link to the game the way a second TmForever.exe started with /singleinst does it: the
// game's window gets WM_COPYDATA with dwData 'LRUC' and the link as an 8-bit string (the receiver opens it
// like a clicked link). Sent from this worker thread, so the game handles it in its own message loop.
bool Net::sendLink(const std::string& link, void* window) {
    if (linkSender_) return linkSender_(link);
    HWND w = static_cast<HWND>(window ? window : gameWindow(nullptr));
    if (!w) return false;
    COPYDATASTRUCT cd = {};
    cd.dwData = 0x4355524c; // 'LRUC'
    cd.cbData = static_cast<DWORD>(link.size() + 1);
    cd.lpData = const_cast<char*>(link.c_str());
    DWORD_PTR result = 0;
    return SendMessageTimeoutW(w, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cd), SMTO_ABORTIFHUNG, 15000, &result) != 0;
}

namespace {
struct FindWin {
    DWORD pid;
    HWND best;
    long long area;
};
BOOL CALLBACK enumWin(HWND w, LPARAM lp) {
    FindWin* f = reinterpret_cast<FindWin*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (pid != f->pid || !IsWindowVisible(w) || GetWindow(w, GW_OWNER)) return TRUE;
    RECT r;
    if (!GetClientRect(w, &r)) return TRUE;
    const long long a = static_cast<long long>(r.right - r.left) * (r.bottom - r.top);
    if (a > f->area) {
        f->area = a;
        f->best = w;
    }
    return TRUE;
}
} // namespace

void* gameWindow(void* d3dDevice) {
    if (d3dDevice) {
        D3DDEVICE_CREATION_PARAMETERS cp = {};
        if (SUCCEEDED(static_cast<IDirect3DDevice9*>(d3dDevice)->GetCreationParameters(&cp)) && cp.hFocusWindow) return cp.hFocusWindow;
    }
    FindWin f = {GetCurrentProcessId(), nullptr, 0};
    EnumWindows(&enumWin, reinterpret_cast<LPARAM>(&f));
    return f.best;
}
#endif

#ifdef _WIN32
void pruneCache(const std::string& folder, size_t keep) {
    struct F {
        std::wstring name;
        FILETIME t;
    };
    std::vector<F> files;
    WIN32_FIND_DATAW fd;
    const std::wstring dir = widen(folder);
    HANDLE h = FindFirstFileW((dir + L"*.img").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) files.push_back(F{fd.cFileName, fd.ftLastWriteTime});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (files.size() <= keep) return;
    std::sort(files.begin(), files.end(), [](const F& a, const F& b) { return CompareFileTime(&a.t, &b.t) < 0; });
    for (size_t i = 0; i + keep < files.size(); i++) DeleteFileW((dir + files[i].name).c_str());
}
#else
void pruneCache(const std::string& folder, size_t keep) {
    struct F {
        std::string name;
        time_t t;
    };
    std::vector<F> files;
    const std::string dir = osPath(folder);
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    while (dirent* e = readdir(d)) {
        const std::string n = e->d_name;
        if (n.size() < 4 || n.compare(n.size() - 4, 4, ".img") != 0) continue;
        struct stat st;
        if (stat((dir + n).c_str(), &st) == 0 && !S_ISDIR(st.st_mode)) files.push_back(F{n, st.st_mtime});
    }
    closedir(d);
    if (files.size() <= keep) return;
    std::sort(files.begin(), files.end(), [](const F& a, const F& b) { return a.t < b.t; });
    for (size_t i = 0; i + keep < files.size(); i++) unlink((dir + files[i].name).c_str());
}
#endif

} // namespace tmx
