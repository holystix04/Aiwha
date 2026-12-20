// the xbox release's audio device. plays its xact banks through the port's sound output. the banks stay in
// their files: short waves are read whole when first played and long ones stream from a loader thread.
#include "EngineClasses.h"
#include "PortProfile.h"
#include "UnEngineGlobals.h"
#include "UnAudio.h"
#include "PortAudio.h"
#include "PortApp.h"
#include "PortMovieSound.h"
#include "XboxAdpcm.h"
#include "I3DL2Reverb.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

static const int OutputRate = 44100;
// the port's distance and direction cues, in unreal units (100 a metre)
static const float PortFullVolumeDistance = 400.f;
static const float PortFalloffRolloff = 0.25f;
static const float PortBehindVolume = 0.15f;
static const float PortBehindDull = 0.6f;
static const float PortFilterReference = 5000.f;
static const int SamplesPerBlock = xboxadpcm::SamplesPerBlock;

static uint32_t ReadU32(const uint8_t* Data) { uint32_t V; memcpy(&V, Data, 4); return V; }
static uint16_t ReadU16(const uint8_t* Data) { uint16_t V; memcpy(&V, Data, 2); return V; }

// waves up to this size are read whole on first play and kept in a cache; longer ones stream
static const uint32_t ResidentWaveBytes = 256 * 1024;
static const size_t WaveCacheBytes = 24 * 1024 * 1024;
// a streaming wave reads about this much at a time, into a ring of four reads
static const uint32_t StreamChunkBytes = 64 * 1024;
static const uint32_t StreamChunks = 4;

// a file read at offsets from any thread. it may be loose or a stretch of the disc image, so reads add Base.
struct FBankFile
{
    uint64_t Base = 0;
    int32_t Size = 0;

    FBankFile() = default;
    FBankFile(const FBankFile&) = delete;
    FBankFile& operator=(const FBankFile&) = delete;
    ~FBankFile()
    {
        if (File)
            fclose(File);
    }
    bool Open(const std::string& Path)
    {
        FString HostPath;
        SQWORD Offset = 0;
        INT Bytes = 0;
        if (!appPortLocateFile(Path.c_str(), HostPath, Offset, Bytes))
            return false;
        Base = static_cast<uint64_t>(Offset);
        Size = Bytes;
        File = fopen(*HostPath, "rb");
        return File != nullptr;
    }
    bool ReadAt(uint64_t Offset, void* Out, uint32_t Bytes) const
    {
        std::lock_guard<std::mutex> Guard(Lock);
#if defined(_WIN32)
        const bool bThere = _fseeki64(File, static_cast<int64_t>(Base + Offset), SEEK_SET) == 0;
#else
        const bool bThere = fseeko(File, static_cast<off_t>(Base + Offset), SEEK_SET) == 0;
#endif
        return bThere && fread(Out, 1, Bytes, File) == Bytes;
    }

private:
    FILE* File = nullptr;
    mutable std::mutex Lock; // a seek and its read belong together
};

static bool ReadWholeFile(const std::string& Path, std::vector<uint8_t>& Out)
{
    FBankFile File;
    if (!File.Open(Path) || File.Size <= 0)
        return false;
    Out.resize(File.Size);
    return File.ReadAt(0, Out.data(), static_cast<uint32_t>(File.Size));
}

struct FXactBank;

struct FXactWave
{
    const FXactBank* Bank = nullptr;
    uint32_t Index = 0;
    uint64_t Offset = 0; // of the wave data in the bank file
    uint32_t Bytes = 0;
    uint32_t Blocks = 0;
    int Channels = 1;
    int Rate = 44100;

    uint32_t BlockBytes() const { return 36 * Channels; }
};

struct FXactCue
{
    int Wave;
    bool bLoop;
};

// a wave bank and the sound bank that names its cues. the wave data stays in the file.
struct FXactBank
{
    FBankFile Waves;
    std::vector<uint8_t> Sounds;
    std::vector<FXactWave> Entries;
    std::unordered_map<std::string, FXactCue> Cues;

    bool LoadWaves()
    {
        uint8_t Header[0x28];
        if (!Waves.ReadAt(0, Header, sizeof(Header)) || memcmp(Header, "WBND", 4) != 0)
            return false;
        // segments are offset, length pairs: bank data, entries, seek tables, wave data
        const uint32_t BankOffset = ReadU32(Header + 0x08);
        const uint32_t BankLength = ReadU32(Header + 0x0c);
        const uint32_t Meta = ReadU32(Header + 0x10);
        const uint32_t MetaLength = ReadU32(Header + 0x14);
        const uint32_t Base = ReadU32(Header + 0x20);
        std::vector<uint8_t> BankData(std::max<uint32_t>(BankLength, 0x1c));
        std::vector<uint8_t> Entry(MetaLength);
        if (!Waves.ReadAt(BankOffset, BankData.data(), static_cast<uint32_t>(BankData.size())) || !Waves.ReadAt(Meta, Entry.data(), MetaLength))
            return false;
        const uint32_t Count = ReadU32(BankData.data() + 4);
        const uint32_t MetaSize = ReadU32(BankData.data() + 0x18);
        if (static_cast<uint64_t>(Count) * MetaSize > MetaLength)
            return false;
        for (uint32_t i = 0; i < Count; i++)
        {
            const uint8_t* E = Entry.data() + i * MetaSize;
            const uint32_t Format = ReadU32(E + 4);
            FXactWave Wave;
            Wave.Bank = this;
            Wave.Index = i;
            Wave.Channels = (Format >> 2) & 7;
            Wave.Rate = (Format >> 5) & 0x3ffff;
            Wave.Offset = static_cast<uint64_t>(Base) + ReadU32(E + 8);
            Wave.Bytes = ReadU32(E + 12);
            Wave.Blocks = Wave.Channels ? Wave.Bytes / Wave.BlockBytes() : 0;
            Entries.push_back(Wave);
        }
        return true;
    }

