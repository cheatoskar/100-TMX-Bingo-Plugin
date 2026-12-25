// A std::thread for globals that must survive the end of the process.
// TmForever ends with ExitProcess and never sends WM_DESTROY to its window, so the shutdown that joins the
// host's threads (overlay.cpp wndProc) does not run. Windows has already ended every other thread by then, and the
// C runtime destroys the globals at DLL detach: a joinable std::thread there calls std::terminate, abort() and
// __fastfail(7) - WER 0xc0000409 in our DLL on every quit (host 0.3.3, stats.cpp g_worker; CHANGELOG).
// This one detaches instead. Normal shutdown code still joins as before.
#pragma once

#ifdef _WIN32
#include <windows.h>
#endif

#include <thread>
#include <utility>

namespace horizon {

// True while the process ends (ExitProcess: DLL_PROCESS_DETACH with the other threads already gone). Globals'
// destructors must then do nothing that waits: no thread join, no WinHTTP/WinINet close (it waits in IPHLPAPI/NSI
// for threads that no longer exist: the game's quit hung ~1 min in tmx-browser, 2026-11-27). Leaking is fine then.
inline bool processExiting() {
#ifdef _WIN32
    using Fn = BOOLEAN(NTAPI*)(void);
    static const Fn f = reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDllShutdownInProgress"));
    return f && f() != 0;
#else
    return false; // Linux/Android (OpenTMF): the host unloads plugins after Shutdown, no ExitProcess case
#endif
}

class ExitSafeThread : public std::thread {
public:
    ExitSafeThread() noexcept = default;
    ExitSafeThread(ExitSafeThread&&) noexcept = default;
    ExitSafeThread& operator=(ExitSafeThread&&) noexcept = default;
    ExitSafeThread& operator=(std::thread&& t) noexcept {
        std::thread::operator=(std::move(t));
        return *this;
    }
    ~ExitSafeThread() {
        if (joinable()) detach();
    }
};

} // namespace horizon
