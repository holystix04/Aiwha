#pragma once

#include "CoreTypes.h"
#include "UnString.h"

class FArchive;
class FOutputDevice;

// file reader and writer flags
enum EFileFlags
{
    FILEREAD_NoFail = 0x01,
    FILEWRITE_NoFail = 0x01,
    FILEWRITE_NoReplaceExisting = 0x02,
    FILEWRITE_EvenIfReadOnly = 0x04,
    FILEWRITE_Append = 0x10,
};

// file activity counts the xbox file manager keeps, logged around level loads
struct FFileStats
{
    INT Opens;
    INT Seeks;
    INT Skips;
    INT Reads;
    INT ReadBytes;
    INT Serializes;
    INT SerializeBytes;

    // 0x00037ffb
    FString Describe() const;
};

// called during a copy with the fraction done. returning zero cancels the copy.
class FCopyProgress
{
public:
    virtual UBOOL Poll(FLOAT Fraction) = 0;
};

// opens files as archives. each platform provides one; the xbox version is platform code the port replaces.
class FFileManager
{
public:
    virtual ~FFileManager() = default;
    virtual void Init(UBOOL Startup) {}
    virtual FArchive* CreateFileReader(const TCHAR* Filename, DWORD ReadFlags = 0, FOutputDevice* Error = nullptr) = 0;
    virtual FArchive* CreateFileWriter(const TCHAR* Filename, DWORD WriteFlags = 0, FOutputDevice* Error = nullptr) = 0;
    // size in bytes, or -1 if the file doesn't exist
    virtual INT FileSize(const TCHAR* Filename) = 0;
    // bytes free on the drive holding Path; the xbox asks before saving ini files
    virtual SQWORD GetDiskFreeSpace(const TCHAR* Path) = 0;
    // xbox slot 0x10
    virtual UBOOL Delete(const TCHAR* Filename, UBOOL RequireExists = 0, UBOOL EvenReadOnly = 0) = 0;
    // xbox slot 0x14. Compress is 0 for a plain copy, 1 to compress Src to Dest.uz2, 2 to decompress Src.uz2 to Dest.
    // returns 0 on success, 2 when Src fails, 3 when Dest fails, 4 on a compress error, 5 on a decompress error, 6 when cancelled.
    virtual INT Copy(const TCHAR* Dest, const TCHAR* Src, UBOOL Replace = 1, UBOOL EvenIfReadOnly = 0, UBOOL Attributes = 0, INT Compress = 0, FCopyProgress* Progress = nullptr);
    // xbox slot 0x18. renames Src to Dest; Replace allows overwriting an existing Dest.
    virtual UBOOL Move(const TCHAR* Dest, const TCHAR* Src, UBOOL Replace = 1, UBOOL EvenIfReadOnly = 0, UBOOL Attributes = 0) = 0;
    virtual UBOOL MakeDirectory(const TCHAR* Path, UBOOL Tree = 0) = 0;
    virtual UBOOL SetDefaultDirectory(const TCHAR* Path) = 0;
    // xbox slot 0x1c. the file's last write time, 0 if it doesn't exist; only useful to compare or pass to appFileTimeToLocal.
    virtual QWORD GetFileTime(const TCHAR* Filename) = 0;
    // xbox slot 0x34
    virtual FString GetDefaultDirectory() = 0;
    // xbox slot 0x2c
    virtual TArray<FString> FindFiles(const TCHAR* Wildcard, UBOOL Files, UBOOL Directories) = 0;
    // xbox slot 0x40. the port's file managers keep no counts, so these stay zero.
    virtual FFileStats GetFileStats(UBOOL Reset) { return FFileStats{}; }
    // port only: removes an empty directory
    virtual UBOOL DeleteDirectory(const TCHAR* Path) { return 0; }
};

extern FFileManager* GFileManager;

class FString;

// reads a whole text file. utf-16 files with a byte order mark are narrowed, with characters past 255 as 0x7f.
UBOOL appLoadFileToString(FString& Result, const TCHAR* Filename, FFileManager* FileManager = GFileManager);
UBOOL appLoadFileToArray(TArray<BYTE>& Result, const TCHAR* Filename, FFileManager* FileManager = GFileManager);
const TCHAR* appFExt(const TCHAR* Filename);
INT appLatinPrefixCompare(const ANSICHAR* String, const ANSICHAR* Prefix);
// touches a file's modification time
UBOOL appUpdateFileModTime(const TCHAR* Filename);
UBOOL appSaveStringToFile(const FString& String, const TCHAR* Filename, FFileManager* FileManager = GFileManager);

// the file manager the port uses on desktop hosts: plain stdio, with the game's backslash paths converted
FFileManager* CreatePosixFileManager();
// port: the file manager changes nothing inside a protected folder, except inside a folder named as writable. the
// launcher protects the game's own folders, so an installation stays as it was.
void appPortProtectFolder(const TCHAR* Folder);
void appPortWritableFolder(const TCHAR* Folder);
void appPortUnprotectFolders();
// port: the host's path of a game file, for code that reads files itself
UBOOL appPortLocateFile(const TCHAR* Filename, FString& HostPath);
