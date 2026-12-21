// the pc release's audio device, ALAudio.dll, on openal soft. it plays the sounds the pc's packages hold as wave data,
// streams the music from ..\Music as ogg vorbis, and gives the reverb and occlusion the pc asked of eax through efx.
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnAudio.h"
#include "PortMovieSound.h"
#include <AL/al.h>
#include <AL/alc.h>
#include <AL/alext.h>
#include <AL/efx.h>
#include <vorbis/vorbisfile.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// unreal units to the metres the pc gave openal
static const FLOAT UnitScale = 0.01f;
// as the pc: a stream is decoded in chunks of 64 kb into four buffers
static const INT StreamChunkBytes = 0x10000;
static const INT StreamBuffers = 4;
// port: chunks the stream thread keeps decoded ahead of the source
static const size_t StreamReadyAhead = 2;
static const INT MovieRate = 44100;

// efx, found at init when the device has it
static LPALGENEFFECTS palGenEffects;
static LPALDELETEEFFECTS palDeleteEffects;
static LPALEFFECTI palEffecti;
static LPALEFFECTF palEffectf;
static LPALEFFECTFV palEffectfv;
static LPALGENAUXILIARYEFFECTSLOTS palGenAuxiliaryEffectSlots;
static LPALDELETEAUXILIARYEFFECTSLOTS palDeleteAuxiliaryEffectSlots;
static LPALAUXILIARYEFFECTSLOTI palAuxiliaryEffectSloti;
static LPALGENFILTERS palGenFilters;
static LPALDELETEFILTERS palDeleteFilters;
static LPALFILTERI palFilteri;
static LPALFILTERF palFilterf;

static bool LoadEfx()
{
    const auto Get = [](const char* Name) { return alGetProcAddress(Name); };
    palGenEffects = reinterpret_cast<LPALGENEFFECTS>(Get("alGenEffects"));
    palDeleteEffects = reinterpret_cast<LPALDELETEEFFECTS>(Get("alDeleteEffects"));
    palEffecti = reinterpret_cast<LPALEFFECTI>(Get("alEffecti"));
    palEffectf = reinterpret_cast<LPALEFFECTF>(Get("alEffectf"));
    palEffectfv = reinterpret_cast<LPALEFFECTFV>(Get("alEffectfv"));
    palGenAuxiliaryEffectSlots = reinterpret_cast<LPALGENAUXILIARYEFFECTSLOTS>(Get("alGenAuxiliaryEffectSlots"));
    palDeleteAuxiliaryEffectSlots = reinterpret_cast<LPALDELETEAUXILIARYEFFECTSLOTS>(Get("alDeleteAuxiliaryEffectSlots"));
    palAuxiliaryEffectSloti = reinterpret_cast<LPALAUXILIARYEFFECTSLOTI>(Get("alAuxiliaryEffectSloti"));
    palGenFilters = reinterpret_cast<LPALGENFILTERS>(Get("alGenFilters"));
    palDeleteFilters = reinterpret_cast<LPALDELETEFILTERS>(Get("alDeleteFilters"));
    palFilteri = reinterpret_cast<LPALFILTERI>(Get("alFilteri"));
    palFilterf = reinterpret_cast<LPALFILTERF>(Get("alFilterf"));
    return palGenEffects && palDeleteEffects && palEffecti && palEffectf && palEffectfv && palGenAuxiliaryEffectSlots
        && palDeleteAuxiliaryEffectSlots && palAuxiliaryEffectSloti && palGenFilters && palDeleteFilters && palFilteri && palFilterf;
}

// as the pc's alError: logs and clears the error, and says whether there was one
static bool ALFailed(const TCHAR* Where)
{
    const ALenum Error = alGetError();
    if (Error == AL_NO_ERROR)
        return false;
    GLog->Logf(TEXT("ALAudio: %s: %s"), Where, alGetString(Error));
    return true;
}

// millibels, as eax took its levels, to a gain
static FLOAT MbToGain(FLOAT Mb)
{
    return powf(10.f, Mb / 2000.f);
}

// a world vector in openal's axes: as the pc, x, z, y. swapping y and z also turns unreal's left handed axes right handed.
static void ToAL(const FVector& V, FLOAT Scale, ALfloat* Out)
{
    Out[0] = V.X * Scale;
    Out[1] = V.Z * Scale;
    Out[2] = V.Y * Scale;
}

// the parts of a riff wave the pc read with FWaveModInfo::ReadWaveInfo
struct FWaveInfo
{
    INT Channels = 0;
    INT Rate = 0;
    INT Bits = 0;
    const BYTE* Samples = nullptr;
    INT Bytes = 0;
};

static DWORD ReadDword(const BYTE* P) { DWORD V; memcpy(&V, P, 4); return V; }
static _WORD ReadWord(const BYTE* P) { _WORD V; memcpy(&V, P, 2); return V; }

// pcm only: the pc gave openal 8 or 16 bit pcm and nothing else
static bool ReadWaveInfo(const TArray<BYTE>& Data, FWaveInfo& Info)
{
    const BYTE* Base = Data.GetData();
    const INT Size = Data.Num();
    if (Size < 12 || memcmp(Base, "RIFF", 4) || memcmp(Base + 8, "WAVE", 4))
        return false;
    bool bFormat = false;
    for (INT At = 12; At + 8 <= Size;)
    {
        const DWORD Length = ReadDword(Base + At + 4);
        const BYTE* Body = Base + At + 8;
        const INT Available = Size - (At + 8);
        if (!memcmp(Base + At, "fmt ", 4) && Length >= 16 && Available >= 16)
        {
            if (ReadWord(Body) != 1)
                return false;
            Info.Channels = ReadWord(Body + 2);
            Info.Rate = static_cast<INT>(ReadDword(Body + 4));
            Info.Bits = ReadWord(Body + 14);
            bFormat = true;
        }
        else if (!memcmp(Base + At, "data", 4))
        {
            Info.Samples = Body;
            Info.Bytes = static_cast<INT>(Min<DWORD>(Length, static_cast<DWORD>(Available)));
        }
        if (Length > static_cast<DWORD>(Available))
            break;
        At += 8 + static_cast<INT>(Length) + (Length & 1);
    }
    return bFormat && Info.Samples && (Info.Channels == 1 || Info.Channels == 2) && (Info.Bits == 8 || Info.Bits == 16) && Info.Rate > 0;
}

// an ogg vorbis file, decoded a chunk at a time
struct FALStream
{
    FILE* File = nullptr;
    OggVorbis_File Vorbis;
    bool bOpen = false;
    bool bLoop = false;
    ALenum Format = AL_FORMAT_MONO16;
    INT Rate = 0;
    FLOAT Duration = 0.f;

    // filled by the stream thread, taken by the game thread
    std::mutex Lock;
    std::deque<std::vector<char>> Ready;
    // the decoder is at the end and adds nothing more
    bool bEnded = false;
    std::atomic<bool> bStopped{ false };

    ~FALStream()
    {
        if (bOpen)
            ov_clear(&Vorbis);
        else if (File)
            fclose(File);
    }

