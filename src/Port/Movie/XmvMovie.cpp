#include "XmvMovie.h"
#include "XboxAdpcm.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <new>
#ifdef __vita__
#include <psp2/io/fcntl.h>
#else
#include <sys/mman.h>
#endif
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace
{

#include "XmvTables.inc"

const uint8_t* TableAt(uint32_t Address) { return XmvTableData + (Address - XmvTableBase); }

uint32_t ReadU32(const uint8_t* Data) { uint32_t V; memcpy(&V, Data, 4); return V; }

// the tables the decoder picks from, by their xbox addresses
enum : uint32_t
{
    IntraCbpTable = 0x2db5b8,
    DcLumaTable0 = 0x2db720,
    DcChromaTable0 = 0x2dbdb8,
    DcLumaTable1 = 0x2dc300,
    DcChromaTable1 = 0x2dce98,
    ScanHorizontal = 0x2db4b0,
    ScanVertical = 0x2db470,
    ScanIntra = 0x2db4f0,
    ScanInter = 0x2db530,
    Scan8x4 = 0x2db570,
    Scan4x8 = 0x2db594,
    RlInterDescriptors = 0x2e3220,
    RlIntraDescriptors = 0x2e3290,
    InterCbpTable0 = 0x2e0408,
    InterCbpTable1 = 0x2dfed0,
    InterCbpTable2 = 0x2df5f8,
    MvTable0 = 0x2dd728,
    MvX0 = 0x2e2980,
    MvY0 = 0x2e2dd0,
    MvTable1 = 0x2de5f8,
    MvX1 = 0x2e20e0,
    MvY1 = 0x2e2530,
};

const int DcEscape = 119;
const int MvEscape = 1099;

// the stream is little endian dwords read from the top bit
struct FBitReader
{
    const uint8_t* Data = nullptr;
    size_t Size = 0;
    uint64_t Position = 0;

    uint32_t Peek(int Count) const
    {
        // two whole dwords hold any run of up to 32 bits; bits past the data read as zero, so the end goes bit by bit
        const size_t First = (Position >> 5) * 4;
        if (Count > 0 && First + 8 <= Size)
        {
            const uint64_t Window = (static_cast<uint64_t>(ReadU32(Data + First)) << 32) | ReadU32(Data + First + 4);
            return static_cast<uint32_t>((Window << (Position & 31)) >> (64 - Count));
        }
        uint32_t Value = 0;
        uint64_t P = Position;
        for (int i = 0; i < Count; i++, P++)
        {
            const size_t Word = (P >> 5) * 4;
            uint32_t Bit = 0;
            if (Word + 4 <= Size)
                Bit = (ReadU32(Data + Word) >> (31 - (P & 31))) & 1;
            Value = (Value << 1) | Bit;
        }
        return Value;
    }
    void Skip(int Count) { Position += Count; }
    uint32_t Read(int Count)
    {
        const uint32_t Value = Peek(Count);
        Skip(Count);
        return Value;
    }
    uint32_t Bit() { return Read(1); }
    // zero is one bit, the others two
    int Read012()
    {
        if (!Bit())
            return 0;
        return Bit() + 1;
    }
    // a table starts with its root width. an entry is value and length; length zero links to a subtable.
    int Vlc(const uint8_t* TableBytes)
    {
        const uint16_t* Table = reinterpret_cast<const uint16_t*>(TableBytes);
        for (;;)
        {
            const int Root = Table[0] & 15;
            Table += Peek(Root) + 1;
            int Entry = static_cast<int16_t>(*Table);
            const int Length = Entry & 15;
            Entry >>= 4;
            if (Length)
            {
                Skip(Length);
                return Entry;
            }
            Table += Entry;
            Skip(static_cast<int16_t>(*Table) >> 4);
        }
    }
};

struct FRlTable
{
    const uint8_t* Huffman;
    int Count;
    int LastStart;
    const uint8_t* Runs;
    const uint8_t* MaxRun[2];
    const uint8_t* Levels;
    const uint8_t* MaxLevel[2];
};

FRlTable GetRlTable(uint32_t Base, int Index)
{
    const uint8_t* D = TableAt(Base + Index * 36);
    FRlTable T;
    T.Huffman = TableAt(ReadU32(D));
    T.Count = ReadU32(D + 4);
    T.LastStart = ReadU32(D + 8);
    T.Runs = TableAt(ReadU32(D + 12));
    T.MaxRun[0] = TableAt(ReadU32(D + 16));
    T.MaxRun[1] = TableAt(ReadU32(D + 20));
    T.Levels = TableAt(ReadU32(D + 24));
    T.MaxLevel[0] = TableAt(ReadU32(D + 28));
    T.MaxLevel[1] = TableAt(ReadU32(D + 32));
    return T;
}

int ClampByte(int V) { return std::clamp(V, 0, 255); }

// the 8x8 transform the game uses, 11 bit basis
const int W1 = 2841, W2 = 2676, W3 = 2408, W5 = 1609, W6 = 1108, W7 = 565;

int Median3(int A, int B, int C)
{
    return std::max(std::min(A, B), std::min(std::max(A, B), C));
}

void Inverse4(const int* X, int Step, int* Out, int OutStep, int Round, int Shift)
{
    const int X0 = X[0], X1 = X[Step], X2 = X[Step * 2], X3 = X[Step * 3];
    const int A = 1448 * (X0 + X2), B = 1448 * (X0 - X2);
    const int C = 1892 * X1 + 784 * X3, D = 784 * X1 - 1892 * X3;
    Out[0] = (A + C + Round) >> Shift;
    Out[OutStep] = (B + D + Round) >> Shift;
    Out[OutStep * 2] = (B - D + Round) >> Shift;
    Out[OutStep * 3] = (A - C + Round) >> Shift;
}

void Row8(int* B)
{
    // a row with only its first coefficient comes out flat, the same value the full transform gives
    if (!(B[1] | B[2] | B[3] | B[4] | B[5] | B[6] | B[7]))
    {
        const int V = (B[0] * 2048 + 128) >> 8;
        for (int i = 0; i < 8; i++)
            B[i] = V;
        return;
    }
    int X1 = B[4] * 2048, X2 = B[6], X3 = B[2], X4 = B[1], X5 = B[7], X6 = B[5], X7 = B[3];
    int X0 = B[0] * 2048 + 128;
    int X8 = W7 * (X4 + X5);
    X4 = X8 + (W1 - W7) * X4;
    X5 = X8 - (W1 + W7) * X5;
    X8 = W3 * (X6 + X7);
    X6 = X8 - (W3 - W5) * X6;
    X7 = X8 - (W3 + W5) * X7;
    X8 = X0 + X1;
    X0 -= X1;
    X1 = W6 * (X3 + X2);
    X2 = X1 - (W2 + W6) * X2;
    X3 = X1 + (W2 - W6) * X3;
    X1 = X4 + X6;
    X4 -= X6;
    X6 = X5 + X7;
    X5 -= X7;
    X7 = X8 + X3;
    X8 -= X3;
    X3 = X0 + X2;
    X0 -= X2;
    X2 = (181 * (X4 + X5) + 128) >> 8;
    X4 = (181 * (X4 - X5) + 128) >> 8;
    B[0] = (X7 + X1) >> 8;
    B[1] = (X3 + X2) >> 8;
    B[2] = (X0 + X4) >> 8;
    B[3] = (X8 + X6) >> 8;
    B[4] = (X8 - X6) >> 8;
    B[5] = (X0 - X4) >> 8;
    B[6] = (X3 - X2) >> 8;
    B[7] = (X7 - X1) >> 8;
}

void Column8(int* B)
{
    if (!(B[8] | B[16] | B[24] | B[32] | B[40] | B[48] | B[56]))
    {
        const int V = (B[0] * 256 + 8192) >> 14;
        for (int i = 0; i < 8; i++)
            B[i * 8] = V;
        return;
    }
    int X1 = B[8 * 4] * 256, X2 = B[8 * 6], X3 = B[8 * 2], X4 = B[8 * 1], X5 = B[8 * 7], X6 = B[8 * 5], X7 = B[8 * 3];
    int X0 = B[0] * 256 + 8192;
    int X8 = W7 * (X4 + X5) + 4;
    X4 = (X8 + (W1 - W7) * X4) >> 3;
    X5 = (X8 - (W1 + W7) * X5) >> 3;
    X8 = W3 * (X6 + X7) + 4;
    X6 = (X8 - (W3 - W5) * X6) >> 3;
    X7 = (X8 - (W3 + W5) * X7) >> 3;
    X8 = X0 + X1;
    X0 -= X1;
    X1 = W6 * (X3 + X2) + 4;
    X2 = (X1 - (W2 + W6) * X2) >> 3;
    X3 = (X1 + (W2 - W6) * X3) >> 3;
    X1 = X4 + X6;
    X4 -= X6;
    X6 = X5 + X7;
    X5 -= X7;
    X7 = X8 + X3;
    X8 -= X3;
    X3 = X0 + X2;
    X0 -= X2;
    X2 = (181 * (X4 + X5) + 128) >> 8;
    X4 = (181 * (X4 - X5) + 128) >> 8;
    B[0] = (X7 + X1) >> 14;
    B[8 * 1] = (X3 + X2) >> 14;
    B[8 * 2] = (X0 + X4) >> 14;
    B[8 * 3] = (X8 + X6) >> 14;
    B[8 * 4] = (X8 - X6) >> 14;
    B[8 * 5] = (X0 - X4) >> 14;
    B[8 * 6] = (X3 - X2) >> 14;
    B[8 * 7] = (X7 - X1) >> 14;
}

void InverseDct(int* Block)
{
    for (int i = 0; i < 8; i++)
        Row8(Block + i * 8);
    for (int i = 0; i < 8; i++)
        Column8(Block + i);
}

// the two halves of an abt block. Half picks the lower or right part.
void Inverse8x4(const int* In, int* Out, int Half)
{
    int* Rows = Out + Half * 32;
    for (int R = 0; R < 4; R++)
    {
        memcpy(Rows + R * 8, In + R * 8, 8 * sizeof(int));
        Row8(Rows + R * 8);
    }
    for (int C = 0; C < 8; C++)
    {
        int Column[4] = { Rows[C], Rows[8 + C], Rows[16 + C], Rows[24 + C] };
        int Result[4];
        Inverse4(Column, 1, Result, 1, 32768, 16);
        for (int R = 0; R < 4; R++)
            Rows[R * 8 + C] = Result[R];
    }
}

void Inverse4x8(const int* In, int* Out, int Half)
{
    int* Left = Out + Half * 4;
    for (int R = 0; R < 8; R++)
    {
        int Result[4];
        Inverse4(In + R * 4, 1, Result, 1, 64, 7);
        for (int C = 0; C < 4; C++)
            Left[R * 8 + C] = Result[C];
    }
    for (int C = 0; C < 4; C++)
        Column8(Left + C);
}

}

