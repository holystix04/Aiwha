// a movie played into a texture or the whole screen: the xbox's .xmv files by the port's own decoder, the pc's .avi and
// .mpg files through ffmpeg. a worker thread decodes, converts and feeds the sound, so a slow machine's game thread
// only copies the frame that is due.
#include "EngineClasses.h"
#include "UnMovie.h"
#include "XmvMovie.h"
#include "PortApp.h"
#include "PortMovieSound.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "PortProfile.h"

FPortMovieSound* GPortMovieSound = nullptr;

#if AIWHA_FFMPEG
std::unique_ptr<FMovieDecoder> NewFFmpegMovie();
#endif

std::unique_ptr<FMovieDecoder> NewMovieDecoder(const char* Path)
{
    const std::string Name(Path);
    const std::string Extension = Name.size() >= 4 ? Name.substr(Name.size() - 4) : std::string();
    if (Extension == ".xmv" || Extension == ".XMV")
        return std::make_unique<FXmvMovie>();
#if AIWHA_FFMPEG
    return NewFFmpegMovie();
#else
    return nullptr;
#endif
}

namespace {

void MovieSoundQueue(const float* Stereo, int Frames)
{
    if (GPortMovieSound)
        GPortMovieSound->Queue(Stereo, Frames);
}

int MovieSoundQueued() { return GPortMovieSound ? GPortMovieSound->Queued() : 0; }

void MovieSoundClear()
{
    if (GPortMovieSound)
        GPortMovieSound->Clear();
}

// bgra bytes from bt.601 limited range yuv. a chroma sample covers two pixels of a row, so its terms are worked out
// once per pair, and the luma term comes from a table.
void ConvertFrame(const FMovieDecoder& Decoder, BYTE* Pixels)
{
    static BYTE Clamp[1024];
    static INT LumaTerm[256];
    static bool bTablesReady = false;
    if (!bTablesReady)
    {
        for (INT i = 0; i < 1024; i++)
            Clamp[i] = static_cast<BYTE>(std::clamp(i - 384, 0, 255));
        for (INT i = 0; i < 256; i++)
            LumaTerm[i] = 298 * (i - 16);
        bTablesReady = true;
    }
    const BYTE* Table = Clamp + 384;
    const INT Width = Decoder.GetWidth(), Height = Decoder.GetHeight();
    const INT YStride = Decoder.GetStride(0), CStride = Decoder.GetStride(1);
    for (INT Y = 0; Y < Height; Y++)
    {
        const BYTE* Luma = Decoder.GetPlane(0) + Y * YStride;
        const BYTE* U = Decoder.GetPlane(1) + (Y >> 1) * CStride;
        const BYTE* V = Decoder.GetPlane(2) + (Y >> 1) * CStride;
        BYTE* Out = Pixels + Y * Width * 4;
        for (INT X = 0; X < Width; X += 2, Out += 8)
        {
            const INT Cu = U[X >> 1] - 128;
            const INT Cv = V[X >> 1] - 128;
            const INT Blue = 516 * Cu + 128, Green = -100 * Cu - 208 * Cv + 128, Red = 409 * Cv + 128;
            const INT L0 = LumaTerm[Luma[X]];
            Out[0] = Table[(L0 + Blue) >> 8];
            Out[1] = Table[(L0 + Green) >> 8];
            Out[2] = Table[(L0 + Red) >> 8];
            Out[3] = 255;
            if (X + 1 < Width)
            {
                const INT L1 = LumaTerm[Luma[X + 1]];
                Out[4] = Table[(L1 + Blue) >> 8];
                Out[5] = Table[(L1 + Green) >> 8];
                Out[6] = Table[(L1 + Red) >> 8];
                Out[7] = 255;
            }
        }
    }
}

class FPortMovie : public FMovie
{
public:
    FPortMovie(const FString& Filename, bool bInUseSound) : bUseSound(bInUseSound)
    {
        // loose, or a stretch of the disc image
        FString HostPath;
        SQWORD Offset = 0;
        INT Size = 0;
        bool bFound = appPortLocateFile(*Filename, HostPath, Offset, Size);
        // port: the pc's names for a movie the xbox release has as .xmv
        if (!bFound && Filename.Len() > 4 && Filename.Right(4).Caps() != TEXT(".XMV"))
            bFound = appPortLocateFile(*(Filename.Left(Filename.Len() - 4) + TEXT(".xmv")), HostPath, Offset, Size);
        if (bFound)
        {
            Owned = NewMovieDecoder(*HostPath);
            if (!Owned)
                GLog->Logf(NAME_Warning, TEXT("PortMovie: this build cannot play %s"), *Filename);
        }
        bOpen = Owned && Owned->Open(*HostPath, Offset, Size);
        if (!bOpen)
            GLog->Logf(NAME_Warning, TEXT("Couldn't open movie file: %s"), *Filename);
        else
            GLog->Logf(TEXT("PortMovie: %s opened, %ix%i%s"), *Filename, Decoder().GetWidth(), Decoder().GetHeight(),
                Decoder().HasAudio() ? TEXT(" with sound") : TEXT(""));
        Name = Filename;
        if (bOpen)
            Current.assign(static_cast<size_t>(Decoder().GetWidth()) * Decoder().GetHeight() * 4, 0);
    }
    ~FPortMovie() override
    {
        StopWorker();
        GLog->Logf(TEXT("PortMovie: %s closed"), *Name);
    }