    bool Open(const FString& HostPath, bool bInLoop)
    {
        File = fopen(*HostPath, "rb");
        if (!File)
            return false;
        bLoop = bInLoop;
        if (ov_open_callbacks(File, &Vorbis, nullptr, 0, OV_CALLBACKS_DEFAULT) < 0)
            return false;
        bOpen = true;
        const vorbis_info* Info = ov_info(&Vorbis, -1);
        if (!Info || (Info->channels != 1 && Info->channels != 2))
            return false;
        Format = Info->channels == 2 ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16;
        Rate = static_cast<INT>(Info->rate);
        const double Total = ov_time_total(&Vorbis, -1);
        Duration = Total > 0.0 ? static_cast<FLOAT>(Total) : 0.f;
        return true;
    }

    // as the pc's stream thread: a chunk of 16 bit samples, the file starting over at its end when it loops. the
    // pc padded the last chunk with silence; port: it is cut short instead, so a sound that ends stops on time.
    void DecodeChunk()
    {
        std::vector<char> Chunk(StreamChunkBytes);
        INT Filled = 0;
        bool bAtEnd = false;
        bool bRewound = false;
        while (Filled < StreamChunkBytes)
        {
            int Section = 0;
            const long Got = ov_read(&Vorbis, Chunk.data() + Filled, StreamChunkBytes - Filled, 0, 2, 1, &Section);
            if (Got > 0)
            {
                Filled += static_cast<INT>(Got);
                bRewound = false;
                continue;
            }
            if (Got == OV_HOLE)
                continue;
            // the end, or a file that cannot be read on: a loop starts over once, unless nothing came since the last time
            if (Got == 0 && bLoop && !bRewound && ov_raw_seek(&Vorbis, 0) == 0)
            {
                bRewound = true;
                continue;
            }
            bAtEnd = true;
            break;
        }
        Chunk.resize(Filled);
        std::lock_guard<std::mutex> Guard(Lock);
        if (Filled)
            Ready.push_back(std::move(Chunk));
        if (bAtEnd)
            bEnded = true;
    }

    bool NeedsChunk()
    {
        std::lock_guard<std::mutex> Guard(Lock);
        return !bEnded && Ready.size() < StreamReadyAhead;
    }

    bool TakeChunk(std::vector<char>& Out)
    {
        std::lock_guard<std::mutex> Guard(Lock);
        if (Ready.empty())
            return false;
        Out = std::move(Ready.front());
        Ready.pop_front();
        return true;
    }

    // nothing more will come
    bool Drained()
    {
        std::lock_guard<std::mutex> Guard(Lock);
        return bEnded && Ready.empty();
    }
};

// as the pc's FALAudioStreamManager: one thread keeps every playing stream decoded ahead
class FALStreamThread
{
public:
    void Start()
    {
        bQuit = false;
        Thread = std::thread([this] { Run(); });
    }
    void Stop()
    {
        {
            std::lock_guard<std::mutex> Guard(Lock);
            bQuit = true;
        }
        Wake.notify_one();
        if (Thread.joinable())
            Thread.join();
        Streams.clear();
    }
    void Add(const std::shared_ptr<FALStream>& Stream)
    {
        {
            std::lock_guard<std::mutex> Guard(Lock);
            Streams.push_back(Stream);
        }
        Wake.notify_one();
    }
    void Poke() { Wake.notify_one(); }

private:
    void Run()
    {
        std::vector<std::shared_ptr<FALStream>> Work;
        for (;;)
        {
            {
                std::unique_lock<std::mutex> Lock_(Lock);
                Wake.wait_for(Lock_, std::chrono::milliseconds(20));
                if (bQuit)
                    return;
                Streams.erase(std::remove_if(Streams.begin(), Streams.end(),
                    [](const std::shared_ptr<FALStream>& S) { return S->bStopped.load() || S->Drained(); }), Streams.end());
                Work = Streams;
            }
            for (const std::shared_ptr<FALStream>& Stream : Work)
                while (!Stream->bStopped.load() && Stream->NeedsChunk())
                    Stream->DecodeChunk();
            Work.clear();
        }
    }

    std::thread Thread;
    std::mutex Lock;
    std::condition_variable Wake;
    std::vector<std::shared_ptr<FALStream>> Streams;
    bool bQuit = false;
};

// what RegisterSound made of a sound: a buffer, or for a streamed sound the file to open when it plays
struct FALSoundBuffer
{
    USound* Sound = nullptr;
    ALuint Buffer = 0;
    FLOAT Duration = 0.f;
    bool bStream = false;
    FString HostPath;
};

class UALAudioSubsystem;

// a movie's sound: a source of its own, fed from the movie's thread
struct FALMovieSound : FPortMovieSound
{
    ALuint Source = 0;
    std::mutex Lock;
    std::deque<std::pair<ALuint, int>> Queue_;
    std::vector<ALuint> Free;
    std::vector<short> Scratch;

    void Init()
    {
        alGenSources(1, &Source);
        if (ALFailed(TEXT("movie source")))
        {
            Source = 0;
            return;
        }
        alSourcei(Source, AL_SOURCE_RELATIVE, AL_TRUE);
        alSource3f(Source, AL_POSITION, 0.f, 0.f, 0.f);
        alSourcef(Source, AL_ROLLOFF_FACTOR, 0.f);
    }
    void Shutdown()
    {
        Clear();
        std::lock_guard<std::mutex> Guard(Lock);
        if (Source)
            alDeleteSources(1, &Source);
        Source = 0;
        if (!Free.empty())
            alDeleteBuffers(static_cast<ALsizei>(Free.size()), Free.data());
        Free.clear();
    }
    // buffers played out go back to the free list
    void Reclaim()
    {
        ALint Processed = 0;
        alGetSourcei(Source, AL_BUFFERS_PROCESSED, &Processed);
        for (; Processed > 0 && !Queue_.empty(); Processed--)
        {
            ALuint Buffer = 0;
            alSourceUnqueueBuffers(Source, 1, &Buffer);
            Queue_.pop_front();
            Free.push_back(Buffer);
        }
    }
    void Queue(const float* Stereo, int Frames) override
    {
        std::lock_guard<std::mutex> Guard(Lock);
        if (!Source || Frames <= 0)
            return;
        Reclaim();
        Scratch.resize(static_cast<size_t>(Frames) * 2);
        for (size_t i = 0; i < Scratch.size(); i++)
            Scratch[i] = static_cast<short>(std::clamp(Stereo[i], -1.f, 1.f) * 32767.f);
        ALuint Buffer = 0;
        if (!Free.empty())
        {
            Buffer = Free.back();
            Free.pop_back();
        }
        else
            alGenBuffers(1, &Buffer);
        alBufferData(Buffer, AL_FORMAT_STEREO16, Scratch.data(), static_cast<ALsizei>(Scratch.size() * sizeof(short)), MovieRate);
        alSourceQueueBuffers(Source, 1, &Buffer);
        Queue_.emplace_back(Buffer, Frames);
        ALint State = 0;
        alGetSourcei(Source, AL_SOURCE_STATE, &State);
        if (State != AL_PLAYING)
            alSourcePlay(Source);
    }
    int Queued() override
    {
        std::lock_guard<std::mutex> Guard(Lock);
        if (!Source)
            return 0;
        Reclaim();
        int Frames = 0;
        for (const auto& Entry : Queue_)
            Frames += Entry.second;
        ALint Offset = 0;
        alGetSourcei(Source, AL_SAMPLE_OFFSET, &Offset);
        return Max(0, Frames - Offset);
    }
    void Clear() override
    {
        std::lock_guard<std::mutex> Guard(Lock);
        if (!Source)
            return;
        alSourceStop(Source);
        alSourcei(Source, AL_BUFFER, 0);
        for (const auto& Entry : Queue_)
            Free.push_back(Entry.first);
        Queue_.clear();
    }
};

