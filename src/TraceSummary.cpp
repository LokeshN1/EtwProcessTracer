#include "TraceSummary.h"
#include <iostream>
#include <iomanip>
#include <fstream>
#include <sstream>
#include <ctime>

namespace
{
    std::string FormatClockOffset(double seconds)
    {
        int total = static_cast<int>(seconds);
        int hh = total / 3600;
        int mm = (total % 3600) / 60;
        int ss = total % 60;

        std::ostringstream oss;
        oss << std::setfill('0') << std::setw(2) << hh << ":"
            << std::setw(2) << mm << ":" << std::setw(2) << ss;
        return oss.str();
    }

    std::string BuildCsvFileName(DWORD pid)
    {
        std::time_t t = std::time(nullptr);
        std::tm local{};
        localtime_s(&local, &t);

        std::ostringstream oss;
        oss << "trace_pid" << pid << "_"
            << std::put_time(&local, "%Y-%m-%d_%H%M%S")
            << ".csv";
        return oss.str();
    }
}

namespace TraceSummary
{
    void Print(const TraceContext& context, DWORD targetPid, const std::string& imageName, double windowSeconds)
    {
        long long busiestSecond = -1;
        long long busiestCount = 0;
        for (const auto& [second, count] : context.switchesPerSecond)
        {
            if (count > busiestCount)
            {
                busiestCount = count;
                busiestSecond = second;
            }
        }

        double cpuPercentOfWindow = (windowSeconds > 0.0)
            ? (context.estimatedCpuSeconds / windowSeconds) * 100.0
            : 0.0;

        std::cout << "\nTrace Summary for PID " << targetPid << " (" << imageName << ") - "
                   << static_cast<int>(windowSeconds) << "s window\n";
        std::cout << std::string(60, '-') << "\n";

        std::cout << "Context switches: " << context.contextSwitchCount << "\n";

        std::cout << std::fixed << std::setprecision(2);
        std::cout << "Estimated CPU time: " << context.estimatedCpuSeconds << "s ("
                   << std::setprecision(1) << cpuPercentOfWindow << "% of window)\n";

        std::cout << "Disk I/O: " << context.diskIoCount << " ops, "
                   << std::setprecision(1) << (context.diskIoBytes / 1024.0) << " KB\n";

        std::cout << "Page faults: " << context.softFaultCount << " soft, "
                   << context.hardFaultCount << " hard\n";

        if (busiestSecond >= 0)
        {
            std::cout << "Busiest interval: " << FormatClockOffset(static_cast<double>(busiestSecond))
                       << " - " << FormatClockOffset(static_cast<double>(busiestSecond + 1))
                       << " (" << busiestCount << " context switches)\n";
        }
        else
        {
            std::cout << "Busiest interval: n/a (no context switches recorded for this process)\n";
        }
    }

    std::string WriteCsv(const TraceContext& context, DWORD targetPid)
    {
        std::string path = BuildCsvFileName(targetPid);
        std::ofstream out(path);
        if (!out.is_open())
            return "";

        out << "offset_seconds,event,detail\n";
        for (const auto& row : context.csvRows)
        {
            out << std::fixed << std::setprecision(4) << row.offsetSeconds << ","
                << row.kind << "," << row.detail << "\n";
        }

        return path;
    }
}
