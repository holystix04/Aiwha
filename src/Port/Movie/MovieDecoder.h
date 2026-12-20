// what the port's movie player needs from a decoder: frames as yuv 4:2:0 planes, due at a time from the start, and the
// sound as stereo floats at 44.1 khz. ffmpeg decodes the pc's .avi and .mpg files when the build has it.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

class FMovieDecoder
{
public:
    virtual ~FMovieDecoder() = default;

    virtual bool Open(const char* Path) = 0;
    // back to the first frame
    virtual void Rewind() = 0;

    virtual int GetWidth() const = 0;
    virtual int GetHeight() const = 0;

    // when the next frame is due, in seconds from the start of the movie. negative when there are no more.
    virtual double GetNextFrameTime() = 0;
    // decodes the next frame. false at the end of the file.
    virtual bool NextFrame() = 0;

    // appends one more packet of sound as stereo floats at 44.1 khz, all the tracks summed. false at the end.
    virtual bool ReadAudio(std::vector<float>& Out) = 0;
    virtual bool HasAudio() const = 0;

    // plane 0 is luma, 1 and 2 are half size chroma
    virtual const uint8_t* GetPlane(int Plane) const = 0;
    virtual int GetStride(int Plane) const = 0;
};
