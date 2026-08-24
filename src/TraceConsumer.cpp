#include "TraceConsumer.h"
#include <iostream>

namespace
{
    // Classic (MOF-based) kernel provider GUIDs. These aren't in any SDK
    // header - the NT Kernel Logger's built-in providers predate the
    // manifest-based ETW model, so you match on these directly instead of
    // enabling them by name the way you would a modern provider.
    const GUID kThreadGuid = { 0x3d6fa8d1, 0xfe05, 0x11d0, { 0x9d, 0xda, 0x00, 0xc0, 0x4f, 0xd7, 0xba, 0x7c } };
    const GUID kDiskIoGuid = { 0x3d6fa8d4, 0xfe05, 0x11d0, { 0x9d, 0xda, 0x00, 0xc0, 0x4f, 0xd7, 0xba, 0x7c } };
    const GUID kPageFaultGuid = { 0x3d6fa8d3, 0xfe05, 0x11d0, { 0x9d, 0xda, 0x00, 0xc0, 0x4f, 0xd7, 0xba, 0x7c } };
    const GUID kProcessGuid = { 0x3d6fa8d0, 0xfe05, 0x11d0, { 0x9d, 0xda, 0x00, 0xc0, 0x4f, 0xd7, 0xba, 0x7c } };

    // Generic lifecycle opcodes shared by several of the classic kernel
    // classes (Process, Thread, Image...). DCStart/DCEnd are the "rundown"
    // events the kernel logger fires for things that already existed when
    // tracing started, so Thread rundown is what seeds threadToProcess for
    // threads that were running before we ever attached.
    constexpr UCHAR kOpStart = 1;
    constexpr UCHAR kOpEnd = 2;
    constexpr UCHAR kOpDCStart = 3;
    constexpr UCHAR kOpDCEnd = 4;

    constexpr UCHAR kOpCSwitch = 36;

    constexpr UCHAR kOpDiskIoRead = 10;
    constexpr UCHAR kOpDiskIoWrite = 11;

    // Every PageFault opcode other than HardFault (32) resolves without
    // touching disk - transition faults, demand-zero pages, copy-on-write,
    // guard pages. Lumping them together as "soft" and treating 32 alone
    // as "hard" is exactly the distinction Task Manager and WPA draw.
    constexpr UCHAR kOpHardFault = 32;

    // First two fields of the Thread class payload (ProcessId, ThreadId)
    // are stable across the Start/Stop/DCStart/DCEnd variants and across
    // OS versions, even though later fields in the struct have changed
    // over time - so only these two are modeled here.
#pragma pack(push, 1)
    struct ThreadEventData
    {
        ULONG ProcessId;
        ULONG ThreadId;
    };

    // CSwitch payload (Thread_V2/CSwitch, opcode 36). 24 bytes, fixed
    // since Vista.
    struct CSwitchEventData
    {
        ULONG NewThreadId;
        ULONG OldThreadId;
        CHAR NewThreadPriority;
        CHAR OldThreadPriority;
        UCHAR PreviousCState;
        CHAR SpareByte;
        CHAR OldThreadWaitReason;
        CHAR OldThreadWaitMode;
        CHAR OldThreadState;
        CHAR OldThreadWaitIdealProcessor;
        ULONG NewThreadWaitTime;
        ULONG Reserved;
    };

    // First three fields of the DiskIo payload (DiskNumber, IrpFlags,
    // TransferSize). The fields after this point are pointer-sized and
    // their exact layout depends on whether the session logged 32- or
    // 64-bit pointers, which isn't worth chasing just for TransferSize.
    struct DiskIoEventData
    {
        ULONG DiskNumber;
        ULONG IrpFlags;
        ULONG TransferSize;
    };
#pragma pack(pop)

    template <typename T>
    const T* PayloadAs(PEVENT_RECORD record)
    {
        if (record->UserDataLength < sizeof(T))
            return nullptr;
        return reinterpret_cast<const T*>(record->UserData);
    }
}

