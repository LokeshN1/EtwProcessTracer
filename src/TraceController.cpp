#include "TraceController.h"
#include <sstream>

void TraceController::BuildProperties(std::vector<BYTE>& buffer, ULONG enableFlags)
{
    ULONG bufferSize = sizeof(EVENT_TRACE_PROPERTIES) + sizeof(KERNEL_LOGGER_NAME);
    buffer.assign(bufferSize, 0);

    EVENT_TRACE_PROPERTIES* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buffer.data());
    props->Wnode.BufferSize = bufferSize;
    props->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
    props->Wnode.ClientContext = 1; // QPC timestamps - matches QueryPerformanceCounter on our end
    props->Wnode.Guid = SystemTraceControlGuid;
    props->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
    props->MaximumFileSize = 0;
    props->EnableFlags = enableFlags;
    props->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
}

void TraceController::CleanupStaleSession()
{
    std::vector<BYTE> buffer;
    BuildProperties(buffer, 0);
    EVENT_TRACE_PROPERTIES* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buffer.data());

    // Result is deliberately ignored beyond this call existing - either it
    // stopped a leftover session (previous crash) or there wasn't one.
    ControlTraceW(0, KERNEL_LOGGER_NAME, props, EVENT_TRACE_CONTROL_STOP);
}

bool TraceController::Start(ULONG enableFlags, std::string& errorMessage)
{
    std::vector<BYTE> buffer;
    BuildProperties(buffer, enableFlags);
    EVENT_TRACE_PROPERTIES* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buffer.data());

    ULONG status = StartTraceW(&m_handle, KERNEL_LOGGER_NAME, props);

    if (status != ERROR_SUCCESS)
    {
        m_handle = 0;

        switch (status)
        {
        case ERROR_ACCESS_DENIED:
            errorMessage = "access denied - run this from an elevated (Administrator) console";
            break;
        case ERROR_ALREADY_EXISTS:
            errorMessage = "an NT Kernel Logger session is already running - close Windows Performance "
                            "Recorder, xperf, or any other ETW tool that might be using it and try again";
            break;
        default:
        {
            std::ostringstream oss;
            oss << "StartTrace failed (error " << status << ")";
            errorMessage = oss.str();
            break;
        }
        }
        return false;
    }

    return true;
}

void TraceController::Stop()
{
    std::vector<BYTE> buffer;
    BuildProperties(buffer, 0);
    EVENT_TRACE_PROPERTIES* props = reinterpret_cast<EVENT_TRACE_PROPERTIES*>(buffer.data());

    ControlTraceW(m_handle, KERNEL_LOGGER_NAME, props, EVENT_TRACE_CONTROL_STOP);
    m_handle = 0;
}