    // cue, then sound, then either the wave itself or a track with one play event
    bool LoadCues()
    {
        const uint8_t* D = Sounds.data();
        if (Sounds.size() < 0x38 || memcmp(D, "SDBK", 4) != 0)
            return false;
        const uint32_t CueCount = ReadU32(D + 0x1c) & 0xffff;
        const uint8_t* CueTable = D + 0x38;
        const uint8_t* SoundTable = CueTable + CueCount * 20;
        for (uint32_t i = 0; i < CueCount; i++)
        {
            const uint8_t* Cue = CueTable + i * 20;
            const uint8_t* Sound = SoundTable + ReadU16(Cue + 2) * 20;
            const uint32_t First = ReadU32(Sound);
            FXactCue Result = { -1, false };
            if (Sound[11] & 8)
                Result.Wave = static_cast<int>(First);
            else
            {
                const uint32_t Track = ReadU32(D + First);
                const uint8_t* Event = D + (Track >> 8);
                Result.Wave = ReadU16(Event + 8);
                Result.bLoop = ReadU16(Event + 6) == 0xffff;
            }
            if (Result.Wave >= 0 && Result.Wave < static_cast<int>(Entries.size()))
                Cues[reinterpret_cast<const char*>(D + ReadU32(Cue + 4))] = Result;
        }
        return true;
    }
};

using FWaveBytes = std::shared_ptr<const std::vector<uint8_t>>;

// short waves read whole, least recently played dropped first once over the budget. the game thread finds waves
// here; port: the loader thread reads missing ones in and inserts them, since a read from the card on the game thread
// took 16 ms a wave
struct FWaveCache
{
    std::list<std::pair<const FXactWave*, FWaveBytes>> Order;
    std::unordered_map<const FXactWave*, decltype(Order)::iterator> Index;
    size_t Total = 0;
    std::mutex Lock;

    // the cached bytes, or null when the wave is not in yet
    FWaveBytes Find(const FXactWave& Wave)
    {
        std::lock_guard<std::mutex> Guard(Lock);
        auto Found = Index.find(&Wave);
        if (Found == Index.end())
            return nullptr;
        Order.splice(Order.begin(), Order, Found->second);
        return Found->second->second;
    }

    // the loader's read of a whole wave
    void Insert(const FXactWave& Wave, const FWaveBytes& Bytes)
    {
        std::lock_guard<std::mutex> Guard(Lock);
        if (Index.find(&Wave) != Index.end())
            return;
        Order.emplace_front(&Wave, Bytes);
        Index[&Wave] = Order.begin();
        Total += Wave.Bytes;
        // a wave a voice still holds is kept
        for (auto It = Order.end(); Total > WaveCacheBytes && It != Order.begin();)
        {
            --It;
            if (It->second.use_count() > 1)
                continue;
            Total -= It->first->Bytes;
            Index.erase(It->first);
            It = Order.erase(It);
        }
    }

    void Clear()
    {
        std::lock_guard<std::mutex> Guard(Lock);
        Order.clear();
        Index.clear();
        Total = 0;
    }
};

// a long wave read ahead into a ring by the loader thread. blocks are counted from the start of play, through loops.
struct FWaveStream
{
    const FXactWave* Wave = nullptr;
    bool bLoop = false;
    uint32_t RingBlocks = 0;
    uint32_t ChunkBlocks = 0;
    std::vector<uint8_t> Ring;
    std::atomic<uint64_t> Loaded{ 0 };
    std::atomic<uint64_t> Consumed{ 0 };
    std::atomic<bool> bStopped{ false };
    // loader side: the next wave block to read, and whether a one-shot wave is all read
    uint32_t NextBlock = 0;
    bool bDone = false;

    FWaveStream(const FXactWave& InWave, bool bInLoop) : Wave(&InWave), bLoop(bInLoop)
    {
        ChunkBlocks = std::max<uint32_t>(StreamChunkBytes / Wave->BlockBytes(), 1);
        // a short wave (one not cached yet) needs no more ring than itself
        RingBlocks = std::max<uint32_t>(std::min<uint32_t>(ChunkBlocks * StreamChunks, Wave->Blocks), 1);
        Ring.resize(static_cast<size_t>(RingBlocks) * Wave->BlockBytes());
    }

    const uint8_t* Block(uint64_t Number) const
    {
        return Number < Loaded.load(std::memory_order_acquire) ? Ring.data() + (Number % RingBlocks) * Wave->BlockBytes() : nullptr;
    }

    // reads one chunk if there is room; false when there is nothing to do
    bool Fill()
    {
        if (bDone || bStopped.load())
            return false;
        const uint64_t Have = Loaded.load(std::memory_order_relaxed);
        const uint64_t Free = RingBlocks - (Have - Consumed.load(std::memory_order_acquire));
        if (Free < ChunkBlocks && !(Free > 0 && Wave->Blocks - NextBlock < ChunkBlocks))
            return false;
        const uint32_t Slot = static_cast<uint32_t>(Have % RingBlocks);
        const uint32_t Count = std::min<uint32_t>({ ChunkBlocks, static_cast<uint32_t>(Free), Wave->Blocks - NextBlock, RingBlocks - Slot });
        const uint32_t Bytes = Count * Wave->BlockBytes();
        if (!Wave->Bank->Waves.ReadAt(Wave->Offset + static_cast<uint64_t>(NextBlock) * Wave->BlockBytes(), Ring.data() + static_cast<size_t>(Slot) * Wave->BlockBytes(), Bytes))
        {
            bDone = true;
            return false;
        }
        Loaded.store(Have + Count, std::memory_order_release);
        NextBlock += Count;
        if (NextBlock >= Wave->Blocks)
        {
            if (bLoop)
                NextBlock = 0;
            else
                bDone = true;
        }
        return true;
    }
};

