// plays an xbox .xmv movie: a wmv2 video stream in the xmv container. decoding follows the game's own decoder.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

class FXmvMovie
{
public:
    FXmvMovie();
    ~FXmvMovie();

    // the movie is Size bytes at Offset in the file (a file inside a disc image), or the whole file when Size is negative
    bool Open(const char* Path, int64_t Offset = 0, int64_t Size = -1);
    void Close();
    // back to the first frame
    void Rewind();

    int GetWidth() const;
    int GetHeight() const;

    // when the next frame is due, in seconds from the start of the movie. negative when there are no more.
    double GetNextFrameTime();

    // decodes the next frame. false at the end of the file.
    bool NextFrame();

    // appends one more packet of sound as stereo floats, all the tracks summed. false at the end of the file.
    bool ReadAudio(std::vector<float>& Out);
    bool HasAudio() const;

    // plane 0 is luma, 1 and 2 are half size chroma
    const uint8_t* GetPlane(int Plane) const;
    int GetStride(int Plane) const;

private:
    struct FImpl;
    std::unique_ptr<FImpl> Impl;
    int64_t MapLead = 0; // the bytes mapped ahead of the movie, to start the mapping on a page
};
