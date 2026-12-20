#include <atomic>
#include <chrono>
#include <thread>
#include <ctime>
#include <cstring>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#ifdef __vita__
#include <psp2/kernel/clib.h>
#include <psp2/rtc.h>
// the port's log file (src/Port/Vita/VitaLog.cpp)
extern "C" void VitaLogLine(const char* Prefix, const char* Text);
#endif
#if defined(__APPLE__)
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

#include "Core.h"

#ifdef __vita__
// the heap is a fixed 256 MB on the vita, so running out is logged before the game trips over the null
static void* CheckAlloc(void* Ptr, size_t Size)
{
    if (!Ptr && Size)
    {
        char Text[96];
        snprintf(Text, sizeof(Text), "allocation of %u bytes failed", static_cast<unsigned>(Size));
        VitaLogLine("OutOfMemory", Text);
    }
    return Ptr;
}
#else
static void* CheckAlloc(void* Ptr, size_t) { return Ptr; }
#endif

#ifdef __vita__
// port: small blocks come from size classes in one region with a free list each. newlib's malloc took a lock and
// searched its bins for each of the thousands of small blocks the engine allocates and frees every frame. blocks
// are never given back to the heap, only reused; larger blocks and an exhausted region go to malloc.
namespace
{
    constexpr size_t PoolGranule = 16;
    constexpr size_t PoolClasses = 64;                 // blocks of 16 to 1024 bytes
    constexpr size_t PoolPage = 64 * 1024;             // carved for one class at a time
    constexpr size_t PoolBytes = 32 * 1024 * 1024;
    constexpr size_t PoolPages = PoolBytes / PoolPage;

    struct FPoolBlock
    {
        FPoolBlock* Next;
    };

    BYTE* GPoolBase = nullptr;
    size_t GPoolPagesUsed = 0;
    bool GPoolFailed = false;
    BYTE GPageClass[PoolPages];
    FPoolBlock* GPoolFree[PoolClasses];
    std::atomic_flag GPoolLock = ATOMIC_FLAG_INIT;

    struct FPoolGuard
    {
        // a holder preempted by a higher priority spinner on its own core would never get to let go, so a long spin sleeps
        FPoolGuard()
        {
            for (int Spins = 0; GPoolLock.test_and_set(std::memory_order_acquire); Spins++)
            {
                if (Spins > 200)
                    std::this_thread::sleep_for(std::chrono::microseconds(100));
            }
        }
        ~FPoolGuard() { GPoolLock.clear(std::memory_order_release); }
    };

    bool InPool(const void* Ptr)
    {
        return GPoolBase && Ptr >= GPoolBase && Ptr < GPoolBase + PoolBytes;
    }

    size_t PoolBlockSize(const void* Ptr)
    {
        return (GPageClass[(static_cast<const BYTE*>(Ptr) - GPoolBase) / PoolPage] + 1) * PoolGranule;
    }

    // null when the region is used up or could not be made
    void* PoolAlloc(size_t Size)
    {
        const size_t Class = (Size - 1) / PoolGranule;
        FPoolGuard Guard;
        if (FPoolBlock* Block = GPoolFree[Class])
        {
            GPoolFree[Class] = Block->Next;
            return Block;
        }
        if (!GPoolBase && !GPoolFailed)
        {
            GPoolBase = static_cast<BYTE*>(memalign(PoolGranule, PoolBytes));
            GPoolFailed = !GPoolBase;
        }
        if (!GPoolBase || GPoolPagesUsed == PoolPages)
            return nullptr;
        // a new page for the class: all but its first block go on the free list
        const size_t BlockSize = (Class + 1) * PoolGranule;
        BYTE* Page = GPoolBase + GPoolPagesUsed * PoolPage;
        GPageClass[GPoolPagesUsed++] = static_cast<BYTE>(Class);
        const size_t Count = PoolPage / BlockSize;
        for (size_t i = Count - 1; i >= 1; i--)
        {
            FPoolBlock* Block = reinterpret_cast<FPoolBlock*>(Page + i * BlockSize);
            Block->Next = GPoolFree[Class];
            GPoolFree[Class] = Block;
        }
        return Page;
    }

