#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif

#include <windows.h>
#include <evntrace.h>
#include <iostream>
#include <string>
#include <thread>
#include <chrono>
#include <atomic>
#include <cstdlib>
#include <algorithm>

#include "ProcessUtils.h"
#include "TraceController.h"
#include "TraceConsumer.h"
#include "TraceSummary.h"

namespace
{
    std::atomic<bool> g_running{ true };

    BOOL WINAPI ConsoleHandler(DWORD signal)
    {
        if (signal == CTRL_C_EVENT || signal == CTRL_CLOSE_EVENT)
        {
            g_running = false;
            return TRUE;
        }
        return FALSE;
    }

    void PrintUsage()
    {
        std::cout << "EtwProcessTracer --pid <pid> [--duration <seconds>] [--verbose]\n";
        std::cout << "  --pid        target process id (required)\n";
        std::cout << "  --duration   how long to trace, in seconds (default 30)\n";
        std::cout << "  --verbose    echo raw event opcodes/process start-stop as they arrive\n";
        std::cout << "\nMust be run from an elevated (Administrator) console - kernel tracing\n";
        std::cout << "requires it, there's no way around that.\n";
    }
}

int main(int argc, char** argv)
{
    DWORD targetPid = 0;
    int durationSeconds = 30;
    bool verbose = false;
    bool havePid = false;

    for (int i = 1; i < argc; ++i)
    {
        std::string arg = argv[i];
        if (arg == "--pid" && i + 1 < argc)
        {
            targetPid = static_cast<DWORD>(std::strtoul(argv[++i], nullptr, 10));
            havePid = true;
        }
        else if (arg == "--duration" && i + 1 < argc)
        {
            durationSeconds = std::max(1, atoi(argv[++i]));
        }
        else if (arg == "--verbose")
        {
            verbose = true;
        }
        else if (arg == "--help" || arg == "-h")
        {
            PrintUsage();
            return 0;
        }
    }

    if (!havePid || targetPid == 0)
    {
        std::cerr << "Missing --pid\n\n";
        PrintUsage();
        return 1;
    }

    if (!ProcessUtils::IsRunningElevated())
    {
        std::cerr << "This process is not running elevated. Kernel tracing needs Administrator "
                     "privileges - right click the console and \"Run as administrator\", then try again.\n";
        return 1;
    }

    std::string imageName;
    if (!ProcessUtils::GetImageName(targetPid, imageName))
    {
        std::cerr << "No running process with pid " << targetPid << " was found. "
                     "Check Task Manager for the current pid and try again.\n";
        return 1;
    }

    SetConsoleCtrlHandler(ConsoleHandler, TRUE);

    std::cout << "Cleaning up any leftover kernel logger session...\n";
    TraceController::CleanupStaleSession();

    TraceController controller;
    std::string startError;

    ULONG flags = EVENT_TRACE_FLAG_PROCESS
                | EVENT_TRACE_FLAG_THREAD
                | EVENT_TRACE_FLAG_CSWITCH
                | EVENT_TRACE_FLAG_DISK_IO
                | EVENT_TRACE_FLAG_MEMORY_PAGE_FAULTS
                | EVENT_TRACE_FLAG_MEMORY_HARD_FAULTS;

    if (!controller.Start(flags, startError))
    {
        std::cerr << "Failed to start trace session: " << startError << "\n";
        return 1;
    }

    TraceContext context;
    context.targetPid = targetPid;
    context.verbose = verbose;

    LARGE_INTEGER freq{};
    LARGE_INTEGER start{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&start);
    context.qpcFrequency = freq.QuadPart;
    context.traceStartQpc = start.QuadPart;

    std::string consumeError;
    std::atomic<bool> consumerFailed{ false };
    std::thread consumerThread([&]()
    {
        if (!ConsumeTrace(context, consumeError))
        {
            std::cerr << "Trace consumer stopped unexpectedly: " << consumeError << "\n";
            consumerFailed = true;
        }
    });

    std::cout << "Tracing pid " << targetPid << " (" << imageName << ") for "
               << durationSeconds << "s. Ctrl+C to stop early.\n";

    int elapsedMs = 0;
    const int pollMs = 200;
    while (g_running && !consumerFailed && elapsedMs < durationSeconds * 1000)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
        elapsedMs += pollMs;
    }

    double actualWindowSeconds = elapsedMs / 1000.0;

    controller.Stop();
    consumerThread.join();

    TraceSummary::Print(context, targetPid, imageName, actualWindowSeconds);

    std::string csvPath = TraceSummary::WriteCsv(context, targetPid);
    if (!csvPath.empty())
        std::cout << "\nRaw event log written to " << csvPath << "\n";
    else
        std::cout << "\nCould not write the CSV log (check write permissions in this folder).\n";

    return 0;
}