class FALSource : public FAbstractSource
{
public:
    ALuint Source = 0;
    // the sound's handle when it played, so the buffer is known after the sound lets go
    INT BufferHandle = 0;
    std::shared_ptr<FALStream> Stream;
    // the stream's buffers, made once and reused
    ALuint Chunks[StreamBuffers] = {};
    std::vector<ALuint> FreeChunks;
    // the occlusion filters for the direct sound and the reverb send
    ALuint DirectFilter = 0;
    ALuint SendFilter = 0;

    FALSource(UAudioSubsystem* InAudio) : FAbstractSource(InAudio) {}

    UALAudioSubsystem* Subsystem() const;
    bool Create();
    void Destroy();

    void Clear() override
    {
        DetachBuffers();
        BufferHandle = 0;
        FAbstractSource::Clear();
    }
    // as the pc's 0x10004f90
    UBOOL Play() override
    {
        alSourcePlay(Source);
        bPaused = 0;
        Unknown34 = 1;
        return 1;
    }
    UBOOL Pause(UBOOL bPause) override
    {
        bPaused = bPause;
        if (!bPause)
            return Play();
        alSourcePause(Source);
        return 1;
    }
    // as the pc's 0x10006760
    UBOOL Stop() override
    {
        if (!bInUse)
            return 0;
        Clear();
        return 1;
    }
    UBOOL IsPlaying() override { return bInUse && Sound && !IsFinished(); }
    // as the pc's 0x10005010: a stream plays until a fade with flag 0x4000 takes it to silence. port: a stream that
    // reached its end is finished when its last buffer has played.
    UBOOL IsFinished() override
    {
        if (Stream && !Stream->Drained())
            return (Flags & 0x4000) && VolumeMultiplier <= 1e-4f && FadeState != 1;
        if (!Stream && (Flags & 2))
            return 0;
        ALint State = AL_STOPPED;
        alGetSourcei(Source, AL_SOURCE_STATE, &State);
        return State == AL_STOPPED;
    }
    UBOOL IsPaused() override { return bPaused; }
    UBOOL IsQueued() override { return 0; }
    UBOOL Update(FLOAT DeltaTime) override;

    // the gain, place, reach and occlusion, as PlaySource and Update set them
    void SetGain();
    void SetPlace(bool bStart);
    void SetOcclusion(FLOAT Ratio);
    void Refill();
    void DetachBuffers();
};

// the subsystem the periodic callback updates
static class UALAudioSubsystem* GALAudio;
static void UpdateVoicesWhileBusy();

class UALAudioSubsystem : public UAudioSubsystem
{
    DECLARE_CLASS(UALAudioSubsystem, UAudioSubsystem, 0x4, UObject)
public:
    // config properties, as the pc's; no initializers, so the ini's values are kept
    INT Channels;
    UBOOL UseEAX;
    UBOOL Use3DSound;
    UBOOL LowQualitySound;
    INT SelectedEAXVersion;
    FLOAT DopplerFactor;
    // as the pc's: the first start on a device without eax 3 turns 3d sound and eax off, and sets it once it has
    UBOOL NotFirstAudioRun;
    // as the pc's: no sound at all
    UBOOL DisableGameSound;

    FListener PortListeners[4];
    std::vector<FALSource*> Voices;
    FALSource* Transient = nullptr;
    std::vector<FALSoundBuffer> Buffers;
    std::vector<INT> FreeHandles;
    ALCdevice* Device = nullptr;
    ALCcontext* Context = nullptr;
    // the eax version the pc would have used (its 0x284): 3 or 2 as SelectedEAXVersion asks, when efx gives the
    // reverb, else 0
    INT EAXVersion = 0;
    // the pc's GetAudioCaps (0x100056d0) asked the device for the highest eax it had (its 0x288). port: efx stands in
    // for eax 3, so a device with efx has 3 and one without has none.
    INT CapsEAXVersion = 0;
    ALuint Effect = 0;
    ALuint EffectSlot = 0;
    FALStreamThread StreamThread;
    FALMovieSound MovieSound;

