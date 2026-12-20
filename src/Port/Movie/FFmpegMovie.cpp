// plays the pc release's movies through ffmpeg: microsoft mpeg-4 in .avi and mpeg-1 in .mpg. the pc game played them
// through directshow (WinMovie in WinDrv for the full screen ones, d3ddrv's codec 3 into textures).
#include "MovieDecoder.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <cstdio>
#include <deque>
#include <string>

namespace {

const int OutputRate = 44100;
const size_t MaxAudioPackets = 512;

class FFFmpegMovie : public FMovieDecoder
{
public:
    ~FFFmpegMovie() override { Close(); }

    bool Open(const char* InPath, int64_t InOffset, int64_t InSize) override
    {
        Close();
        Path = InPath;
        Offset = InOffset;
        Size = InSize;
        return Reopen();
    }

    // ffmpeg seeks these old files back to their start unreliably, so the file is opened again
    void Rewind() override { Reopen(); }

    int GetWidth() const override { return Width; }
    int GetHeight() const override { return Height; }

    double GetNextFrameTime() override
    {
        if (!bPending && !DecodeVideo())
            return -1.0;
        return PendingTime;
    }

    bool NextFrame() override
    {
        if (!bPending && !DecodeVideo())
            return false;
        bPending = false;
        // the decoder's own planes when they are already 4:2:0, else a converted copy
        const AVPixelFormat Format = static_cast<AVPixelFormat>(Frame->format);
        if (Format == AV_PIX_FMT_YUV420P || Format == AV_PIX_FMT_YUVJ420P)
        {
            for (int i = 0; i < 3; i++)
            {
                Planes[i] = Frame->data[i];
                Strides[i] = Frame->linesize[i];
            }
            return true;
        }
        Scaler = sws_getCachedContext(Scaler, Frame->width, Frame->height, Format, Width, Height, AV_PIX_FMT_YUV420P,
            SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!Scaler)
            return false;
        if (Converted.empty())
        {
            Converted.resize(static_cast<size_t>(av_image_get_buffer_size(AV_PIX_FMT_YUV420P, Width, Height, 1)));
            uint8_t* Data[4];
            int Lines[4];
            av_image_fill_arrays(Data, Lines, Converted.data(), AV_PIX_FMT_YUV420P, Width, Height, 1);
            for (int i = 0; i < 3; i++)
            {
                ConvertedPlanes[i] = Data[i];
                ConvertedStrides[i] = Lines[i];
            }
        }
        sws_scale(Scaler, Frame->data, Frame->linesize, 0, Frame->height, ConvertedPlanes, ConvertedStrides);
        for (int i = 0; i < 3; i++)
        {
            Planes[i] = ConvertedPlanes[i];
            Strides[i] = ConvertedStrides[i];
        }
        return true;
    }

    bool ReadAudio(std::vector<float>& Out) override
    {
        if (!Audio)
            return false;
        for (;;)
        {
            const int Got = avcodec_receive_frame(Audio, SoundFrame);
            if (Got == 0)
            {
                AppendSound(SoundFrame, Out);
                av_frame_unref(SoundFrame);
                return true;
            }
            if (Got == AVERROR_EOF)
                return false;
            if (AudioPackets.empty() && !ReadPacket())
            {
                if (bAudioDrained)
                    return false;
                avcodec_send_packet(Audio, nullptr);
                bAudioDrained = true;
                continue;
            }
            if (AudioPackets.empty())
                continue;
            AVPacket* Packet = AudioPackets.front();
            AudioPackets.pop_front();
            avcodec_send_packet(Audio, Packet);
            av_packet_free(&Packet);
        }
    }

    bool HasAudio() const override { return Audio != nullptr; }

    const uint8_t* GetPlane(int Plane) const override { return Planes[Plane]; }
    int GetStride(int Plane) const override { return Strides[Plane]; }

private:
    bool Reopen()
    {
        CloseStreams();
        if (Offset != 0 || Size >= 0)
            return OpenSlice();
        if (avformat_open_input(&Format, Path.c_str(), nullptr, nullptr) < 0)
            return false;
        return OpenStreams();
    }

    // a movie inside a disc image is read through its own io context
    bool OpenSlice()
    {
        Slice = fopen(Path.c_str(), "rb");
        if (!Slice)
            return false;
        SlicePosition = 0;
        const int BufferSize = 64 * 1024;
        uint8_t* Buffer = static_cast<uint8_t*>(av_malloc(BufferSize));
        Io = avio_alloc_context(Buffer, BufferSize, 0, this, &FFFmpegMovie::ReadSlice, nullptr, &FFFmpegMovie::SeekSlice);
        Format = avformat_alloc_context();
        if (!Io || !Format)
            return false;
        Format->pb = Io;
        if (avformat_open_input(&Format, nullptr, nullptr, nullptr) < 0)
            return false;
        return OpenStreams();
    }

