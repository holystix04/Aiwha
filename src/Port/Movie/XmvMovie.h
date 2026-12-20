// plays an xbox .xmv movie: a wmv2 video stream in the xmv container. decoding follows the game's own decoder.
#pragma once

#include "MovieDecoder.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

class FXmvMovie : public FMovieDecoder
{
public:
    FXmvMovie();
    ~FXmvMovie() override;

    bool Open(const char* Path, int64_t Offset = 0, int64_t Size = -1) override;
    void Close();
    void Rewind() override;

    int GetWidth() const override;
    int GetHeight() const override;

    double GetNextFrameTime() override;
    bool NextFrame() override;

    bool ReadAudio(std::vector<float>& Out) override;
    bool HasAudio() const override;

    const uint8_t* GetPlane(int Plane) const override;
    int GetStride(int Plane) const override;

private:
    struct FImpl;
    std::unique_ptr<FImpl> Impl;
    std::vector<uint8_t> Bytes; // the whole movie
};
