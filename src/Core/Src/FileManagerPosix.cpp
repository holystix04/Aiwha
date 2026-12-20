// port code: replaces the xbox file manager. not part of the decompilation.

#include <algorithm>
#ifdef __vita__
extern "C" void VitaPinWorker(const char* Name);
#endif
#include <cctype>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cstdio>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <new>
#include <cstdlib>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <string>
#include <unordered_map>
#include <vector>
#ifdef __vita__
#include <malloc.h>
#include <psp2/io/devctl.h>
#include <psp2/io/fcntl.h>
#endif

#include "Core.h"

FFileManager* GFileManager;

namespace
{
    void Exchange(FString& A, FString& B)
    {
        FString Temp(A);
        A = B;
        B = Temp;
    }

    // the engine's file patterns use only * and ?. not every host's c library has fnmatch.
    bool WildcardMatch(const char* Pattern, const char* Name)
    {
        const char* Star = nullptr;
        const char* Resume = nullptr;
        while (*Name)
        {
            if (*Pattern == '*')
            {
                Star = Pattern++;
                Resume = Name;
            }
            else if (*Pattern == '?' || *Pattern == *Name)
            {
                Pattern++;
                Name++;
            }
            else if (Star)
            {
                Pattern = Star + 1;
                Name = ++Resume;
            }
            else
                return false;
        }
        while (*Pattern == '*')
            Pattern++;
        return !*Pattern;
    }

    void MakeDirectoryTree(const std::string& Path)
    {
        for (size_t Slash = Path.find('/', 1); Slash != std::string::npos; Slash = Path.find('/', Slash + 1))
            mkdir(Path.substr(0, Slash).c_str(), 0755);
        mkdir(Path.c_str(), 0755);
    }

    // host folder for an xbox drive, with a trailing slash. empty means relative to the working directory.
    std::string DriveRoot(char Drive)
    {
        if (Drive >= 'a' && Drive <= 'z')
            Drive -= 'a' - 'A';
        if (Drive == 'D')
        {
            // the disc is the parent of the base (System) directory
            std::string Base(appBaseDir());
            while (!Base.empty() && Base.back() == '/')
                Base.pop_back();
            const size_t Slash = Base.rfind('/');
            return Slash == std::string::npos ? std::string() : Base.substr(0, Slash + 1);
        }
        if (Drive == 'T' || Drive == 'U' || Drive == 'Z')
        {
#ifdef __vita__
            // beside the game's folders on the memory card
            const std::string Root = std::string("ux0:data/deltasquad/") + Drive;
#else
            const char* Home = getenv("HOME");
            if (!Home)
                return std::string();
            const std::string Root = std::string(Home) + "/Library/Application Support/deltasquad/" + Drive;
#endif
            MakeDirectoryTree(Root);
            return Root + "/";
        }
        return std::string();
    }

    // xbox drive paths: D: is the game folder, T:/U:/Z: live in the per-user folder
    std::string ToHostPath(const TCHAR* Filename)
    {
        std::string Path(Filename);
        if (Path.size() >= 2 && Path[1] == ':')
        {
            const std::string Root = DriveRoot(Path[0]);
            Path.erase(0, 2);
            while (!Path.empty() && (Path[0] == '\\' || Path[0] == '/'))
                Path.erase(0, 1);
            Path = Root + Path;
            if (Path.empty())
                Path = ".";
        }
        for (char& Ch : Path)
        {
            if (Ch == '\\')
                Ch = '/';
        }
        return Path;
    }

    std::string LowerText(std::string Text)
    {
        for (char& C : Text)
            C = static_cast<char>(tolower(static_cast<unsigned char>(C)));
        return Text;
    }

    // the folder holding the game's folders (the D: drive), with a trailing slash: the parent of the base directory
    std::string GameRoot()
    {
        std::string Base(appBaseDir());
        while (!Base.empty() && Base.back() == '/')
            Base.pop_back();
        const size_t Slash = Base.rfind('/');
        return Slash == std::string::npos ? std::string() : Base.substr(0, Slash + 1);
    }