    void StaticConstructor()
    {
        UClass* Class = GetClass();
        const auto Offset = [&](void* Member)
        {
            return static_cast<INT>(reinterpret_cast<BYTE*>(Member) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this)));
        };
        const auto Float = [&](const TCHAR* Name, FLOAT& Member)
        {
            new(Class, Name, RF_Public) UFloatProperty(Offset(&Member), TEXT("ALAudio"), CPF_Config);
        };
        const auto Int = [&](const TCHAR* Name, INT& Member)
        {
            new(Class, Name, RF_Public) UIntProperty(Offset(&Member), TEXT("ALAudio"), CPF_Config);
        };
        const auto Bool = [&](const TCHAR* Name, UBOOL& Member)
        {
            new(Class, Name, RF_Public) UBoolProperty(Offset(&Member), TEXT("ALAudio"), CPF_Config);
        };
        Bool(TEXT("NotFirstAudioRun"), NotFirstAudioRun);
        Bool(TEXT("DisableGameSound"), DisableGameSound);
        Bool(TEXT("DisablePlaySound"), bDisablePlaySound);
        Float(TEXT("MusicVolume"), MusicVolume);
        Float(TEXT("SoundVolume"), SoundVolume);
        Float(TEXT("VoiceVolume"), VoiceVolume);
        Int(TEXT("Channels"), Channels);
        Bool(TEXT("UseEAX"), UseEAX);
        Bool(TEXT("Use3DSound"), Use3DSound);
        Bool(TEXT("LowQualitySound"), LowQualitySound);
        Int(TEXT("SelectedEAXVersion"), SelectedEAXVersion);
        Float(TEXT("DopplerFactor"), DopplerFactor);
        Float(TEXT("DuckMusicMultiplier"), DuckLevels[0]);
        Float(TEXT("DuckVoiceMultiplier"), DuckLevels[1]);
        Float(TEXT("DuckSFXMultiplier"), DuckLevels[2]);
        Float(TEXT("DuckFadeIn"), DuckAttackTime);
        Float(TEXT("DuckFadeOut"), DuckReleaseTime);
        Float(TEXT("ForceClampSFXRadius"), MaxRadius[0]);
        Float(TEXT("ForceClampAmbientRadius"), MaxRadius[1]);
        Float(TEXT("ForceClampVoiceRadius"), MaxRadius[2]);
    }

    // as the pc's 0x10007560, without its driver choices (UseDefaultDriver, CompatibilityMode and Use3DSound picked
    // between openal32.dll's DirectSound3D, DirectSound and MMSYSTEM devices): openal soft picks the output
    UBOOL Init() override
    {
        if (DisableGameSound)
        {
            GLog->Logf(TEXT("-------------------------------"));
            GLog->Logf(TEXT("DisableGameSound = TRUE"));
            GLog->Logf(TEXT("Game will have no sound!!!"));
            return 0;
        }
        Device = alcOpenDevice(nullptr);
        if (!Device)
        {
            GLog->Logf(TEXT("ALAudio: no sound device"));
            return 0;
        }
        const bool bEfx = alcIsExtensionPresent(Device, "ALC_EXT_EFX") == ALC_TRUE;
        CapsEAXVersion = bEfx ? 3 : 0;
        // as the pc: eax needs 3d sound. on the first start with a device short of eax 3 both go off, the channels go
        // down to 16, and the four are kept in the ini.
        if (UseEAX)
            Use3DSound = 1;
        if (!NotFirstAudioRun && CapsEAXVersion < 3)
        {
            Use3DSound = 0;
            UseEAX = 0;
            NotFirstAudioRun = 1;
            Channels = 16;
            const TCHAR* Section = GetClass()->GetPathName();
            GConfig->SetBool(Section, TEXT("NotFirstAudioRun"), 1);
            GConfig->SetBool(Section, TEXT("Use3DSound"), Use3DSound);
            GConfig->SetBool(Section, TEXT("UseEAX"), UseEAX);
            GConfig->SetInt(Section, TEXT("Channels"), Channels);
        }
        const ALCint Attributes[] = { ALC_MAX_AUXILIARY_SENDS, 1, 0 };
        Context = alcCreateContext(Device, bEfx ? Attributes : nullptr);
        if (!Context || !alcMakeContextCurrent(Context))
        {
            GLog->Logf(TEXT("ALAudio: no context"));
            Shutdown();
            return 0;
        }
        GLog->Logf(TEXT("ALAudio: %s, %s, %s"), alGetString(AL_VENDOR), alGetString(AL_RENDERER), alGetString(AL_VERSION));

        // as the pc: up to 32 voices and a spare. port: a missing Channels key would leave none.
        if (Channels <= 0)
            Channels = 32;
        Transient = new FALSource(this);
        if (!Transient->Create())
        {
            Shutdown();
            return 0;
        }
        for (INT i = 0; i < Min(Channels, 32); i++)
        {
            FALSource* Voice = new FALSource(this);
            if (!Voice->Create())
            {
                delete Voice;
                break;
            }
            Voices.push_back(Voice);
        }
        if (Voices.empty())
        {
            GLog->Logf(TEXT("ALAudio: no sources"));
            Shutdown();
            return 0;
        }
        GLog->Logf(TEXT("ALAudio: %i sources"), static_cast<INT>(Voices.size()));
        alDistanceModel(AL_INVERSE_DISTANCE_CLAMPED);
        // as the pc, the ini's factor as it is. neither the pc nor the port gives sources a velocity, so it changes
        // nothing that is heard. a negative factor was an error the pc's openal ignored.
        if (DopplerFactor >= 0.f)
            alDopplerFactor(DopplerFactor);

        // as the pc: eax 3 when the device has it and SelectedEAXVersion is over 2, else eax 2 when it is over 1, and
        // UseEAX goes off without either. port: efx stands in for both. its reverb takes the zone's i3dl2 settings
        // (eax 2's share of them under eax 2) and its filters the occlusion.
        EAXVersion = 0;
        if (CapsEAXVersion >= 3 && LoadEfx())
            EAXVersion = SelectedEAXVersion > 2 ? 3 : SelectedEAXVersion > 1 ? 2 : 0;
        if (EAXVersion < 2)
            UseEAX = 0;
        if (EAXVersion && UseEAX)
            CreateReverb();
        if (EffectSlot)
            GLog->Logf(TEXT("ALAudio: using EAX %i"), EAXVersion);

        UAudioSubsystem::Init();
        for (INT i = 0; i < static_cast<INT>(ARRAY_COUNT(PortListeners)); i++)
        {
            PortListeners[i].Init(this, i);
            Listeners.AddItem(&PortListeners[i]);
        }
        StreamThread.Start();
        MovieSound.Init();
        GPortMovieSound = &MovieSound;
        GAudioSubsystem = this;
        // as the pc (FEngineSystemsUpdate::Add of 0x10004320, every 0.02 s): while packages load or a game saves,
        // which can take seconds without a tick, the voices are updated with no time passing, so music and other
        // streams go on being fed
        GALAudio = this;
        GPeriodicCallbacks.Callbacks.AddUniqueItem(&UpdateVoicesWhileBusy);
        GPeriodicCallbacks.Interval = 0.02;
        return 1;
    }

    void CreateReverb()
    {
        palGenEffects(1, &Effect);
        palEffecti(Effect, AL_EFFECT_TYPE, AL_EFFECT_EAXREVERB);
        palGenAuxiliaryEffectSlots(1, &EffectSlot);
        if (ALFailed(TEXT("creating the reverb")))
        {
            if (EffectSlot)
                palDeleteAuxiliaryEffectSlots(1, &EffectSlot);
            if (Effect)
                palDeleteEffects(1, &Effect);
            Effect = EffectSlot = 0;
            return;
        }
        // silent until a zone gives it settings
        palEffectf(Effect, AL_EAXREVERB_GAIN, 0.f);
        palAuxiliaryEffectSloti(EffectSlot, AL_EFFECTSLOT_EFFECT, static_cast<ALint>(Effect));
        for (FALSource* Voice : Voices)
            Voice->Create();
        Transient->Create();
    }

    void Shutdown()
    {
        if (GALAudio == this)
        {
            GPeriodicCallbacks.Callbacks.RemoveItem(&UpdateVoicesWhileBusy);
            GALAudio = nullptr;
        }
        if (GPortMovieSound == &MovieSound)
            GPortMovieSound = nullptr;
        StreamThread.Stop();
        if (Context)
            MovieSound.Shutdown();
        for (FALSource* Voice : Voices)
        {
            Voice->Destroy();
            delete Voice;
        }
        Voices.clear();
        if (Transient)
        {
            Transient->Destroy();
            delete Transient;
        }
        Transient = nullptr;
        for (FALSoundBuffer& Entry : Buffers)
        {
            if (Entry.Buffer)
                alDeleteBuffers(1, &Entry.Buffer);
            if (Entry.Sound)
                Entry.Sound->SetHandle(0);
        }
        Buffers.clear();
        FreeHandles.clear();
        if (EffectSlot)
            palDeleteAuxiliaryEffectSlots(1, &EffectSlot);
        if (Effect)
            palDeleteEffects(1, &Effect);
        Effect = EffectSlot = 0;
        alcMakeContextCurrent(nullptr);
        if (Context)
            alcDestroyContext(Context);
        Context = nullptr;
        if (Device)
            alcCloseDevice(Device);
        Device = nullptr;
    }

    void Destroy() override
    {
        Shutdown();
        if (GAudioSubsystem == this)
            GAudioSubsystem = nullptr;
        UAudioSubsystem::Destroy();
    }

    FALSoundBuffer* BufferFor(INT Handle)
    {
        return Handle > 0 && Handle <= static_cast<INT>(Buffers.size()) && Buffers[Handle - 1].Sound ? &Buffers[Handle - 1] : nullptr;
    }

    INT NewHandle()
    {
        if (!FreeHandles.empty())
        {
            const INT Handle = FreeHandles.back();
            FreeHandles.pop_back();
            return Handle;
        }
        Buffers.emplace_back();
        return static_cast<INT>(Buffers.size());
    }

    // as the pc's 0x10008100: the sound's wave data into a buffer, or for a streamed sound its file in ..\Music,
    // opened here to check it and learn its length
    bool RegisterBuffer(USound* Sound)
    {
        if (Sound->GetHandle())
            return BufferFor(Sound->GetHandle()) != nullptr;
        FALSoundBuffer Entry;
        Entry.Sound = Sound;
        if (!Sound->Streaming)
        {
            Sound->GetData().Load();
            if (!Sound->GetData().Num())
            {
                GLog->Logf(TEXT("No WAV data for sound %s"), Sound->GetPathName());
                return false;
            }
            FWaveInfo Wave;
            if (!ReadWaveInfo(Sound->GetData(), Wave))
            {
                GLog->Logf(NAME_Warning, TEXT("%s is not a WAVE file?"), Sound->GetPathName());
                Sound->GetData().Unload();
                Sound->SetHandle(0);
                return false;
            }
            if (!Sound->GetParams()->NonPositional && Wave.Channels != 1)
            {
                GLog->Logf(NAME_Warning, TEXT("Shouldn't use stereo sound: %s"), Sound->GetPathName());
                Sound->GetData().Unload();
                Sound->SetHandle(0);
                return false;
            }
            const ALenum Format = Wave.Bits == 8 ? (Wave.Channels == 1 ? AL_FORMAT_MONO8 : AL_FORMAT_STEREO8)
                : (Wave.Channels == 1 ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16);
            const INT FrameBytes = Wave.Channels * Wave.Bits / 8;
            const INT Bytes = Wave.Bytes - Wave.Bytes % FrameBytes;
            alGenBuffers(1, &Entry.Buffer);
            if (ALFailed(TEXT("RegisterSound (generating buffer)")))
            {
                Sound->GetData().Unload();
                return false;
            }
            alBufferData(Entry.Buffer, Format, Wave.Samples, Bytes, Wave.Rate);
            Sound->GetData().Unload();
            if (ALFailed(TEXT("RegisterSound (creating buffer)")))
            {
                alDeleteBuffers(1, &Entry.Buffer);
                return false;
            }
            Entry.Duration = static_cast<FLOAT>(Bytes / FrameBytes) / static_cast<FLOAT>(Wave.Rate);
        }
        else
        {
            const TCHAR* Name = Sound->GetFilename();
            if (!Name || !*Name)
                return false;
            FString Path(appBaseDir());
            Path *= TEXT("..\\Music\\");
            Path += Name;
            if (Path.Right(3).Caps() != TEXT("OGG"))
                Path += TEXT(".ogg");
            FALStream Probe;
            if (!appPortLocateFile(*Path, Entry.HostPath) || !Probe.Open(Entry.HostPath, false))
            {
                GLog->Logf(NAME_Warning, TEXT("ALAudio: cannot stream %s"), *Path);
                Sound->SetHandle(0);
                return false;
            }
            Entry.bStream = true;
            Entry.Duration = Probe.Duration;
            Sound->SetDuration(Probe.Duration);
        }
        const INT Handle = NewHandle();
        Buffers[Handle - 1] = std::move(Entry);
        Sound->SetHandle(Handle);
        return true;
    }

    void RegisterSound(USound* Sound) override
    {
        if (!Sound->GetHandle())
            RegisterBuffer(Sound);
    }

    // as the pc's 0x10008050: the voices playing it stop first
    void UnregisterSound(USound* Sound) override
    {
        const INT Handle = Sound->GetHandle();
        FALSoundBuffer* Entry = BufferFor(Handle);
        if (Entry)
        {
            for (FALSource* Voice : Voices)
                if (Voice->BufferHandle == Handle)
                    Voice->Stop();
            if (Transient->BufferHandle == Handle)
                Transient->Stop();
            if (Entry->Buffer)
                alDeleteBuffers(1, &Entry->Buffer);
            *Entry = FALSoundBuffer();
            FreeHandles.push_back(Handle);
        }
        Sound->SetHandle(0);
    }

    FLOAT GetSoundDuration(USound* Sound) override
    {
        if (!Sound->GetHandle())
            RegisterBuffer(Sound);
        const FALSoundBuffer* Entry = BufferFor(Sound->GetHandle());
        return Entry ? Entry->Duration : 0.f;
    }

    INT GetSourceCount() override { return static_cast<INT>(Voices.size()); }
    FAbstractSource* GetSourceByIndex(INT Index) override { return Voices[Index]; }
    FAbstractSource* GetTransientSource() override { return Transient; }

    // as the pc's 0x10005890: the found voice becomes the spare, stopped, and the spare takes its slot
    void SetTransientSource(FAbstractSource* Source) override
    {
        for (FALSource*& Voice : Voices)
        {
            if (Voice == Source)
            {
                Voice = Transient;
                Transient = static_cast<FALSource*>(Source);
                Transient->Stop();
                return;
            }
        }
    }

    // as the pc's 0x10008800. the queued source is copied to the spare, which takes a voice and starts.
    void PlaySource(FAbstractSource* Source) override
    {
        if (!Viewport || !Source->Sound || !Source->Sound->IsValid() || !RegisterBuffer(Source->Sound))
            return;
        const INT Handle = Source->Sound->GetHandle();
        const UBOOL bStartPaused = Source->IsQueued() ? Source->bPaused : 0;
        FALSource* Spare = Transient;
        *static_cast<FAbstractSource*>(Spare) = *Source;
        if (Spare->Flags & 0x100)
            Spare->Location = FVector(0.f, 0.f, 0.f);
        if (!FindSource())
        {
            Spare->Clear();
            return;
        }
        Spare->BufferHandle = Handle;
        const ALuint AL = Spare->Source;
        // an error an earlier call left is not this sound's
        ALFailed(TEXT("before PlaySound"));
        Spare->SetGain();
        alSourcef(AL, AL_PITCH, std::clamp(Spare->Pitch, 0.7f, 1.2f));
        alSourcei(AL, AL_LOOPING, (Spare->Flags & 2) ? AL_TRUE : AL_FALSE);
        alSourcef(AL, AL_ROLLOFF_FACTOR, 1.f);
        Spare->SetPlace(true);
        // as the pc's eax room of -10000 for music: no reverb
        if (EffectSlot)
            alSource3i(AL, AL_AUXILIARY_SEND_FILTER, (Spare->Flags & 0x18) ? AL_EFFECTSLOT_NULL : static_cast<ALint>(EffectSlot), 0,
                static_cast<ALint>(Spare->SendFilter));
        if (ALFailed(TEXT("PlaySound")))
            GLog->Logf(TEXT("ALAudio: PlaySound: %s flags %x volume %.3f pitch %.3f at %.0f,%.0f,%.0f radius %.1f smoothed %.1f base %.1f"), Spare->Sound->GetPathName(), Spare->Flags, Spare->Volume, Spare->Pitch,
                Spare->Location.X, Spare->Location.Y, Spare->Location.Z, Spare->Radius, Spare->SmoothedRadius, Spare->BaseRadius);

        const FALSoundBuffer* Entry = BufferFor(Handle);
        if (Entry->bStream)
        {
            auto Stream = std::make_shared<FALStream>();
            if (!Stream->Open(Entry->HostPath, Spare->Sound->Looping != 0))
            {
                GLog->Logf(NAME_Warning, TEXT("ALAudio: cannot stream %s"), *Entry->HostPath);
                Spare->Clear();
                return;
            }
            // the stream loops itself, so the source does not
            alSourcei(AL, AL_LOOPING, AL_FALSE);
            // port: the first chunks are decoded here, so it starts at once; the stream thread does the rest
            for (size_t i = 0; i < StreamReadyAhead; i++)
                Stream->DecodeChunk();
            Spare->Stream = Stream;
            Spare->FreeChunks.assign(Spare->Chunks, Spare->Chunks + StreamBuffers);
            Spare->Refill();
            StreamThread.Add(Stream);
            GLog->Logf(TEXT("ALAudio: streaming %s%s"), Spare->Sound->GetFilename(), Stream->bLoop ? TEXT(", looping") : TEXT(""));
        }
        else
            alSourcei(AL, AL_BUFFER, static_cast<ALint>(Entry->Buffer));
        ALFailed(TEXT("PlaySound buffers"));
        Spare->Play();
        Spare->StartTime = 0.0;
        if (bStartPaused)
            Spare->Pause(1);
    }

    // a voice that reached its end is freed here: the update loop still reads the sound after Update
    void PlatformUpdate(FSceneNode* SceneNode, FLOAT DeltaTime) override
    {
        for (FALSource* Source : Voices)
            if (Source->bInUse && Source->IsFinished())
                Source->Clear();
    }

    void PlatformTick(FLOAT DeltaTime) override {}

    // as the pc's SetListenerTranforms (0x10005940): the place in metres and the view's facing
    void UpdateListener(FListener* Listener) override
    {
        if (Listener != &PortListeners[0])
            return;
        ALfloat Position[3];
        ToAL(Listener->Location, UnitScale, Position);
        // the camera looks down z with x to the right; openal wants the facing and up, with right their cross product
        ALfloat At[3], Right[3];
        ToAL(Listener->CameraToWorld.TransformNormal(FVector(0.f, 0.f, 1.f)).SafeNormal(), 1.f, At);
        ToAL(Listener->CameraToWorld.TransformNormal(FVector(1.f, 0.f, 0.f)).SafeNormal(), 1.f, Right);
        const ALfloat Orientation[6] = { At[0], At[1], At[2],
            Right[1] * At[2] - Right[2] * At[1], Right[2] * At[0] - Right[0] * At[2], Right[0] * At[1] - Right[1] * At[0] };
        alListenerfv(AL_POSITION, Position);
        alListenerfv(AL_ORIENTATION, Orientation);
    }

    void SetVoiceNetRate(INT Rate) override {}
    INT GetVoiceNetRate() override { return 0; }

    // as the pc's SetAudioEnvReverb (0x10005d20): the zone's i3dl2 settings as eax 3's listener (or eax 2's), here efx's
    // eax reverb. with eax off or no settings the room is at -10000, silent. the pc's eax flags that scale times with
    // the environment's size only act when the size changes later, which neither does.
    void SetEnvironmentEffect(UI3DL2Listener* Listener, UI3DL2Listener* ListenerXBox) override
    {
        if (Listener == CurrentEffect)
            return;
        CurrentEffect = Listener;
        if (!EffectSlot)
            return;
        if (!Listener || !UseEAX)
            palEffectf(Effect, AL_EAXREVERB_GAIN, 0.f);
        else
        {
            const auto Set = [&](ALenum Param, FLOAT Value, FLOAT Low, FLOAT High) { palEffectf(Effect, Param, std::clamp(Value, Low, High)); };
            const FLOAT Size = Listener->EnvironmentSize;
            Set(AL_EAXREVERB_DENSITY, Size * Size * Size / 16.f, AL_EAXREVERB_MIN_DENSITY, AL_EAXREVERB_MAX_DENSITY);
            Set(AL_EAXREVERB_DIFFUSION, Listener->EnvironmentDiffusion, AL_EAXREVERB_MIN_DIFFUSION, AL_EAXREVERB_MAX_DIFFUSION);
            Set(AL_EAXREVERB_GAIN, MbToGain(static_cast<FLOAT>(Listener->Room)), AL_EAXREVERB_MIN_GAIN, AL_EAXREVERB_MAX_GAIN);
            Set(AL_EAXREVERB_GAINHF, MbToGain(static_cast<FLOAT>(Listener->RoomHF)), AL_EAXREVERB_MIN_GAINHF, AL_EAXREVERB_MAX_GAINHF);
            Set(AL_EAXREVERB_GAINLF, MbToGain(static_cast<FLOAT>(Listener->RoomLF)), AL_EAXREVERB_MIN_GAINLF, AL_EAXREVERB_MAX_GAINLF);
            Set(AL_EAXREVERB_DECAY_TIME, Listener->DecayTime, AL_EAXREVERB_MIN_DECAY_TIME, AL_EAXREVERB_MAX_DECAY_TIME);
            Set(AL_EAXREVERB_DECAY_HFRATIO, Listener->DecayHFRatio, AL_EAXREVERB_MIN_DECAY_HFRATIO, AL_EAXREVERB_MAX_DECAY_HFRATIO);
            Set(AL_EAXREVERB_DECAY_LFRATIO, Listener->DecayLFRatio, AL_EAXREVERB_MIN_DECAY_LFRATIO, AL_EAXREVERB_MAX_DECAY_LFRATIO);
            Set(AL_EAXREVERB_REFLECTIONS_GAIN, MbToGain(static_cast<FLOAT>(Listener->Reflections)), AL_EAXREVERB_MIN_REFLECTIONS_GAIN,
                AL_EAXREVERB_MAX_REFLECTIONS_GAIN);
            Set(AL_EAXREVERB_REFLECTIONS_DELAY, Listener->ReflectionsDelay, AL_EAXREVERB_MIN_REFLECTIONS_DELAY, AL_EAXREVERB_MAX_REFLECTIONS_DELAY);
            Set(AL_EAXREVERB_LATE_REVERB_GAIN, MbToGain(static_cast<FLOAT>(Listener->Reverb)), AL_EAXREVERB_MIN_LATE_REVERB_GAIN,
                AL_EAXREVERB_MAX_LATE_REVERB_GAIN);
            Set(AL_EAXREVERB_LATE_REVERB_DELAY, Listener->ReverbDelay, AL_EAXREVERB_MIN_LATE_REVERB_DELAY, AL_EAXREVERB_MAX_LATE_REVERB_DELAY);
            Set(AL_EAXREVERB_ECHO_TIME, Listener->EchoTime, AL_EAXREVERB_MIN_ECHO_TIME, AL_EAXREVERB_MAX_ECHO_TIME);
            Set(AL_EAXREVERB_ECHO_DEPTH, Listener->EchoDepth, AL_EAXREVERB_MIN_ECHO_DEPTH, AL_EAXREVERB_MAX_ECHO_DEPTH);
            Set(AL_EAXREVERB_MODULATION_TIME, Listener->ModulationTime, AL_EAXREVERB_MIN_MODULATION_TIME, AL_EAXREVERB_MAX_MODULATION_TIME);
            Set(AL_EAXREVERB_MODULATION_DEPTH, Listener->ModulationDepth, AL_EAXREVERB_MIN_MODULATION_DEPTH, AL_EAXREVERB_MAX_MODULATION_DEPTH);
            Set(AL_EAXREVERB_AIR_ABSORPTION_GAINHF, MbToGain(Listener->AirAbsorptionHF), AL_EAXREVERB_MIN_AIR_ABSORPTION_GAINHF,
                AL_EAXREVERB_MAX_AIR_ABSORPTION_GAINHF);
            Set(AL_EAXREVERB_HFREFERENCE, Listener->HFReference, AL_EAXREVERB_MIN_HFREFERENCE, AL_EAXREVERB_MAX_HFREFERENCE);
            Set(AL_EAXREVERB_LFREFERENCE, Listener->LFReference, AL_EAXREVERB_MIN_LFREFERENCE, AL_EAXREVERB_MAX_LFREFERENCE);
            Set(AL_EAXREVERB_ROOM_ROLLOFF_FACTOR, Listener->RoomRolloffFactor, AL_EAXREVERB_MIN_ROOM_ROLLOFF_FACTOR,
                AL_EAXREVERB_MAX_ROOM_ROLLOFF_FACTOR);
            const ALfloat ReflectionsPan[3] = { Listener->ReflectionsPan.X, Listener->ReflectionsPan.Y, Listener->ReflectionsPan.Z };
            const ALfloat ReverbPan[3] = { Listener->ReverbPan.X, Listener->ReverbPan.Y, Listener->ReverbPan.Z };
            palEffectfv(Effect, AL_EAXREVERB_REFLECTIONS_PAN, ReflectionsPan);
            palEffectfv(Effect, AL_EAXREVERB_LATE_REVERB_PAN, ReverbPan);
            palEffecti(Effect, AL_EAXREVERB_DECAY_HFLIMIT, Listener->bDecayHFLimit ? AL_TRUE : AL_FALSE);
            // as the pc under eax 2: its listener has no low band, pans, echo, modulation or reference frequencies,
            // so those stay at eax's defaults (its high band reference was fixed at 5 kHz)
            if (EAXVersion < 3)
            {
                const ALfloat Centre[3] = { 0.f, 0.f, 0.f };
                palEffectf(Effect, AL_EAXREVERB_GAINLF, AL_EAXREVERB_DEFAULT_GAINLF);
                palEffectf(Effect, AL_EAXREVERB_DECAY_LFRATIO, AL_EAXREVERB_DEFAULT_DECAY_LFRATIO);
                palEffectfv(Effect, AL_EAXREVERB_REFLECTIONS_PAN, Centre);
                palEffectfv(Effect, AL_EAXREVERB_LATE_REVERB_PAN, Centre);
                palEffectf(Effect, AL_EAXREVERB_ECHO_TIME, AL_EAXREVERB_DEFAULT_ECHO_TIME);
                palEffectf(Effect, AL_EAXREVERB_ECHO_DEPTH, AL_EAXREVERB_DEFAULT_ECHO_DEPTH);
                palEffectf(Effect, AL_EAXREVERB_MODULATION_TIME, AL_EAXREVERB_DEFAULT_MODULATION_TIME);
                palEffectf(Effect, AL_EAXREVERB_MODULATION_DEPTH, AL_EAXREVERB_DEFAULT_MODULATION_DEPTH);
                palEffectf(Effect, AL_EAXREVERB_HFREFERENCE, AL_EAXREVERB_DEFAULT_HFREFERENCE);
                palEffectf(Effect, AL_EAXREVERB_LFREFERENCE, AL_EAXREVERB_DEFAULT_LFREFERENCE);
            }
        }
        // a slot takes a copy of the effect, so it is given again
        palAuxiliaryEffectSloti(EffectSlot, AL_EFFECTSLOT_EFFECT, static_cast<ALint>(Effect));
        ALFailed(TEXT("SetAudioEnvReverb"));
        GLog->Logf(TEXT("ALAudio: reverb %s"), Listener && UseEAX ? Listener->GetPathName() : TEXT("off"));
    }

    FListener* GetListener(INT ViewportIndex) override { return &PortListeners[Clamp(ViewportIndex, 0, 3)]; }

    // as the pc: the version in use, and the device's highest, which the sound menu offers up to
    INT GetMaxSupportedEAXVersion() override { return EAXVersion; }
    INT GetCapsMaxEAXVersion() override { return CapsEAXVersion; }
    UBOOL GetCapsHasDirectSound3D() override { return 1; }
    // as the pc's 0x10001470: a version past the device's is refused. kept for the next start.
    INT SetUseEAXVersion(INT Version) override
    {
        if (CapsEAXVersion < Version)
            return 0;
        SelectedEAXVersion = Version;
        return 1;
    }
    INT GetUseEAXVersion() override { return SelectedEAXVersion; }
    // the engine asks as it loads a sound's data, and makes the data low quality itself
    UBOOL GetUseLowQualitySound() override { return LowQualitySound; }
    void SetUseLowQualitySound(UBOOL bLowQuality) override { LowQualitySound = bLowQuality; }
    UBOOL GetUse3DSound() override { return Use3DSound; }
    void SetUse3DSound(UBOOL bUse) override { Use3DSound = bUse; }
    UBOOL GetUseEAX() override { return UseEAX; }
    // as the pc, kept for the next start
    void SetUseEAX(UBOOL bUse) override { UseEAX = bUse; }
    INT GetNumChannels() override { return Channels; }
    void SetNumChannels(INT InChannels) override { Channels = InChannels; }
};

