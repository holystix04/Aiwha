// port code: replaces the xbox file manager. not part of the decompilation.

#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <new>
#include <cstdlib>
#include <sys/stat.h>
#include <string>
#include <unordered_map>
#include <vector>

#include "Core.h"

FFileManager* GFileManager;

namespace fs = std::filesystem;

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
        std::error_code Error;
        fs::create_directories(Path, Error);
    }

    // where the host keeps a user's files, without a trailing slash
    std::string UserFolder()
    {
#if defined(_WIN32)
        const char* Local = getenv("LOCALAPPDATA");
        return Local ? Local : "";
#else
        const char* Home = getenv("HOME");
#if defined(__APPLE__)
        return Home ? std::string(Home) + "/Library/Application Support" : "";
#else
        // a relative XDG_DATA_HOME is invalid and ignored
        const char* Data = getenv("XDG_DATA_HOME");
        if (Data && *Data == '/')
            return Data;
        return Home ? std::string(Home) + "/.local/share" : "";
#endif
#endif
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
            const std::string User = UserFolder();
            if (User.empty())
                return std::string();
            const std::string Root = User + "/aiwha/" + Drive;
            MakeDirectoryTree(Root);
            return Root + "/";
        }
        return std::string();
    }

    std::string LowerText(std::string Text)
    {
        for (char& C : Text)
            C = static_cast<char>(tolower(static_cast<unsigned char>(C)));
        return Text;
    }

#if !defined(_WIN32) && !defined(__APPLE__)
    // the names in a folder by their lower case spelling, read again when the folder changes
    const std::string* FindName(const std::string& Folder, const std::string& Name, std::string& Found)
    {
        struct FFolder
        {
            fs::file_time_type Time;
            std::unordered_map<std::string, std::string> Names;
        };
        static std::mutex Lock;
        static std::unordered_map<std::string, FFolder> Folders;

        const std::string Place = Folder.empty() ? "." : Folder;
        std::error_code Error;
        const fs::file_time_type Time = fs::last_write_time(Place, Error);
        if (Error)
            return nullptr;
        std::lock_guard<std::mutex> Guard(Lock);
        auto Cached = Folders.find(Place);
        if (Cached == Folders.end() || Cached->second.Time != Time)
        {
            FFolder Listing = {Time, {}};
            for (fs::directory_iterator It(Place, Error), End; !Error && It != End; It.increment(Error))
            {
                const std::string Entry = It->path().filename().string();
                // of names that differ only by case the first in order is used, whatever order the host lists them in
                auto Added = Listing.Names.emplace(LowerText(Entry), Entry);
                if (!Added.second && Entry < Added.first->second)
                    Added.first->second = Entry;
            }
            Cached = Folders.insert_or_assign(Place, std::move(Listing)).first;
        }
        auto Match = Cached->second.Names.find(LowerText(Name));
        if (Match == Cached->second.Names.end())
            return nullptr;
        Found = Match->second;
        return &Found;
    }

    // the engine's file systems ignore case and the game relies on it, so a path takes the spelling found on disk.
    // the part that does not exist yet stays as given.
    std::string OnDiskCase(const std::string& Path)
    {
        std::error_code Error;
        if (Path.empty() || fs::exists(Path, Error))
            return Path;
        std::string Result = Path[0] == '/' ? "/" : "";
        size_t Start = Result.size();
        while (Start < Path.size())
        {
            size_t End = Path.find('/', Start);
            if (End == std::string::npos)
                End = Path.size();
            const std::string Part = Path.substr(Start, End - Start);
            if (!Part.empty())
            {
                std::string Found;
                if (fs::exists(Result + Part, Error))
                    Result += Part;
                else if (FindName(Result, Part, Found))
                    Result += Found;
                else
                    return Result + Path.substr(Start);
            }
            if (End < Path.size())
                Result += '/';
            Start = End + 1;
        }
        return Result;
    }
#else
    const std::string& OnDiskCase(const std::string& Path) { return Path; }