    // a host path made absolute against the working directory, with "." and ".." folded away
    std::string AbsolutePath(const std::string& Path)
    {
        std::string Full = Path;
        if (Path.find(':') == std::string::npos && (Path.empty() || Path[0] != '/'))
        {
            char Cwd[512];
            if (getcwd(Cwd, sizeof(Cwd)))
                Full = std::string(Cwd) + "/" + Path;
        }
        // the vita's getcwd writes "ux0:/data" where its paths elsewhere read "ux0:data"
        const size_t Device = Full.find(':');
        if (Device != std::string::npos && Device + 1 < Full.size() && Full[Device + 1] == '/')
            Full.erase(Device + 1, 1);
        std::vector<std::string> Parts;
        size_t Start = 0;
        while (Start <= Full.size())
        {
            size_t End = Full.find('/', Start);
            if (End == std::string::npos)
                End = Full.size();
            const std::string Part = Full.substr(Start, End - Start);
            if (Part == "..")
            {
                if (Parts.size() > 1)
                    Parts.pop_back();
            }
            else if (Part != "." && !(Part.empty() && !Parts.empty()))
                Parts.push_back(Part);
            Start = End + 1;
        }
        std::string Result;
        for (size_t i = 0; i < Parts.size(); i++)
            Result += (i ? "/" : "") + Parts[i];
        return Result;
    }

    // a host path as a path inside the game root ("System/Core.u"), or false when it lies outside it
    bool GameRelative(const std::string& HostPath, std::string& Relative)
    {
        const std::string Root = AbsolutePath(GameRoot());
        const std::string Full = AbsolutePath(HostPath);
        if (Root.empty() || Full.size() <= Root.size() + 1 || LowerText(Full.substr(0, Root.size())) != LowerText(Root) || Full[Root.size()] != '/')
            return false;
        Relative = Full.substr(Root.size() + 1);
        return true;
    }

    // the game's xbox disc image (any .iso in the game root). files not found loose are read out of it, so the
    // player only copies the iso; the game's own writes still go to loose files, which are found first.
    class FDiscImage
    {
    public:
        struct FEntry
        {
            SQWORD Offset = 0; // from the start of the image
            INT Size = 0;
            bool Directory = false;
        };

        // finds and indexes the image on first use
        static FDiscImage& Get()
        {
            static FDiscImage Disc;
            static bool Tried = false;
            if (!Tried)
            {
                Tried = true;
                Disc.Load();
            }
            return Disc;
        }

        bool IsOpen() const { return !ImagePath.empty(); }
        const std::string& Path() const { return ImagePath; }

        const FEntry* Find(const std::string& Relative) const
        {
            auto Found = Entries.find(LowerText(Relative));
            return Found == Entries.end() ? nullptr : &Found->second;
        }

        // the names in a folder, as the disc spells them
        const std::vector<std::string>* List(const std::string& RelativeFolder) const
        {
            auto Found = Children.find(LowerText(RelativeFolder));
            return Found == Children.end() ? nullptr : &Found->second;
        }

    private:
        // the xdvdfs volume sits at the start of the game partition, which a full disc dump puts after the video one
        static constexpr SQWORD Partitions[] = {0, 0x18300000, 0xFD90000, 0x2080000};
        static constexpr SQWORD SectorSize = 2048;

        std::string ImagePath;
        std::unordered_map<std::string, FEntry> Entries;
        std::unordered_map<std::string, std::vector<std::string>> Children;
#ifdef __vita__
        SceUID File = -1;
#else
        FILE* File = nullptr;
#endif

        bool ReadAt(void* Dest, INT Length, SQWORD Offset)
        {
#ifdef __vita__
            return sceIoPread(File, Dest, Length, Offset) == Length;
#else
            return fseeko(File, Offset, SEEK_SET) == 0 && fread(Dest, 1, Length, File) == static_cast<size_t>(Length);
#endif
        }