    UBOOL Play(UBOOL LoopMovie) override
    {
        if (!bOpen)
            return 0;
        StopWorker();
        bLoop = LoopMovie != 0;
        bPlaying = 1;
        bPaused = 0;
        bStopAtEnd = false;
        bEnded = false;
        PlayTime = 0.0;
        bRestartPending = false;
        LastConverted = -1.0;
        Ready.clear();
        Decoder().Rewind();
        if (bUseSound)
            MovieSoundClear();
        StartTime = appSeconds();
        GLog->Logf(TEXT("PortMovie: %s playing%s"), *Name, bLoop ? TEXT(", looped") : TEXT(""));
        bStop = false;
        Worker = std::thread([this] { Work(); });
        return 1;
    }
    void Pause(UBOOL bPause) override
    {
        if (bPause && !bPaused)
            PauseTime = appSeconds();
        else if (!bPause && bPaused)
            StartTime += appSeconds() - PauseTime;
        bPaused = bPause;
        bWorkerPaused = bPause != 0;
    }
    UBOOL IsPaused() override { return bPaused; }
    void StopNow() override
    {
        if (bPlaying)
            GLog->Logf(TEXT("PortMovie: %s stopped"), *Name);
        bPlaying = 0;
        StopWorker();
        if (bUseSound)
            MovieSoundClear();
    }
    void StopAtEnd() override { bStopAtEnd = true; }
    UBOOL IsPlaying() override { return bPlaying; }
    INT GetWidth() override { return bOpen ? Decoder().GetWidth() : 0; }
    INT GetHeight() override { return bOpen ? Decoder().GetHeight() : 0; }
    void PreRender(void* RenderTarget, INT PosX, INT PosY) override {}

    void RenderToRGBAArray(BYTE* Pixels) override
    {
        FPortZone Zone(PZ_Movie);
        Advance();
        if (!Current.empty())
            memcpy(Pixels, Current.data(), Current.size());
        Stats.Shown++;
        LogStats();
    }

private:
    struct FFrame
    {
        DOUBLE Due = 0.0;     // seconds from the start of the movie
        bool bRestart = false; // the first frame after a loop back
        std::vector<BYTE> Pixels;
    };

    // takes the newest frame that is due. a decoder behind the clock holds the clock back instead of skipping.
    void Advance()
    {
        if (!bPlaying || bPaused)
            return;
        const DOUBLE Now = appSeconds();
        std::unique_lock<std::mutex> Lock(Mutex);
        while (!Ready.empty())
        {
            FFrame& Next = Ready.front();
            if (Next.bRestart)
            {
                StartTime = Now - Next.Due;
                Next.bRestart = false;
                bRestartPending = false;
            }
            if (Next.Due > Now - StartTime)
                break;
            Current.swap(Next.Pixels);
            Spare.push_back(std::move(Next.Pixels));
            Ready.pop_front();
        }
        // the clock keeps running with the sound; a worker behind it skips converting frames that would never show
        if (!bRestartPending)
            PlayTime = Now - StartTime;
        if (Ready.empty() && bEnded)
        {
            GLog->Logf(TEXT("PortMovie: %s reached its end"), *Name);
            bPlaying = 0;
        }
        Lock.unlock();
        Wake.notify_one();
    }