struct FXmvMovie::FImpl
{
    const uint8_t* File = nullptr;
    size_t FileSize = 0;
    int Width = 0;
    int Height = 0;
    int AudioTracks = 0;
    size_t PacketStart = 0;
    size_t PacketSize = 0;
    size_t PacketOffset = 0;
    size_t NextPacketSize = 0;
    size_t FrameOffset = 0;
    int FramesLeft = 0;
    uint32_t Extra = 0;
    uint32_t ClockMs = 0;
    size_t AudioStart = 0;
    size_t AudioSize = 0;
    size_t AudioHeader = 0;
    bool bAudioDone = false;

    int MbWidth = 0;
    int MbHeight = 0;
    std::vector<uint8_t> Planes[3];
    std::vector<uint8_t> References[3];
    int Strides[3] = {};

    std::vector<int> TopLuma, TopChromaU, TopChromaV;
    std::vector<uint8_t> CodedFlags;

    FBitReader Bits;
    int EscRunLength = 0;
    int EscLevelLength = 0;
    int Rounding = 0;

    bool ReadPacketHeader()
    {
        if (PacketOffset + 12 > FileSize)
            return false;
        size_t P = PacketOffset;
        NextPacketSize = ReadU32(File + P);
        const uint32_t Video = ReadU32(File + P + 4);
        P += 12 + AudioTracks * 4;
        FramesLeft = (Video >> 23) & 0xff;
        if (Video & 0x80000000u)
        {
            Extra = ReadU32(File + P);
            P += 4;
        }
        FrameOffset = P;
        return true;
    }

    void Rewind()
    {
        PacketStart = 0;
        PacketSize = ReadU32(File + 4);
        PacketOffset = 0x24 + AudioTracks * 12;
        ReadPacketHeader();
        ClockMs = 0;
        AudioStart = 0;
        AudioSize = PacketSize;
        AudioHeader = PacketOffset;
        bAudioDone = AudioTracks == 0;
    }

