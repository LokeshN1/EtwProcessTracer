#pragma once

#include <string>
#include "TraceConsumer.h"

// Turns a filled-in TraceContext into the console report and the CSV
// dump of every matched event, once the trace window has closed.
namespace TraceSummary
{
    void Print(const TraceContext& context, DWORD targetPid, const std::string& imageName, double windowSeconds);

    // Returns the path it wrote to, or an empty string if the file
    // couldn't be opened.
    std::string WriteCsv(const TraceContext& context, DWORD targetPid);
}