        void Load()
        {
            const std::string Root = GameRoot();
            DIR* Dir = opendir(Root.empty() ? "." : Root.c_str());
            if (!Dir)
            {
                if (GLog)
                    GLog->Logf(TEXT("Disc image: game folder %s could not be opened"), Root.c_str());
                return;
            }
            std::string Candidate;
            while (dirent* Entry = readdir(Dir))
            {
                const std::string Name = Entry->d_name;
                if (Name.size() > 4 && LowerText(Name.substr(Name.size() - 4)) == ".iso" && Name[0] != '.')
                {
                    Candidate = Root + Name;
                    break;
                }
            }
            closedir(Dir);
            if (Candidate.empty())
            {
                if (GLog)
                    GLog->Logf(TEXT("Disc image: no .iso in %s, only loose files are used"), Root.c_str());
                return;
            }
#ifdef __vita__
            File = sceIoOpen(Candidate.c_str(), SCE_O_RDONLY, 0);
            if (File < 0)
            {
                if (GLog)
                    GLog->Logf(TEXT("Disc image: %s could not be opened (0x%08x)"), Candidate.c_str(), static_cast<unsigned>(File));
                return;
            }
#else
            File = fopen(Candidate.c_str(), "rb");
            if (!File)
                return;
#endif
            for (SQWORD Partition : Partitions)
            {
                BYTE Volume[28];
                if (!ReadAt(Volume, sizeof(Volume), Partition + 32 * SectorSize) || memcmp(Volume, "MICROSOFT*XBOX*MEDIA", 20) != 0)
                    continue;
                DWORD RootSector, RootSize;
                memcpy(&RootSector, Volume + 20, 4);
                memcpy(&RootSize, Volume + 24, 4);
                ReadFolder(Partition, RootSector, RootSize, std::string());
                ImagePath = Candidate;
                if (GLog)
                    GLog->Logf(TEXT("Disc image: %s, %i entries"), Candidate.c_str(), static_cast<INT>(Entries.size()));
                break;
            }
#ifdef __vita__
            sceIoClose(File);
            File = -1;
#else
            fclose(File);
            File = nullptr;
#endif
            if (ImagePath.empty() && GLog)
                GLog->Logf(TEXT("Disc image: %s is not an xbox disc"), Candidate.c_str());
        }

        // a folder's entries form a binary tree of records: left and right links in dwords, first sector, size,
        // attributes, name length, name
        void ReadFolder(SQWORD Partition, DWORD Sector, DWORD Size, const std::string& Prefix)
        {
            std::vector<std::string>& Names = Children[LowerText(Prefix)];
            if (!Size)
                return;
            std::vector<BYTE> Bytes(Size);
            if (!ReadAt(Bytes.data(), static_cast<INT>(Size), Partition + Sector * SectorSize))
                return;
            std::vector<DWORD> Pending = {0};
            std::vector<bool> Seen(Size / 4 + 1, false);
            while (!Pending.empty())
            {
                const DWORD At = Pending.back() * 4;
                Pending.pop_back();
                if (At + 14 > Size || Seen[At / 4])
                    continue;
                Seen[At / 4] = true;
                _WORD Left, Right;
                DWORD EntrySector, EntrySize;
                memcpy(&Left, &Bytes[At], 2);
                memcpy(&Right, &Bytes[At + 2], 2);
                if (Left == 0xffff && Right == 0xffff)
                    continue; // padding
                memcpy(&EntrySector, &Bytes[At + 4], 4);
                memcpy(&EntrySize, &Bytes[At + 8], 4);
                const BYTE Attributes = Bytes[At + 12];
                const BYTE NameLength = Bytes[At + 13];
                if (At + 14 + NameLength > Size)
                    continue;
                const std::string Name(reinterpret_cast<const char*>(&Bytes[At + 14]), NameLength);
                if (Left)
                    Pending.push_back(Left);
                if (Right)
                    Pending.push_back(Right);
                const std::string Path = Prefix.empty() ? Name : Prefix + "/" + Name;
                FEntry Entry;
                Entry.Offset = Partition + static_cast<SQWORD>(EntrySector) * SectorSize;
                Entry.Size = static_cast<INT>(EntrySize);
                Entry.Directory = (Attributes & 0x10) != 0;
                Entries[LowerText(Path)] = Entry;
                Names.push_back(Name);
                if (Entry.Directory)
                    ReadFolder(Partition, EntrySector, EntrySize, Path);
            }
        }
    };
    constexpr SQWORD FDiscImage::Partitions[];

#ifdef __vita__
    // the port's own files packed in the vpk (System/VitaPort.ini, PortSystem), found after loose files
    std::string PackagedPath(const std::string& Relative)
    {
        return "app0:" + Relative;
    }
#endif

    // a file's bytes, or with Base a file inside the disc image starting at that offset
    class FArchiveFileReaderPosix : public FArchive
    {
    public:
        FArchiveFileReaderPosix(FILE* InFile, INT InSize, SQWORD InBase = 0)
            : File(InFile)
            , Size(InSize)
            , Base(InBase)
        {
            ArIsLoading = true;
            ArIsPersistent = true;
            Seek(0);
        }
        ~FArchiveFileReaderPosix() override { fclose(File); }

