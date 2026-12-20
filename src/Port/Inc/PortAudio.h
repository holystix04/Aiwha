// the sound output the game's mixer feeds. every port implements this.
#pragma once

namespace port {

// fills frames of interleaved stereo float. called on the host's audio thread.
using AudioRender = void (*)(float* samples, int frames, void* user);

bool StartAudio(int sampleRate, AudioRender render, void* user);
void StopAudio();

}
