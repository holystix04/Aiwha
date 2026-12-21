#pragma once

#include "Core.h"

class USound;

// pc: a sound's wave data, which works out the sound's length when it loads and, with the audio
// subsystem's low quality option, halves its rate or turns 16 bit samples into 8 bit. the xbox
// keeps a plain lazy array.
class FSoundData : public TLazyArray<BYTE>
{
public:
    // pc 0x10387500
    explicit FSoundData(USound* InOwner = nullptr) : Owner(InOwner) {}

    // pc 0x103d8880
    void Load() override;
    // pc 0x103d7c20
    void CheckForDownSample();
    // pc 0x103d7e20. the wave's length in seconds, 0 for anything not a riff wave.
    FLOAT GetPeriod();

    USound* Owner;
};

// pc: one sample loop of a wave's smpl chunk
struct FSampleLoop
{
    DWORD dwIdentifier;
    DWORD dwType;
    DWORD dwStart;
    DWORD dwEnd;
    DWORD dwFraction;
    DWORD dwPlayCount;
};

// pc: pointers into a riff wave's header fields and sample data, so they can be changed in place
struct FWaveModInfo
{
    DWORD* pSamplesPerSec = nullptr;   // 0x00
    DWORD* pAvgBytesPerSec = nullptr;  // 0x04
    _WORD* pBlockAlign = nullptr;      // 0x08
    _WORD* pBitsPerSample = nullptr;   // 0x0c
    _WORD* pChannels = nullptr;        // 0x10
    BYTE* pFormat = nullptr;           // 0x14, the fmt chunk's body
    DWORD OldBitsPerSample = 0;        // 0x18
    DWORD* pWaveDataSize = nullptr;    // 0x1c
    DWORD* pMasterSize = nullptr;      // 0x20
    BYTE* SampleDataStart = nullptr;   // 0x24
    BYTE* SampleDataEnd = nullptr;     // 0x28
    DWORD SampleDataSize = 0;          // 0x2c
    BYTE* WaveDataEnd = nullptr;       // 0x30
    INT SampleLoopsNum = 0;            // 0x34
    FSampleLoop* pSampleLoop = nullptr; // 0x38
    DWORD NewDataSize = 0;             // 0x3c
    UBOOL NoiseGate = 0;               // 0x40

    // pc 0x103d2240
    UBOOL ReadWaveInfo(TArray<BYTE>& WavData);
    // pc 0x103d70e0. shrinks the data chunk to NewDataSize and fixes the header and loop points.
    UBOOL UpdateWaveData(TArray<BYTE>& WavData);
    // pc 0x103d0a30
    void HalveReduce16to8();
    // pc 0x103d0ab0
    void Reduce16to8();
    // pc 0x103d0b20
    void HalveData();
};
