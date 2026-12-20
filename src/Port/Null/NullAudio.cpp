// no sound output. the game runs on without a mixer, as it does on a machine with no sound card.
#include "PortAudio.h"

bool port::StartAudio(int, AudioRender, void*) { return false; }
void port::StopAudio() {}
