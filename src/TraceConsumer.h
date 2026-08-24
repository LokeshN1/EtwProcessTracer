#pragma once

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif

#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <cstdint>

struct CsvRow
{
    double offsetSeconds = 0.0;
    std::string kind;
    std::string detail;
};

// Shared between the controller thread (reads the summary at the end) and
// the ProcessTrace callback thread (writes into it as events arrive), so
// every field that both sides touch is behind m_lock. QPC ticks are used
// throughout because the session is opened with Wnode.ClientContext = 1,
// which is the same clock QueryPerformanceCounter reads from.
struct TraceContext
{
    DWORD targetPid = 0;
    LONGLONG traceStartQpc = 0;
    LONGLONG qpcFrequency = 1;
    bool verbose = false;

    std::mutex lock;

    // Thread -> owning process, built from Thread start/stop/DCStart
    // events. CSwitch only carries thread IDs, so this is what makes
    // "was this switch about our target process" answerable at all.
    std::unordered_map<DWORD, DWORD> threadToProcess;

    // Thread -> QPC timestamp of its most recent switch-in, so the
    // matching switch-out can turn it into a CPU time delta.
    std::unordered_map<DWORD, LONGLONG> switchInTime;

    long long contextSwitchCount = 0;
    double estimatedCpuSeconds = 0.0;

    long long diskIoCount = 0;
    unsigned long long diskIoBytes = 0;

    long long softFaultCount = 0;
    long long hardFaultCount = 0;

    // Context switches into the target process, bucketed by the second
    // of the trace they landed in - source data for "busiest interval".
    std::unordered_map<long long, long long> switchesPerSecond;

    std::vector<CsvRow> csvRows;

    double SecondsSinceStart(LONGLONG qpcTimestamp) const
    {
        return static_cast<double>(qpcTimestamp - traceStartQpc) / static_cast<double>(qpcFrequency);
    }
};

void WINAPI EtwEventCallback(PEVENT_RECORD eventRecord);

// Runs OpenTrace + ProcessTrace for the NT Kernel Logger session and
// blocks until the session is stopped from the controller side. Meant to
// be run on its own thread since ProcessTrace does not return until then.
bool ConsumeTrace(TraceContext& context, std::string& errorMessage);
