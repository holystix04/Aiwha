// port: a dev aid that notices a game thread which stops finishing frames. AIWHA_WATCHDOG=<seconds> starts a thread
// that, when no frame has ended for that long (four times as long, and at least two minutes, while a map loads),
// writes the game thread's stack to stderr once, as offsets into the program for addr2line. AIWHA_WATCHDOG_ABORT=1
// then aborts, so a core is left for a debugger. Off by default; quiet while a debugger is attached. Linux only.
#pragma once

// from the game thread, as the main loop starts: the thread it watches
void PortWatchdogStart();
// from the game thread, at the end of each frame
void PortWatchdogFrame();
// a map load in progress: the limit is longer while one is
void PortWatchdogLoading(bool bLoading);

struct FPortWatchdogLoad
{
    FPortWatchdogLoad() { PortWatchdogLoading(true); }
    ~FPortWatchdogLoad() { PortWatchdogLoading(false); }
};
