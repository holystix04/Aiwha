// the vita's log file, ux0:data/deltasquad/log.txt; the previous boot's log is kept as log_prev.txt.
#pragma once

// one line, with the seconds since boot in front; also sent to the kernel tty
void VitaLog(const char* Format, ...) __attribute__((format(printf, 1, 2)));
// a line from the engine's log, with its event name
extern "C" void VitaLogLine(const char* Prefix, const char* Text);
// counts a frame the game thread finished and where its time went; the first one is logged with its time
// BeforeUs: frame start to first draw (game logic); SceneUs: first draw to the frame's end; WaitUs: waiting for the
// render thread to take it
void VitaLogFrame(unsigned long long BeforeUs, unsigned long long SceneUs, unsigned long long WaitUs, unsigned Draws);
// the render thread: time replaying a batch of calls, and time in present (waiting on the gpu and display)
void VitaLogRender(unsigned long long BusyUs);
void VitaLogSwap(unsigned long long Us);
// a shader program built, for the heartbeat's count
void VitaLogCompile(unsigned long long Us);
// a frame the display flipped to (from vitaGL's display queue callback)
void VitaLogDisplayed();
// a draw that passed 32 bit indices to vitaGL
void VitaLogWideIndexDraw();
// a render target switch, which on the vita ends a gpu scene; window says the switch was back to the screen
void VitaLogTargetSwitch(bool window);
// target scenes the render thread moved ahead of their frame
void VitaLogMovedScenes(unsigned count);
// frames presented by the game and frames flipped to by the display so far
void VitaLogFrameCounts(unsigned& Presented, unsigned& Displayed);
// a status line: frames and rate since the last one, heap in use, seconds since the last other log line
void VitaLogHeartbeat();
// waits until the writer has put every queued line on the card
void VitaLogFlush();
// a shown frame's end: time waiting for the render thread to take the batch, then for the display to show the last
void VitaLogWaitSplit(unsigned long long SubmitUs, unsigned long long DisplayUs);
// names the calling thread for the heartbeat's per thread cpu time line
extern "C" void VitaRegisterThread(const char* Name);
// (VitaApp.cpp) pins the calling helper thread to cores 0 and 1 and names it
extern "C" void VitaPinWorker(const char* Name);