    // the video size counts the audio size words, so the audio follows at header + 12 + video size
    bool ReadAudioPacket(std::vector<float>& Out)
    {
        if (bAudioDone || AudioHeader + 12 + AudioTracks * 4 > FileSize)
            return false;
        const size_t NextSize = ReadU32(File + AudioHeader);
        const size_t VideoSize = ReadU32(File + AudioHeader + 4) & 0x7fffff;
        const uint8_t* Track = File + AudioHeader + 12 + VideoSize;
        size_t Longest = 0;
        for (int T = 0; T < AudioTracks; T++)
            Longest = std::max<size_t>(Longest, (ReadU32(File + AudioHeader + 12 + T * 4) & 0x7fffff) / 72);
        const size_t Base = Out.size();
        Out.resize(Base + Longest * xboxadpcm::SamplesPerBlock * 2, 0.f);
        for (int T = 0; T < AudioTracks; T++)
        {
            const size_t Size = ReadU32(File + AudioHeader + 12 + T * 4) & 0x7fffff;
            if (Track + Size > File + FileSize)
                break;
            for (size_t B = 0; B < Size / 72; B++)
            {
                int16_t Samples[xboxadpcm::SamplesPerBlock * 2];
                xboxadpcm::DecodeBlock(Track + B * 72, 2, Samples);
                float* Dest = Out.data() + Base + B * xboxadpcm::SamplesPerBlock * 2;
                for (int I = 0; I < xboxadpcm::SamplesPerBlock; I++)
                {
                    Dest[I * 2] += Samples[I] / 32768.f;
                    Dest[I * 2 + 1] += Samples[xboxadpcm::SamplesPerBlock + I] / 32768.f;
                }
            }
            Track += Size;
        }
        if (NextSize == 0)
        {
            bAudioDone = true;
            return true;
        }
        AudioStart += AudioSize;
        AudioSize = NextSize;
        AudioHeader = AudioStart;
        return true;
    }

    // a packet's header gives the size of the packet after it
    bool Advance()
    {
        while (FramesLeft == 0)
        {
            if (NextPacketSize == 0)
                return false;
            PacketStart += PacketSize;
            PacketSize = NextPacketSize;
            PacketOffset = PacketStart;
            if (!ReadPacketHeader())
                return false;
        }
        return true;
    }

    // one run and level. escape 1 adds to the level, escape 2 to the run, escape 3 spells both out.
    void ReadRunLevel(const FRlTable& Rl, int Quant, int& Run, int& Value, bool& bLast)
    {
        bool bNegative;
        const int Symbol = Bits.Vlc(Rl.Huffman);
        if (Symbol != Rl.Count)
        {
            Run = Rl.Runs[Symbol];
            Value = static_cast<int8_t>(Rl.Levels[Symbol]);
            bLast = Symbol >= Rl.LastStart;
            bNegative = Bits.Bit() != 0;
        }
        else if (Bits.Bit())
        {
            const int S = Bits.Vlc(Rl.Huffman);
            Run = Rl.Runs[S];
            bLast = S >= Rl.LastStart;
            Value = static_cast<int8_t>(Rl.Levels[S]) + Rl.MaxLevel[bLast][Run];
            bNegative = Bits.Bit() != 0;
        }
        else if (Bits.Bit())
        {
            const int S = Bits.Vlc(Rl.Huffman);
            Run = Rl.Runs[S];
            bLast = S >= Rl.LastStart;
            Value = static_cast<int8_t>(Rl.Levels[S]);
            Run += Rl.MaxRun[bLast][Value] + 1;
            bNegative = Bits.Bit() != 0;
        }
        else
        {
            bLast = Bits.Bit() != 0;
            if (!EscRunLength)
            {
                if (Quant >= 8)
                {
                    int Count = 0;
                    uint32_t Marker = 0;
                    while (!Marker && Count < 6)
                    {
                        Marker = Bits.Bit();
                        Count++;
                    }
                    EscLevelLength = Marker ? Count + 1 : 8;
                }
                else
                {
                    EscLevelLength = Bits.Read(3);
                    if (!EscLevelLength)
                        EscLevelLength = 8 + Bits.Bit();
                }
                EscRunLength = Bits.Read(2) + 3;
            }
            Run = Bits.Read(EscRunLength);
            bNegative = Bits.Bit() != 0;
            Value = Bits.Read(EscLevelLength);
        }
        if (bNegative)
            Value = -Value;
    }

    void DecodeIntraBlock(uint8_t* Dst, int Stride, int DcScale, int Quant, bool bCoded, bool bAcPred, int TopLeft, int* ArrayA, int* ArrayB,
        const uint8_t* DcTable, const FRlTable& Rl)
    {
        int Block[64];
        memset(Block, 0, sizeof(Block));
        const int A = ArrayA[0], B = ArrayB[0];
        int Prediction;
        bool bFromB;
        if (std::abs(TopLeft - A) <= std::abs(TopLeft - B))
        {
            Prediction = B;
            bFromB = true;
        }
        else
        {
            Prediction = A;
            bFromB = false;
        }

        int Level = Bits.Vlc(DcTable);
        if (Level == DcEscape)
            Level = Bits.Read(8);
        if (Level && Bits.Bit())
            Level = -Level;

        const uint8_t* Scan;
        if (bAcPred)
        {
            if (bFromB)
            {
                memset(ArrayA, 0, 8 * sizeof(int));
                Scan = TableAt(ScanHorizontal);
            }
            else
            {
                memset(ArrayB, 0, 8 * sizeof(int));
                Scan = TableAt(ScanVertical);
            }
        }
        else
        {
            memset(ArrayA, 0, 8 * sizeof(int));
            memset(ArrayB, 0, 8 * sizeof(int));
            Scan = TableAt(ScanIntra);
        }
        const int Dc = Level + Prediction;
        ArrayA[0] = Dc;
        ArrayB[0] = Dc;
        Block[0] = Dc * DcScale;

        const int Mul = Quant * 2;
        const int Add = (Quant & 1) ? Quant : Quant - 1;
        if (bCoded)
        {
            int Index = 1;
            bool bLast = false;
            while (!bLast)
            {
                int Run;
                int Value;
                ReadRunLevel(Rl, Quant, Run, Value, bLast);
                Index += Run;
                if (Index > 63)
                    Index = 63;
                const int Position = Scan[Index];
                const int Row = Position >> 3;
                if (Row == 0)
                    ArrayB[Position] += Value;
                else if ((Position & 7) == 0)
                    ArrayA[Row] += Value;
                else
                    Block[Position] = Value > 0 ? Value * Mul + Add : Value * Mul - Add;
                Index++;
            }
        }
        for (int i = 1; i < 8; i++)
        {
            const int Va = ArrayB[i];
            Block[i] = Va == 0 ? 0 : (Va > 0 ? Va * Mul + Add : Va * Mul - Add);
            const int Vb = ArrayA[i];
            Block[i * 8] = Vb == 0 ? 0 : (Vb > 0 ? Vb * Mul + Add : Vb * Mul - Add);
        }
        // the game keeps coefficients with rows and columns swapped
        for (int y = 0; y < 8; y++)
            for (int x = y + 1; x < 8; x++)
                std::swap(Block[y * 8 + x], Block[x * 8 + y]);
        InverseDct(Block);
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                Dst[y * Stride + x] = static_cast<uint8_t>(ClampByte(Block[y * 8 + x]));
    }