IMPLEMENT_CLASS(UALAudioSubsystem, PortDrv)

static_assert(!std::is_abstract_v<UALAudioSubsystem>);

static void UpdateVoicesWhileBusy()
{
    if (GALAudio)
        for (FALSource* Voice : GALAudio->Voices)
            Voice->Update(0.f);
}

UALAudioSubsystem* FALSource::Subsystem() const
{
    return static_cast<UALAudioSubsystem*>(Audio);
}

// the source and its filters; made again when the reverb comes, for the filters
bool FALSource::Create()
{
    if (!Source)
    {
        alGenSources(1, &Source);
        if (ALFailed(TEXT("Init (creating sources)")))
        {
            Source = 0;
            return false;
        }
        alSourcef(Source, AL_ROLLOFF_FACTOR, 1.f);
        alGenBuffers(StreamBuffers, Chunks);
        if (ALFailed(TEXT("Init (creating stream buffers)")))
        {
            alDeleteSources(1, &Source);
            Source = 0;
            return false;
        }
    }
    if (Subsystem()->EffectSlot && !DirectFilter)
    {
        palGenFilters(1, &DirectFilter);
        palFilteri(DirectFilter, AL_FILTER_TYPE, AL_FILTER_LOWPASS);
        palGenFilters(1, &SendFilter);
        palFilteri(SendFilter, AL_FILTER_TYPE, AL_FILTER_LOWPASS);
        // as eax's source default of 1
        alSourcef(Source, AL_AIR_ABSORPTION_FACTOR, 1.f);
        ALFailed(TEXT("Init (creating filters)"));
    }
    return true;
}

