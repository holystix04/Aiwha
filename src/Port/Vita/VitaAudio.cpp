// the vita's sound output: a bgm port, which takes the mixer's 44.1 khz, fed by its own thread
#include "PortAudio.h"
#include "VitaLog.h"
#include <atomic>
#include <psp2/audioout.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

namespace {

constexpr int Grain = 512; // frames per output, about 12 ms

SceUID GThread = -1;
int GPort = -1;
port::AudioRender GRender = nullptr;
void* GUser = nullptr;
std::atomic<bool> GRunning{ false };

int AudioThread(SceSize, void*)
{
    static float Mixed[Grain * 2];
    static short Out[2][Grain * 2];
    int Buffer = 0;
    VitaRegisterThread("audio out");
    while (GRunning.load())
    {
        GRender(Mixed, Grain, GUser);
        for (int i = 0; i < Grain * 2; i++)
            Out[Buffer][i] = static_cast<short>(Mixed[i] * 32767.f);
        // blocks until the port can take more, which paces the thread
        sceAudioOutOutput(GPort, Out[Buffer]);
        Buffer ^= 1;
    }
    sceAudioOutOutput(GPort, nullptr);
    return 0;
}

}

bool port::StartAudio(int sampleRate, AudioRender render, void* user)
{
    GPort = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, Grain, sampleRate, SCE_AUDIO_OUT_MODE_STEREO);
    if (GPort < 0)
    {
        VitaLog("ERROR: VitaAudio: sceAudioOutOpenPort failed (0x%08x)", GPort);
        return false;
    }
    int Volume[2] = { SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB };
    sceAudioOutSetVolume(GPort, static_cast<SceAudioOutChannelFlag>(SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH), Volume);
    GRender = render;
    GUser = user;
    GRunning.store(true);
    // above the game thread, so the mixer is not starved by a busy frame, and off its core
    // core 0 only: on core 1 the mixer (higher priority) took the render thread's time and the game thread waited for it
    GThread = sceKernelCreateThread("audio", AudioThread, 0x10000100 - 10, 64 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_0, nullptr);
    if (GThread < 0 || sceKernelStartThread(GThread, 0, nullptr) < 0)
    {
        VitaLog("ERROR: VitaAudio: audio thread failed (0x%08x)", GThread);
        GRunning.store(false);
        sceAudioOutReleasePort(GPort);
        GPort = -1;
        return false;
    }
    VitaLog("VitaAudio: output open at %d Hz", sampleRate);
    return true;
}

void port::StopAudio()
{
    if (GPort < 0)
        return;
    GRunning.store(false);
    if (GThread >= 0)
    {
        sceKernelWaitThreadEnd(GThread, nullptr, nullptr);
        sceKernelDeleteThread(GThread);
    }
    GThread = -1;
    sceAudioOutReleasePort(GPort);
    GPort = -1;
}