    struct FIntraContext
    {
        int LeftLuma[16];
        int LeftU[8];
        int LeftV[8];
        int TopLeft[2];
        int TopLeftU;
        int TopLeftV;
    };

    void ResetLeft(FIntraContext& C, int DcInit)
    {
        memset(&C, 0, sizeof(C));
        C.LeftLuma[0] = DcInit;
        C.LeftLuma[8] = DcInit;
        C.LeftU[0] = DcInit;
        C.LeftV[0] = DcInit;
        C.TopLeft[0] = DcInit;
        C.TopLeftU = DcInit;
        C.TopLeftV = DcInit;
    }

    void DecodeIntraMacroblock(FIntraContext& C, int X, int Row, int F, bool bAcPred, int Scale, int Quant, const uint8_t* DcLuma, const uint8_t* DcChroma,
        const FRlTable& RlLuma, const FRlTable& RlChroma)
    {
        int* A = &TopLuma[X * 16];
        const int Kept = A[8];
        C.TopLeft[1] = C.LeftLuma[0];
        for (int I = 0; I < 4; I++)
        {
            const int K = I & 1, H = I >> 1;
            int* ArrayA = A + K * 8;
            int* ArrayB = C.LeftLuma + H * 8;
            const int KeepA = ArrayA[0];
            DecodeIntraBlock(Planes[0].data() + (X * 16 + K * 8) + (Row * 16 + H * 8) * Strides[0], Strides[0], Scale, Quant, ((F >> (5 - I)) & 1) != 0,
                bAcPred, C.TopLeft[H], ArrayA, ArrayB, DcLuma, RlLuma);
            C.TopLeft[H] = KeepA;
        }
        C.TopLeft[0] = Kept;

        const int KeepU = TopChromaU[X * 8];
        DecodeIntraBlock(Planes[1].data() + X * 8 + Row * 8 * Strides[1], Strides[1], Scale, Quant, ((F >> 1) & 1) != 0, bAcPred, C.TopLeftU, &TopChromaU[X * 8], C.LeftU, DcChroma, RlChroma);
        C.TopLeftU = KeepU;
        const int KeepV = TopChromaV[X * 8];
        DecodeIntraBlock(Planes[2].data() + X * 8 + Row * 8 * Strides[2], Strides[2], Scale, Quant, (F & 1) != 0, bAcPred, C.TopLeftV, &TopChromaV[X * 8], C.LeftV, DcChroma, RlChroma);
        C.TopLeftV = KeepV;
    }

    void ResetTop(int DcInit)
    {
        TopLuma.assign(MbWidth * 16, 0);
        TopChromaU.assign(MbWidth * 8, 0);
        TopChromaV.assign(MbWidth * 8, 0);
        for (int X = 0; X < MbWidth; X++)
        {
            TopLuma[X * 16] = DcInit;
            TopLuma[X * 16 + 8] = DcInit;
            TopChromaU[X * 8] = DcInit;
            TopChromaV[X * 8] = DcInit;
        }
    }

    void DecodeIntraFrame(int Quant)
    {
        const bool bPerMbRl = (Extra >> 5) & 1;
        const bool bMbRl = bPerMbRl && Bits.Bit();
        FRlTable RlChroma = {}, RlLuma = {};
        if (!bMbRl)
        {
            RlChroma = GetRlTable(RlInterDescriptors, Bits.Read012());
            RlLuma = GetRlTable(RlIntraDescriptors, Bits.Read012());
        }
        const bool bDc1 = Bits.Bit() != 0;
        const uint8_t* DcLuma = TableAt(bDc1 ? DcLumaTable1 : DcLumaTable0);
        const uint8_t* DcChroma = TableAt(bDc1 ? DcChromaTable1 : DcChromaTable0);

        EscRunLength = 0;
        EscLevelLength = 0;
        const int Scale = Quant <= 4 ? 8 : (Quant >> 1) + 6;
        const int DcInit = (1024 + Scale / 2) / Scale;

        ResetTop(DcInit);
        CodedFlags.assign(MbWidth, 0);

        for (int Row = 0; Row < MbHeight; Row++)
        {
            FIntraContext C;
            ResetLeft(C, DcInit);
            uint8_t LeftFlags = 0;
            uint8_t Saved = 0;
            for (int X = 0; X < MbWidth; X++)
            {
                uint8_t Top = CodedFlags[X];
                const int Code = Bits.Vlc(TableAt(IntraCbpTable));
                const int TopB3 = (Saved >> 2) & 1, TopB2 = (Top >> 3) & 1;
                uint8_t F = Top;
                const int Bit5 = (Code >> 5) & 1;
                const int P0 = TopB3 == TopB2 ? (LeftFlags >> 4) & 1 : TopB2;
                F = static_cast<uint8_t>((F & ~32) | ((P0 ^ Bit5) << 5));
                const int T1 = (Top >> 2) & 1;
                const int P1 = TopB2 == T1 ? (F >> 5) & 1 : T1;
                F = static_cast<uint8_t>((F & ~16) | ((P1 ^ ((Code >> 4) & 1)) << 4));
                const int L2 = (LeftFlags >> 4) & 1, Cur0 = (F >> 5) & 1;
                const int P2 = L2 == Cur0 ? (LeftFlags >> 2) & 1 : Cur0;
                F = static_cast<uint8_t>((F & ~8) | ((P2 ^ ((Code >> 3) & 1)) << 3));
                const int C1 = (F >> 4) & 1, C0 = (F >> 5) & 1;
                const int P3 = C0 == C1 ? (F >> 3) & 1 : C1;
                F = static_cast<uint8_t>((F & ~4) | ((P3 ^ ((Code >> 2) & 1)) << 2));
                F = static_cast<uint8_t>((F & ~3) | (Code & 3));
                CodedFlags[X] = F;
                LeftFlags = F;
                Saved = Top;

                const bool bAcPred = Bits.Bit() != 0;
                if (bMbRl && F)
                {
                    const int Index = Bits.Read012();
                    RlChroma = GetRlTable(RlInterDescriptors, Index);
                    RlLuma = GetRlTable(RlIntraDescriptors, Index);
                }

                DecodeIntraMacroblock(C, X, Row, F, bAcPred, Scale, Quant, DcLuma, DcChroma, RlLuma, RlChroma);
            }
        }
    }

    static int FetchClamped(const uint8_t* Plane, int Stride, int W, int H, int X, int Y)
    {
        return Plane[std::clamp(Y, 0, H - 1) * Stride + std::clamp(X, 0, W - 1)];
    }

