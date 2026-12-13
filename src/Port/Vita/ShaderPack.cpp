#include "ShaderPack.h"

#include <cstring>
#include <unordered_map>
#include <vector>

#include "VitaLog.h"

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

namespace {

// the xxhash library's default secret
const unsigned char Secret[192] = {
    0xb8, 0xfe, 0x6c, 0x39, 0x23, 0xa4, 0x4b, 0xbe, 0x7c, 0x01, 0x81, 0x2c, 0xf7, 0x21, 0xad, 0x1c, 0xde, 0xd4, 0x6d, 0xe9, 0x83, 0x90, 0x97, 0xdb,
    0x72, 0x40, 0xa4, 0xa4, 0xb7, 0xb3, 0x67, 0x1f, 0xcb, 0x79, 0xe6, 0x4e, 0xcc, 0xc0, 0xe5, 0x78, 0x82, 0x5a, 0xd0, 0x7d, 0xcc, 0xff, 0x72, 0x21,
    0xb8, 0x08, 0x46, 0x74, 0xf7, 0x43, 0x24, 0x8e, 0xe0, 0x35, 0x90, 0xe6, 0x81, 0x3a, 0x26, 0x4c, 0x3c, 0x28, 0x52, 0xbb, 0x91, 0xc3, 0x00, 0xcb,
    0x88, 0xd0, 0x65, 0x8b, 0x1b, 0x53, 0x2e, 0xa3, 0x71, 0x64, 0x48, 0x97, 0xa2, 0x0d, 0xf9, 0x4e, 0x38, 0x19, 0xef, 0x46, 0xa9, 0xde, 0xac, 0xd8,
    0xa8, 0xfa, 0x76, 0x3f, 0xe3, 0x9c, 0x34, 0x3f, 0xf9, 0xdc, 0xbb, 0xc7, 0xc7, 0x0b, 0x4f, 0x1d, 0x8a, 0x51, 0xe0, 0x4b, 0xcd, 0xb4, 0x59, 0x31,
    0xc8, 0x9f, 0x7e, 0xc9, 0xd9, 0x78, 0x73, 0x64, 0xea, 0xc5, 0xac, 0x83, 0x34, 0xd3, 0xeb, 0xc3, 0xc5, 0x81, 0xa0, 0xff, 0xfa, 0x13, 0x63, 0xeb,
    0x17, 0x0d, 0xdd, 0x51, 0xb7, 0xf0, 0xda, 0x49, 0xd3, 0x16, 0x55, 0x26, 0x29, 0xd4, 0x68, 0x9e, 0x2b, 0x16, 0xbe, 0x58, 0x7d, 0x47, 0xa1, 0xfc,
    0x8f, 0xf8, 0xb8, 0xd1, 0x7a, 0xd0, 0x31, 0xce, 0x45, 0xcb, 0x3a, 0x8f, 0x95, 0x16, 0x04, 0x28, 0xaf, 0xd7, 0xfb, 0xca, 0xbb, 0x4b, 0x40, 0x7e,
};

constexpr uint64_t P32_1 = 0x9E3779B1u, P32_2 = 0x85EBCA77u, P32_3 = 0xC2B2AE3Du;
constexpr uint64_t P64_1 = 0x9E3779B185EBCA87ull, P64_2 = 0xC2B2AE3D27D4EB4Full, P64_3 = 0x165667B19E3779F9ull,
                   P64_4 = 0x85EBCA77C2B2AE63ull, P64_5 = 0x27D4EB2F165667C5ull;

uint64_t Read64(const unsigned char* P)
{
    uint64_t V;
    memcpy(&V, P, 8);
    return V;
}

void Accumulate(uint64_t* Acc, const unsigned char* In, const unsigned char* Key)
{
    for (int i = 0; i < 8; i++)
    {
        const uint64_t Value = Read64(In + i * 8), Mixed = Value ^ Read64(Key + i * 8);
        Acc[i ^ 1] += Value;
        Acc[i] += (Mixed & 0xffffffffu) * (Mixed >> 32);
    }
}

uint64_t MulFold(uint64_t A, uint64_t B)
{
    const uint64_t LoLo = (A & 0xffffffffu) * (B & 0xffffffffu), HiLo = (A >> 32) * (B & 0xffffffffu);
    const uint64_t LoHi = (A & 0xffffffffu) * (B >> 32), HiHi = (A >> 32) * (B >> 32);
    const uint64_t Cross = (LoLo >> 32) + (HiLo & 0xffffffffu) + LoHi;
    return ((HiLo >> 32) + (Cross >> 32) + HiHi) ^ ((Cross << 32) | (LoLo & 0xffffffffu));
}

const char* const ShippedPath = "app0:shader_cache/shaders.pak";
const char* const LearnedPath = "ux0:data/deltasquad/shaders.bin";
constexpr uint32_t PackMagic = 0x31504853; // "SHP1"
constexpr uint32_t MaxShader = 1024 * 1024;

// before each shader in either file; tools/shader_pack.py writes the same
struct FRecord
{
    uint32_t Magic;
    uint32_t Fragment;
    uint64_t SourceHash;
    uint64_t Sum; // Hash of the program
    uint32_t Size;
    uint32_t Pad;
};
static_assert(sizeof(FRecord) == 32, "shader pack record");

struct FEntry
{
    SceUID   File;
    uint32_t Offset, Size;
    uint64_t Sum;
};

std::unordered_map<uint64_t, FEntry> GEntries[2];
SceUID GLearned = -1;
uint32_t GLearnedEnd = 0;

// programs can be under the hash's 240 bytes in theory, so those are padded
uint64_t Checksum(const void* Data, uint32_t Size)
{
    if (Size > 240)
        return shaderpack::Hash(Data, Size);
    unsigned char Padded[256] = {};
    memcpy(Padded, Data, Size);
    return shaderpack::Hash(Padded, sizeof(Padded)) + Size;
}

bool ReadAt(SceUID File, uint32_t Offset, void* Out, uint32_t Size)
{
    return sceIoPread(File, Out, Size, Offset) == static_cast<int>(Size);
}

// lists a file's records; returns where the last whole one ends
uint32_t Scan(SceUID File, uint32_t FileSize, int& Count)
{
    uint32_t At = 0;
    FRecord Record;
    while (At + sizeof(Record) <= FileSize && ReadAt(File, At, &Record, sizeof(Record)))
    {
        if (Record.Magic != PackMagic || Record.Fragment > 1 || !Record.Size || Record.Size > MaxShader || Record.Size > FileSize - At - sizeof(Record))
            break;
        GEntries[Record.Fragment][Record.SourceHash] = {File, static_cast<uint32_t>(At + sizeof(Record)), Record.Size, Record.Sum};
        At += sizeof(Record) + Record.Size;
        Count++;
    }
    return At;
}

}