// the thread that keeps the streaming waves ahead of the mixer
struct FStreamLoader
{
    std::thread Thread;
    std::mutex Lock;
    std::condition_variable Wake;
    std::vector<std::shared_ptr<FWaveStream>> Streams;
    bool bQuit = false;
    // waves to read whole into the cache, each once
    FWaveCache* Cache = nullptr;
    std::vector<const FXactWave*> Fills;
    std::unordered_set<const FXactWave*> Pending;

    void AddFill(const FXactWave* Wave)
    {
        {
            std::lock_guard<std::mutex> Guard(Lock);
            if (!Pending.insert(Wave).second)
                return;
            Fills.push_back(Wave);
        }
        Wake.notify_all();
    }

    void Start()
    {
        Thread = std::thread([this] { Run(); });
    }

    void Stop()
    {
        if (!Thread.joinable())
            return;
        {
            std::lock_guard<std::mutex> Guard(Lock);
            bQuit = true;
        }
        Wake.notify_all();
        Thread.join();
        Streams.clear();
    }

    void Add(const std::shared_ptr<FWaveStream>& Stream)
    {
        {
            std::lock_guard<std::mutex> Guard(Lock);
            Streams.push_back(Stream);
        }
        Wake.notify_all();
    }

    void Run()
    {
        std::unique_lock<std::mutex> Guard(Lock);
        while (!bQuit)
        {
            Streams.erase(std::remove_if(Streams.begin(), Streams.end(), [](const std::shared_ptr<FWaveStream>& S) { return S->bStopped.load() || S->bDone; }), Streams.end());
            std::vector<std::shared_ptr<FWaveStream>> Work = Streams;
            std::vector<const FXactWave*> FillWork;
            FillWork.swap(Fills);
            Guard.unlock();
            bool bAny = false;
            for (const std::shared_ptr<FWaveStream>& Stream : Work)
                bAny |= Stream->Fill();
            // streams first, so a playing voice is never kept waiting by a cache read
            for (const FXactWave* Wave : FillWork)
            {
                auto Bytes = std::make_shared<std::vector<uint8_t>>(Wave->Bytes);
                if (Cache && Wave->Bank->Waves.ReadAt(Wave->Offset, Bytes->data(), Wave->Bytes))
                    Cache->Insert(*Wave, Bytes);
                bAny = true;
            }
            Guard.lock();
            for (const FXactWave* Wave : FillWork)
                Pending.erase(Wave);
            if (!bAny)
                Wake.wait_for(Guard, std::chrono::milliseconds(10));
        }
    }
};

// what the audio thread plays. the wave, its data and the position change only with the mixer lock held.
struct FMixVoice
{
    const FXactWave* Wave = nullptr;
    bool bLoop = false;
    // its first block decoded; a stream the loader has not read yet stays silent until then
    bool bPrimed = false;
    // a short wave's bytes, or a long wave's stream
    FWaveBytes Resident;
    std::shared_ptr<FWaveStream> Stream;
    uint32_t Block = 0;
    uint64_t Played = 0; // blocks decoded since play started, the stream's count
    // the play position in the decoded block, 32.32 fixed point: double arithmetic per sample per voice was most of
    // the audio thread on a slow cpu
    uint64_t Position = 0;
    // the next block's first sample per channel, read once a block
    int NextFirst[2] = {};
    bool bNextFirst = false;
    int16_t Samples[2 * SamplesPerBlock];
    float CurrentLeft = 0.f;
    float CurrentRight = 0.f;
    std::atomic<bool> bFinished{ false };
    std::atomic<bool> bPaused{ false };
    std::atomic<float> Left{ 0.f };
    std::atomic<float> Right{ 0.f };
    std::atomic<float> Step{ 1.f };
    // what positional voices feed the reverb, 0 for the rest
    std::atomic<float> Send{ 0.f };
    float CurrentSend = 0.f;
    // a one pole low pass on the direct sound (1 passes all), for occlusion and sounds behind the listener
    std::atomic<float> Filter{ 1.f };
    float CurrentFilter = 1.f;
    float LowLeft = 0.f;
    float LowRight = 0.f;
    // held while the mixer mixes this voice and while the game thread starts or stops it. the mixer used to hold one
    // lock over its whole 3 to 5 ms mix, and every sound the game started or stopped waited for it
    std::mutex Lock;

    // the bytes of a wave block, given the count since play started; null while a stream has not read it yet
    const uint8_t* BlockData(uint32_t WaveBlock, uint64_t Count) const
    {
        if (Resident)
            return Resident->data() + static_cast<size_t>(WaveBlock) * Wave->BlockBytes();
        return Stream->Block(Count);
    }

    bool DecodeCurrent()
    {
        const uint8_t* Data = BlockData(Block, Played);
        if (!Data)
            return false;
        xboxadpcm::DecodeBlock(Data, Wave->Channels, Samples);
        bNextFirst = false;
        if (Stream)
            Stream->Consumed.store(Played, std::memory_order_release);
        return true;
    }

    // the first sample of the block after this one, for interpolating across the seam
    int NextBlockSample(int Channel) const
    {
        uint32_t Next = Block + 1;
        if (Next >= Wave->Blocks)
        {
            if (!bLoop)
                return Samples[Channel * SamplesPerBlock + SamplesPerBlock - 1];
            Next = 0;
        }
        const uint8_t* Data = BlockData(Next, Played + 1);
        if (!Data)
            return Samples[Channel * SamplesPerBlock + SamplesPerBlock - 1];
        return static_cast<int16_t>(ReadU16(Data + Channel * 4));
    }