    // half pel by rounded averages, or the 4 tap filter with its extra average
    static void Predict8x8(uint8_t* Out, const uint8_t* Ref, int Stride, int W, int H, int X2, int Y2, bool bMspel, bool bFilter, int Rounding)
    {
        const int Sx = X2 >> 1, Sy = Y2 >> 1, Fx = X2 & 1, Fy = Y2 & 1;
        // the samples any filter below reads, from one before the block to two past its end, fetched once. edge
        // samples repeat, so only a block near the edge clamps each fetch.
        const int Span = 12;
        uint8_t Window[Span * Span];
        if (Sx - 1 >= 0 && Sy - 1 >= 0 && Sx - 1 + Span <= W && Sy - 1 + Span <= H)
        {
            for (int Y = 0; Y < Span; Y++)
                memcpy(Window + Y * Span, Ref + (Sy - 1 + Y) * Stride + Sx - 1, Span);
        }
        else
        {
            for (int Y = 0; Y < Span; Y++)
                for (int X = 0; X < Span; X++)
                    Window[Y * Span + X] = static_cast<uint8_t>(FetchClamped(Ref, Stride, W, H, Sx - 1 + X, Sy - 1 + Y));
        }
        auto P = [&](int X, int Y) -> int { return Window[(Y + 1) * Span + X + 1]; };
        // each case gets its own loop, so the choice is made once per block
        if (!Fx && !Fy)
        {
            for (int Y = 0; Y < 8; Y++)
                memcpy(Out + Y * 8, Window + (Y + 1) * Span + 1, 8);
            return;
        }
        if (!bMspel)
        {
            if (Fx && Fy)
            {
                for (int Y = 0; Y < 8; Y++)
                    for (int X = 0; X < 8; X++)
                        Out[Y * 8 + X] = static_cast<uint8_t>((P(X, Y) + P(X + 1, Y) + P(X, Y + 1) + P(X + 1, Y + 1) + 2 - Rounding) >> 2);
            }
            else if (Fx)
            {
                for (int Y = 0; Y < 8; Y++)
                    for (int X = 0; X < 8; X++)
                        Out[Y * 8 + X] = static_cast<uint8_t>((P(X, Y) + P(X + 1, Y) + 1 - Rounding) >> 1);
            }
            else
            {
                for (int Y = 0; Y < 8; Y++)
                    for (int X = 0; X < 8; X++)
                        Out[Y * 8 + X] = static_cast<uint8_t>((P(X, Y) + P(X, Y + 1) + 1 - Rounding) >> 1);
            }
            return;
        }
        auto Tap = [](int A, int B, int C, int D) { return ClampByte((9 * (B + C) - A - D + 8) >> 4); };
        auto V1 = [&](int X, int Y) { return Tap(P(X, Y - 1), P(X, Y), P(X, Y + 1), P(X, Y + 2)); };
        auto Avg = [](int A, int B) { return (A + B + 1) >> 1; };
        // the horizontal taps of rows -1 to 9, each worked out once
        int Horizontal[11][8];
        if (Fx || Fy)
        {
            const int First = Fy ? -1 : 0, Last = Fy ? 9 : 7;
            for (int Y = First; Y <= Last; Y++)
                for (int X = 0; X < 8; X++)
                    Horizontal[Y + 1][X] = Tap(P(X - 1, Y), P(X, Y), P(X + 1, Y), P(X + 2, Y));
        }
        auto H1 = [&](int X, int Y) { return Horizontal[Y + 1][X]; };
        auto Hv = [&](int X, int Y) { return Tap(H1(X, Y - 1), H1(X, Y), H1(X, Y + 1), H1(X, Y + 2)); };
        if (Fx && !Fy)
        {
            for (int Y = 0; Y < 8; Y++)
                for (int X = 0; X < 8; X++)
                    Out[Y * 8 + X] = static_cast<uint8_t>(bFilter ? Avg(H1(X, Y), P(X + 1, Y)) : H1(X, Y));
        }
        else if (!Fx)
        {
            for (int Y = 0; Y < 8; Y++)
                for (int X = 0; X < 8; X++)
                    Out[Y * 8 + X] = static_cast<uint8_t>(bFilter ? Avg(V1(X, Y), Hv(X, Y)) : V1(X, Y));
        }
        else
        {
            for (int Y = 0; Y < 8; Y++)
                for (int X = 0; X < 8; X++)
                    Out[Y * 8 + X] = static_cast<uint8_t>(bFilter ? Avg(V1(X + 1, Y), Hv(X, Y)) : Hv(X, Y));
        }
    }

    void ReadInterCoefficients(int Quant, const FRlTable& Rl, const uint8_t* Scan, int* Block)
    {
        memset(Block, 0, 64 * sizeof(int));
        const int Mul = Quant * 2;
        const int Add = (Quant & 1) ? Quant : Quant - 1;
        int Index = 0;
        bool bLast = false;
        while (!bLast)
        {
            int Run, Value;
            ReadRunLevel(Rl, Quant, Run, Value, bLast);
            Index += Run;
            if (Index > 63)
                Index = 63;
            Block[Scan[Index]] = Value > 0 ? Value * Mul + Add : Value * Mul - Add;
            Index++;
        }
    }

    void DecodeInterBlock(int Plane, int Quant, bool bCoded, int AbtType, bool bPerBlockAbt, int MvX, int MvY, bool bMspel, bool bFilter, const FRlTable& Rl, int X, int Y)
    {
        const int Stride = Strides[Plane];
        const int W = Stride, H = static_cast<int>(Planes[Plane].size()) / Stride;
        uint8_t Pred[64];
        Predict8x8(Pred, References[Plane].data(), Stride, W, H, X * 2 + MvX, Y * 2 + MvY, bMspel, bFilter, Rounding);
        uint8_t* Dst = Planes[Plane].data() + Y * Stride + X;
        if (!bCoded)
        {
            for (int R = 0; R < 8; R++)
                memcpy(Dst + R * Stride, Pred + R * 8, 8);
            return;
        }
        int Residual[64] = {};
        {
            int Block[64];
            if (bPerBlockAbt)
                AbtType = Bits.Read012();
            if (AbtType == 0)
            {
                ReadInterCoefficients(Quant, Rl, TableAt(ScanInter), Block);
                for (int R = 0; R < 8; R++)
                    for (int C = R + 1; C < 8; C++)
                        std::swap(Block[R * 8 + C], Block[C * 8 + R]);
                InverseDct(Block);
                memcpy(Residual, Block, sizeof(Block));
            }
            else
            {
                bool bFirst = true, bSecond = true;
                if (!Bits.Bit())
                    bFirst = false;
                else
                    bSecond = Bits.Bit() == 0;
                const uint8_t* Scan = TableAt(AbtType == 1 ? Scan8x4 : Scan4x8);
                for (int Half = 0; Half < 2; Half++)
                {
                    if (!(Half ? bSecond : bFirst))
                        continue;
                    ReadInterCoefficients(Quant, Rl, Scan, Block);
                    if (AbtType == 1)
                        Inverse8x4(Block, Residual, Half);
                    else
                        Inverse4x8(Block, Residual, Half);
                }
            }
        }
        for (int R = 0; R < 8; R++)
            for (int C = 0; C < 8; C++)
                Dst[R * Stride + C] = static_cast<uint8_t>(ClampByte(Pred[R * 8 + C] + Residual[R * 8 + C]));
    }

