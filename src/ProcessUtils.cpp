#include "ProcessUtils.h"
#include <tlhelp32.h>

namespace ProcessUtils
{
    bool GetImageName(DWORD pid, std::string& imageNameOut)
    {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE)
            return false;

        PROCESSENTRY32W entry{};
        entry.dwSize = sizeof(entry);

        bool found = false;
        if (Process32FirstW(snap, &entry))
        {
            do
            {
                if (entry.th32ProcessID == pid)
                {
                    std::wstring wide = entry.szExeFile;
                    imageNameOut.assign(wide.begin(), wide.end());
                    found = true;
                    break;
                }
            } while (Process32NextW(snap, &entry));
        }

        CloseHandle(snap);
        return found;
    }

    bool IsRunningElevated()
    {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return false;

        TOKEN_ELEVATION elevation{};
        DWORD returnedSize = 0;
        bool elevated = false;

        if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &returnedSize))
            elevated = (elevation.TokenIsElevated != 0);

        CloseHandle(token);
        return elevated;
    }
}
