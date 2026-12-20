// the xbox's adpcm: per channel a four byte header, then eight dwords of nibbles interleaved by channel.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace xboxadpcm {

constexpr int SamplesPerBlock = 64;
constexpr int BytesPerBlock = 36; // per channel

// Out holds SamplesPerBlock samples for each channel, one channel after the other.
// the last nibble's sample is the next block's header, so a block gives 64 samples.
inline void DecodeBlock(const uint8_t* Data, int Channels, int16_t* Out)
{
    static const int StepTable[89] =
    {
        7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
        157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411,
        1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493,
        10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
    };
    static const int IndexTable[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
    for (int C = 0; C < Channels; C++)
    {
        const uint8_t* Header = Data + C * 4;
        int16_t First;
        memcpy(&First, Header, 2);
        int Sample = First;
        int Index = std::min<int>(Header[2], 88);
        int Written = 0;
        Out[C * SamplesPerBlock] = First;
        for (int Word = 0; Word < 8; Word++)
        {
            uint32_t Bits;
            memcpy(&Bits, Data + Channels * 4 + Word * Channels * 4 + C * 4, 4);
            for (int N = 0; N < 8 && Written < SamplesPerBlock - 1; N++, Bits >>= 4)
            {
                const int Nibble = Bits & 15;
                const int Step = StepTable[Index];
                int Delta = Step >> 3;
                if (Nibble & 4) Delta += Step;
                if (Nibble & 2) Delta += Step >> 1;
                if (Nibble & 1) Delta += Step >> 2;
                Sample = std::clamp(Nibble & 8 ? Sample - Delta : Sample + Delta, -32768, 32767);
                Index = std::clamp(Index + IndexTable[Nibble & 7], 0, 88);
                Out[C * SamplesPerBlock + ++Written] = static_cast<int16_t>(Sample);
            }
        }
    }
}

}