    void Mix(float* Out, float* SendOut, int Frames)
    {
        if (!bPrimed)
        {
            if (!DecodeCurrent())
                return;
            bPrimed = true;
        }
        const float TargetSend = Send.load(std::memory_order_relaxed);
        const float RampSend = (TargetSend - CurrentSend) / Frames;
        if (TargetSend == 0.f && CurrentSend == 0.f)
            SendOut = nullptr;
        const float TargetLeft = Left.load(std::memory_order_relaxed);
        const float TargetRight = Right.load(std::memory_order_relaxed);
        const float RampLeft = (TargetLeft - CurrentLeft) / Frames;
        const float RampRight = (TargetRight - CurrentRight) / Frames;
        const float TargetFilter = Filter.load(std::memory_order_relaxed);
        const float RampFilter = (TargetFilter - CurrentFilter) / Frames;
        const uint64_t Rate = static_cast<uint64_t>(static_cast<double>(Step.load(std::memory_order_relaxed)) * 4294967296.0);
        constexpr uint64_t BlockEnd = static_cast<uint64_t>(SamplesPerBlock) << 32;
        const int Channels = Wave->Channels;
        for (int i = 0; i < Frames; i++)
        {
            CurrentLeft += RampLeft;
            CurrentRight += RampRight;
            CurrentSend += RampSend;
            CurrentFilter += RampFilter;
            // a stream the loader has not caught up with holds its place in silence until the next buffer
            if (Position >= BlockEnd)
            {
                bool bStarved = false;
                while (Position >= BlockEnd)
                {
                    if (Block + 1 >= Wave->Blocks && !bLoop)
                    {
                        Wave = nullptr;
                        bFinished.store(true);
                        return;
                    }
                    const uint32_t NextBlock = Block + 1 >= Wave->Blocks ? 0 : Block + 1;
                    if (!BlockData(NextBlock, Played + 1))
                    {
                        bStarved = true;
                        break;
                    }
                    Position -= BlockEnd;
                    Block = NextBlock;
                    Played++;
                    DecodeCurrent();
                }
                if (bStarved)
                {
                    // the ramps still run to their targets over the rest of the buffer
                    const int Rest = Frames - i - 1;
                    CurrentLeft += RampLeft * Rest;
                    CurrentRight += RampRight * Rest;
                    CurrentSend += RampSend * Rest;
                    CurrentFilter += RampFilter * Rest;
                    return;
                }
            }
            const int Index = static_cast<int>(Position >> 32);
            const float Fraction = static_cast<float>(static_cast<uint32_t>(Position) >> 8) * (1.f / 16777216.f);
            float Channel[2];
            for (int C = 0; C < Channels && C < 2; C++)
            {
                const int16_t* Row = Samples + C * SamplesPerBlock;
                const int A = Row[Index];
                int B;
                if (Index + 1 < SamplesPerBlock)
                    B = Row[Index + 1];
                else
                {
                    if (!bNextFirst)
                    {
                        NextFirst[0] = NextBlockSample(0);
                        NextFirst[1] = Channels > 1 ? NextBlockSample(1) : NextFirst[0];
                        bNextFirst = true;
                    }
                    B = NextFirst[C];
                }
                Channel[C] = (static_cast<float>(A) + static_cast<float>(B - A) * Fraction) * (1.f / 32768.f);
            }
            if (Channels == 1)
                Channel[1] = Channel[0];
            LowLeft += (Channel[0] - LowLeft) * CurrentFilter;
            LowRight += (Channel[1] - LowRight) * CurrentFilter;
            Out[i * 2] += LowLeft * CurrentLeft;
            Out[i * 2 + 1] += LowRight * CurrentRight;
            if (SendOut)
            {
                SendOut[i * 2] += Channel[0] * CurrentSend;
                SendOut[i * 2 + 1] += Channel[1] * CurrentSend;
            }
            Position += Rate;
        }
    }
};

class UPortAudioSubsystem;

// a movie's sound mixed in after the voices
struct FMixMovieSound : FPortMovieSound
{
    UPortAudioSubsystem* Subsystem = nullptr;
    void Queue(const float* Stereo, int Frames) override;
    int Queued() override;
    void Clear() override;
};

class FPortSource : public FAbstractSource
{
public:
    FMixVoice Voice;

    FPortSource(UAudioSubsystem* InAudio) : FAbstractSource(InAudio) {}

    void Clear() override;
    UBOOL Play() override;
    UBOOL Pause(UBOOL bPause) override
    {
        bPaused = bPause;
        Voice.bPaused.store(bPause != 0);
        return 1;
    }
    UBOOL IsPlaying() override { return bInUse && Sound && !IsFinished(); }
    UBOOL IsFinished() override { return Voice.bFinished.load(); }
    UBOOL IsPaused() override { return bPaused; }
    UBOOL IsQueued() override { return 0; }
    UBOOL Update(FLOAT DeltaTime) override
    {
        UpdateGains();
        return 1;
    }

    void UpdateGains();
};

class UPortAudioSubsystem : public UAudioSubsystem
{
    DECLARE_CLASS(UPortAudioSubsystem, UAudioSubsystem, 0x4, UObject)
public:
    FListener PortListeners[4];
    std::vector<FPortSource*> Voices;
    FPortSource* Transient = nullptr;
    std::vector<std::unique_ptr<FXactBank>> Banks;
    std::unordered_map<std::string, int> BankByPackage;
    FWaveCache WaveCache;
    FStreamLoader Loader;
    std::mutex MixerLock;
    bool bOutputStarted = false;
    // the zone's reverb and what positional voices send it. changed only with the mixer lock held.
    FI3DL2Reverb Reverb{ OutputRate };
    FLOAT RoomRolloff = 0.f;
    std::vector<float> SendBuffer;
    // a playing movie's sound, stereo floats. changed only with the mixer lock held.
    std::vector<float> MovieSamples;
    size_t MovieRead = 0;
    FMixMovieSound MovieSound;
    // voices to mix, a config property as on the xbox (0x2a0 there); no initializer, so the config value is kept
    INT Channels;