        void Serialize(void* V, INT Length) override
        {
            if (Length && fread(V, Length, 1, File) != 1)
            {
                ArIsError = true;
                GError->Logf(TEXT("ReadFile failed: %i bytes at %i of %i"), Length, Tell(), Size);
            }
        }
#ifdef __vita__
        // the vita reads through FArchiveFileReaderVita; this one never holds a disc file there
        INT Tell() override { return static_cast<INT>(ftell(File)); }
        void Seek(INT Pos) override { fseek(File, Pos, SEEK_SET); }
#else
        INT Tell() override { return static_cast<INT>(ftello(File) - Base); }
        void Seek(INT Pos) override { fseeko(File, Base + Pos, SEEK_SET); }
#endif
        INT TotalSize() override { return Size; }

    private:
        FILE* File;
        INT   Size;
        SQWORD Base;
    };

#ifdef __vita__
    // the vita allows 50 open files to a process while the game keeps every package's file open, and its c library
    // reads slowly through stdio. so each reader opens its file only while it is among the most recently used, and
    // reads with sceIoPread through its own buffer at 512 byte offsets, as the system reads fastest.
    class FArchiveFileReaderVita : public FArchive
    {
    public:
        // with Base, the file is inside the disc image at Path, starting at that offset
        FArchiveFileReaderVita(const std::string& InPath, SceUID InFile, INT InSize, SQWORD InBase = 0)
            : Path(InPath)
            , File(InFile)
            , Size(InSize)
            , Base(InBase)
        {
            ArIsLoading = true;
            ArIsPersistent = true;
            Opened(this);
        }
        ~FArchiveFileReaderVita() override
        {
            CloseFile();
            free(Buffer);
        }

        void Serialize(void* V, INT Length) override
        {
            BYTE* Dest = static_cast<BYTE*>(V);
            while (Length > 0)
            {
                if (Pos >= BufferStart && Pos < BufferStart + BufferCount)
                {
                    const INT Count = Min(Length, BufferStart + BufferCount - Pos);
                    memcpy(Dest, Buffer + (Pos - BufferStart), Count);
                    Dest += Count;
                    Pos += Count;
                    Length -= Count;
                }
                else if (Length >= BufferSize)
                {
                    // a large read goes straight to its destination
                    if (!Read(Dest, Length, Pos))
                        return;
                    Pos += Length;
                    Length = 0;
                }
                else
                {
                    if (!Buffer)
                        Buffer = static_cast<BYTE*>(memalign(64, BufferSize));
                    BufferStart = Pos & ~511;
                    BufferCount = Min(BufferSize, Size - BufferStart);
                    if (BufferCount <= 0 || !Read(Buffer, BufferCount, BufferStart))
                    {
                        BufferCount = 0;
                        return;
                    }
                }
            }
        }
        INT Tell() override { return Pos; }
        INT TotalSize() override { return Size; }
        void Seek(INT InPos) override { Pos = InPos; }

    private:
        static constexpr INT BufferSize = 64 * 1024;
        static constexpr INT MaxOpen = 24;
        // what a read returns on a file opened before a suspend
        static constexpr unsigned StaleHandle = 0x80010013;

        std::string Path;
        SceUID File;
        INT Size;
        SQWORD Base;
        INT Pos = 0;
        BYTE* Buffer = nullptr;
        INT BufferStart = 0;
        INT BufferCount = 0;
        DWORD LastUse = 0;

        static FArchiveFileReaderVita* OpenReaders[MaxOpen];
        static DWORD UseCount;

        bool Read(void* Dest, INT Length, INT Offset)
        {
            if (File < 0)
            {
                File = sceIoOpen(Path.c_str(), SCE_O_RDONLY, 0);
                if (File < 0)
                    GError->Logf(TEXT("ReadFile failed: could not open %s again (0x%08x)"), Path.c_str(), static_cast<DWORD>(File));
                Opened(this);
            }
            LastUse = ++UseCount;
            int Got = sceIoPread(File, Dest, Length, Base + Offset);
            if (Got == static_cast<int>(StaleHandle))
            {
                // a suspend leaves every open file under ux0:data unusable, so the file is opened again
                sceIoClose(File);
                File = sceIoOpen(Path.c_str(), SCE_O_RDONLY, 0);
                Got = File >= 0 ? sceIoPread(File, Dest, Length, Base + Offset) : -1;
            }
            if (Got != Length)
            {
                ArIsError = true;
                GError->Logf(TEXT("ReadFile failed: %i bytes at %i of %i"), Length, Offset, Size);
                return false;
            }
            return true;
        }

