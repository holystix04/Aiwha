#pragma once

#include "CoreTypes.h"
#include "UnTemplate.h"

extern DWORD GCRCTable[256];

void appInitCRCTable();

// uppercases one latin-1 character the way the engine does, including its quirks
TCHAR appToUpper(TCHAR Ch);

// case-insensitive crc of a string, used for name hashing
DWORD appStrihash(const TCHAR* Str);

INT appStricmp(const TCHAR* A, const TCHAR* B);
INT appStrcmp(const TCHAR* A, const TCHAR* B);
INT appStrlen(const TCHAR* Str);
TCHAR* appStrcpy(TCHAR* Dest, const TCHAR* Src);
TCHAR* appStrcat(TCHAR* Dest, const TCHAR* Src);
const TCHAR* appStrchr(const TCHAR* String, INT Ch);
inline TCHAR* appStrchr(TCHAR* String, INT Ch) { return const_cast<TCHAR*>(appStrchr(static_cast<const TCHAR*>(String), Ch)); }
// the latin-1 letters the engine accepts, as the xbox inlines it: no eth, sharp s or y with diaeresis
inline UBOOL appIsAlpha(TCHAR Ch)
{
    const BYTE C = static_cast<BYTE>(Ch);
    return (C >= 'A' && C <= 'Z') || (C >= 0xc0 && C <= 0xcf) || (C >= 0xd1 && C <= 0xd6) || (C >= 0xd8 && C <= 0xdd)
        || C == 0x8a || C == 0x8e || C == 0xfe || (C >= 'a' && C <= 'z') || (C >= 0xe0 && C <= 0xef) || (C >= 0xf1 && C <= 0xf6)
        || (C >= 0xf8 && C <= 0xfd) || C == 0x9a || C == 0x9e || C == 0xde;
}
inline UBOOL appIsDigit(TCHAR Ch) { return Ch >= '0' && Ch <= '9'; }
inline UBOOL appIsAlnum(TCHAR Ch) { return appIsAlpha(Ch) || appIsDigit(Ch); }
INT appAtoi(const TCHAR* Str);
FLOAT appAtof(const TCHAR* Str);
INT appStrnicmp(const TCHAR* A, const TCHAR* B, INT Count);
// pc (core 0x101100e0)
INT appStrncmp(const TCHAR* A, const TCHAR* B, INT Count);
// 0x0003adbb, pc (core 0x10110120): the C library's qsort. PCQsort leaves equal items in the order the PC's does.
typedef int (*QSORT_COMPARE)(const void* A, const void* B);
void appQsort(void* Base, INT Num, INT Width, QSORT_COMPARE Compare);
// pc (core 0x10110350): appends Src while the whole string stays under MaxLen characters; always terminated
TCHAR* appStrncat(TCHAR* Dest, const TCHAR* Src, INT MaxLen);
// pc (core 0x10148810): 0 when Str starts with Prefix, ignoring case as appToUpper does; otherwise the
// difference of the first characters that differ
INT appStrPrefix(const TCHAR* Str, const TCHAR* Prefix);
const TCHAR* appStrstr(const TCHAR* String, const TCHAR* Find);
TCHAR* appStrstr(TCHAR* String, const TCHAR* Find);
// case-insensitive search for Find starting at a word boundary
const TCHAR* appStrfind(const TCHAR* Str, const TCHAR* Find);

// copies at most MaxLen - 1 characters and always terminates
TCHAR* appStrncpy(TCHAR* Dest, const TCHAR* Src, INT MaxLen);
TCHAR* appStrupr(TCHAR* String);
// a shared buffer for a returned string; good until enough later calls wrap round to it
TCHAR* appStaticString1024();

// sprintf into a buffer the caller guarantees is large enough, like the engine's appSprintf
INT appSprintf(TCHAR* Dest, const TCHAR* Fmt, ...);

// a dynamic string. stored with its terminator, so an empty string has no data at all.
class FString
{
public:
    FString() = default;
    explicit FString(ENoInit) : Data(E_NoInit) {}
    FString(const TCHAR* In) { *this = In; }
    FString(const FString& Other) { *this = *Other; }
    // the first Count characters of In
    FString(INT Count, const TCHAR* In);

    static FString Printf(const TCHAR* Fmt, ...);

    FString& operator=(const TCHAR* In);
    FString& operator=(const FString& Other) { return this == &Other ? *this : (*this = *Other); }

    INT Len() const { return Data.Num() ? Data.Num() - 1 : 0; }
    // pc (core 0x10101c20)
    const TCHAR& operator[](INT i) const { return Data[i]; }
    // pc (core 0x10103a20): frees the characters
    void Empty() { Data.Empty(); }
    const TCHAR* operator*() const { return Data.Num() ? Data.GetData() : TEXT(""); }