    // as xbox 0x002453c8: the settings are config properties, so the sound menu's set ini: and get ini: reach them.
    // ReverseStereo, UsePrecache, DopplerFactor and RollOff are left out because the port mixer has none of them.
    void StaticConstructor()
    {
        UClass* Class = GetClass();
        const auto Float = [&](const TCHAR* Name, FLOAT& Member)
        {
            new(Class, Name, RF_Public) UFloatProperty(static_cast<INT>(reinterpret_cast<BYTE*>(&Member) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this))), TEXT("XBoxAudio"), CPF_Config);
        };
        Float(TEXT("MusicVolume"), MusicVolume);
        Float(TEXT("SoundVolume"), SoundVolume);
        Float(TEXT("VoiceVolume"), VoiceVolume);
        new(Class, TEXT("Channels"), RF_Public) UIntProperty(static_cast<INT>(reinterpret_cast<BYTE*>(&Channels) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this))), TEXT("XBoxAudio"), CPF_Config);
        Float(TEXT("DuckMusicMultiplier"), DuckLevels[0]);
        Float(TEXT("DuckVoiceMultiplier"), DuckLevels[1]);
        Float(TEXT("DuckSFXMultiplier"), DuckLevels[2]);
        Float(TEXT("DuckFadeIn"), DuckAttackTime);
        Float(TEXT("DuckFadeOut"), DuckReleaseTime);
        Float(TEXT("ForceClampSFXRadius"), MaxRadius[0]);
        Float(TEXT("ForceClampAmbientRadius"), MaxRadius[1]);
        Float(TEXT("ForceClampVoiceRadius"), MaxRadius[2]);
    }

    UBOOL Init() override
    {
        for (INT i = 0; i < ARRAY_COUNT(PortListeners); i++)
            PortListeners[i].Init(this, i);

        // port: a missing Channels key would leave no voices
        if (Channels <= 0)
            Channels = 32;
        for (INT i = 0; i < Channels; i++)
            Voices.push_back(new FPortSource(this));
        Transient = new FPortSource(this);

        GAudioSubsystem = this;
        Loader.Cache = &WaveCache;
        Loader.Start();
        bOutputStarted = port::StartAudio(OutputRate, &UPortAudioSubsystem::Render, this);
        if (!bOutputStarted)
            GLog->Logf(TEXT("PortAudio: no sound output"));
        MovieSound.Subsystem = this;
        GPortMovieSound = &MovieSound;
        return UAudioSubsystem::Init();
    }

    void Destroy() override
    {
        if (GPortMovieSound == &MovieSound)
            GPortMovieSound = nullptr;
        if (bOutputStarted)
            port::StopAudio();
        bOutputStarted = false;
        for (FPortSource* Voice : Voices)
            delete Voice;
        Voices.clear();
        delete Transient;
        Transient = nullptr;
        // the loader reads from the banks, so it stops first
        Loader.Stop();
        WaveCache.Clear();
        Banks.clear();
        BankByPackage.clear();
        if (GAudioSubsystem == this)
            GAudioSubsystem = nullptr;
        UAudioSubsystem::Destroy();
    }

    static void Render(float* Out, int Frames, void* User)
    {
        memset(Out, 0, Frames * 2 * sizeof(float));
        UPortAudioSubsystem* Self = static_cast<UPortAudioSubsystem*>(User);
        // the game thread holds this only to start or stop a voice, so missing it costs one quiet buffer at most
        if (!Self->MixerLock.try_lock())
            return;
        Self->SendBuffer.assign(Frames * 2, 0.f);
        for (FPortSource* Source : Self->Voices)
            Self->MixVoice(Source, Out, Frames);
        Self->MixVoice(Self->Transient, Out, Frames);
        Self->Reverb.Process(Self->SendBuffer.data(), Out, Frames);
        Self->MixMovie(Out, Frames);
        Self->MixerLock.unlock();
        for (int i = 0; i < Frames * 2; i++)
            Out[i] = std::clamp(Out[i], -1.f, 1.f);
    }

    void MixMovie(float* Out, int Frames)
    {
        const size_t Count = std::min<size_t>(Frames * 2, MovieSamples.size() - MovieRead);
        for (size_t i = 0; i < Count; i++)
            Out[i] += MovieSamples[MovieRead + i];
        MovieRead += Count;
    }

    void MixVoice(FPortSource* Source, float* Out, int Frames)
    {
        std::lock_guard<std::mutex> Guard(Source->Voice.Lock);
        if (Source->Voice.Wave && !Source->Voice.bPaused.load())
            Source->Voice.Mix(Out, SendBuffer.data(), Frames);
    }

    // the bank for a package, opened the first time. file names are upper case on the disc.
    FXactBank* FindBank(const std::string& Package, INT* OutIndex)
    {
        auto Found = BankByPackage.find(Package);
        if (Found != BankByPackage.end())
        {
            *OutIndex = Found->second;
            return Found->second >= 0 ? Banks[Found->second].get() : nullptr;
        }
        const std::string Directory = std::string(appBaseDir()) + "../Sounds/";
        auto Bank = std::make_unique<FXactBank>();
        bool bLoaded = Bank->Waves.Open(Directory + Package + ".xwb") && ReadWholeFile(Directory + Package + ".xsb", Bank->Sounds)
            && Bank->LoadWaves() && Bank->LoadCues();
        if (!bLoaded)
        {
            GLog->Logf(TEXT("PortAudio: no bank for %s"), Package.c_str());
            BankByPackage[Package] = -1;
            *OutIndex = -1;
            return nullptr;
        }
        GLog->Logf(TEXT("PortAudio: bank %s, %i waves, %i cues"), Package.c_str(), (INT)Bank->Entries.size(), (INT)Bank->Cues.size());
        Banks.push_back(std::move(Bank));
        *OutIndex = static_cast<INT>(Banks.size()) - 1;
        BankByPackage[Package] = *OutIndex;
        return Banks.back().get();
    }

    static std::string Upper(const TCHAR* Text)
    {
        std::string Result(Text);
        for (char& C : Result)
            C = static_cast<char>(toupper(static_cast<unsigned char>(C)));
        return Result;
    }

    // as the xbox: the outermost package names the bank, the upper case path names the cue
    void RegisterSound(USound* Sound) override
    {
        INT BankIndex = -1;
        FXactBank* Bank = FindBank(Upper(Sound->GetOutermostPackage()->GetName()), &BankIndex);
        if (!Bank)
            return;
        auto Cue = Bank->Cues.find(Upper(Sound->GetPathName()));
        if (Cue == Bank->Cues.end())
        {
            GLog->Logf(TEXT("PortAudio: no cue for %s"), Sound->GetPathName());
            return;
        }
        const FXactWave& Wave = Bank->Entries[Cue->second.Wave];
        Sound->SetXBBankHandle(BankIndex);
        Sound->SetHandle(Cue->second.Wave + 1);
        if (Cue->second.bLoop)
            Sound->Looping = 1;
        Sound->SetDuration(Wave.Rate ? static_cast<FLOAT>(Wave.Blocks) * SamplesPerBlock / Wave.Rate : 0.f);
    }

    void UnregisterSound(USound* Sound) override { Sound->SetHandle(0); }

    FLOAT GetSoundDuration(USound* Sound) override
    {
        if (!Sound->GetHandle())
            RegisterSound(Sound);
        if (!Sound->GetHandle())
            return 0.f;
        const FXactWave& Wave = Banks[Sound->GetXBBankHandle()]->Entries[Sound->GetHandle() - 1];
        return Wave.Rate ? static_cast<FLOAT>(Wave.Blocks) * SamplesPerBlock / Wave.Rate : 0.f;
    }

    const FXactWave* WaveFor(USound* Sound)
    {
        return Sound->GetHandle() ? &Banks[Sound->GetXBBankHandle()]->Entries[Sound->GetHandle() - 1] : nullptr;
    }

    INT GetSourceCount() override { return static_cast<INT>(Voices.size()); }
    FAbstractSource* GetSourceByIndex(INT Index) override { return Voices[Index]; }
    FAbstractSource* GetTransientSource() override { return Transient; }

    // the found voice becomes the spare and the spare takes its slot
    void SetTransientSource(FAbstractSource* Source) override
    {
        for (FPortSource*& Voice : Voices)
        {
            if (Voice == Source)
            {
                Voice = Transient;
                Transient = static_cast<FPortSource*>(Source);
                return;
            }
        }
    }

    // follows 0x24640a. the queued source is copied to the spare voice, which then takes a slot.
    void PlaySource(FAbstractSource* Source) override
    {
        if (Viewport && Source->Sound && Source->Sound->IsValid())
        {
            if (!Source->Sound->GetHandle())
            {
                GLog->Logf(TEXT("WARNING : UPortAudioSubsystem::PlaySource() :  Attempting to play unregistered sound! Ignoring Play!"));
                return;
            }
            const UBOOL bStartPaused = Source->IsQueued() ? Source->bPaused : 0;
            Source->Volume = std::clamp(Source->Volume, 0.f, 1.f);
            Source->Pitch = std::clamp(Source->Pitch, 0.5f, 2.f);
            FPortSource* Spare = Transient;
            *static_cast<FAbstractSource*>(Spare) = *Source;
            if (FindSource())
            {
                Spare->Play();
                Spare->StartTime = 0.0;
                if (bStartPaused)
                    Spare->Pause(1);
                return;
            }
        }
        Source->Clear();
    }

    // a voice that reached its end is freed here: the update loop still reads the sound after Update
    void PlatformUpdate(FSceneNode* SceneNode, FLOAT DeltaTime) override
    {
        for (FPortSource* Source : Voices)
            if (Source->bInUse && Source->IsFinished())
                Source->Clear();
    }

    void PlatformTick(FLOAT DeltaTime) override {}
    void UpdateListener(FListener* Listener) override {}
    void SetVoiceNetRate(INT Rate) override {}
    INT GetVoiceNetRate() override { return 0; }
    void SetEnvironmentEffect(UI3DL2Listener* Effect, UI3DL2Listener* EffectXBox) override;
    FListener* GetListener(INT ViewportIndex) override { return &PortListeners[ViewportIndex]; }
};