        void CloseFile()
        {
            if (File >= 0)
                sceIoClose(File);
            File = -1;
            for (FArchiveFileReaderVita*& Reader : OpenReaders)
            {
                if (Reader == this)
                    Reader = nullptr;
            }
        }

        // takes a free slot for a newly opened reader, closing the least recently used one when none is free
        static void Opened(FArchiveFileReaderVita* Reader)
        {
            FArchiveFileReaderVita** Slot = nullptr;
            for (FArchiveFileReaderVita*& Open : OpenReaders)
            {
                if (!Open)
                {
                    Slot = &Open;
                    break;
                }
                if (!Slot || Open->LastUse < (*Slot)->LastUse)
                    Slot = &Open;
            }
            if (*Slot)
                (*Slot)->CloseFile();
            *Slot = Reader;
            Reader->LastUse = ++UseCount;
        }
    };
    FArchiveFileReaderVita* FArchiveFileReaderVita::OpenReaders[MaxOpen];
    DWORD FArchiveFileReaderVita::UseCount = 0;
#endif

    // files a writer thread is still putting on disk. anything that opens, sizes, moves or deletes one of them waits
    // for it first; a folder listing or delete waits for all of them.
    std::mutex GWritingLock;
    std::condition_variable GWritingDone;
    std::vector<std::string> GWritingPaths;

    void WaitForWrite(const std::string& Path)
    {
        std::unique_lock<std::mutex> Guard(GWritingLock);
        GWritingDone.wait(Guard, [&] { return std::find(GWritingPaths.begin(), GWritingPaths.end(), Path) == GWritingPaths.end(); });
    }

    void WaitForAllWrites()
    {
        std::unique_lock<std::mutex> Guard(GWritingLock);
        GWritingDone.wait(Guard, [] { return GWritingPaths.empty(); });
    }

    // the process waits for its files at exit
    struct FWritesAtExit
    {
        ~FWritesAtExit() { WaitForAllWrites(); }
    } GWritesAtExit;

    // writes collect in memory and reach the file on Flush, at close, or past 4 MB. a package save serializes in small
    // pieces and asks Tell and Seek all the time; on the vita each of those was a call into the memory card, and a
    // checkpoint save took four seconds.
    class FArchiveFileWriterPosix : public FArchive
    {
    public:
        FArchiveFileWriterPosix(FILE* InFile, const std::string& InPath)
            : File(InFile), Path(InPath)
        {
            ArIsSaving = true;
            ArIsPersistent = true;
            // an appended file carries on from its end
            fseek(File, 0, SEEK_END);
            Pos = BufferStart = static_cast<INT>(ftell(File));
        }
        // what is still in memory goes to the file on a thread of its own, so a save does not wait for the card
        ~FArchiveFileWriterPosix() override
        {
            KeepBuffer();
            if (Kept.empty())
            {
                fclose(File);
                return;
            }
            {
                std::lock_guard<std::mutex> Guard(GWritingLock);
                GWritingPaths.push_back(Path);
            }
            std::thread([File = File, Path = Path, Spans = std::move(Kept)]() {
#ifdef __vita__
                // off the game thread's core
                VitaPinWorker(nullptr);
#endif
                for (const auto& Span : Spans)
                    if (fseek(File, Span.first, SEEK_SET) == 0)
                        fwrite(Span.second.data(), Span.second.size(), 1, File);
                fclose(File);
                std::lock_guard<std::mutex> Guard(GWritingLock);
                GWritingPaths.erase(std::find(GWritingPaths.begin(), GWritingPaths.end(), Path));
                GWritingDone.notify_all();
            }).detach();
        }

        void Serialize(void* V, INT Length) override
        {
            if (!Length)
                return;
            // a write outside the collected span keeps what is collected for later and starts a new span
            if (Pos < BufferStart || Pos > BufferStart + static_cast<INT>(Buffer.size()))
            {
                KeepBuffer();
                BufferStart = Pos;
            }
            const size_t Offset = static_cast<size_t>(Pos - BufferStart);
            if (Offset + Length > Buffer.size())
                Buffer.resize(Offset + Length);
            memcpy(Buffer.data() + Offset, V, Length);
            Pos += Length;
            if (Buffer.size() >= 4 * 1024 * 1024)
            {
                KeepBuffer();
                BufferStart = Pos;
            }
        }
        INT Tell() override { return Pos; }
        void Seek(INT InPos) override { Pos = InPos; }
        UBOOL Close() override
        {
            WriteKept();
            BufferStart = Pos;
            fflush(File);
            return !ArIsError;
        }
        void Flush() override
        {
            WriteKept();
            BufferStart = Pos;
            fflush(File);
        }

