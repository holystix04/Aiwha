#include <atomic>
#include <mutex>
#include <chrono>
#include <random>
#include <thread>
#include <ctime>
#include <cstring>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#if defined(_WIN32)
#include <malloc.h>
#elif defined(__APPLE__)
#include <unistd.h>
#include <malloc/malloc.h>
#else
#include <malloc.h>
#include <unistd.h>
#endif

#include "Core.h"
#include "WindowsApi.h"

static void* CheckAlloc(void* Ptr, size_t) { return Ptr; }

void* appMalloc(size_t Size)
{
    return CheckAlloc(malloc(Size), Size);
}

void* appRealloc(void* Ptr, size_t Size)
{
    if (!Size)
    {
        free(Ptr);
        return nullptr;
    }
    return CheckAlloc(realloc(Ptr, Size), Size);
}

void appFree(void* Ptr)
{
    free(Ptr);
}

// the size the allocator actually gave a block, as the xbox allocator reports for its memory stats
size_t appMallocSize(void* Ptr)
{
#if defined(_WIN32)
    return Ptr ? _msize(Ptr) : 0;
#elif defined(__APPLE__)
    return malloc_size(Ptr);
#else
    return malloc_usable_size(Ptr);
#endif
}

// stand-in log devices until the platform layer is written
namespace
{
    // event names not in the name table yet print as their number
    const TCHAR* EventName(EName Event)
    {
        if (Event < FName::GetMaxNames() && FName::GetEntry(Event))
            return FName::GetEntry(Event)->Name;
        static TCHAR Buffer[16];
        snprintf(Buffer, sizeof(Buffer), "%d", Event);
        return Buffer;
    }

    void HostLog(const TCHAR* Prefix, const TCHAR* Text)
    {
        printf("%s: %s\n", Prefix, Text);
    }

    class FOutputDeviceStdout : public FOutputDevice
    {
    public:
        void Serialize(const TCHAR* Text, EName Event) override
        {
            HostLog(EventName(Event), Text);
        }
    };

    class FOutputDeviceStdoutError : public FOutputDeviceError
    {
    public:
        void Serialize(const TCHAR* Text, EName Event) override
        {
            fprintf(stderr, "Critical: %s\n", Text);
            // pc (core 0x1016cad0): the error device lets every object shut down before the process goes
            GIsCriticalError = 1;
            UObject::StaticShutdownAfterError();
            abort();
        }
    };

    class FFeedbackContextStdout : public FFeedbackContext
    {
    public:
        void Serialize(const TCHAR* Text, EName Event) override
        {
            HostLog(EventName(Event), Text);
        }
    };

    FOutputDeviceStdout      LogStdout;
    FOutputDeviceStdoutError ErrorStdout;
    FFeedbackContextStdout   WarnStdout;
}

FOutputDevice*      GLog   = &LogStdout;
FOutputDeviceError* GError = &ErrorStdout;
FFeedbackContext*   GWarn  = &WarnStdout;
FOutputDevice*      GLogDetail = &LogStdout;
UBOOL               GIsCriticalError;

// pc (core 0x10149240, 0x10149270)
void FOutputDevice::Log(const TCHAR* Text)
{
    if (FName::SafeSuppressed(NAME_Log))
        return;
    Serialize(Text, NAME_Log);
}

// 0x00035bcd
void FOutputDevice::Logf(const TCHAR* Fmt, ...)
{
    if (FName::SafeSuppressed(NAME_Log))
        return;
    TCHAR Buffer[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Buffer, sizeof(Buffer), Fmt, Args);
    va_end(Args);
    Serialize(Buffer, NAME_Log);
}