void WINAPI EtwEventCallback(PEVENT_RECORD eventRecord)
{
    TraceContext* ctx = reinterpret_cast<TraceContext*>(eventRecord->UserContext);
    if (!ctx)
        return;

    const GUID& providerId = eventRecord->EventHeader.ProviderId;
    UCHAR opcode = eventRecord->EventHeader.EventDescriptor.Opcode;
    LONGLONG timestamp = eventRecord->EventHeader.TimeStamp.QuadPart;
    double offset = ctx->SecondsSinceStart(timestamp);

    if (ctx->verbose)
    {
        std::cout << "[event] opcode=" << static_cast<int>(opcode)
                   << " pid=" << eventRecord->EventHeader.ProcessId
                   << " t=" << offset << "s\n";
    }

    if (IsEqualGUID(providerId, kThreadGuid))
    {
        if (opcode == kOpCSwitch)
        {
            const CSwitchEventData* sw = PayloadAs<CSwitchEventData>(eventRecord);
            if (!sw)
                return;

            std::lock_guard<std::mutex> guard(ctx->lock);

            auto oldProcIt = ctx->threadToProcess.find(sw->OldThreadId);
            auto newProcIt = ctx->threadToProcess.find(sw->NewThreadId);

            bool switchingOutTarget = (oldProcIt != ctx->threadToProcess.end() && oldProcIt->second == ctx->targetPid);
            bool switchingInTarget = (newProcIt != ctx->threadToProcess.end() && newProcIt->second == ctx->targetPid);

            if (switchingOutTarget)
            {
                auto inIt = ctx->switchInTime.find(sw->OldThreadId);
                if (inIt != ctx->switchInTime.end())
                {
                    double delta = static_cast<double>(timestamp - inIt->second) / static_cast<double>(ctx->qpcFrequency);
                    if (delta > 0)
                        ctx->estimatedCpuSeconds += delta;
                    ctx->switchInTime.erase(inIt);
                }
            }

            if (switchingInTarget)
            {
                ctx->switchInTime[sw->NewThreadId] = timestamp;
                ctx->contextSwitchCount++;

                long long secondBucket = static_cast<long long>(offset);
                ctx->switchesPerSecond[secondBucket]++;

                ctx->csvRows.push_back({ offset, "CSwitch", "thread " + std::to_string(sw->NewThreadId) + " scheduled in" });
            }
        }
        else if (opcode == kOpStart || opcode == kOpEnd || opcode == kOpDCStart || opcode == kOpDCEnd)
        {
            const ThreadEventData* th = PayloadAs<ThreadEventData>(eventRecord);
            if (!th)
                return;

            std::lock_guard<std::mutex> guard(ctx->lock);

            if (opcode == kOpStart || opcode == kOpDCStart)
                ctx->threadToProcess[th->ThreadId] = th->ProcessId;
            else
                ctx->threadToProcess.erase(th->ThreadId);
        }
    }
    else if (IsEqualGUID(providerId, kDiskIoGuid))
    {
        if (opcode != kOpDiskIoRead && opcode != kOpDiskIoWrite)
            return;

        if (eventRecord->EventHeader.ProcessId != ctx->targetPid)
            return;

        const DiskIoEventData* io = PayloadAs<DiskIoEventData>(eventRecord);
        unsigned long bytes = io ? io->TransferSize : 0;
        const char* direction = (opcode == kOpDiskIoRead) ? "read" : "write";

        std::lock_guard<std::mutex> guard(ctx->lock);
        ctx->diskIoCount++;
        ctx->diskIoBytes += bytes;
        ctx->csvRows.push_back({ offset, "DiskIo", std::string(direction) + " " + std::to_string(bytes) + " bytes" });
    }
    else if (IsEqualGUID(providerId, kPageFaultGuid))
    {
        if (eventRecord->EventHeader.ProcessId != ctx->targetPid)
            return;

        // Page fault handling runs synchronously on the faulting thread
        // (the thread blocks until the fault resolves), so unlike disk
        // completions the ETW header's ProcessId is reliable here without
        // needing to cross-reference the payload.
        bool isHard = (opcode == kOpHardFault);

        std::lock_guard<std::mutex> guard(ctx->lock);
        if (isHard)
            ctx->hardFaultCount++;
        else
            ctx->softFaultCount++;

        ctx->csvRows.push_back({ offset, "PageFault", isHard ? "hard" : "soft" });
    }
    else if (IsEqualGUID(providerId, kProcessGuid) && ctx->verbose)
    {
        if (opcode == kOpStart)
            std::cout << "[process start] pid=" << eventRecord->EventHeader.ProcessId << "\n";
        else if (opcode == kOpEnd)
            std::cout << "[process end]   pid=" << eventRecord->EventHeader.ProcessId << "\n";
    }
}

bool ConsumeTrace(TraceContext& context, std::string& errorMessage)
{
    EVENT_TRACE_LOGFILEW logFile{};
    logFile.LoggerName = const_cast<LPWSTR>(KERNEL_LOGGER_NAME);
    logFile.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
    logFile.EventRecordCallback = EtwEventCallback;
    logFile.Context = &context;

    TRACEHANDLE traceHandle = OpenTraceW(&logFile);
    if (traceHandle == INVALID_PROCESSTRACE_HANDLE)
    {
        errorMessage = "OpenTrace failed (error " + std::to_string(GetLastError()) + ")";
        return false;
    }

    // Blocks until the session is stopped from the controller thread.
    ULONG status = ProcessTrace(&traceHandle, 1, nullptr, nullptr);

    CloseTrace(traceHandle);

    if (status != ERROR_SUCCESS && status != ERROR_CANCELLED)
    {
        errorMessage = "ProcessTrace exited with error " + std::to_string(status);
        return false;
    }

    return true;
}