    private:
        // the collected span joins the kept ones; past 16 MB kept they are written now
        void KeepBuffer()
        {
            if (Buffer.empty())
                return;
            KeptBytes += Buffer.size();
            Kept.emplace_back(BufferStart, std::move(Buffer));
            Buffer = std::vector<BYTE>();
            if (KeptBytes >= 16 * 1024 * 1024)
                WriteKept();
        }
        // spans in the order written, so a later write over an earlier one wins
        void WriteKept()
        {
            KeepBuffer();
            for (const auto& Span : Kept)
                if (fseek(File, Span.first, SEEK_SET) != 0 || fwrite(Span.second.data(), Span.second.size(), 1, File) != 1)
                    ArIsError = true;
            Kept.clear();
            KeptBytes = 0;
        }

        FILE* File;
        std::string Path;
        std::vector<BYTE> Buffer;
        std::vector<std::pair<INT, std::vector<BYTE>>> Kept;
        size_t KeptBytes = 0;
        INT BufferStart = 0, Pos = 0;
    };

    class FFileManagerPosix : public FFileManager
    {
    public:
        FArchive* CreateFileReader(const TCHAR* Filename, DWORD ReadFlags, FOutputDevice* Error) override
        {
#ifdef __vita__
            // the system's own open does not know the c library's working directory
            std::string Path = ToHostPath(Filename);
            WaitForWrite(Path);
            if (Path.find(':') == std::string::npos)
            {
                char Cwd[512];
                if (getcwd(Cwd, sizeof(Cwd)))
                    Path = std::string(Cwd) + "/" + Path;
            }
            SceUID Handle = sceIoOpen(Path.c_str(), SCE_O_RDONLY, 0);
            std::string Relative;
            if (Handle < 0 && GameRelative(Path, Relative))
            {
                // the port's packaged files, then the disc
                Path = PackagedPath(Relative);
                Handle = sceIoOpen(Path.c_str(), SCE_O_RDONLY, 0);
                const FDiscImage& Disc = FDiscImage::Get();
                const FDiscImage::FEntry* Entry = Handle < 0 && Disc.IsOpen() ? Disc.Find(Relative) : nullptr;
                if (Entry && !Entry->Directory)
                {
                    Handle = sceIoOpen(Disc.Path().c_str(), SCE_O_RDONLY, 0);
                    if (Handle >= 0)
                        return new FArchiveFileReaderVita(Disc.Path(), Handle, Entry->Size, Entry->Offset);
                }
            }
            if (Handle < 0)
            {
                if (ReadFlags & FILEREAD_NoFail)
                    GError->Logf(TEXT("Failed to read file: %s"), Filename);
                return nullptr;
            }
            const INT HandleSize = static_cast<INT>(sceIoLseek(Handle, 0, SCE_SEEK_END));
            return new FArchiveFileReaderVita(Path, Handle, HandleSize);
#else
            const std::string Path = ToHostPath(Filename);
            WaitForWrite(Path);
            FILE* File = fopen(Path.c_str(), "rb");
            std::string Relative;
            if (!File && GameRelative(Path, Relative))
            {
                const FDiscImage& Disc = FDiscImage::Get();
                const FDiscImage::FEntry* Entry = Disc.IsOpen() ? Disc.Find(Relative) : nullptr;
                if (Entry && !Entry->Directory)
                {
                    if (FILE* Image = fopen(Disc.Path().c_str(), "rb"))
                        return new FArchiveFileReaderPosix(Image, Entry->Size, Entry->Offset);
                }
            }
            if (!File)
            {
                if (ReadFlags & FILEREAD_NoFail)
                    GError->Logf(TEXT("Failed to read file: %s"), Filename);
                return nullptr;
            }
            fseek(File, 0, SEEK_END);
            const INT Size = static_cast<INT>(ftell(File));
            fseek(File, 0, SEEK_SET);
            return new FArchiveFileReaderPosix(File, Size);
#endif
        }

