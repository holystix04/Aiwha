// a reverb driven by I3DL2 listener values, standing in for the xbox's DSP effect. the sound is the port's own.
#pragma once
#include <vector>

struct FI3DL2Params
{
    int Room = -10000, RoomHF = -10000;  // millibels
    float RoomRolloffFactor = 0.f;
    float DecayTime = 1.f, DecayHFRatio = 0.5f;
    int Reflections = -10000;
    float ReflectionsDelay = 0.f;
    int Reverb = -10000;
    float ReverbDelay = 0.f;
    float Diffusion = 100.f, Density = 100.f;  // percent
    float HFReference = 5000.f;
};

class FI3DL2Reverb
{
public:
    explicit FI3DL2Reverb(int InRate);
    void SetParams(const FI3DL2Params& InParams);
    // reads the stereo send and adds the wet signal to Out
    void Process(const float* Send, float* Out, int Frames);

private:
    // a ring of samples. the vita's cpu has no integer divide, so the ring wraps by comparison: a modulo per read and
    // write was a library call each, over thirty per sample
    struct FDelay
    {
        std::vector<float> Buffer;
        int Pos = 0;
        int N = 1;
        void Resize(int Length)
        {
            N = Length > 0 ? Length : 1;
            Buffer.assign(N, 0.f);
            Pos = 0;
        }
        float Read(int Back) const
        {
            int I = Pos - Back;
            if (I < 0)
            {
                I += N;
                if (I < 0)
                    I = (I % N + N) % N;
            }
            return Buffer[I];
        }
        // the sample written the whole length ago, as Read(N)
        float Oldest() const { return Buffer[Pos]; }
        void Write(float V)
        {
            Buffer[Pos] = V;
            if (++Pos == N)
                Pos = 0;
        }
    };

    static constexpr int Lines = 8;
    static constexpr int Diffusers = 4;
    int Rate;
    bool bActive = false;
    FI3DL2Params Params;
    float InputLowpass = 0.f, InputState = 0.f;
    float ReflectionsGain = 0.f, ReverbGain = 0.f;
    int ReflectionsDelay = 0, LateDelay = 0;
    int TapDelay[6] = {};
    FDelay PreDelay;
    FDelay Diffuser[Diffusers];
    float DiffuserCoefficient = 0.f;
    FDelay Line[Lines];
    // an allpass inside each line's loop, so the echoes multiply on every pass instead of repeating
    FDelay LoopDiffuser[Lines];
    float LoopCoefficient = 0.f;
    float LineFeedback[Lines] = {};
    float LineDamping[Lines] = {};
    // what the input enters each line with: long decays are scaled down so the tail's energy stays near a 1.5 s room's
    float LineInput[Lines] = {};
    float LineState[Lines] = {};
};