    TArray<TCHAR>& GetCharArray() { return Data; }

    FString& operator+=(const TCHAR* Str);
    FString& operator+=(const FString& Str) { return *this += *Str; }
    FString operator+(const TCHAR* Str) const { return FString(*this) += Str; }
    FString operator+(const FString& Str) const { return *this + *Str; }
    // appends a path, turning slashes into backslashes and resolving leading ..\ against this one
    FString& operator*=(const TCHAR* Str);
    FString& operator*=(const FString& Str) { return *this *= *Str; }
    FString operator*(const TCHAR* Str) const { return FString(*this) *= Str; }

    // comparisons ignore case. 0x00011314, 0x00011337, 0x0001136e
    UBOOL operator==(const TCHAR* Other) const { return !appStricmp(**this, Other); }
    UBOOL operator==(const FString& Other) const { return !appStricmp(**this, *Other); }
    UBOOL operator!=(const TCHAR* Other) const { return appStricmp(**this, Other) != 0; }
    UBOOL operator!=(const FString& Other) const { return appStricmp(**this, *Other) != 0; }

    // index of SubStr, searching from the end when Right is set; -1 if missing
    INT InStr(const TCHAR* SubStr, UBOOL Right = 0) const;
    INT InStr(TCHAR Ch, UBOOL Right = 0) const;
    FString Left(INT Count) const;
    FString Mid(INT Start, INT Count = 0x7FFFFFFF) const;
    UBOOL Split(const FString& InS, FString* LeftS, FString* RightS, UBOOL Right = 0) const;
    INT ParseIntoArray(const TCHAR* Delim, TArray<FString>* InArray) const;
    FString Replace(const FString& Find, const FString& With) const;
    FString ReplaceMark(const FString& With) const;
    FString ReplaceMark(INT With) const;
    FString Right(INT Count) const;
    // uppercased with appToUpper
    FString Caps() const;

    friend class FArchive& operator<<(class FArchive& Ar, FString& S);

private:
    TArray<TCHAR> Data;
};

// an FString member left as the object system initialized it
class FStringNoInit : public FString
{
public:
    FStringNoInit() : FString(E_NoInit) {}
    FStringNoInit& operator=(const TCHAR* In) { FString::operator=(In); return *this; }
    FStringNoInit& operator=(const FString& In) { FString::operator=(In); return *this; }
};

inline DWORD GetTypeHash(const FString& S) { return appStrihash(*S); }

// the command line the game was started with
extern TCHAR GCmdLine[4096];
const TCHAR* appCmdLine();

// true if -Param or /Param appears in Stream
UBOOL ParseParam(const TCHAR* Stream, const TCHAR* Param);

// the value after Match in Stream, quoted or up to the next space, tab, comma or line break
UBOOL Parse(const TCHAR* Stream, const TCHAR* Match, TCHAR* Value, INT MaxLen);
UBOOL Parse(const TCHAR* Stream, const TCHAR* Match, FString& Value);
UBOOL Parse(const TCHAR* Stream, const TCHAR* Match, INT& Value);
// pc (core 0x1014aa00): the number after Match, read as a signed decimal
UBOOL Parse(const TCHAR* Stream, const TCHAR* Match, DWORD& Value);
UBOOL Parse(const TCHAR* Stream, const TCHAR* Match, BYTE& Value);
UBOOL Parse(const TCHAR* Stream, const TCHAR* Match, FLOAT& Value);
// 0x0003537d
UBOOL Parse(const TCHAR* Stream, const TCHAR* Match, class FName& Name);
UBOOL Parse(const TCHAR* Stream, const TCHAR* Match, struct FGuid& Guid);
// 0x0003547d. the parsed word is true when it is On, True, the localized True, or 1 (name invented).
UBOOL ParseBool(const TCHAR* Stream, const TCHAR* Match, UBOOL& Value);
// the next word, or quoted string, of Str; moves Str past it. false if there was none.
UBOOL ParseToken(const TCHAR*& Str, TCHAR* Result, INT MaxLen, UBOOL UseEscape);
UBOOL ParseToken(const TCHAR*& Str, class FString& Arg, UBOOL UseEscape);
class FString ParseToken(const TCHAR*& Str, UBOOL UseEscape);
// 0x00035597. whether Stream starts with the command word Match; moves Stream past it and the spaces after.
UBOOL ParseCommand(const TCHAR** Stream, const TCHAR* Match);
// 0x00035754. the next line of Stream into Result; unless Exact, // starts a comment and | ends the line.
UBOOL ParseLine(const TCHAR** Stream, TCHAR* Result, INT MaxLen, UBOOL Exact = 0);
// 0x00035036. a shared buffer of Num spaces.
const TCHAR* appSpc(INT Num);
// skips whitespace and ; comments
void ParseNext(const TCHAR** Stream);