    // chroma vectors round halves away from zero unless the halved luma vector is odd
    static int ChromaVector(int V)
    {
        const int Half = V / 2;
        if (Half & 1)
            return Half;
        return (V + (V < 0 ? -2 : 0) + 1) / 2;
    }

    int DecodeInterFrame()
    {
        const int Quant = Bits.Read(5);
        const int Scale = Quant <= 4 ? 8 : (Quant >> 1) + 6;
        const int DcInit = (Scale / 2 + 1024) / Scale;
        ResetTop(DcInit);
        EscRunLength = 0;
        EscLevelLength = 0;
        const int Slices = (Extra >> 6) & 7;
        const int SliceRows = Slices ? MbHeight / Slices : MbHeight;

        std::vector<int8_t> Vectors((MbWidth + 2) * 2, 0);
        std::vector<uint8_t> Skip(MbWidth * MbHeight, 0);
        const int SkipMode = Bits.Read(2);
        if (SkipMode == 1)
        {
            for (int I = 0; I < MbWidth * MbHeight; I++)
                Skip[I] = static_cast<uint8_t>(Bits.Bit());
        }
        else if (SkipMode == 2)
        {
            for (int R = 0; R < MbHeight; R++)
            {
                const bool bAll = Bits.Bit() != 0;
                for (int C = 0; C < MbWidth; C++)
                    Skip[R * MbWidth + C] = bAll ? 1 : static_cast<uint8_t>(Bits.Bit());
            }
        }
        else if (SkipMode == 3)
        {
            for (int C = 0; C < MbWidth; C++)
            {
                const bool bAll = Bits.Bit() != 0;
                for (int R = 0; R < MbHeight; R++)
                    Skip[R * MbWidth + C] = bAll ? 1 : static_cast<uint8_t>(Bits.Bit());
            }
        }

        int CbpIndex = Bits.Read012();
        if (Quant <= 10)
            CbpIndex += 2;
        else if (Quant <= 20)
            CbpIndex += 1;
        CbpIndex %= 3;
        const uint8_t* CbpTable = TableAt(CbpIndex == 0 ? InterCbpTable0 : CbpIndex == 1 ? InterCbpTable1 : InterCbpTable2);

        const bool bMspel = (Extra & 1) && Bits.Bit();
        bool bPerMbAbt = false;
        int AbtType = 0;
        if ((Extra >> 2) & 1)
        {
            bPerMbAbt = Bits.Bit() == 0;
            if (!bPerMbAbt)
                AbtType = Bits.Read012();
        }
        const bool bMbRl = ((Extra >> 5) & 1) && Bits.Bit();
        FRlTable RlInter = {}, RlIntra = {};
        if (!bMbRl)
        {
            const int Index = Bits.Read012();
            RlInter = GetRlTable(RlInterDescriptors, Index);
            RlIntra = GetRlTable(RlIntraDescriptors, Index);
        }
        const bool bDc1 = Bits.Bit() != 0;
        const uint8_t* DcLuma = TableAt(bDc1 ? DcLumaTable1 : DcLumaTable0);
        const uint8_t* DcChroma = TableAt(bDc1 ? DcChromaTable1 : DcChromaTable0);
        const bool bMv1 = Bits.Bit() != 0;
        const uint8_t* MvTable = TableAt(bMv1 ? MvTable1 : MvTable0);
        const uint8_t* MvXTable = TableAt(bMv1 ? MvX1 : MvX0);
        const uint8_t* MvYTable = TableAt(bMv1 ? MvY1 : MvY0);

        const bool bTopLeftMv = (Extra >> 4) & 1;
        for (int Row = 0; Row < MbHeight; Row++)
        {
            const bool bSliceStart = SliceRows && Row % SliceRows == 0;
            FIntraContext C;
            ResetLeft(C, DcInit);
            for (int X = 0; X < MbWidth; X++)
            {
                int8_t* Mv = &Vectors[(X + 1) * 2];
                const bool bSkip = Skip[Row * MbWidth + X] != 0;
                bool bInter = false;
                if (bSkip)
                {
                    for (int P = 0; P < 3; P++)
                    {
                        const int Size = P ? 8 : 16;
                        const int Px = X * Size, Py = Row * Size;
                        for (int L = 0; L < Size; L++)
                            memcpy(Planes[P].data() + (Py + L) * Strides[P] + Px, References[P].data() + (Py + L) * Strides[P] + Px, Size);
                    }
                }
                else
                {
                    const int Code = Bits.Vlc(CbpTable);
                    const int F = Code & 63;
                    bInter = (Code & 64) != 0;
                    if (bInter)
                    {
                        bool bUseFlag = false;
                        if (bTopLeftMv && X != 0 && !bSliceStart && !bMspel)
                        {
                            const int Dy = std::abs(Mv[-1] - Mv[1]);
                            const int Dx = std::abs(Mv[-2] - Mv[0]);
                            bUseFlag = std::max(Dx, Dy) >= 8;
                        }
                        const bool bFlag = bUseFlag && Bits.Bit();
                        if (bMbRl && F)
                        {
                            const int Index = Bits.Read012();
                            RlInter = GetRlTable(RlInterDescriptors, Index);
                            RlIntra = GetRlTable(RlIntraDescriptors, Index);
                        }
                        bool bPerBlock = false;
                        if (bPerMbAbt && F)
                        {
                            bPerBlock = Bits.Bit() != 0;
                            if (!bPerBlock)
                                AbtType = Bits.Read012();
                        }
                        int PredX, PredY;
                        if (bSliceStart || (bUseFlag && !bFlag))
                        {
                            PredX = Mv[-2];
                            PredY = Mv[-1];
                        }
                        else if (bUseFlag)
                        {
                            PredX = Mv[0];
                            PredY = Mv[1];
                        }
                        else
                        {
                            PredX = Median3(Mv[-2], Mv[0], Mv[2]);
                            PredY = Median3(Mv[-1], Mv[1], Mv[3]);
                        }
                        const int Symbol = Bits.Vlc(MvTable);
                        int DeltaX, DeltaY;
                        if (Symbol == MvEscape)
                        {
                            DeltaX = Bits.Read(6);
                            DeltaY = Bits.Read(6);
                        }
                        else
                        {
                            DeltaX = MvXTable[Symbol];
                            DeltaY = MvYTable[Symbol];
                        }
                        int ValueX = PredX + DeltaX - 32;
                        if (ValueX > 63) ValueX -= 64;
                        else if (ValueX < -63) ValueX += 64;
                        int ValueY = PredY + DeltaY - 32;
                        if (ValueY > 63) ValueY -= 64;
                        else if (ValueY < -63) ValueY += 64;
                        Mv[0] = static_cast<int8_t>(ValueX);
                        Mv[1] = static_cast<int8_t>(ValueY);
                        const int ChromaX = ChromaVector(ValueX), ChromaY = ChromaVector(ValueY);
                        const bool bFilter = bMspel && ((ValueX & 1) || (ValueY & 1)) && Bits.Bit();
                        for (int I = 0; I < 4; I++)
                            DecodeInterBlock(0, Quant, ((F >> (5 - I)) & 1) != 0, AbtType, bPerBlock, ValueX, ValueY, bMspel, bFilter, RlInter, X * 16 + (I & 1) * 8, Row * 16 + (I >> 1) * 8);
                        DecodeInterBlock(1, Quant, ((F >> 1) & 1) != 0, AbtType, bPerBlock, ChromaX, ChromaY, false, false, RlInter, X * 8, Row * 8);
                        DecodeInterBlock(2, Quant, (F & 1) != 0, AbtType, bPerBlock, ChromaX, ChromaY, false, false, RlInter, X * 8, Row * 8);
                    }
                    else
                    {
                        const bool bAcPred = Bits.Bit() != 0;
                        if (bMbRl && F)
                        {
                            const int Index = Bits.Read012();
                            RlInter = GetRlTable(RlInterDescriptors, Index);
                            RlIntra = GetRlTable(RlIntraDescriptors, Index);
                        }
                        DecodeIntraMacroblock(C, X, Row, F, bAcPred, Scale, Quant, DcLuma, DcChroma, RlIntra, RlInter);
                    }
                }

                if (bSkip || bInter)
                {
                    // an intra neighbour must not predict from a block that had none
                    int* Top = &TopLuma[X * 16];
                    C.TopLeft[0] = Top[8];
                    C.TopLeftU = TopChromaU[X * 8];
                    C.TopLeftV = TopChromaV[X * 8];
                    memset(C.LeftLuma, 0, sizeof(C.LeftLuma));
                    memset(C.LeftU, 0, sizeof(C.LeftU));
                    memset(C.LeftV, 0, sizeof(C.LeftV));
                    C.LeftLuma[0] = DcInit;
                    C.LeftLuma[8] = DcInit;
                    C.LeftU[0] = DcInit;
                    C.LeftV[0] = DcInit;
                    memset(Top, 0, 16 * sizeof(int));
                    Top[0] = DcInit;
                    Top[8] = DcInit;
                    memset(&TopChromaU[X * 8], 0, 8 * sizeof(int));
                    memset(&TopChromaV[X * 8], 0, 8 * sizeof(int));
                    TopChromaU[X * 8] = DcInit;
                    TopChromaV[X * 8] = DcInit;
                }
                if (bSkip || !bInter)
                {
                    Mv[0] = 0;
                    Mv[1] = 0;
                }
            }
        }
        return Quant;
    }