IMPLEMENT_CLASS(UPortAudioSubsystem, PortDrv)

#if !AIWHA_OPENAL
// a build without openal still has the device the pc release's ini names. this mixer finds no banks in the pc's
// files, so the game runs on silent.
class UALAudioSubsystem : public UPortAudioSubsystem
{
    DECLARE_CLASS(UALAudioSubsystem, UPortAudioSubsystem, 0x4, UObject)
public:
    // the properties are the base's
    void StaticConstructor() {}
};
IMPLEMENT_CLASS(UALAudioSubsystem, PortDrv)
#endif

static_assert(!std::is_abstract_v<UPortAudioSubsystem>);

void FPortSource::Clear()
{
    std::shared_ptr<FWaveStream> Stream;
    FWaveBytes Resident;
    {
        std::lock_guard<std::mutex> Guard(Voice.Lock);
        // port: a voice line's end, finished or cut, with how far it got
        if (bInUse && Sound && Sound->GetParams()->Category == 1 && (Voice.Wave || Voice.bFinished.load()))
            GLog->Logf(TEXT("voice line: end %s id %d %s at block %u of %u"), Sound->GetName(), Id,
                Voice.bFinished.load() ? TEXT("finished") : TEXT("stopped"), Voice.Block, Voice.Wave ? Voice.Wave->Blocks : 0u);
        Voice.Wave = nullptr;
        Stream.swap(Voice.Stream);
        Resident.swap(Voice.Resident);
    }
    if (Stream)
        Stream->bStopped.store(true);
    Voice.bFinished.store(false);
    Voice.bPaused.store(false);
    FAbstractSource::Clear();
}