        FArchive* CreateFileWriter(const TCHAR* Filename, DWORD WriteFlags, FOutputDevice* Error) override
        {
            if ((WriteFlags & FILEWRITE_NoReplaceExisting) && FileSize(Filename) >= 0)
                return nullptr;
            const std::string Path = ToHostPath(Filename);
            WaitForWrite(Path);
            FILE* File = fopen(Path.c_str(), (WriteFlags & FILEWRITE_Append) ? "ab" : "wb");
            if (!File)
            {
                if (WriteFlags & FILEWRITE_NoFail)
                    GError->Logf(TEXT("Failed to write file: %s"), Filename);
                return nullptr;
            }
            return new FArchiveFileWriterPosix(File, Path);
        }

        INT FileSize(const TCHAR* Filename) override
        {
            const std::string Path = ToHostPath(Filename);
            WaitForWrite(Path);
            FILE* File = fopen(Path.c_str(), "rb");
            std::string Relative;
            if (!File && GameRelative(Path, Relative))
            {
#ifdef __vita__
                File = fopen(PackagedPath(Relative).c_str(), "rb");
#endif
                const FDiscImage& Disc = FDiscImage::Get();
                const FDiscImage::FEntry* Entry = !File && Disc.IsOpen() ? Disc.Find(Relative) : nullptr;
                if (Entry && !Entry->Directory)
                    return Entry->Size;
            }
            if (!File)
                return -1;
            fseek(File, 0, SEEK_END);
            const INT Size = static_cast<INT>(ftell(File));
            fclose(File);
            return Size;
        }

        SQWORD GetDiskFreeSpace(const TCHAR* Path) override
        {
            const std::string HostPath = ToHostPath(Path);
#ifdef __vita__
            // newlib has no statvfs here: it answered 0 free, so the config cache never wrote a profile's User.ini
            // and every profile read as damaged on the next boot. the device behind the path answers instead.
            SceIoDevInfo Info = {};
            const size_t Colon = HostPath.find(':');
            const std::string Device = Colon == std::string::npos ? std::string("ux0:") : HostPath.substr(0, Colon + 1);
            if (sceIoDevctl(Device.c_str(), 0x3001, nullptr, 0, &Info, sizeof(Info)) < 0)
                return 0;
            return static_cast<SQWORD>(Info.free_size);
#else
            struct statvfs Stats;
            if (statvfs(HostPath.c_str(), &Stats) != 0)
                return 0;
            return static_cast<SQWORD>(Stats.f_bavail) * static_cast<SQWORD>(Stats.f_frsize);
#endif
        }

        UBOOL Move(const TCHAR* Dest, const TCHAR* Src, UBOOL Replace, UBOOL EvenIfReadOnly, UBOOL Attributes) override
        {
            const std::string HostDest = ToHostPath(Dest);
            WaitForWrite(HostDest);
            WaitForWrite(ToHostPath(Src));
            struct stat Info;
            if (!Replace && stat(HostDest.c_str(), &Info) == 0)
                return 0;
            return rename(ToHostPath(Src).c_str(), HostDest.c_str()) == 0;
        }

        UBOOL DeleteDirectory(const TCHAR* Path) override
        {
            WaitForAllWrites();
            std::string HostPath = ToHostPath(Path);
            while (!HostPath.empty() && HostPath.back() == '/')
                HostPath.pop_back();
            return rmdir(HostPath.c_str()) == 0;
        }

        UBOOL MakeDirectory(const TCHAR* Path, UBOOL Tree) override
        {
            std::string HostPath = ToHostPath(Path);
            while (!HostPath.empty() && HostPath.back() == '/')
                HostPath.pop_back();
            if (HostPath.empty() || HostPath == ".")
                return 1;
            if (Tree)
                MakeDirectoryTree(HostPath);
            return mkdir(HostPath.c_str(), 0755) == 0 || errno == EEXIST;
        }

        QWORD GetFileTime(const TCHAR* Filename) override
        {
            struct stat Info;
            WaitForWrite(ToHostPath(Filename));
            return stat(ToHostPath(Filename).c_str(), &Info) == 0 ? static_cast<QWORD>(Info.st_mtime) : 0;
        }

        FString GetDefaultDirectory() override
        {
            char Buffer[1024];
            return getcwd(Buffer, sizeof(Buffer)) ? FString(Buffer) : FString();
        }

        UBOOL Delete(const TCHAR* Filename, UBOOL RequireExists, UBOOL EvenReadOnly) override
        {
            WaitForWrite(ToHostPath(Filename));
            return unlink(ToHostPath(Filename).c_str()) == 0 || !RequireExists;
        }