    // the edge filter: Edge is the first sample after the edge, Step the distance across it
    static void FilterSample(uint8_t* Edge, int Step, int Quant)
    {
        auto S = [&](int K) -> int { return Edge[K * Step]; };
        const int A0 = (2 * S(-2) - 5 * S(-1) + 5 * S(0) - 2 * S(1) + 4) >> 3;
        if (std::abs(A0) >= Quant)
            return;
        const int A1 = (2 * S(-4) - 5 * S(-3) + 5 * S(-2) - 2 * S(-1) + 4) >> 3;
        const int A2 = (2 * S(0) - 5 * S(1) + 5 * S(2) - 2 * S(3) + 4) >> 3;
        const int Least = std::min({ std::abs(A1), std::abs(A2), std::abs(A0) });
        const int Signed = A0 < 0 ? -Least : Least;
        const int D = (Signed - A0) * 5;
        int V = D < 0 ? -(-D >> 3) : D >> 3;
        const int C = S(-1) - S(0);
        const int Sign = C < 0 ? -1 : 1;
        const int Limit = std::abs(C) >> 1;
        V = std::clamp(V * Sign, 0, Limit) * Sign;
        Edge[-Step] = static_cast<uint8_t>(ClampByte(S(-1) - V));
        Edge[0] = static_cast<uint8_t>(ClampByte(S(0) + V));
    }

    static void FilterHorizontal(uint8_t* Edge, int Stride, int Quant, int Width)
    {
        for (int X = 0; X < Width; X++)
            FilterSample(Edge + X, Stride, Quant);
    }

    // Column points 5 samples before the edge
    static void FilterVertical(uint8_t* Column, int Stride, int Quant, int Rows)
    {
        for (int Y = 0; Y < Rows; Y++)
            FilterSample(Column + Y * Stride + 5, 1, Quant);
    }

    static void FilterChromaRow(uint8_t* Edge, int Stride, int Quant, int Count, bool bFirst, bool bLast)
    {
        const int Rows = (bFirst ? 12 : 8) + (bLast ? 4 : 0);
        uint8_t* Column = Edge + (bFirst ? -8 : -4) * Stride + 3;
        FilterHorizontal(Edge, Stride, Quant, 4);
        for (int I = 0; I < Count - 1; I++)
        {
            FilterHorizontal(Edge + 4 + I * 8, Stride, Quant, 8);
            FilterVertical(Column + I * 8, Stride, Quant, Rows);
        }
        FilterHorizontal(Edge + 4 + (Count - 1) * 8, Stride, Quant, 4);
    }

    static void FilterLumaRow(uint8_t* Base, int Stride, int Quant, int Width, bool bLast)
    {
        const int Rows = bLast ? 20 : 16;
        uint8_t* Middle = Base + 8 * Stride;
        uint8_t* Column = Base - 4 * Stride + 3;
        FilterHorizontal(Base, Stride, Quant, 4);
        FilterHorizontal(Middle, Stride, Quant, 4);
        for (int I = 0; I < Width - 1; I++)
        {
            FilterHorizontal(Base + 4 + I * 16, Stride, Quant, 16);
            FilterHorizontal(Middle + 4 + I * 16, Stride, Quant, 16);
            FilterVertical(Column + I * 16, Stride, Quant, Rows);
            FilterVertical(Column + 8 + I * 16, Stride, Quant, Rows);
        }
        FilterHorizontal(Base + 4 + (Width - 1) * 16, Stride, Quant, 12);
        FilterHorizontal(Middle + 4 + (Width - 1) * 16, Stride, Quant, 12);
    }