// where the game's files live
const TCHAR* appBaseDir();
// port only: the directory appBaseDir returns, normally the game's System directory with a trailing separator
void appSetBaseDir(const TCHAR* Dir);

// seconds since some fixed point, for timing
DOUBLE appSeconds();
// 0x0003b53a
void appSleep(FLOAT Seconds);
// the cycle counter; GSecondsPerCycle converts it to seconds. the xbox reads the cpu's timestamp counter.
DWORD appCycles();
// 0x00430fc0
extern DOUBLE GSecondsPerCycle;
const TCHAR* appTimestamp(UBOOL Date, UBOOL Time);
void appSystemTime(INT& Year, INT& Month, INT& DayOfWeek, INT& Day, INT& Hour, INT& Min, INT& Sec, INT& MSec);
// 0x0003b5af. a time from FFileManager::GetFileTime as local date and time.
void appFileTimeToLocal(QWORD Time, INT& Year, INT& Month, INT& DayOfWeek, INT& Day, INT& Hour, INT& Min, INT& Sec, INT& MSec);

// pc (core 0x1016b650): puts the text on the system clipboard. the xbox has none.
void appClipboardCopy(const TCHAR* Str);
// pc (core 0x101728c0): the system clipboard's text, empty when it holds none
FString appClipboardPaste();
// port only: the host's clipboard, which the port supplies. unset, nothing is copied and nothing pasted.
extern void (*GClipboardCopyHook)(const TCHAR* Str);
extern FString (*GClipboardPasteHook)();

// pc (core 0x1016b7d0): asks the player. Type 0 shows OK, 1 Yes and No, 2 OK and Cancel; true for OK or Yes.
// port: through the host's message box; with no host the text goes to the log and the answer is OK or Yes.
UBOOL appMsgf(INT Type, const TCHAR* Fmt, ...);
// port only: the host's message box, as appMsgf takes it
extern UBOOL (*GMessageBoxHook)(INT Type, const TCHAR* Text);
// pc (core 0x10170920): opens URL with the system's opener; Error, when given, gets the localized UrlFailed on a
// failure and is emptied otherwise. port: through the host; with no host (tests) nothing opens and it counts
// as a failure.
void appLaunchURL(const TCHAR* URL, const TCHAR* Parms = nullptr, FString* Error = nullptr);
// port only: the host's opener; true when the URL was handed on
extern UBOOL (*GLaunchURLHook)(const TCHAR* URL, const TCHAR* Parms);
// port only: the host starts the program again in its base folder with Parms as its command line, for RELAUNCH
// (core 0x101737d0), where the pc ran its exe again through ShellExecute; true when it was started. unset (tests),
// RELAUNCH only closes the game.
extern UBOOL (*GRelaunchHook)(const TCHAR* Parms);
// pc (core 0x1016b9c0): whether a debugger is attached
UBOOL appIsDebuggerPresent();
// pc (core 0x1016bab0): seconds from a millisecond clock, cheaper than appSeconds
DOUBLE appSecondsSlow();
// pc (core 0x1016c370): the executable's name without its directory or extension
const TCHAR* appPackage();
// pc (core 0x10149f70): what a catch block calls while unwinding from a critical error: adds Fmt to the error
// history, " <- " between frames, and logs it
void appUnwindf(const TCHAR* Fmt, ...);
// pc (core 0x10173d30): deletes the cache's temporary files, and its files older than PurgeCacheDays
void appCleanFileCache();

// pc (core 0x1016bf60, 0x1016bf70, 0x1016bfa0): a lock. port: a standard mutex in place of windows' critical
// section.
class FCriticalSection
{
public:
    FCriticalSection();
    ~FCriticalSection();
    FCriticalSection(const FCriticalSection&) = delete;
    FCriticalSection& operator=(const FCriticalSection&) = delete;
    void Lock();
    void Unlock();

private:
    void* Mutex;
};

// holds a lock for its scope
class FScopeCriticalSection
{
public:
    explicit FScopeCriticalSection(FCriticalSection* InSection) : Section(InSection) { Section->Lock(); }
    ~FScopeCriticalSection() { Section->Unlock(); }
    FScopeCriticalSection(const FScopeCriticalSection&) = delete;
    FScopeCriticalSection& operator=(const FScopeCriticalSection&) = delete;

private:
    FCriticalSection* Section;
};

// with everything statically linked this just returns a non-null handle, as on the xbox
void* appGetDllHandle(const TCHAR* Filename);