void FALSource::Destroy()
{
    if (Source)
    {
        alSourceStop(Source);
        alSourcei(Source, AL_BUFFER, 0);
        alDeleteSources(1, &Source);
        alDeleteBuffers(StreamBuffers, Chunks);
    }
    if (DirectFilter)
        palDeleteFilters(1, &DirectFilter);
    if (SendFilter)
        palDeleteFilters(1, &SendFilter);
    Source = DirectFilter = SendFilter = 0;
    Stream.reset();
}

// stops the source and lets go of its buffers and stream
void FALSource::DetachBuffers()
{
    if (!Source)
        return;
    alSourceStop(Source);
    alSourcei(Source, AL_BUFFER, 0);
    if (Stream)
        Stream->bStopped.store(true);
    Stream.reset();
    FreeChunks.clear();
}

// as the pc: the volume by its category, kept just inside 0 and 1
void FALSource::SetGain()
{
    const FLOAT Master = Audio->GetMasterVolumeMultiplier(Sound->GetParams()->Category);
    alSourcef(Source, AL_GAIN, std::clamp(Volume * Master, 1e-4f, 0.9999f));
}

// as the pc: a sound with a place is at its location in metres and full volume out to its radius, or to the listener
// with flag 0x1000; one without sits on the listener. the pc's editor put every sound on the listener.
// the occlusion: PlaySource (0x10008800) takes it from the smoothed radius against the base radius. Update
// (0x10006270) takes the smoothed radius against the reach in metres, which is 100 times smaller than the radius
// itself, or the distance with flag 0x1000. that makes a positive level, past the 0 eax allows, which eax refused, so
// the level from the start stays, except for a sound with flag 0x1000 farther away than 100 times its radius.
void FALSource::SetPlace(bool bStart)
{
    if (Flags & 0x100)
    {
        alSourcei(Source, AL_SOURCE_RELATIVE, AL_TRUE);
        alSource3f(Source, AL_POSITION, 0.f, 0.f, 0.f);
        alSourcef(Source, AL_REFERENCE_DISTANCE, 10.f);
        SetOcclusion(1.f);
        return;
    }
    alSourcei(Source, AL_SOURCE_RELATIVE, AL_FALSE);
    ALfloat Position[3];
    ToAL(Location, UnitScale, Position);
    alSourcefv(Source, AL_POSITION, Position);
    const FLOAT Reach = (Flags & 0x1000) ? (Location - Audio->GetListener(ViewportIndex)->Location).Size() * UnitScale : SmoothedRadius * UnitScale;
    // the smoothed radius swings below 0 for a few frames when the way to the listener opens or shuts a second or more
    // after it last did (FAbstractSource::UpdateRadii, the same on the pc). openal refuses a distance below 0, so the
    // source keeps the last one. port: not given at all, or the refusal is logged as the next PlaySound's error.
    if (Reach >= 0.f)
        alSourcef(Source, AL_REFERENCE_DISTANCE, Reach);
    if (Flags & 0x800)
    {
        if (bStart)
            SetOcclusion(1.f);
        return;
    }
    if (bStart)
        SetOcclusion(BaseRadius > 0.f ? SmoothedRadius / BaseRadius : 1.f);
    else if (Reach > 0.f && SmoothedRadius / Reach <= 1.f)
        SetOcclusion(SmoothedRadius / Reach);
}