    void Work()
    {
        for (;;)
        {
            if (bUseSound && Decoder().HasAudio() && !bWorkerPaused)
                FeedAudio();
            std::unique_lock<std::mutex> Lock(Mutex);
            // a few frames ahead is enough; waking now and then keeps the sound fed
            Wake.wait_for(Lock, std::chrono::milliseconds(20), [this] { return bStop || Ready.size() < MaxReady; });
            if (bStop)
                return;
            if (Ready.size() >= MaxReady)
                continue;
            std::vector<BYTE> Pixels;
            if (!Spare.empty())
            {
                Pixels = std::move(Spare.back());
                Spare.pop_back();
            }
            Lock.unlock();

            bool bRestart = false;
            DOUBLE Due = Decoder().GetNextFrameTime();
            if (Due < 0.0)
            {
                if (!bLoop || bStopAtEnd)
                {
                    std::lock_guard<std::mutex> Guard(Mutex);
                    bEnded = true;
                    return;
                }
                Decoder().Rewind();
                Due = Decoder().GetNextFrameTime();
                bRestart = true;
                // the clock restarts when the game thread reaches this frame; until then nothing counts as late
                {
                    std::lock_guard<std::mutex> Guard(Mutex);
                    PlayTime = 0.0;
                    bRestartPending = true;
                }
                if (Due < 0.0)
                {
                    std::lock_guard<std::mutex> Guard(Mutex);
                    bEnded = true;
                    return;
                }
            }
            const DOUBLE DecodeStart = appSeconds();
            Decoder().NextFrame();
            const DOUBLE ConvertStart = appSeconds();
            // a frame whose successor is already due would be replaced before it is shown; it is decoded, since the
            // frames after it build on it, but not converted. a frame is converted anyway once the picture is a tenth
            // of a second old, so a decoder slower than the movie shows fewer frames instead of none.
            const DOUBLE Following = Decoder().GetNextFrameTime();
            bool bLate;
            {
                std::lock_guard<std::mutex> Guard(Mutex);
                bLate = !bRestart && Following >= 0.0 && Following <= PlayTime && Due - LastConverted < 0.1;
            }
            if (bLate)
            {
                std::lock_guard<std::mutex> Guard(Mutex);
                Stats.DecodeTime += ConvertStart - DecodeStart;
                Stats.Decoded++;
                Stats.Skipped++;
                if (!Pixels.empty())
                    Spare.push_back(std::move(Pixels));
                continue;
            }
            LastConverted = Due;
            Pixels.resize(static_cast<size_t>(Decoder().GetWidth()) * Decoder().GetHeight() * 4);
            ConvertFrame(Decoder(), Pixels.data());
            const DOUBLE End = appSeconds();

            std::lock_guard<std::mutex> Guard(Mutex);
            Stats.DecodeTime += ConvertStart - DecodeStart;
            Stats.ConvertTime += End - ConvertStart;
            Stats.Decoded++;
            Stats.Converted++;
            FFrame Frame;
            Frame.Due = Due;
            Frame.bRestart = bRestart;
            Frame.Pixels = std::move(Pixels);
            Ready.push_back(std::move(Frame));
        }
    }

    void StopWorker()
    {
        if (!Worker.joinable())
            return;
        {
            std::lock_guard<std::mutex> Guard(Mutex);
            bStop = true;
        }
        Wake.notify_one();
        Worker.join();
    }

    // keeps about a second queued, enough to ride over a packet boundary
    void FeedAudio()
    {
        std::vector<float> Samples;
        while (MovieSoundQueued() + static_cast<int>(Samples.size() / 2) < 44100 && Decoder().ReadAudio(Samples))
        {
        }
        if (!Samples.empty())
            MovieSoundQueue(Samples.data(), static_cast<int>(Samples.size() / 2));
    }

    // port: where a slow machine's movie time goes, once every two seconds
    void LogStats()
    {
        const DOUBLE Now = appSeconds();
        if (Stats.Since == 0.0)
            Stats.Since = Now;
        const DOUBLE Span = Now - Stats.Since;
        if (Span < 2.0)
            return;
        std::lock_guard<std::mutex> Guard(Mutex);
        GLog->Logf(TEXT("PortMovie: %s %.1f shown/s, %.1f decoded/s, decode %.1f ms/frame, convert %.1f ms/frame (worker), %i late frames not converted"),
            *Name, Stats.Shown / Span, Stats.Decoded / Span, Stats.Decoded ? Stats.DecodeTime * 1000.0 / Stats.Decoded : 0.0,
            Stats.Converted ? Stats.ConvertTime * 1000.0 / Stats.Converted : 0.0, Stats.Skipped);
        Stats = FStats();
        Stats.Since = Now;
    }

    static const size_t MaxReady = 3;
    FMovieDecoder& Decoder() { return *Owned; }
    const FMovieDecoder& Decoder() const { return *Owned; }

    bool bUseSound = false;
    std::unique_ptr<FMovieDecoder> Owned;
    bool bOpen = false;
    std::atomic<bool> bLoop{false};
    UBOOL bPlaying = 0;
    UBOOL bPaused = 0;
    std::atomic<bool> bStopAtEnd{false};
    std::atomic<bool> bWorkerPaused{false};
    DOUBLE StartTime = 0.0;
    DOUBLE PauseTime = 0.0;
    FString Name;

    // shared with the worker, under Mutex
    std::thread Worker;
    std::mutex Mutex;
    std::condition_variable Wake;
    bool bStop = false;
    bool bEnded = false;
    DOUBLE PlayTime = 0.0; // seconds into the movie at the last draw
    bool bRestartPending = false; // the worker looped back and the game thread has not reached the first frame yet
    DOUBLE LastConverted = -1.0;  // the movie time of the last frame the worker converted
    std::deque<FFrame> Ready;
    std::vector<std::vector<BYTE>> Spare;
    std::vector<BYTE> Current;
    struct FStats
    {
        DOUBLE Since = 0.0;
        DOUBLE DecodeTime = 0.0;
        DOUBLE ConvertTime = 0.0;
        INT Decoded = 0;
        INT Converted = 0;
        INT Shown = 0;
        INT Skipped = 0;
    } Stats;
};

}

FMovie* NewPortMovie(const FString& Filename, UBOOL bUseSound) { return new FPortMovie(Filename, bUseSound != 0); }