        UBOOL SetDefaultDirectory(const TCHAR* Path) override
        {
            return !*Path || chdir(ToHostPath(Path).c_str()) == 0;
        }

        // the names, without the folder, of the files or folders matching the wildcard. the xbox file system
        // ignores case, so matching does too.
        TArray<FString> FindFiles(const TCHAR* Wildcard, UBOOL Files, UBOOL Directories) override
        {
            TArray<FString> Result;
            WaitForAllWrites();
            const std::string HostPath = ToHostPath(Wildcard);
            const size_t Slash = HostPath.rfind('/');
            const std::string Folder = Slash == std::string::npos ? std::string(".") : HostPath.substr(0, Slash);
            // matched without case, by lowering both sides
            const auto Lower = [](std::string Text)
            {
                for (char& C : Text)
                    C = static_cast<char>(tolower(static_cast<unsigned char>(C)));
                return Text;
            };
            const std::string Pattern = Lower(Slash == std::string::npos ? HostPath : HostPath.substr(Slash + 1));
            const auto Add = [&](const std::string& Name, bool IsDirectory)
            {
                if (!WildcardMatch(Pattern.c_str(), Lower(Name).c_str()) || !((IsDirectory && Directories) || (!IsDirectory && Files)))
                    return;
                // a loose file hides the packaged or disc file of the same name
                for (INT i = 0; i < Result.Num(); i++)
                {
                    if (!appStricmp(*Result[i], Name.c_str()))
                        return;
                }
                new(&Result[Result.Add()]) FString(Name.c_str());
            };
            const auto AddFolder = [&](const std::string& Path)
            {
                DIR* Dir = opendir(Path.c_str());
                if (!Dir)
                    return;
                while (dirent* Entry = readdir(Dir))
                {
                    if (!strcmp(Entry->d_name, ".") || !strcmp(Entry->d_name, ".."))
                        continue;
                    struct stat Info;
                    if (stat((Path + "/" + Entry->d_name).c_str(), &Info) == 0)
                        Add(Entry->d_name, S_ISDIR(Info.st_mode));
                }
                closedir(Dir);
            };
            AddFolder(Folder);
            std::string Relative;
            if (GameRelative(Folder + "/x", Relative))
            {
                Relative = Relative.substr(0, Relative.size() - 1);
                if (!Relative.empty() && Relative.back() == '/')
                    Relative.pop_back();
#ifdef __vita__
                AddFolder(PackagedPath(Relative));
#endif
                const FDiscImage& Disc = FDiscImage::Get();
                if (const std::vector<std::string>* Names = Disc.IsOpen() ? Disc.List(Relative) : nullptr)
                {
                    for (const std::string& Name : *Names)
                    {
                        const FDiscImage::FEntry* Entry = Disc.Find(Relative.empty() ? Name : Relative + "/" + Name);
                        Add(Name, Entry && Entry->Directory);
                    }
                }
            }
            // directory order depends on the host; sorted so loading is the same everywhere
            for (INT i = 1; i < Result.Num(); i++)
                for (INT j = i; j > 0 && appStricmp(*Result[j - 1], *Result[j]) > 0; j--)
                    Exchange(Result[j - 1], Result[j]);
            return Result;
        }
    };
}

UBOOL appPortLocateFile(const TCHAR* Filename, FString& HostPath, SQWORD& Offset, INT& Size)
{
    const std::string Path = ToHostPath(Filename);
    std::vector<std::string> Candidates = {Path};
    std::string Relative;
    const bool bInGame = GameRelative(Path, Relative);
#ifdef __vita__
    if (bInGame)
        Candidates.push_back(PackagedPath(Relative));
#endif
    for (const std::string& Candidate : Candidates)
    {
        struct stat Info;
        if (stat(Candidate.c_str(), &Info) == 0 && !S_ISDIR(Info.st_mode))
        {
            HostPath = Candidate.c_str();
            Offset = 0;
            Size = static_cast<INT>(Info.st_size);
            return 1;
        }
    }
    const FDiscImage& Disc = FDiscImage::Get();
    const FDiscImage::FEntry* Entry = bInGame && Disc.IsOpen() ? Disc.Find(Relative) : nullptr;
    if (!Entry || Entry->Directory)
        return 0;
    HostPath = Disc.Path().c_str();
    Offset = Entry->Offset;
    Size = Entry->Size;
    return 1;
}

FFileManager* CreatePosixFileManager()
{
    static FFileManagerPosix FileManager;
    return &FileManager;
}