// as the pc's eax occlusion: the radius occlusion left against its base, 2000 log10 of it in millibels. port: efx has
// no occlusion, so filters do what eax 3 did with it: the low band takes a quarter (eax's lf ratio) and the high band
// the rest, and the reverb send takes 1.5 times the direct's low band (eax's room ratio).
void FALSource::SetOcclusion(FLOAT Ratio)
{
    if (!DirectFilter)
        return;
    const FLOAT Occlusion = std::clamp(2000.f * log10f(Max(Ratio, 1e-5f)), -10000.f, 0.f);
    const FLOAT Low = Occlusion * 0.25f;
    palFilterf(DirectFilter, AL_LOWPASS_GAIN, MbToGain(Low));
    palFilterf(DirectFilter, AL_LOWPASS_GAINHF, MbToGain(Occlusion - Low));
    palFilterf(SendFilter, AL_LOWPASS_GAIN, MbToGain(Low * 1.5f));
    palFilterf(SendFilter, AL_LOWPASS_GAINHF, MbToGain(Occlusion - Low));
    // a source takes a copy of its filters, so they are given again
    alSourcei(Source, AL_DIRECT_FILTER, static_cast<ALint>(DirectFilter));
    const UALAudioSubsystem* AL = Subsystem();
    if (AL->EffectSlot && !(Flags & 0x18))
        alSource3i(Source, AL_AUXILIARY_SEND_FILTER, static_cast<ALint>(AL->EffectSlot), 0, static_cast<ALint>(SendFilter));
}