void appThrowf(const TCHAR* Fmt, ...)
{
    // 0x00451318
    static TCHAR TempStr[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(TempStr, sizeof(TempStr), Fmt, Args);
    va_end(Args);
    throw static_cast<const TCHAR*>(TempStr);
}

// 0x00035b8d
void FOutputDevice::Logf(EName Event, const TCHAR* Fmt, ...)
{
    if (FName::SafeSuppressed(Event))
        return;
    TCHAR Buffer[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Buffer, sizeof(Buffer), Fmt, Args);
    va_end(Args);
    Serialize(Buffer, Event);
}

static TCHAR GBaseDir[1024];

// 0x0003b6a5. the xbox returned the System directory on the disc; the port's launcher sets it.
const TCHAR* appBaseDir()
{
    return GBaseDir;
}

void appSetBaseDir(const TCHAR* Dir)
{
    appStrncpy(GBaseDir, Dir, ARRAY_COUNT(GBaseDir));
}

// 0x0003add0. the crt's date and time formats, "MM/DD/YY HH:MM:SS".
const TCHAR* appTimestamp(UBOOL Date, UBOOL Time)
{
    static TCHAR Result[64];
    Result[0] = 0;
    INT Year, Month, DayOfWeek, Day, Hour, Min, Sec, MSec;
    appSystemTime(Year, Month, DayOfWeek, Day, Hour, Min, Sec, MSec);
    if (Date)
        snprintf(Result, sizeof(Result), "%02d/%02d/%02d", Month, Day, Year % 100);
    if (Time)
    {
        if (Date)
            strcat(Result, " ");
        snprintf(Result + strlen(Result), sizeof(Result) - strlen(Result), "%02d:%02d:%02d", Hour, Min, Sec);
    }
    return Result;
}

void appFileTimeToLocal(QWORD Time, INT& Year, INT& Month, INT& DayOfWeek, INT& Day, INT& Hour, INT& Min, INT& Sec, INT& MSec)
{
    const time_t Seconds = static_cast<time_t>(Time);
    const tm* Local = localtime(&Seconds);
    Year = Local->tm_year + 1900;
    Month = Local->tm_mon + 1;
    DayOfWeek = Local->tm_wday;
    Day = Local->tm_mday;
    Hour = Local->tm_hour;
    Min = Local->tm_min;
    Sec = Local->tm_sec;
    MSec = 0;
}

void (*GClipboardCopyHook)(const TCHAR* Str) = nullptr;
FString (*GClipboardPasteHook)() = nullptr;

// pc (core 0x1016b650). the pc puts the text on windows' clipboard as CF_TEXT.
void appClipboardCopy(const TCHAR* Str)
{
    if (GClipboardCopyHook)
        GClipboardCopyHook(Str);
}

// pc (core 0x101728c0)
FString appClipboardPaste()
{
    return GClipboardPasteHook ? GClipboardPasteHook() : FString(TEXT(""));
}

UBOOL (*GMessageBoxHook)(INT Type, const TCHAR* Text) = nullptr;
UBOOL (*GLaunchURLHook)(const TCHAR* URL, const TCHAR* Parms) = nullptr;
UBOOL (*GRelaunchHook)(const TCHAR* Parms) = nullptr;

// pc (core 0x1016b7d0)
UBOOL appMsgf(INT Type, const TCHAR* Fmt, ...)
{
    TCHAR Text[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Text, sizeof(Text), Fmt, Args);
    va_end(Args);
    if (GMessageBoxHook)
        return GMessageBoxHook(Type, Text);
    // port: no one to ask
    GLog->Logf(NAME_Warning, TEXT("Message: %s"), Text);
    return 1;
}

// pc (core 0x10170920)
void appLaunchURL(const TCHAR* URL, const TCHAR* Parms, FString* Error)
{
    if (!Parms)
        Parms = TEXT("");
    if (appStrlen(URL) > 256)
        GLog->Logf(NAME_Log, TEXT("LaunchURL %253.253s...%s"), URL, Parms);
    else
        GLog->Logf(NAME_Log, TEXT("LaunchURL %s %s"), URL, Parms);
    // port: the host hands the URL to the system in place of ShellExecute
    const UBOOL Opened = GLaunchURLHook && GLaunchURLHook(URL, Parms);
    if (Error)
        *Error = Opened ? TEXT("") : LocalizeError(TEXT("UrlFailed"), TEXT("Core"));
}

// pc (core 0x1016b9c0). port: windows asks the system; elsewhere a tracer shows in the process's status.
UBOOL appIsDebuggerPresent()
{
#if defined(_WIN32)
    return IsDebuggerPresent() != 0;
#elif defined(__linux__)
    FILE* Status = fopen("/proc/self/status", "r");
    if (!Status)
        return 0;
    char Line[256];
    INT TracerPid = 0;
    while (fgets(Line, sizeof(Line), Status))
        if (sscanf(Line, "TracerPid: %d", &TracerPid) == 1)
            break;
    fclose(Status);
    return TracerPid != 0;
#else
    return 0;
#endif
}

// pc (core 0x1016bab0): the pc adds up GetTickCount's milliseconds. port: a steady clock's milliseconds.
DOUBLE appSecondsSlow()
{
    const auto Since = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(Since).count() * 0.001;
}

// pc (core 0x1016c370): the pc reads the module's path. port: the path the host was started with.
const TCHAR* appPackage()
{
    static TCHAR Package[256] = TEXT("");
    if (!Package[0])
    {
        char Path[1024] = "";
#if defined(_WIN32)
        GetModuleFileNameA(nullptr, Path, sizeof(Path));
#elif defined(__linux__)
        const ssize_t Len = readlink("/proc/self/exe", Path, sizeof(Path) - 1);
        Path[Len > 0 ? Len : 0] = 0;
#endif
        const TCHAR* Name = Path;
        for (const TCHAR* C = Path; *C; C++)
            if (*C == '\\' || *C == '/')
                Name = C + 1;
        appStrncpy(Package, Name, 256);
        if (TCHAR* Dot = appStrchr(Package, '.'))
            *Dot = 0;
    }
    return Package;
}

// pc (core 0x10149f70)
void appUnwindf(const TCHAR* Fmt, ...)
{
    static INT Count = 0;
    TCHAR Text[4096];
    va_list Args;
    va_start(Args, Fmt);
    vsnprintf(Text, sizeof(Text), Fmt, Args);
    va_end(Args);
    GIsCriticalError = 1;
    if (Count++)
        appStrncat(GErrorHist, TEXT(" <- "), 4096);
    appStrncat(GErrorHist, Text, 4096);
    GLog->Logf(NAME_Critical, TEXT("%s"), Text);
}

// pc (core 0x10173d30)
void appCleanFileCache()
{
    const TArray<FString> Temps = GFileManager->FindFiles(*(GSys->CachePath * TEXT("*.tmp")), 1, 0);
    for (INT i = 0; i < Temps.Num(); i++)
    {
        const FString Temp = GSys->CachePath * *Temps[i];
        GLog->Logf(NAME_Log, TEXT("Deleting temporary file: %s"), *Temp);
        GFileManager->Delete(*Temp);
    }
    if (GSys->PurgeCacheDays)
    {
        // port: file times are seconds since 1970
        const QWORD Now = static_cast<QWORD>(time(nullptr));
        const TArray<FString> Files = GFileManager->FindFiles(*(GSys->CachePath * *(FString(TEXT("*")) + GSys->CacheExt)), 1, 0);
        for (INT i = 0; i < Files.Num(); i++)
        {
            const FString File = GSys->CachePath * *Files[i];
            const QWORD Time = GFileManager->GetFileTime(*File);
            const INT Days = Time && Now > Time ? static_cast<INT>((Now - Time) / (60 * 60 * 24)) : 0;
            if (Days > GSys->PurgeCacheDays)
            {
                GLog->Logf(NAME_Log, TEXT("Purging outdated file from cache: %s (%i days old)"), *File, Days);
                GFileManager->Delete(*File);
            }
        }
    }
}

// pc (core 0x1016bf60, 0x1016bf70)
FCriticalSection::FCriticalSection() : Mutex(new std::recursive_mutex) {}
FCriticalSection::~FCriticalSection() { delete static_cast<std::recursive_mutex*>(Mutex); }
void FCriticalSection::Lock() { static_cast<std::recursive_mutex*>(Mutex)->lock(); }
void FCriticalSection::Unlock() { static_cast<std::recursive_mutex*>(Mutex)->unlock(); }

// 0x0003b552. the local date and time, as the xbox's GetLocalTime gives it.
void appSystemTime(INT& Year, INT& Month, INT& DayOfWeek, INT& Day, INT& Hour, INT& Min, INT& Sec, INT& MSec)
{
    const auto Now = std::chrono::system_clock::now();
    const time_t Seconds = std::chrono::system_clock::to_time_t(Now);
    const tm* Local = localtime(&Seconds);
    Year = Local->tm_year + 1900;
    Month = Local->tm_mon + 1;
    DayOfWeek = Local->tm_wday;
    Day = Local->tm_mday;
    Hour = Local->tm_hour;
    Min = Local->tm_min;
    Sec = Local->tm_sec;
    MSec = static_cast<INT>(std::chrono::duration_cast<std::chrono::milliseconds>(Now.time_since_epoch()).count() % 1000);
}

// 0x0003b53a
void appSleep(FLOAT Seconds)
{
#if defined(_WIN32)
    // port: windows sleeps in whole ticks of its timer, 15.6 ms unless a program raises its rate. a high resolution
    // waitable timer sleeps as long as asked, with or without sdl, which raises the rate for the client.
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
    static thread_local HANDLE Timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    LARGE_INTEGER Due;
    // relative, in units of 100 ns
    Due.QuadPart = -static_cast<LONGLONG>(Seconds * 1e7);
    if (Seconds > 0.f && Timer && SetWaitableTimer(Timer, &Due, 0, nullptr, nullptr, FALSE))
    {
        WaitForSingleObject(Timer, INFINITE);
        return;
    }
#endif
    std::this_thread::sleep_for(std::chrono::microseconds(static_cast<long long>(Seconds * 1000000.f)));
}

// 0x0003b4da. counts from the first call, as the xbox's millisecond tick sum does.
DOUBLE appSeconds()
{
    static const std::chrono::steady_clock::time_point Start = std::chrono::steady_clock::now();
    return std::chrono::duration<DOUBLE>(std::chrono::steady_clock::now() - Start).count();
}

// the port counts nanoseconds of the same clock as appSeconds
DOUBLE GSecondsPerCycle = 1e-9;

DWORD appCycles()
{
    return static_cast<DWORD>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// 0x0003b4cf
void* appGetDllHandle(const TCHAR* Filename)
{
    static BYTE StaticDllHandle;
    return &StaticDllHandle;
}

// 0x0003de82 is the xbox version. the platform name stays "XBox" since game code may compare it.
// pc (core 0x10170ae0): names the version of windows in GMachineOS and GRunningOS, and logs it.
// port: the host's system, with GRunningOS the pc's value for an unknown one.
void appPlatformPreInit()
{
    GPlatformName = TEXT("XBox");
    GRunningOS = OS_Unknown;
#if defined(_WIN32)
    GMachineOS = TEXT("Windows");
#elif defined(__APPLE__)
    GMachineOS = TEXT("macOS");
#else
    GMachineOS = TEXT("Linux");
#endif
    GLog->Logf(NAME_Init, TEXT("Detected: %s"), *GMachineOS);
}

// pc (core 0x1016c210): the computer's name, keeping only its letters and digits.
// port: the name comes from the host.
const TCHAR* appComputerName()
{
    static TCHAR Name[256];
    if (!Name[0])
    {
#if defined(_WIN32)
        const char* Host = getenv("COMPUTERNAME");
        appStrncpy(Name, Host ? Host : "Unknown", ARRAY_COUNT(Name));
#else
        if (gethostname(Name, sizeof(Name)) != 0)
            appStrcpy(Name, TEXT("Unknown"));
        Name[ARRAY_COUNT(Name) - 1] = 0;
#endif
        TCHAR* To = Name;
        for (const TCHAR* From = Name; *From; From++)
        {
            if (appIsAlnum(*From))
                *To++ = *From;
        }
        *To = 0;
    }
    return Name;
}

// pc (core 0x1016bae0): the processor time the process has used, in seconds; appSeconds if that is unknown.
// the xbox's is appSeconds. port: the host's process clock.
DOUBLE appProcessSeconds()
{
#if defined(_WIN32)
    FILETIME Creation, Exit, Kernel, User;
    if (!GetProcessTimes(GetCurrentProcess(), &Creation, &Exit, &Kernel, &User))
        return appSeconds();
    const QWORD Ticks = ((static_cast<QWORD>(Kernel.dwHighDateTime) << 32) | Kernel.dwLowDateTime)
        + ((static_cast<QWORD>(User.dwHighDateTime) << 32) | User.dwLowDateTime);
    return static_cast<DOUBLE>(Ticks) * 1e-7;
#else
    timespec Time;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &Time) != 0)
        return appSeconds();
    return static_cast<DOUBLE>(Time.tv_sec) + static_cast<DOUBLE>(Time.tv_nsec) * 1e-9;
#endif
}

// the pc's (core.dll 0x1016c100) asks windows for one with CoCreateGuid.
// port: 128 random bits from the system
FGuid appCreateGuid()
{
    std::random_device Device;
    FGuid Guid;
    Guid.A = Device();
    Guid.B = Device();
    Guid.C = Device();
    Guid.D = Device();
    return Guid;
}

const TCHAR* appUserName()
{
    const TCHAR* Name = getenv(
#if defined(_WIN32)
        "USERNAME"
#else
        "USER"
#endif
    );
    return Name ? Name : TEXT("Unknown");
}
