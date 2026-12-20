// where a playing movie's sound goes: straight to the output, past the game's voices. the audio device in use sets
// GPortMovieSound while it runs; without one a movie plays silent.
#pragma once

struct FPortMovieSound
{
    virtual ~FPortMovieSound() = default;
    // stereo floats at 44.1 khz, after what is already queued
    virtual void Queue(const float* Stereo, int Frames) = 0;
    // the frames queued and not played yet
    virtual int Queued() = 0;
    virtual void Clear() = 0;
};

extern FPortMovieSound* GPortMovieSound;