UBOOL FPortSource::Play()
{
    FPortZone PortZone(PZ_AudioPlay, Sound ? Sound->GetFName().GetIndex() : 0, 0);
    UPortAudioSubsystem* Subsystem = static_cast<UPortAudioSubsystem*>(Audio);
    const FXactWave* Wave = Sound ? Subsystem->WaveFor(Sound) : nullptr;
    if (!Wave || !Wave->Blocks)
    {
        Clear();
        return 0;
    }
    const bool bLoop = (Flags & 2) != 0;
    // a short wave from the cache; a long one starts with its first read done here so it plays at once
    FWaveBytes Resident;
    std::shared_ptr<FWaveStream> Stream;
    if (Wave->Bytes <= ResidentWaveBytes)
        Resident = Subsystem->WaveCache.Find(*Wave);
    if (!Resident)
    {
        // port: nothing is read here. a short wave not cached yet plays as a stream the loader thread fills, and is
        // read whole into the cache for next time; the voice is silent until its first block is in, a few ms
        if (Wave->Bytes <= ResidentWaveBytes)
        {
            Subsystem->Loader.AddFill(Wave);
        }
        Stream = std::make_shared<FWaveStream>(*Wave, bLoop);
    }
    if (!Resident && !Stream)
    {
        Clear();
        return 0;
    }
    UpdateGains();
    std::shared_ptr<FWaveStream> OldStream;
    FWaveBytes OldResident;
    {
        std::lock_guard<std::mutex> Guard(Voice.Lock);
        OldStream.swap(Voice.Stream);
        OldResident.swap(Voice.Resident);
        Voice.Resident = Resident;
        Voice.Stream = Stream;
        Voice.Wave = Wave;
        Voice.bLoop = bLoop;
        Voice.Block = 0;
        Voice.Played = 0;
        Voice.Position = 0;
        Voice.CurrentLeft = 0.f;
        Voice.CurrentRight = 0.f;
        Voice.CurrentFilter = Voice.Filter.load(std::memory_order_relaxed);
        Voice.LowLeft = 0.f;
        Voice.LowRight = 0.f;
        Voice.bFinished.store(false);
        Voice.bPrimed = Voice.DecodeCurrent();
    }
    if (OldStream)
        OldStream->bStopped.store(true);
    if (Stream)
        Subsystem->Loader.Add(Stream);
    return 1;
}

// as the xbox's 0x002469d0: the xbox effect when given, clamped into an i3dl2 listener with the room level at full
void UPortAudioSubsystem::SetEnvironmentEffect(UI3DL2Listener* Effect, UI3DL2Listener* EffectXBox)
{
    UI3DL2Listener* Listener = EffectXBox ? EffectXBox : Effect;
    if (Listener == CurrentEffect)
        return;
    FI3DL2Params P;
    if (!Listener)
    {
        P.Room = P.RoomHF = P.Reflections = P.Reverb = -10000;
        P.DecayTime = 0.1f;
        P.DecayHFRatio = 0.5f;
        P.HFReference = 5000.f;
    }
    else
    {
        P.Room = 0;
        P.RoomHF = Clamp(Listener->RoomHF, -10000, 0);
        P.RoomRolloffFactor = Clamp(Listener->RoomRolloffFactor, 0.f, 9.999f);
        P.DecayTime = Clamp(Listener->DecayTime, 0.1f, 20.f);
        P.DecayHFRatio = Clamp(Listener->DecayHFRatio, 0.1f, 2.f);
        P.Reflections = Clamp(Listener->Reflections, -10000, 1000);
        P.ReflectionsDelay = Clamp(Listener->ReflectionsDelay, 0.f, 0.2999f);
        P.Reverb = Clamp(Listener->Reverb, -10000, 2000);
        P.ReverbDelay = Clamp(Listener->ReverbDelay, 0.f, 0.1f);
        P.Diffusion = Clamp(Listener->EnvironmentDiffusion, 0.f, 100.f);
        P.Density = Clamp(Listener->Density, 0.f, 100.f);
        P.HFReference = Clamp(Listener->HFReference, 20.f, 20000.f);
    }
    {
        std::lock_guard<std::mutex> Lock(MixerLock);
        Reverb.SetParams(P);
    }
    RoomRolloff = P.RoomRolloffFactor;
    CurrentEffect = Listener;
    GLog->Logf(TEXT("PortAudio: reverb %s room hf %d rolloff %.2f decay %.2f hf ratio %.2f reflections %d at %.3f reverb %d at %.3f diffusion %.0f density %.0f hf ref %.0f"),
        Listener ? Listener->GetPathName() : TEXT("off"), P.RoomHF, P.RoomRolloffFactor, P.DecayTime, P.DecayHFRatio,
        P.Reflections, P.ReflectionsDelay, P.Reverb, P.ReverbDelay, P.Diffusion, P.Density, P.HFReference);
}

