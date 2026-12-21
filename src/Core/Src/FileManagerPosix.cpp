// port code: the file manager, on the standard library. not part of the decompilation.

#include <algorithm>
#include <cctype>
#include <chrono>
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
#if defined(_WIN32)
#include "WindowsApi.h"
// the file manager has a method of this name
#undef GetDiskFreeSpace
#endif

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

    std::string LowerText(std::string Text)
    {
        for (char& C : Text)
            C = static_cast<char>(tolower(static_cast<unsigned char>(C)));
        return Text;
    }

#if !defined(_WIN32) && !defined(__APPLE__)
    // the names in a folder by their lower case spelling, read again when the folder changes. the host stamps a folder's
    // changes with a coarse clock, so one changed in the same tick as it was read keeps its time: a listing read while
    // the folder's time is that recent is read again each time.
    const std::string* FindName(const std::string& Folder, const std::string& Name, std::string& Found)
    {
        struct FFolder
        {
            fs::file_time_type Time;
            bool Recent;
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
        if (Cached == Folders.end() || Cached->second.Time != Time || Cached->second.Recent)
        {
            FFolder Listing = {Time, fs::file_time_type::clock::now() - Time < std::chrono::seconds(2), {}};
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

    // the characters of windows-1252 from 0x80 to 0x9f; the five it leaves open stand for themselves
    const _WORD GAnsiHigh[32] = {
        0x20ac, 0x81, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x8d, 0x017d, 0x8f,
        0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x9d, 0x017e, 0x0178,
    };

    // the length of the utf-8 character of more than one byte at this place, or 0 when there is none
    size_t Utf8Length(const std::string& Text, size_t At)
    {
        const BYTE Lead = static_cast<BYTE>(Text[At]);
        const size_t Length = Lead >= 0xc2 && Lead < 0xe0 ? 2 : Lead >= 0xe0 && Lead < 0xf0 ? 3 : Lead >= 0xf0 && Lead < 0xf5 ? 4 : 0;
        if (!Length || At + Length > Text.size())
            return 0;
        for (size_t i = 1; i < Length; i++)
        {
            if ((static_cast<BYTE>(Text[At + i]) & 0xc0) != 0x80)
                return 0;
        }
        // spelled longer than it needs to be, a surrogate, or past the last character
        const BYTE Next = static_cast<BYTE>(Text[At + 1]);
        if ((Lead == 0xe0 && Next < 0xa0) || (Lead == 0xed && Next >= 0xa0) || (Lead == 0xf0 && Next < 0x90) || (Lead == 0xf4 && Next >= 0x90))
            return 0;
        return Length;
    }

    // what a player typed, such as a profile's name, is windows-1252, and the program's file names are utf-8: on
    // windows by aiwha.manifest, where a byte that is no utf-8 is not a name the standard library takes, and it throws;
    // on linux and macos by custom, where such a byte is a name nothing else shows. so those bytes become utf-8 here,
    // and what is utf-8 already, such as the user's folder in front of the name, stays. a windows too old for the
    // manifest takes the bytes as they are.
    std::string ToHostName(const std::string& Text)
    {
#if defined(_WIN32)
        if (GetACP() != CP_UTF8)
            return Text;
#endif
        std::string Result;
        for (size_t At = 0; At < Text.size();)
        {
            const BYTE Byte = static_cast<BYTE>(Text[At]);
            const size_t Length = Byte < 0x80 ? 1 : Utf8Length(Text, At);
            if (Length)
            {
                Result.append(Text, At, Length);
                At += Length;
                continue;
            }
            const DWORD Code = Byte < 0xa0 ? GAnsiHigh[Byte - 0x80] : Byte;
            if (Code >= 0x800)
            {
                Result += static_cast<char>(0xe0 | Code >> 12);
                Result += static_cast<char>(0x80 | (Code >> 6 & 0x3f));
            }
            else
                Result += static_cast<char>(0xc0 | Code >> 6);
            Result += static_cast<char>(0x80 | (Code & 0x3f));
            At++;
        }
        return Result;
    }

    // a name found on disk as the game's text shows it, when that leads back to the same file
    std::string FromHostName(const std::string& Name)
    {
#if defined(_WIN32)
        if (GetACP() != CP_UTF8)
            return Name;
#endif
        std::string Result;
        for (size_t At = 0; At < Name.size();)
        {
            const size_t Length = Utf8Length(Name, At);
            DWORD Code = static_cast<BYTE>(Name[At]);
            if (Length)
            {
                Code &= 0xff >> (Length + 1);
                for (size_t i = 1; i < Length; i++)
                    Code = Code << 6 | (static_cast<BYTE>(Name[At + i]) & 0x3f);
            }
            At += Length ? Length : 1;
            if (Code >= 0x80 && (Code < 0xa0 || Code > 0xff))
            {
                const _WORD* Found = std::find(GAnsiHigh, GAnsiHigh + 32, Code);
                if (Found == GAnsiHigh + 32)
                    return Name;
                Code = static_cast<DWORD>(0x80 + (Found - GAnsiHigh));
            }
            Result += static_cast<char>(Code);
        }
        return ToHostName(Result) == Name ? Result : Name;
    }

#if !defined(_WIN32)
    // before the port wrote utf-8 here, a typed name's bytes were the file's name: a part of the path that is not on
    // disk as utf-8 but is under its old bytes is used as it is, so a profile made then is still found
    std::string WithOldNames(const std::string& Path, const std::string& Host)
    {
        std::error_code Error;
        if (Host == Path || fs::exists(Host, Error))
            return Host;
        std::string Result;
        size_t Start = 0;
        while (Start <= Path.size())
        {
            const size_t End = std::min(Path.find('/', Start), Path.size());
            const std::string Part = Path.substr(Start, End - Start);
            const std::string HostPart = ToHostName(Part);
            if (HostPart != Part && !fs::exists(OnDiskCase(Result + HostPart), Error) && fs::exists(OnDiskCase(Result + Part), Error))
                Result += Part;
            else
                Result += HostPart;
            if (End < Path.size())
                Result += '/';
            Start = End + 1;
        }
        return Result;
    }
#endif

    // the engine writes paths with either slash. a windows host's own paths, such as C:\Games, pass through.
    std::string ToHostPath(const TCHAR* Filename)
    {
        std::string Path(Filename);
        for (char& Ch : Path)
        {
            if (Ch == '\\')
                Ch = '/';
        }
#if defined(_WIN32)
        return OnDiskCase(ToHostName(Path));
#else
        return OnDiskCase(WithOldNames(Path, ToHostName(Path)));
#endif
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

    // port: the folders the game was installed in are never changed. a write, move, delete or new folder inside one of
    // them is refused, unless it is inside a folder named as writable. each folder is kept as it is spelled and as it
    // resolves through links, so neither a link nor a ..\ reaches around it.
    struct FGuardedFolder
    {
        std::string Spelled, Resolved;
    };
    std::mutex GGuardLock;
    std::vector<FGuardedFolder> GProtectedFolders, GWritableFolders;

    // a full path with forward slashes and no . or .. parts, in lower case since the game's file systems ignore case
    std::string GuardSpelling(const fs::path& Path)
    {
        std::error_code Error;
        fs::path Full = fs::absolute(Path, Error);
        if (Error)
            Full = Path;
        std::string Text = LowerText(Full.lexically_normal().generic_string());
        while (Text.size() > 1 && Text.back() == '/')
            Text.pop_back();
        return Text;
    }

    FGuardedFolder GuardedPath(const std::string& HostPath)
    {
        std::error_code Error;
        const fs::path Resolved = fs::weakly_canonical(fs::absolute(HostPath, Error), Error);
        return {GuardSpelling(HostPath), Error ? GuardSpelling(HostPath) : GuardSpelling(Resolved)};
    }

    bool IsInside(const std::string& Path, const std::string& Folder)
    {
        if (Path.compare(0, Folder.size(), Folder) != 0)
            return false;
        return Path.size() == Folder.size() || Path[Folder.size()] == '/' || Folder.back() == '/';
    }

    // whether the game may change this file or folder
    bool MayWrite(const std::string& HostPath, const TCHAR* Filename)
    {
        std::lock_guard<std::mutex> Guard(GGuardLock);
        if (GProtectedFolders.empty())
            return true;
        const FGuardedFolder Path = GuardedPath(HostPath);
        bool Protected = false;
        for (const FGuardedFolder& Folder : GProtectedFolders)
        {
            for (const std::string* Place : {&Folder.Spelled, &Folder.Resolved})
                Protected = Protected || IsInside(Path.Spelled, *Place) || IsInside(Path.Resolved, *Place);
        }
        if (!Protected)
            return true;
        // a writable folder counts only where it really is: a link out of it stays protected
        for (const FGuardedFolder& Folder : GWritableFolders)
        {
            if (IsInside(Path.Resolved, Folder.Resolved))
                return true;
        }
        if (GLog)
            GLog->Logf(TEXT("Not writing %s: the game's own folders are left as they are"), Filename);
        return false;
    }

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
            FILE* File = MayWrite(Path, Filename) ? fopen(Path.c_str(), (WriteFlags & FILEWRITE_Append) ? "ab" : "wb") : nullptr;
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
            if (!MayWrite(HostDest, Dest) || !MayWrite(ToHostPath(Src), Src))
                return 0;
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
            return fs::is_directory(HostPath, Error) && MayWrite(HostPath, Path) && fs::remove(HostPath, Error);
        }

        UBOOL MakeDirectory(const TCHAR* Path, UBOOL Tree) override
        {
            std::string HostPath = ToHostPath(Path);
            while (!HostPath.empty() && HostPath.back() == '/')
                HostPath.pop_back();
            if (HostPath.empty() || HostPath == ".")
                return 1;
            std::error_code Error;
            // a folder that is already there needs nothing written
            if (fs::is_directory(HostPath, Error))
                return 1;
            if (!MayWrite(HostPath, Path))
                return 0;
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
            // a file that is not there needs nothing deleted
            if (!fs::exists(fs::symlink_status(Path, Error)))
                return !RequireExists;
            if (!MayWrite(Path, Filename))
                return 0;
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
            std::string Folder = Slash == std::string::npos ? std::string(".") : HostPath.substr(0, Slash);
            // the root of a windows drive keeps its slash: C: alone is the drive's current folder
            if (!Folder.empty() && Folder.back() == ':')
                Folder += '/';
            const std::string Pattern = LowerText(Slash == std::string::npos ? HostPath : HostPath.substr(Slash + 1));
            const auto Add = [&](const std::string& HostName, bool IsDirectory)
            {
                const std::string Name = FromHostName(HostName);
                if (!WildcardMatch(Pattern.c_str(), LowerText(HostName).c_str()) || !((IsDirectory && Directories) || (!IsDirectory && Files)))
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

void appPortProtectFolder(const TCHAR* Folder)
{
    std::lock_guard<std::mutex> Guard(GGuardLock);
    GProtectedFolders.push_back(GuardedPath(ToHostPath(Folder)));
}

void appPortWritableFolder(const TCHAR* Folder)
{
    std::lock_guard<std::mutex> Guard(GGuardLock);
    GWritableFolders.push_back(GuardedPath(ToHostPath(Folder)));
}

void appPortUnprotectFolders()
{
    std::lock_guard<std::mutex> Guard(GGuardLock);
    GProtectedFolders.clear();
    GWritableFolders.clear();
}

FFileManager* CreatePosixFileManager()
{
    static FFileManagerPosix FileManager;
    return &FileManager;
}