    void PoolFree(void* Ptr)
    {
        const size_t Class = GPageClass[(static_cast<BYTE*>(Ptr) - GPoolBase) / PoolPage];
        FPoolGuard Guard;
        FPoolBlock* Block = static_cast<FPoolBlock*>(Ptr);
        Block->Next = GPoolFree[Class];
        GPoolFree[Class] = Block;
    }
}

void* appMalloc(size_t Size)
{
    if (Size && Size <= PoolGranule * PoolClasses)
    {
        if (void* Block = PoolAlloc(Size))
            return Block;
    }
    return CheckAlloc(malloc(Size), Size);
}

void* appRealloc(void* Ptr, size_t Size)
{
    if (!Size)
    {
        appFree(Ptr);
        return nullptr;
    }
    // a first allocation (an array's or string's first element) goes to the pool too, not to newlib's realloc
    if (!Ptr)
        return appMalloc(Size);
    if (!InPool(Ptr))
        return CheckAlloc(realloc(Ptr, Size), Size);
    // a block that still fits stays where it is, as a shrinking realloc does
    const size_t Old = PoolBlockSize(Ptr);
    if (Size <= Old)
        return Ptr;
    void* New = appMalloc(Size);
    if (New)
    {
        memcpy(New, Ptr, Size < Old ? Size : Old);
        PoolFree(Ptr);
    }
    return New;
}

void appFree(void* Ptr)
{
    if (InPool(Ptr))
        PoolFree(Ptr);
    else
        free(Ptr);
}

// the size the allocator actually gave a block, as the xbox allocator reports for its memory stats
size_t appMallocSize(void* Ptr)
{
    if (InPool(Ptr))
        return PoolBlockSize(Ptr);
    return malloc_usable_size(Ptr);
}
#else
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
#if defined(__APPLE__)
    return malloc_size(Ptr);
#else
    return malloc_usable_size(Ptr);
#endif
}
#endif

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

    // the vita's stdout never reaches its tty, so the log goes to the port's log file and the kernel's printf there
    void HostLog(const TCHAR* Prefix, const TCHAR* Text)
    {
#ifdef __vita__
        VitaLogLine(Prefix, Text);
#else
        printf("%s: %s\n", Prefix, Text);
#endif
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
#ifdef __vita__
            HostLog(TEXT("Critical"), Text);
#else
            fprintf(stderr, "Critical: %s\n", Text);
#endif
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

void FOutputDevice::Log(const TCHAR* Text)
{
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

// 0x0003b552. the local date and time, as the xbox's GetLocalTime gives it.
void appSystemTime(INT& Year, INT& Month, INT& DayOfWeek, INT& Day, INT& Hour, INT& Min, INT& Sec, INT& MSec)
{
#ifdef __vita__
    // the c library's clock has the wrong epoch on the vita, so the local time comes from the clock chip
    SceDateTime Time;
    sceRtcGetCurrentClockLocalTime(&Time);
    Year = Time.year;
    Month = Time.month;
    DayOfWeek = sceRtcGetDayOfWeek(Time.year, Time.month, Time.day);
    Day = Time.day;
    Hour = Time.hour;
    Min = Time.minute;
    Sec = Time.second;
    MSec = static_cast<INT>(Time.microsecond / 1000);
#else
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
#endif
}

// 0x0003b4da. counts from the first call, as the xbox's millisecond tick sum does.
// 0x0003b53a
void appSleep(FLOAT Seconds)
{
    std::this_thread::sleep_for(std::chrono::microseconds(static_cast<long long>(Seconds * 1000000.f)));
}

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
void appPlatformPreInit()
{
    GPlatformName = TEXT("XBox");
}

const TCHAR* appComputerName()
{
    static TCHAR Name[256];
#ifdef __vita__
    // the vita has no host name
    if (!Name[0])
        appStrcpy(Name, TEXT("PSVita"));
#else
    if (!Name[0] && gethostname(Name, sizeof(Name)) != 0)
        appStrcpy(Name, TEXT("Unknown"));
#endif
    return Name;
}

const TCHAR* appUserName()
{
    const TCHAR* Name = getenv("USER");
    return Name ? Name : TEXT("Unknown");
}