    static int ReadSlice(void* Opaque, uint8_t* Buffer, int Bytes)
    {
        FFFmpegMovie* Self = static_cast<FFFmpegMovie*>(Opaque);
        if (Self->Size >= 0)
            Bytes = static_cast<int>(std::min<int64_t>(Bytes, Self->Size - Self->SlicePosition));
        if (Bytes <= 0)
            return AVERROR_EOF;
#if defined(_WIN32)
        if (_fseeki64(Self->Slice, Self->Offset + Self->SlicePosition, SEEK_SET) != 0)
#else
        if (fseeko(Self->Slice, Self->Offset + Self->SlicePosition, SEEK_SET) != 0)
#endif
            return AVERROR(EIO);
        const size_t Read = fread(Buffer, 1, static_cast<size_t>(Bytes), Self->Slice);
        Self->SlicePosition += static_cast<int64_t>(Read);
        return Read ? static_cast<int>(Read) : AVERROR_EOF;
    }

    static int64_t SeekSlice(void* Opaque, int64_t Position, int Whence)
    {
        FFFmpegMovie* Self = static_cast<FFFmpegMovie*>(Opaque);
        if (Whence & AVSEEK_SIZE)
            return Self->Size;
        Whence &= ~AVSEEK_FORCE;
        if (Whence == SEEK_CUR)
            Position += Self->SlicePosition;
        else if (Whence == SEEK_END)
            Position += Self->Size;
        Self->SlicePosition = Position;
        return Position;
    }