    void ApplyLoopFilter(int Quant)
    {
        const int LumaStride = Strides[0], ChromaStride = Strides[1];
        uint8_t* Y = Planes[0].data();
        FilterChromaRow(Y + 8 * LumaStride, LumaStride, Quant, MbWidth * 2, true, false);
        uint8_t* Row = Y + 16 * LumaStride;
        for (int R = 1; R < MbHeight - 1; R++, Row += 16 * LumaStride)
            FilterLumaRow(Row, LumaStride, Quant, MbWidth, false);
        if (MbHeight > 1)
            FilterLumaRow(Row, LumaStride, Quant, MbWidth, true);
        FilterVertical(Y + 12 * LumaStride + LumaStride - 13, LumaStride, Quant, MbHeight * 16 - 12);

        for (int P = 1; P < 3; P++)
        {
            uint8_t* Base = Planes[P].data();
            FilterChromaRow(Base + 8 * ChromaStride, ChromaStride, Quant, MbWidth, true, false);
            uint8_t* Edge = Base + 16 * ChromaStride;
            for (int R = 1; R < MbHeight - 2; R++, Edge += 8 * ChromaStride)
                FilterChromaRow(Edge, ChromaStride, Quant, MbWidth, false, false);
            if (MbHeight > 1)
                FilterChromaRow(Edge, ChromaStride, Quant, MbWidth, false, true);
        }
    }

    bool DecodeFrame(const uint8_t* Data, size_t Size)
    {
        Bits.Data = Data;
        Bits.Size = Size;
        Bits.Position = 0;
        if (Bits.Bit())
        {
            for (int I = 0; I < 3; I++)
                Planes[I].swap(References[I]);
            const int Quant = DecodeInterFrame();
            Rounding ^= 1;
            if ((Extra >> 1) & 1)
                ApplyLoopFilter(Quant);
            return true;
        }
        Rounding = 0;
        Bits.Skip(7);
        const int Quant = Bits.Read(5);
        if ((Extra >> 3) & 1)
            if (Bits.Bit())
                return false;
        DecodeIntraFrame(Quant);
        if ((Extra >> 1) & 1)
            ApplyLoopFilter(Quant);
        return true;
    }
};

FXmvMovie::FXmvMovie() : Impl(new FImpl) {}
FXmvMovie::~FXmvMovie() { Close(); }

bool FXmvMovie::Open(const char* Path, int64_t Offset, int64_t Size)
{
    Close();
#ifdef __vita__
    // the vita has no mmap, so the movie is read whole. newlib's off_t is 32 bit, and a disc image holds movies past
    // 2 GB, so the read goes through sceIoPread's 64 bit offset.
    const SceUID F = sceIoOpen(Path, SCE_O_RDONLY, 0);
    if (F < 0)
        return false;
    if (Size < 0)
        Size = sceIoLseek(F, 0, SCE_SEEK_END);
    uint8_t* Mapped = Size > 0 ? new (std::nothrow) uint8_t[Size] : nullptr;
    const bool bRead = Mapped && sceIoPread(F, Mapped, static_cast<SceSize>(Size), static_cast<SceOff>(Offset)) == Size;
    sceIoClose(F);
    if (!bRead)
    {
        delete[] Mapped;
        return false;
    }
    const uint8_t* Start = Mapped;
#else
    const int F = open(Path, O_RDONLY);
    if (F < 0)
        return false;
    if (Size < 0)
    {
        struct stat Info;
        fstat(F, &Info);
        Size = Info.st_size;
    }
    // a mapping starts on a page, so it begins at the page holding Offset
    const int64_t Page = sysconf(_SC_PAGESIZE);
    const int64_t Lead = Offset % Page;
    void* Mapped = mmap(nullptr, Size + Lead, PROT_READ, MAP_PRIVATE, F, Offset - Lead);
    close(F);
    if (Mapped == MAP_FAILED)
        return false;
    const uint8_t* Start = static_cast<const uint8_t*>(Mapped) + Lead;
    MapLead = Lead;
#endif
    FImpl& M = *Impl;
    M.File = Start;
    M.FileSize = Size;
    if (M.FileSize < 0x40 || memcmp(M.File + 12, "xobX", 4) != 0)
    {
        Close();
        return false;
    }
    M.Width = ReadU32(M.File + 20);
    M.Height = ReadU32(M.File + 24);
    M.AudioTracks = ReadU32(M.File + 32) & 0xffff;
    M.MbWidth = (M.Width + 15) / 16;
    M.MbHeight = (M.Height + 15) / 16;
    for (int I = 0; I < 3; I++)
    {
        const int Shift = I ? 1 : 0;
        M.Strides[I] = (M.MbWidth * 16) >> Shift;
        M.Planes[I].assign(M.Strides[I] * ((M.MbHeight * 16) >> Shift), 128);
        M.References[I] = M.Planes[I];
    }
    M.Rewind();
    return true;
}

void FXmvMovie::Close()
{
    FImpl& M = *Impl;
#ifdef __vita__
    delete[] M.File;
#else
    if (M.File)
        munmap(const_cast<uint8_t*>(M.File) - MapLead, M.FileSize + MapLead);
    MapLead = 0;
#endif
    M.File = nullptr;
}

void FXmvMovie::Rewind() { Impl->Rewind(); }
int FXmvMovie::GetWidth() const { return Impl->Width; }
int FXmvMovie::GetHeight() const { return Impl->Height; }
bool FXmvMovie::HasAudio() const { return Impl->AudioTracks != 0; }
bool FXmvMovie::ReadAudio(std::vector<float>& Out) { return Impl->ReadAudioPacket(Out); }
const uint8_t* FXmvMovie::GetPlane(int Plane) const { return Impl->Planes[Plane].data(); }
int FXmvMovie::GetStride(int Plane) const { return Impl->Strides[Plane]; }

double FXmvMovie::GetNextFrameTime()
{
    FImpl& M = *Impl;
    if (!M.Advance())
        return -1.0;
    // the header holds the time since the frame before
    return (M.ClockMs + (ReadU32(M.File + M.FrameOffset) >> 17)) / 1000.0;
}

bool FXmvMovie::NextFrame()
{
    FImpl& M = *Impl;
    if (!M.Advance())
        return false;
    const uint32_t Header = ReadU32(M.File + M.FrameOffset);
    const size_t Size = (Header & 0x1ffff) * 4 + 4;
    M.ClockMs += Header >> 17;
    const bool bDecoded = M.DecodeFrame(M.File + M.FrameOffset + 4, Size);
    M.FrameOffset += Size + 4;
    M.FramesLeft--;
    return bDecoded;
}