#endif

    // xbox drive paths: D: is the game folder, T:/U:/Z: live in the per-user folder. they are always written with a
    // backslash, so a windows host's own absolute paths are given with a slash (C:/Games).
    std::string ToHostPath(const TCHAR* Filename)
    {
        std::string Path(Filename);
        if (Path.size() >= 2 && Path[1] == ':' && (Path.size() == 2 || Path[2] != '/'))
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
        return OnDiskCase(Path);
    }

    class FArchiveFileReaderPosix : public FArchive
    {
    public:
        FArchiveFileReaderPosix(FILE* InFile, INT InSize)
            : File(InFile)
            , Size(InSize)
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
        INT Tell() override { return static_cast<INT>(ftell(File)); }
        void Seek(INT Pos) override { fseek(File, Pos, SEEK_SET); }
        INT TotalSize() override { return Size; }

    private:
        FILE* File;
        INT   Size;
    };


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
    // pieces and asks Tell and Seek all the time.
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
        // what is still in memory goes to the file on a thread of its own, so a save does not wait for the disk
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
            const std::string Path = ToHostPath(Filename);
            WaitForWrite(Path);
            FILE* File = fopen(Path.c_str(), "rb");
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
            std::error_code Error;
            const fs::space_info Space = fs::space(HostPath.empty() ? "." : HostPath, Error);
            return Error ? 0 : static_cast<SQWORD>(Space.available);
        }

        UBOOL Move(const TCHAR* Dest, const TCHAR* Src, UBOOL Replace, UBOOL EvenIfReadOnly, UBOOL Attributes) override
        {
            const std::string HostDest = ToHostPath(Dest);
            WaitForWrite(HostDest);
            WaitForWrite(ToHostPath(Src));
            std::error_code Error;
            if (!Replace && fs::exists(HostDest, Error))
                return 0;
            fs::rename(ToHostPath(Src), HostDest, Error);
            return !Error;
        }

        UBOOL DeleteDirectory(const TCHAR* Path) override
        {
            WaitForAllWrites();
            std::string HostPath = ToHostPath(Path);
            while (!HostPath.empty() && HostPath.back() == '/')
                HostPath.pop_back();
            std::error_code Error;
            return fs::is_directory(HostPath, Error) && fs::remove(HostPath, Error);
        }

        UBOOL MakeDirectory(const TCHAR* Path, UBOOL Tree) override
        {
            std::string HostPath = ToHostPath(Path);
            while (!HostPath.empty() && HostPath.back() == '/')
                HostPath.pop_back();
            if (HostPath.empty() || HostPath == ".")
                return 1;
            std::error_code Error;
            if (Tree)
                fs::create_directories(HostPath, Error);
            else
                fs::create_directory(HostPath, Error);
            return fs::exists(HostPath, Error);
        }

        QWORD GetFileTime(const TCHAR* Filename) override
        {
            struct stat Info;
            WaitForWrite(ToHostPath(Filename));
            return stat(ToHostPath(Filename).c_str(), &Info) == 0 ? static_cast<QWORD>(Info.st_mtime) : 0;
        }

        FString GetDefaultDirectory() override
        {
            std::error_code Error;
            return FString(fs::current_path(Error).generic_string().c_str());
        }

        UBOOL Delete(const TCHAR* Filename, UBOOL RequireExists, UBOOL EvenReadOnly) override
        {
            WaitForWrite(ToHostPath(Filename));
            const std::string Path = ToHostPath(Filename);
            std::error_code Error;
            return (!fs::is_directory(Path, Error) && fs::remove(Path, Error)) || !RequireExists;
        }

        UBOOL SetDefaultDirectory(const TCHAR* Path) override
        {
            std::error_code Error;
            if (*Path)
                fs::current_path(ToHostPath(Path), Error);
            return !Error;
        }

        // the names, without the folder, of the files or folders matching the wildcard. the game's file system
        // ignores case, so matching does too.
        TArray<FString> FindFiles(const TCHAR* Wildcard, UBOOL Files, UBOOL Directories) override
        {
            TArray<FString> Result;
            WaitForAllWrites();
            const std::string HostPath = ToHostPath(Wildcard);
            const size_t Slash = HostPath.rfind('/');
            const std::string Folder = Slash == std::string::npos ? std::string(".") : HostPath.substr(0, Slash);
            const std::string Pattern = LowerText(Slash == std::string::npos ? HostPath : HostPath.substr(Slash + 1));
            const auto Add = [&](const std::string& Name, bool IsDirectory)
            {
                if (!WildcardMatch(Pattern.c_str(), LowerText(Name).c_str()) || !((IsDirectory && Directories) || (!IsDirectory && Files)))
                    return;
                // names that differ only by case are one file to the game
                for (INT i = 0; i < Result.Num(); i++)
                {
                    if (!appStricmp(*Result[i], Name.c_str()))
                        return;
                }
                new(&Result[Result.Add()]) FString(Name.c_str());
            };
            std::error_code Error;
            for (fs::directory_iterator It(Folder.empty() ? "/" : Folder, Error), End; !Error && It != End; It.increment(Error))
            {
                std::error_code Broken;
                const fs::file_status Status = It->status(Broken);
                if (!Broken)
                    Add(It->path().filename().string(), fs::is_directory(Status));
            }
            // directory order depends on the host; sorted so loading is the same everywhere
            for (INT i = 1; i < Result.Num(); i++)
                for (INT j = i; j > 0 && appStricmp(*Result[j - 1], *Result[j]) > 0; j--)
                    Exchange(Result[j - 1], Result[j]);
            return Result;
        }
    };
}

UBOOL appPortLocateFile(const TCHAR* Filename, FString& HostPath)
{
    const std::string Path = ToHostPath(Filename);
    std::error_code Error;
    if (!fs::is_regular_file(Path, Error))
        return 0;
    HostPath = Path.c_str();
    return 1;
}

FFileManager* CreatePosixFileManager()
{
    static FFileManagerPosix FileManager;
    return &FileManager;
}
