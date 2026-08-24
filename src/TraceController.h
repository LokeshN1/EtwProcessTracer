#pragma once

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif

#include <windows.h>
#include <evntrace.h>
#include <string>
#include <vector>

// Controller side of the NT Kernel Logger session: start, stop, and the
// stale-session cleanup that has to run before start. This intentionally
// talks to the classic "NT Kernel Logger" session by name rather than the
// newer EnableTraceEx2/multi-session kernel API, since only one kernel
// logger session can exist system-wide anyway and the classic API is a
// lot less code for that case.
class TraceController
{
public:
    // If a previous run crashed or was killed without calling Stop(), the
    // kernel logger session it opened is still alive and the next Start()
    // will fail with "already exists". Call this once before Start() -
    // it's a no-op (ERROR_WMI_INSTANCE_NOT_FOUND) when there's nothing to
    // clean up, which is the normal case.
    static void CleanupStaleSession();

    // Opens a real-time NT Kernel Logger session with the given
    // EVENT_TRACE_FLAG_* combination already enabled. On failure,
    // errorMessage is filled with something readable (not just a raw
    // GetLastError() code) for the common cases: not elevated, session
    // already running, disallowed flag combination.
    bool Start(ULONG enableFlags, std::string& errorMessage);

    // Stops the session this controller started. Also safe to call if
    // Start() never succeeded.
    void Stop();

    bool IsRunning() const { return m_handle != 0; }

private:
    TRACEHANDLE m_handle = 0;

    static void BuildProperties(std::vector<BYTE>& buffer, ULONG enableFlags);
};
