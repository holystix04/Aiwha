#include "I3DL2Reverb.h"
#include <algorithm>
#include <cmath>

namespace {

float MillibelsToGain(int Millibels) { return std::pow(10.f, static_cast<float>(Millibels) / 2000.f); }

// the coefficient of y += a * (x - y) whose gain at the frequency is Target, by bisection
float OnePoleFor(float Target, float Frequency, int Rate)
{
    if (Target >= 0.999f)
        return 1.f;
    const float W = 2.f * 3.14159265f * std::min(Frequency, Rate * 0.49f) / static_cast<float>(Rate);
    float Low = 0.0001f, High = 1.f;
    for (int i = 0; i < 40; i++)
    {
        const float A = 0.5f * (Low + High);
        const float B = 1.f - A;
        const float Gain = A / std::sqrt(1.f - 2.f * B * std::cos(W) + B * B);
        (Gain > Target ? High : Low) = A;
    }
    return 0.5f * (Low + High);
}

// line lengths in milliseconds, mutually prime enough to keep the echoes from lining up
const float LineMs[8] = { 29.7f, 37.1f, 41.1f, 43.7f, 53.3f, 59.9f, 67.7f, 73.1f };
const float DiffuserMs[4] = { 4.7f, 3.6f, 12.7f, 9.3f };
const float LoopDiffuserMs[8] = { 3.1f, 4.3f, 5.3f, 6.7f, 7.9f, 8.9f, 10.3f, 11.7f };
const float TapMs[6] = { 0.f, 7.1f, 11.3f, 17.9f, 23.3f, 29.1f };
const float TapGain[6] = { 1.f, 0.85f, 0.72f, 0.6f, 0.5f, 0.42f };
// the decay time whose tail level the late gain was tuned at
const float ReferenceDecay = 1.5f;

}

FI3DL2Reverb::FI3DL2Reverb(int InRate) : Rate(InRate)
{
    PreDelay.Resize(Rate / 2 + Rate / 10);
    for (int i = 0; i < Diffusers; i++)
        Diffuser[i].Resize(static_cast<int>(DiffuserMs[i] * Rate / 1000.f));
    for (int i = 0; i < Lines; i++)
        LoopDiffuser[i].Resize(static_cast<int>(LoopDiffuserMs[i] * Rate / 1000.f));
    SetParams(FI3DL2Params());
}

void FI3DL2Reverb::SetParams(const FI3DL2Params& InParams)
{
    Params = InParams;
    const float RoomGain = MillibelsToGain(Params.Room);
    ReflectionsGain = RoomGain * MillibelsToGain(Params.Reflections);
    ReverbGain = RoomGain * MillibelsToGain(Params.Reverb);
    bActive = ReflectionsGain > 0.0005f || ReverbGain > 0.0005f;
    InputLowpass = OnePoleFor(MillibelsToGain(Params.RoomHF), Params.HFReference, Rate);
    ReflectionsDelay = static_cast<int>(Params.ReflectionsDelay * Rate);
    LateDelay = static_cast<int>((Params.ReflectionsDelay + Params.ReverbDelay) * Rate);
    for (int t = 0; t < 6; t++)
        TapDelay[t] = ReflectionsDelay + static_cast<int>(TapMs[t] * Rate / 1000.f) + 1;
    // with the plain lines alone, low diffusion left a few echoes ringing at the lines' pitches (the geonosis caves'
    // presets have 1%). diffusion now only thins the echoes; the network always stays dense.
    const float Diffusion = std::clamp(Params.Diffusion, 0.f, 100.f) / 100.f;
    DiffuserCoefficient = 0.65f + 0.1f * Diffusion;
    LoopCoefficient = 0.5f + 0.1f * Diffusion;

    // lower density spreads the modes out by shortening the lines
    const float Scale = 0.6f + 0.4f * std::clamp(Params.Density, 0.f, 100.f) / 100.f;
    const float Decay = std::max(Params.DecayTime, 0.1f);
    const float DecayHF = Decay * std::clamp(Params.DecayHFRatio, 0.1f, 2.f);
    for (int i = 0; i < Lines; i++)
    {
        const int Length = std::max(1, static_cast<int>(LineMs[i] * Scale * Rate / 1000.f));
        if (static_cast<int>(Line[i].Buffer.size()) != Length)
        {
            Line[i].Resize(Length);
            LineState[i] = 0.f;
        }
        // the loop's allpass adds its length to the trip
        const float Trip = static_cast<float>(Length) + LoopDiffuser[i].N;
        LineFeedback[i] = std::pow(10.f, -3.f * Trip / (Decay * Rate));
        const float FeedbackHF = std::pow(10.f, -3.f * Trip / (DecayHF * Rate));
        LineDamping[i] = OnePoleFor(std::min(1.f, FeedbackHF / LineFeedback[i]), Params.HFReference, Rate);
        // a tail's energy grows as 1 / (1 - feedback^2); past the reference decay the input is cut by the same amount
        const float Reference = std::pow(10.f, -3.f * Trip / (ReferenceDecay * Rate));
        LineInput[i] = std::min(1.f, std::sqrt((1.f - LineFeedback[i] * LineFeedback[i]) / (1.f - Reference * Reference)));
    }
}

void FI3DL2Reverb::Process(const float* Send, float* Out, int Frames)
{
    if (!bActive)
        return;
    const float LateScale = ReverbGain * 0.3f;
    const float TapScale = ReflectionsGain * 0.4f;
    for (int f = 0; f < Frames; f++)
    {
        const float In = 0.5f * (Send[f * 2] + Send[f * 2 + 1]);
        InputState += InputLowpass * (In - InputState);
        PreDelay.Write(InputState);

        float Left = 0.f, Right = 0.f;
        for (int t = 0; t < 6; t++)
        {
            const float Tap = PreDelay.Read(TapDelay[t]) * TapGain[t];
            (t & 1 ? Right : Left) += Tap;
        }
        Left *= TapScale;
        Right *= TapScale;

        float X = PreDelay.Read(LateDelay + 1);
        for (int d = 0; d < Diffusers; d++)
        {
            const float Delayed = Diffuser[d].Oldest();
            const float Y = -DiffuserCoefficient * X + Delayed;
            Diffuser[d].Write(X + DiffuserCoefficient * Y);
            X = Y;
        }

        float Outputs[Lines];
        float Sum = 0.f;
        for (int i = 0; i < Lines; i++)
        {
            const float Delayed = Line[i].Oldest();
            LineState[i] += LineDamping[i] * (Delayed - LineState[i]);
            Outputs[i] = LineState[i] * LineFeedback[i];
            Sum += Outputs[i];
        }
        // householder mixing keeps the network lossless before the per line decay
        const float Mix = 2.f / Lines * Sum;
        for (int i = 0; i < Lines; i++)
        {
            // the input enters with alternating signs so the lines start out of step
            const float Into = Outputs[i] - Mix + (i & 2 ? -X : X) * LineInput[i];
            const float Delayed = LoopDiffuser[i].Oldest();
            const float Y = -LoopCoefficient * Into + Delayed;
            LoopDiffuser[i].Write(Into + LoopCoefficient * Y);
            Line[i].Write(Y);
            (i & 1 ? Right : Left) += Outputs[i] * LateScale;
        }
        Out[f * 2] += Left;
        Out[f * 2 + 1] += Right;
    }
}
