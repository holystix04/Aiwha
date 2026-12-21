#include "Core.h"
#include "UnSystem.h"
#include "WindowsApi.h"

#include <cstdio>
#include <cstdlib>
#if defined(__linux__)
#include <sys/sysinfo.h>
#endif

USystem* GSys;

// the offset of a member of this class, for native property constructors
#define CPP_PROPERTY(Name) static_cast<INT>(reinterpret_cast<BYTE*>(&this->Name) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this)))

// 0x0003deaa
USystem::USystem()
    : Unknown2C(1)
{
}

// 0x0003c3b6
void USystem::StaticConstructor()
{
    UClass* Class = GetClass();
    new(Class, TEXT("PurgeCacheDays"), RF_Public) UIntProperty(CPP_PROPERTY(PurgeCacheDays), TEXT("Options"), CPF_Config);
    new(Class, TEXT("SavePath"), RF_Public) UStrProperty(CPP_PROPERTY(SavePath), TEXT("Options"), CPF_Config);
    new(Class, TEXT("CachePath"), RF_Public) UStrProperty(CPP_PROPERTY(CachePath), TEXT("Options"), CPF_Config);
    new(Class, TEXT("CacheExt"), RF_Public) UStrProperty(CPP_PROPERTY(CacheExt), TEXT("Options"), CPF_Config);
    new(Class, TEXT("SourcePath"), RF_Public) UStrProperty(CPP_PROPERTY(SourcePath), TEXT("Options"), CPF_Config);
    new(Class, TEXT("bLinearLoad"), RF_Public) UIntProperty(CPP_PROPERTY(bLinearLoad), TEXT("Options"), CPF_Config);
    new(Class, TEXT("bLinearSave"), RF_Public) UIntProperty(CPP_PROPERTY(bLinearSave), TEXT("Options"), CPF_Config);

    UArrayProperty* PathsProperty = new(Class, TEXT("Paths"), RF_Public) UArrayProperty(CPP_PROPERTY(Paths), TEXT("Options"), CPF_Config);
    PathsProperty->Inner = new(PathsProperty, NAME_None, RF_Public) UStrProperty;

    UArrayProperty* SuppressProperty = new(Class, TEXT("Suppress"), RF_Public) UArrayProperty(CPP_PROPERTY(Suppress), TEXT("Options"), CPF_Config);
    SuppressProperty->Inner = new(SuppressProperty, NAME_None, RF_Public) UNameProperty;
}

// 0x0003e8a8
UBOOL USystem::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    // port: MEMSTAT and MEMINFO, which print windows' memory status, are not there
    if (ParseCommand(&Cmd, TEXT("CONFIGHASH")))
    {
        GConfig->Dump(Ar);
    }
    else if (ParseCommand(&Cmd, TEXT("EXIT")) || ParseCommand(&Cmd, TEXT("QUIT")))
    {
        Ar.Log(TEXT("Closing by request"));
        appRequestExit(0);
    }
    else if (ParseCommand(&Cmd, TEXT("RELAUNCH")))
    {
        // pc (core 0x101737d0): the settings are saved and the exe runs again in the base folder, with the rest of
        // the command as its whole command line, and this game closes. the host menu's dedicated option relaunches as
        // a server this way.
        GLog->Logf(TEXT("Relaunch: %s"), Cmd);
        GConfig->Flush(0);
        // port: the host starts the program, as the pc's ShellExecute of its own exe did, and logs its path in place
        // of "GetModuleFileName returned"
        if (!GRelaunchHook || !GRelaunchHook(Cmd))
            GLog->Logf(NAME_Warning, TEXT("Relaunch: the program could not be started again"));
        appRequestExit(0);
    }
    else if (ParseCommand(&Cmd, TEXT("DEBUG")))
    {
        if (ParseCommand(&Cmd, TEXT("CRASH")))
        {
            GError->Logf(TEXT("%s"), TEXT("Unreal crashed at your request"));
        }
        else if (ParseCommand(&Cmd, TEXT("GPF")))
        {
            Ar.Log(TEXT("Unreal crashing with voluntary GPF"));
            *static_cast<volatile INT*>(nullptr) = 123;
        }
        // port: the game thread stops here for good, for the hang watchdog to find. only with AIWHA_WATCHDOG set:
        // the pc has no such command, and a player must not reach it from the console
        else if (getenv("AIWHA_WATCHDOG") && ParseCommand(&Cmd, TEXT("HANG")))
        {
            Ar.Log(TEXT("Unreal hanging at your request"));
            for (;;)
                appSleep(0.1f);
        }
        else if (ParseCommand(&Cmd, TEXT("EATMEM")))
        {
            Ar.Log(TEXT("Eating up all available memory"));
            for (;;)
                memset(appMalloc(65536), 0, 65536);
        }
        else
        {
            return 0;
        }
    }
    else if (ParseCommand(&Cmd, TEXT("DIR")))
    {
        TArray<FString> Files = GFileManager->FindFiles(Cmd, 1, 0);
        TArray<FString> Directories = GFileManager->FindFiles(Cmd, 0, 1);
        // each list is sorted through an array of pointers, ignoring case. pc (core 0x101737d0): with appQsort
        const QSORT_COMPARE Compare = [](const void* A, const void* B)
        {
            return static_cast<int>(appStricmp(***static_cast<FString* const*>(A), ***static_cast<FString* const*>(B)));
        };
        TArray<FString*> Sorted;
        for (INT i = 0; i < Directories.Num(); i++)
            Sorted.AddItem(&Directories[i]);
        appQsort(Sorted.GetData(), Sorted.Num(), sizeof(FString*), Compare);
        for (INT i = 0; i < Sorted.Num(); i++)
            Ar.Logf(TEXT("[%s]"), **Sorted[i]);
        Sorted.Empty();
        for (INT i = 0; i < Files.Num(); i++)
            Sorted.AddItem(&Files[i]);
        appQsort(Sorted.GetData(), Sorted.Num(), sizeof(FString*), Compare);
        for (INT i = 0; i < Sorted.Num(); i++)
            Ar.Logf(TEXT("%s"), **Sorted[i]);
    }
    else
    {
        return 0;
    }
    return 1;
}

IMPLEMENT_CLASS(USubsystem, Core)
IMPLEMENT_CLASS(ULanguage, Core)
IMPLEMENT_CLASS(USystem, Core)

// pc (core 0x1016b5a0): the bytes the process has committed (psapi's PagefileUsage), or when psapi is missing the
// physical memory in use. port: on linux, the process's anonymous resident memory, else the physical memory in use.
DWORD USystem::GetMemory() const
{
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS Counters;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &Counters, sizeof(Counters)))
        return static_cast<DWORD>(Counters.PagefileUsage);
    MEMORYSTATUSEX Status;
    Status.dwLength = sizeof(Status);
    GlobalMemoryStatusEx(&Status);
    return static_cast<DWORD>(Status.ullTotalPhys - Status.ullAvailPhys);
#elif defined(__linux__)
    if (FILE* Status = fopen("/proc/self/status", "r"))
    {
        char Line[256];
        unsigned long Kb = 0;
        UBOOL Found = 0;
        while (!Found && fgets(Line, sizeof(Line), Status))
            Found = sscanf(Line, "RssAnon: %lu kB", &Kb) == 1;
        fclose(Status);
        if (Found)
            return static_cast<DWORD>(Kb * 1024);
    }
    struct sysinfo Info;
    if (sysinfo(&Info) != 0)
        return 0;
    return static_cast<DWORD>((Info.totalram - Info.freeram) * static_cast<unsigned long long>(Info.mem_unit));
#else
    return 0;
#endif
}
