// the xbox compiled push buffer path, written from the binary.
#include "EngineClasses.h"
#include "UnPushBuffer.h"
#include "XboxApi.h"
#include <string.h>

namespace
{
    // 0x00283d35, xgraphics. a begin, runs of index pairs, one odd index, an end, then nops up to 159 words.
    // without a buffer it only reports the size.
    INT XGCompileDrawIndexedVertices(void* Buffer, DWORD* Size, INT PrimitiveType, INT VertexCount, const _WORD* Indices)
    {
        for (INT Pass = 0; Pass < 2; Pass++)
        {
            DWORD* Write = Pass ? static_cast<DWORD*>(Buffer) : nullptr;
            const _WORD* Source = Indices;
            DWORD Bytes = 0;
            const auto Put = [&](DWORD Value)
            {
                if (Write)
                    Write[Bytes / 4] = Value;
                Bytes += 4;
            };
            const auto PutPairs = [&](DWORD Words)
            {
                if (Write)
                    memcpy(Write + Bytes / 4, Source, Words * 4);
                Source += Words * 2;
                Bytes += Words * 4;
            };

            Put(0x417fc);
            Put(PrimitiveType);
            INT Words = 1;
            INT Remaining = VertexCount;
            if (Remaining > 4094)
            {
                const INT Blocks = (Remaining - 4095) / 4094 + 1;
                Words = Blocks * 2047 + 1;
                for (INT i = 0; i < Blocks; i++)
                {
                    Put(0x5ffc1800);
                    PutPairs(2047);
                    Remaining -= 4094;
                }
            }
            const DWORD Pairs = Remaining >> 1;
            Put(0x40001800 | (Pairs << 18));
            PutPairs(Pairs);
            Words += Pairs;
            if (Remaining & 1)
            {
                Put(0x41808);
                Put(*Source);
                Words++;
            }
            Put(0x417fc);
            Put(0);
            const INT Padding = 159 - Words;
            if (Padding > 0)
            {
                Put(0x40000100 | (static_cast<DWORD>(Padding) << 18));
                for (INT i = 0; i < Padding; i++)
                    Put(0);
            }
            if (Pass == 0)
            {
                const DWORD Needed = Bytes + 4;
                const DWORD Available = *Size;
                *Size = Needed;
                if (!Buffer)
                    return 0;
                if (Available < Needed)
                    return static_cast<INT>(0x88760829);
            }
        }
        return 0;
    }
}

namespace
{
    // 0x004aa004 and 0x004aa02c, 0x004aa054 and 0x004aa07c: render stats
    INT GLargePushBuffers = 0, GLargePushBufferMem = 0, GSmallPushBuffers = 0, GSmallPushBufferMem = 0;
}

FCompiledPushBuffer::FCompiledPushBuffer(DWORD InSize) : Size(InSize), Allocated(InSize)
{
    if (InSize < 0x9ec)
    {
        // small buffers run as a copy, padded to the minimum with a nop command
        Common = 0x80020001;
        const DWORD AllocSize = InSize > 0x293 ? InSize : 0x294;
        Data = appMalloc(AllocSize);
        if (AllocSize != InSize)
        {
            BYTE* End = static_cast<BYTE*>(Data) + InSize;
            *reinterpret_cast<DWORD*>(End) = 0x42700100;
            memset(End + 4, 0, AllocSize - InSize - 4);
        }
        Allocated = AllocSize;
        GSmallPushBuffers++;
        GSmallPushBufferMem += 0x20 + AllocSize;
    }
    else
    {
        Data = appPhysicalAlloc(InSize, 4);
        GLargePushBuffers++;
        GLargePushBufferMem += 0x20 + InSize;
    }
}

void (*GPortPushBufferFreed)(const void* Data) = nullptr;

FCompiledPushBuffer::~FCompiledPushBuffer()
{
    if (GPortPushBufferFreed)
        GPortPushBufferFreed(Data);
    if (Size < 0x9ec)
    {
        GSmallPushBuffers--;
        GSmallPushBufferMem -= 0x20 + Allocated;
        appFree(Data);
    }
    else
    {
        appPhysicalFree(Data, Size);
        GLargePushBuffers--;
        GLargePushBufferMem -= 0x20 + Size;
    }
}

void FCompiledPushBuffer::Serialize(FArchive& Ar)
{
    if (!Ar.IsCountingMem() || !Data)
        return;
    if (Size < 0x9ec)
        Ar.CountBytes(Data, Allocated);
    else
    {
        const DWORD Bytes = appPhysicalSize(Data);
        const FMemCount Count = { 1, Allocated ? Allocated : Bytes, Bytes };
        Ar.CountBytes(static_cast<char>(0), Count);
    }
}

// 0x0025e74c. sizes the compiled draw, then compiles it when it is big or the caller insists.
FCompiledPushBuffer* CompilePushBuffer(INT PrimitiveType, INT VertexCount, const _WORD* Indices, UBOOL bOnlyIfLarge)
{
    FCompiledPushBuffer* Buffer = nullptr;
    DWORD Size = 0;
    XGCompileDrawIndexedVertices(nullptr, &Size, PrimitiveType, VertexCount, Indices);
    if (Size > 0x9eb || !bOnlyIfLarge)
    {
        Buffer = new FCompiledPushBuffer(Size);
        XGCompileDrawIndexedVertices(Buffer->Data, &Size, PrimitiveType, VertexCount, Indices);
    }
    return Buffer;
}
