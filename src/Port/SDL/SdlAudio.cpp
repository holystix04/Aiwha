// sound output through sdl's default playback device. the game's mixer fills each request on sdl's audio thread.
#include "PortAudio.h"

#include <SDL3/SDL.h>

#include <vector>

namespace port {

namespace {

SDL_AudioStream* GStream;
AudioRender GRender;
void* GUser;

void SDLCALL Fill(void*, SDL_AudioStream* Stream, int Additional, int)
{
    static std::vector<float> Samples;
    const int Frames = Additional / static_cast<int>(sizeof(float) * 2);
    if (Frames <= 0)
        return;
    Samples.resize(static_cast<size_t>(Frames) * 2);
    GRender(Samples.data(), Frames, GUser);
    SDL_PutAudioStreamData(Stream, Samples.data(), Frames * static_cast<int>(sizeof(float) * 2));
}

}

bool StartAudio(int sampleRate, AudioRender render, void* user)
{
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
    {
        SDL_Log("no sound: %s", SDL_GetError());
        return false;
    }
    GRender = render;
    GUser = user;
    const SDL_AudioSpec Spec = {SDL_AUDIO_F32, 2, sampleRate};
    GStream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &Spec, Fill, nullptr);
    if (!GStream)
    {
        SDL_Log("no sound: %s", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    SDL_ResumeAudioStreamDevice(GStream);
    return true;
}

void StopAudio()
{
    if (!GStream)
        return;
    SDL_DestroyAudioStream(GStream);
    GStream = nullptr;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

}
