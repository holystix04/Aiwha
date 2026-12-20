#pragma once

#include <cstdint>
#include <string>

// the compiled shaders: one pack shipped in the vpk, read in place, and one file on the card that shaders compiled on
// the device are appended to. every shader has a checksum, so a damaged one is compiled again instead of drawn with.
namespace shaderpack
{
// XXH3_64bits with the default secret and seed 0, as vitaGL names its cache files; only for more than 240 bytes
uint64_t Hash(const void* Data, size_t Size);

void Open();
// the serialized program for vitaGL's glShaderBinary, or false if it is not kept or its checksum is wrong
bool Find(bool bFragment, uint64_t SourceHash, std::string& Out);
void Store(bool bFragment, uint64_t SourceHash, const void* Data, uint32_t Size);
}