// volume by category, then a distance falloff, a pan and filtering for sounds with a place. the falloff, pan and
// behind cue are the port's own: on the xbox the global rolloff is 0, so sounds kept full volume and hrtf placed them.
// the occlusion filter follows the xbox source's i3dl2 occlusion (0x00246d5a).
void FPortSource::UpdateGains()
{
    if (!Sound)
        return;
    const FLOAT Master = Audio->GetMasterVolumeMultiplier(Sound->GetParams()->Category);
    FLOAT Left = Volume * Master;
    FLOAT Right = Left;
    FLOAT SendGain = 0.f;
    // the high band's gain against the low band's at the filter's reference frequency
    FLOAT HighRatio = 1.f;
    if (!(Flags & 0x100))
    {
        FListener* Listener = Audio->GetListener(ViewportIndex);
        const FVector Relative = Listener->WorldToCamera.TransformFVector(Location);
        const FLOAT Distance = Relative.Size();
        if (!(Flags & 0x1000))
        {
            // full inside 4 m (100 units a metre), 0.67 at 12 m, then a taper to nothing at the radius
            const FLOAT Reach = SmoothedRadius * 100.f;
            FLOAT Falloff = Distance > PortFullVolumeDistance ? 1.f / (1.f + PortFalloffRolloff * (Distance / PortFullVolumeDistance - 1.f)) : 1.f;
            const FLOAT Fraction = Reach > 0.f ? Distance / Reach : 1.f;
            Falloff *= Clamp(1.f - Fraction * Fraction * Fraction * Fraction, 0.f, 1.f);
            // the xbox kept direct and reverb at full volume at any distance, so the send takes the port's falloff too
            // and the wet to dry balance stays the xbox's; a full send under a faded direct sound made far sounds
            // mostly reverb. the room rolloff factor takes more off, and the send stops past the radius.
            const FLOAT Rolloff = Min(static_cast<UPortAudioSubsystem*>(Audio)->RoomRolloff, 1.f);
            SendGain = Fraction < 1.f ? Left * Falloff * (1.f + (Falloff - 1.f) * Rolloff) : 0.f;
            Left *= Falloff;
            Right *= Falloff;
        }
        else
            SendGain = Left;
        if (Distance > 1.f)
        {
            const FLOAT Pan = Clamp(Relative.X / Distance, -1.f, 1.f);
            Left *= Min(1.f, 1.f - Pan);
            Right *= Min(1.f, 1.f + Pan);
            // behind the listener: a little quieter and duller
            const FLOAT Behind = Clamp(-Relative.Z / Distance, 0.f, 1.f);
            Left *= 1.f - PortBehindVolume * Behind;
            Right *= 1.f - PortBehindVolume * Behind;
            HighRatio *= 1.f - PortBehindDull * Behind;
        }
        if (!(Flags & 0x800) && BaseRadius > 0.f)
        {
            // as the xbox: occlusion shrinks the radius; the open fraction to the fifth power is the occlusion level
            // in hundredths of a decibel times -10000 at the reference, and the low band gets that times the level
            FLOAT Open = 1.f - SmoothedRadius / BaseRadius;
            if (!(Open >= 1e-5f))
                Open = 1e-5f;
            const FLOAT Occlusion = Clamp(Open * Open * Open * Open * Open, 0.f, 1.f);
            const FLOAT LowGain = powf(10.f, -5.f * Occlusion * Occlusion);
            Left *= LowGain;
            Right *= LowGain;
            HighRatio *= powf(10.f, -5.f * Occlusion * (1.f - Occlusion));
        }
    }
    // a one pole low pass with HighRatio of the gain at the reference
    FLOAT FilterAlpha = 1.f;
    if (HighRatio < 0.99f)
    {
        const FLOAT Ratio = Max(HighRatio, 1e-4f);
        const FLOAT Cutoff = PortFilterReference / appSqrt(1.f / (Ratio * Ratio) - 1.f);
        FilterAlpha = 1.f - expf(-2.f * 3.14159265f * Cutoff / OutputRate);
    }
    const FXactWave* Wave = static_cast<UPortAudioSubsystem*>(Audio)->WaveFor(Sound);
    Voice.Left.store(Left, std::memory_order_relaxed);
    Voice.Right.store(Right, std::memory_order_relaxed);
    Voice.Send.store(SendGain, std::memory_order_relaxed);
    Voice.Filter.store(FilterAlpha, std::memory_order_relaxed);
    if (Wave)
        Voice.Step.store(Pitch * Wave->Rate / OutputRate, std::memory_order_relaxed);
}

// the sound of a movie goes straight to the output, past the voices
void FMixMovieSound::Queue(const float* Stereo, int Frames)
{
    std::lock_guard<std::mutex> Guard(Subsystem->MixerLock);
    Subsystem->MovieSamples.erase(Subsystem->MovieSamples.begin(), Subsystem->MovieSamples.begin() + Subsystem->MovieRead);
    Subsystem->MovieRead = 0;
    Subsystem->MovieSamples.insert(Subsystem->MovieSamples.end(), Stereo, Stereo + Frames * 2);
}

int FMixMovieSound::Queued()
{
    std::lock_guard<std::mutex> Guard(Subsystem->MixerLock);
    return static_cast<int>((Subsystem->MovieSamples.size() - Subsystem->MovieRead) / 2);
}

void FMixMovieSound::Clear()
{
    std::lock_guard<std::mutex> Guard(Subsystem->MixerLock);
    Subsystem->MovieSamples.clear();
    Subsystem->MovieRead = 0;
}