    bool OpenStreams()
    {
        if (avformat_find_stream_info(Format, nullptr) < 0)
            return false;
        VideoIndex = av_find_best_stream(Format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (VideoIndex < 0 || !OpenCodec(VideoIndex, Video))
            return false;
        Width = Video->width;
        Height = Video->height;
        AudioIndex = av_find_best_stream(Format, AVMEDIA_TYPE_AUDIO, -1, VideoIndex, nullptr, 0);
        if (AudioIndex >= 0 && !OpenCodec(AudioIndex, Audio))
            AudioIndex = -1;
        // the .mpg files start at about 0.4 s; the movie's clock starts at its first frame
        StartTime = Format->start_time != AV_NOPTS_VALUE ? Format->start_time / static_cast<double>(AV_TIME_BASE) : 0.0;
        Frame = av_frame_alloc();
        SoundFrame = av_frame_alloc();
        return Frame && SoundFrame;
    }

    bool OpenCodec(int Index, AVCodecContext*& Context)
    {
        const AVCodecParameters* Parameters = Format->streams[Index]->codecpar;
        const AVCodec* Codec = avcodec_find_decoder(Parameters->codec_id);
        if (!Codec)
            return false;
        Context = avcodec_alloc_context3(Codec);
        if (!Context || avcodec_parameters_to_context(Context, Parameters) < 0 || avcodec_open2(Context, Codec, nullptr) < 0)
        {
            avcodec_free_context(&Context);
            return false;
        }
        return true;
    }

    // one packet from the file into the queue of its stream; false at the end
    bool ReadPacket()
    {
        if (bEnd)
            return false;
        AVPacket* Packet = av_packet_alloc();
        while (av_read_frame(Format, Packet) >= 0)
        {
            if (Packet->stream_index == VideoIndex)
            {
                VideoPackets.push_back(Packet);
                return true;
            }
            if (Packet->stream_index == AudioIndex)
            {
                // a movie played without its sound never takes these, so only the last few seconds are kept
                if (AudioPackets.size() >= MaxAudioPackets)
                {
                    av_packet_free(&AudioPackets.front());
                    AudioPackets.pop_front();
                }
                AudioPackets.push_back(Packet);
                return true;
            }
            av_packet_unref(Packet);
        }
        av_packet_free(&Packet);
        bEnd = true;
        return false;
    }

    bool DecodeVideo()
    {
        for (;;)
        {
            const int Got = avcodec_receive_frame(Video, Frame);
            if (Got == 0)
            {
                const AVStream* Stream = Format->streams[VideoIndex];
                const int64_t Stamp = Frame->best_effort_timestamp != AV_NOPTS_VALUE ? Frame->best_effort_timestamp : Frame->pts;
                PendingTime = Stamp != AV_NOPTS_VALUE ? Stamp * av_q2d(Stream->time_base) - StartTime : LastTime + FrameStep();
                if (PendingTime < 0.0)
                    PendingTime = 0.0;
                LastTime = PendingTime;
                bPending = true;
                return true;
            }
            if (Got == AVERROR_EOF)
                return false;
            if (VideoPackets.empty() && !ReadPacket())
            {
                if (bVideoDrained)
                    return false;
                avcodec_send_packet(Video, nullptr);
                bVideoDrained = true;
                continue;
            }
            if (VideoPackets.empty())
                continue;
            AVPacket* Packet = VideoPackets.front();
            VideoPackets.pop_front();
            avcodec_send_packet(Video, Packet);
            av_packet_free(&Packet);
        }
    }

    double FrameStep() const
    {
        const AVRational Rate = Format->streams[VideoIndex]->avg_frame_rate;
        return Rate.num > 0 && Rate.den > 0 ? av_q2d(av_inv_q(Rate)) : 1.0 / 30.0;
    }

    void AppendSound(const AVFrame* Sound, std::vector<float>& Out)
    {
        if (!Resampler)
        {
            AVChannelLayout Stereo = AV_CHANNEL_LAYOUT_STEREO;
            if (swr_alloc_set_opts2(&Resampler, &Stereo, AV_SAMPLE_FMT_FLT, OutputRate, &Sound->ch_layout,
                    static_cast<AVSampleFormat>(Sound->format), Sound->sample_rate, 0, nullptr) < 0
                || swr_init(Resampler) < 0)
            {
                swr_free(&Resampler);
                return;
            }
        }
        const int Most = swr_get_out_samples(Resampler, Sound->nb_samples);
        if (Most <= 0)
            return;
        const size_t Start = Out.size();
        Out.resize(Start + static_cast<size_t>(Most) * 2);
        uint8_t* Target = reinterpret_cast<uint8_t*>(Out.data() + Start);
        const int Made = swr_convert(Resampler, &Target, Most, const_cast<const uint8_t**>(Sound->extended_data), Sound->nb_samples);
        Out.resize(Start + static_cast<size_t>(Made > 0 ? Made : 0) * 2);
    }

    void CloseStreams()
    {
        for (AVPacket* Packet : VideoPackets)
            av_packet_free(&Packet);
        for (AVPacket* Packet : AudioPackets)
            av_packet_free(&Packet);
        VideoPackets.clear();
        AudioPackets.clear();
        av_frame_free(&Frame);
        av_frame_free(&SoundFrame);
        avcodec_free_context(&Video);
        avcodec_free_context(&Audio);
        swr_free(&Resampler);
        avformat_close_input(&Format);
        if (Io)
        {
            av_freep(&Io->buffer);
            avio_context_free(&Io);
        }
        if (Slice)
            fclose(Slice);
        Slice = nullptr;
        VideoIndex = AudioIndex = -1;
        bPending = bEnd = bVideoDrained = bAudioDrained = false;
        LastTime = -1.0;
        for (int i = 0; i < 3; i++)
        {
            Planes[i] = nullptr;
            Strides[i] = 0;
        }
    }

    void Close()
    {
        CloseStreams();
        sws_freeContext(Scaler);
        Scaler = nullptr;
    }

    std::string Path;
    int64_t Offset = 0;
    int64_t Size = -1;
    FILE* Slice = nullptr;
    int64_t SlicePosition = 0;
    AVIOContext* Io = nullptr;
    AVFormatContext* Format = nullptr;
    AVCodecContext* Video = nullptr;
    AVCodecContext* Audio = nullptr;
    int VideoIndex = -1;
    int AudioIndex = -1;
    std::deque<AVPacket*> VideoPackets;
    std::deque<AVPacket*> AudioPackets;
    bool bEnd = false;
    bool bVideoDrained = false;
    bool bAudioDrained = false;
    AVFrame* Frame = nullptr;
    AVFrame* SoundFrame = nullptr;
    bool bPending = false;
    double PendingTime = 0.0;
    double LastTime = -1.0;
    double StartTime = 0.0;
    int Width = 0;
    int Height = 0;
    SwrContext* Resampler = nullptr;
    SwsContext* Scaler = nullptr;
    std::vector<uint8_t> Converted;
    uint8_t* ConvertedPlanes[4] = {};
    int ConvertedStrides[4] = {};
    const uint8_t* Planes[3] = {};
    int Strides[3] = {};
};

}

std::unique_ptr<FMovieDecoder> NewFFmpegMovie() { return std::make_unique<FFFmpegMovie>(); }
