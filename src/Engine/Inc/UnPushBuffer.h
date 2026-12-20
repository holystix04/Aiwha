// a compiled draw of one mesh section, vtable 0x00402810. 0x20 bytes on the xbox.
#pragma once
#include "Core.h"

class FCompiledPushBuffer
{
public:
    // 0x0025e597
    explicit FCompiledPushBuffer(DWORD InSize);
    // 0x0025e6f3
    virtual ~FCompiledPushBuffer();
    // 0x0025e675, slot 0x18
    void Serialize(FArchive& Ar);
    // 0x0025e667
    DWORD* GetResource() { return &Common; }
    // 0x0025e65e
    DWORD IsInline() const { return Common & 0x80000000; }

    DWORD Common = 0x20001;      // 0x04, the d3d resource header
    DWORD Unknown8 = 0;          // 0x08
    DWORD UnknownC = 0;          // 0x0c
    DWORD Size = 0;              // 0x10
    DWORD Allocated = 0;         // 0x14
    DWORD Unknown18 = 0;         // 0x18
    void* Data = nullptr;        // 0x1c
};

// port: told when a compiled draw's memory is freed, so a renderer keeping its own copy can drop it
extern void (*GPortPushBufferFreed)(const void* Data);

// 0x0025e74c
FCompiledPushBuffer* CompilePushBuffer(INT PrimitiveType, INT VertexCount, const _WORD* Indices, UBOOL bOnlyIfLarge);