uint64_t shaderpack::Hash(const void* Data, size_t Size)
{
    const unsigned char* In = static_cast<const unsigned char*>(Data);
    uint64_t Acc[8] = {P32_3, P64_1, P64_2, P64_3, P64_4, P32_2, P64_5, P32_1};
    constexpr size_t Stripe = 64, StripesPerBlock = (sizeof(Secret) - Stripe) / 8, Block = Stripe * StripesPerBlock;
    const size_t Blocks = (Size - 1) / Block;
    for (size_t b = 0; b < Blocks; b++)
    {
        for (size_t s = 0; s < StripesPerBlock; s++)
            Accumulate(Acc, In + b * Block + s * Stripe, Secret + s * 8);
        for (int i = 0; i < 8; i++)
            Acc[i] = (Acc[i] ^ (Acc[i] >> 47) ^ Read64(Secret + sizeof(Secret) - Stripe + i * 8)) * P32_1;
    }
    const size_t Stripes = (Size - 1 - Blocks * Block) / Stripe;
    for (size_t s = 0; s < Stripes; s++)
        Accumulate(Acc, In + Blocks * Block + s * Stripe, Secret + s * 8);
    Accumulate(Acc, In + Size - Stripe, Secret + sizeof(Secret) - Stripe - 7);

    uint64_t Result = Size * P64_1;
    for (int i = 0; i < 4; i++)
        Result += MulFold(Acc[i * 2] ^ Read64(Secret + 11 + i * 16), Acc[i * 2 + 1] ^ Read64(Secret + 11 + i * 16 + 8));
    Result ^= Result >> 37;
    Result *= 0x165667919E3779F9ull;
    return Result ^ (Result >> 32);
}

void shaderpack::Open()
{
    int Shipped = 0, Learned = 0;
    const SceUID Pack = sceIoOpen(ShippedPath, SCE_O_RDONLY, 0);
    if (Pack >= 0)
        Scan(Pack, static_cast<uint32_t>(sceIoLseek(Pack, 0, SCE_SEEK_END)), Shipped);
    GLearned = sceIoOpen(LearnedPath, SCE_O_RDWR | SCE_O_CREAT, 0666);
    uint32_t Damaged = 0;
    if (GLearned >= 0)
    {
        const uint32_t Size = static_cast<uint32_t>(sceIoLseek(GLearned, 0, SCE_SEEK_END));
        GLearnedEnd = Scan(GLearned, Size, Learned);
        // a write cut short by a crash or power loss: new shaders go over it
        Damaged = Size - GLearnedEnd;
    }
    VitaLog("shader pack: %d shaders shipped, %d compiled here before, %u damaged bytes dropped", Shipped, Learned, static_cast<unsigned>(Damaged));
}

bool shaderpack::Find(bool bFragment, uint64_t SourceHash, std::string& Out)
{
    const auto Found = GEntries[bFragment].find(SourceHash);
    if (Found == GEntries[bFragment].end())
        return false;
    const FEntry& Entry = Found->second;
    Out.resize(Entry.Size);
    if (ReadAt(Entry.File, Entry.Offset, &Out[0], Entry.Size) && Checksum(Out.data(), Entry.Size) == Entry.Sum)
        return true;
    VitaLog("shader pack: %s shader %016llx is damaged, compiling it again", bFragment ? "fragment" : "vertex", SourceHash);
    GEntries[bFragment].erase(Found);
    return false;
}

void shaderpack::Store(bool bFragment, uint64_t SourceHash, const void* Data, uint32_t Size)
{
    if (GLearned < 0 || !Size || Size > MaxShader)
        return;
    const FRecord Record = {PackMagic, bFragment ? 1u : 0u, SourceHash, Checksum(Data, Size), Size, 0};
    std::string Bytes(reinterpret_cast<const char*>(&Record), sizeof(Record));
    Bytes.append(static_cast<const char*>(Data), Size);
    if (sceIoPwrite(GLearned, Bytes.data(), Bytes.size(), GLearnedEnd) != static_cast<int>(Bytes.size()))
    {
        VitaLog("shader pack: could not write to %s", LearnedPath);
        return;
    }
    GEntries[bFragment][SourceHash] = {GLearned, static_cast<uint32_t>(GLearnedEnd + sizeof(Record)), Size, Record.Sum};
    GLearnedEnd += Bytes.size();
}
