#pragma once

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00 // Windows 10
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif

#include <windows.h>
#include <string>

// Small grab-bag of process/privilege helpers that don't really belong
// to the trace controller or consumer.
namespace ProcessUtils
{
    // Looks the pid up via CreateToolhelp32Snapshot (same approach as the
    // PerfTelemetryDashboard project) and returns its image file name.
    // Returns false if the pid isn't currently running.
    bool GetImageName(DWORD pid, std::string& imageNameOut);

    // Checks the actual elevation state of this process's token rather
    // than just admin-group membership - IsUserAnAdmin() says yes even
    // when UAC has this process running non-elevated, which is exactly
    // the case that makes StartTrace fail with access denied.
    bool IsRunningElevated();
}
