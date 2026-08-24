# EtwProcessTracer

A Windows console tool that traces a single running process using ETW (Event Tracing for Windows) - the NT Kernel Logger, specifically - and prints a summary of its CPU scheduling, disk I/O, and page fault activity over a fixed window.

This is the follow-up to [PerfTelemetryDashboard](../PerfTelemetryDashboard), which polled PDH counters once a second. The README there flagged ETW as the obvious next step, since it gets pushed events as they happen instead of sampling a counter and hoping nothing important happened between ticks. Turned out to be a much bigger rabbit hole than the polling version - most of the work here isn't the tracing API itself, it's figuring out how to correctly attribute raw kernel events (which only carry thread IDs, not process IDs, for the events that matter most) back to the one process you actually care about.

## What it does

- Opens a real-time NT Kernel Logger session and enables the process, thread, context-switch, disk I/O, and page fault providers.
- Filters everything down to one target PID given on the command line.
- Tracks, for that process only:
  - Context switch count and an estimated CPU time (sum of switch-in-to-switch-out deltas across all of its threads).
  - Disk I/O op count and total bytes transferred.
  - Page faults, split into soft (resolved in memory - copy-on-write, demand-zero, transition faults) and hard (required an actual disk read).
  - Which one-second interval of the trace had the most context switches.
- Prints a summary block at the end and dumps every matched event to a timestamped CSV alongside the exe.
- Stops automatically after a configurable duration, or on Ctrl+C.

## Building

Requires Visual Studio 2022 with the "Desktop development with C++" workload. No extra SDKs or NuGet packages - `evntrace.h`/`evntcons.h` and `advapi32.lib` both ship with the Windows SDK.

1. Open `EtwProcessTracer.sln` in Visual Studio 2022.
2. Set the configuration to `Release` / `x64` (or `Debug` while poking at it).
3. Build (`Ctrl+Shift+B`).
4. **Run the resulting console as Administrator.** This is not optional - `StartTrace` on the kernel logger session fails with access denied otherwise. Right-click the exe (or the terminal you're launching it from) and pick "Run as administrator".

## Running it

```
EtwProcessTracer.exe --pid 4521 --duration 30
EtwProcessTracer.exe --pid 4521 --duration 10 --verbose
```

- `--pid` (required) - the process to trace. Grab it from Task Manager's Details tab.
- `--duration` - how long to trace, in seconds. Defaults to 30.
- `--verbose` - echoes raw opcode/pid pairs as events arrive, plus process start/stop lines for every process on the system, not just the target. Useful for confirming events are flowing at all before trusting the filtered numbers - that was the first checkpoint I built toward, before any of the per-event-type parsing existed.

Typical run, tracing Notepad while typing into it and triggering an occasional save:

```
Cleaning up any leftover kernel logger session...
Tracing pid 4521 (notepad.exe) for 30s. Ctrl+C to stop early.

Trace Summary for PID 4521 (notepad.exe) - 30s window
------------------------------------------------------
Context switches: 842
Estimated CPU time: 1.18s (3.9% of window)
Disk I/O: 12 ops, 340.0 KB
Page faults: 156 soft, 3 hard
Busiest interval: 00:00:14 - 00:00:15 (91 context switches)

Raw event log written to trace_pid4521_2026-08-24_214012.csv
```

## CSV output

Each row is one matched event, with a timestamp relative to the start of the trace:

```
offset_seconds,event,detail
0.0421,CSwitch,thread 6188 scheduled in
0.0433,PageFault,soft
1.2010,DiskIo,write 4096 bytes
14.3312,CSwitch,thread 6188 scheduled in
```

## A couple of things worth knowing

- **Only one NT Kernel Logger session can exist system-wide.** If Windows Performance Recorder, xperf, or another instance of this tool is already tracing, `StartTrace` will fail with "already exists" - close whatever else is using it first. The tool also cleans up a stale session left behind by a previous crashed run before it starts a new one, since that's the same underlying problem.
- **CSwitch events only carry thread IDs, not process IDs.** To know whether a given context switch belongs to the target process, the tool builds a thread-ID-to-process-ID map from Thread start/stop events (and the "DCStart" rundown events the kernel logger fires for threads that already existed before tracing began) and looks each switch up in that map. Threads that start and exit within the same second the map hasn't caught up could theoretically be missed - not something I hit in testing, but worth knowing if the context switch count looks slightly low on a very short trace window.
- **Disk I/O and page fault attribution uses the event header's ProcessId directly**, rather than digging into the pointer-sized fields deeper in the DiskIo payload. Page fault handling runs synchronously on the faulting thread so this is reliable there; disk I/O completions can in principle happen on a different thread than the one that issued the read/write, so on some systems disk numbers could be marginally off. Given the numbers matched what I expected against Process Explorer's own I/O counters in testing, I didn't chase the extra payload parsing to shave that edge case off.
- **This build assumes 64-bit Windows.** Some of the kernel event payloads have pointer-sized fields whose offsets shift on 32-bit builds; nothing here reads far enough into those structs for it to matter on any current Windows install, but it's worth flagging if you ever port this to Win32.
- Estimated CPU time is a floor, not a precise figure - it only counts time between a switch-in and the next switch-out for the same thread, so a trace that starts or ends mid-slice slightly undercounts.

## Where this could go next

The filtering and struct parsing here is all hand-rolled against the classic kernel MOF layouts, which is exactly the kind of thing that's brittle across Windows versions. TDH (`tdh.h`) can decode the same classic kernel events by field name instead of hardcoded offsets, which would be the more robust way to do this - I skipped it here to keep the scope to "get raw ETW consumption working end to end" rather than "also learn a second parsing API in the same project."

The other obvious extension is tracing more than one process at once and reporting them side by side, which mostly just means keying all the per-process counters in `TraceContext` by PID instead of assuming a single target - the thread-to-process map already has to track every thread on the system to work at all, so most of the plumbing is already there.