// as the pc's stream refill: buffers played out are filled with the next chunks and queued again. port: they are
// queued as chunks come rather than one a frame, and the stream thread decodes ahead.
void FALSource::Refill()
{
    ALint Processed = 0;
    alGetSourcei(Source, AL_BUFFERS_PROCESSED, &Processed);
    for (; Processed > 0; Processed--)
    {
        ALuint Buffer = 0;
        alSourceUnqueueBuffers(Source, 1, &Buffer);
        FreeChunks.push_back(Buffer);
    }
    bool bQueued = false;
    std::vector<char> Chunk;
    while (!FreeChunks.empty() && Stream->TakeChunk(Chunk))
    {
        const ALuint Buffer = FreeChunks.back();
        FreeChunks.pop_back();
        alBufferData(Buffer, Stream->Format, Chunk.data(), static_cast<ALsizei>(Chunk.size()), Stream->Rate);
        alSourceQueueBuffers(Source, 1, &Buffer);
        bQueued = true;
    }
    if (bQueued)
        Subsystem()->StreamThread.Poke();
}

// as the pc's 0x10006270
UBOOL FALSource::Update(FLOAT DeltaTime)
{
    if (!bInUse || bPaused)
        return 0;
    SetGain();
    if (!(Flags & 0x100))
        SetPlace(false);
    if (Stream)
    {
        Refill();
        // as the pc, a stream that ran dry starts again once it has more
        ALint State = AL_STOPPED, Queued = 0;
        alGetSourcei(Source, AL_SOURCE_STATE, &State);
        alGetSourcei(Source, AL_BUFFERS_QUEUED, &Queued);
        if (State == AL_STOPPED && Queued > 0)
            Play();
    }
    StartTime += DeltaTime;
    return 1;
}
