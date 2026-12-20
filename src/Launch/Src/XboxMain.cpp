// the xbox startup: main 0x00015281 and the file manager. the port starts in Launch.cpp; nothing calls this yet.
#include "Core.h"
#include "FConfigCacheIni.h"
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnProfile.h"
#include "XboxApi.h"
#include <cstring>
#include <cstdio>

UBOOL XboxCopyFileEx(const ANSICHAR* From, const ANSICHAR* To, void* Progress, void* User, DWORD Flags);
void DeleteStaleLinearMaps(INT bUseLinearMaps);

namespace
{
    enum { XFileShareRead = 1 };
    enum { XWriteNoFail = 1, XWriteNoReplace = 2, XWriteEvenIfReadOnly = 4, XWriteAppend = 0x10, XWriteUnbuffered = 0x40 };

    // xapi calls, fatal until the port supplies them
    DWORD XGetLanguage() { NOT_DECOMPILED(0x000194b6); return 0; }
    void XSetFileCacheSize(DWORD) { NOT_DECOMPILED(0x00015281); }
    DWORD XGetLaunchInfo(DWORD*, void*) { NOT_DECOMPILED(0x00015281); return 0; }
    void XLaunchNewImage(const ANSICHAR*, void*) { NOT_DECOMPILED(0x00015281); }
    const ANSICHAR* XboxImagePath(void*) { NOT_DECOMPILED(0x002bee5f); return ""; }
    UBOOL XPathExists(const TCHAR*) { NOT_DECOMPILED(0x00017f86); return 0; }
    void XCreateDirectory(const TCHAR*) { NOT_DECOMPILED(0x00019120); }
    void XOutputDebugString(const TCHAR*) { NOT_DECOMPILED(0x00012bd7); }
    UBOOL XGetDiskFreeSpace(const TCHAR*, QWORD*) { NOT_DECOMPILED(0x00019515); return 0; }
    UBOOL XDeleteDirectory(const TCHAR*, UBOOL, UBOOL) { NOT_DECOMPILED(0x00011f2b); return 0; }
    void XPrecacheFile(const TCHAR*) { NOT_DECOMPILED(0x00015281); }
    void XDeleteFile(const TCHAR*) { NOT_DECOMPILED(0x00017ee0); }
    void* XCreateFileWrite(const TCHAR*, DWORD, DWORD, DWORD) { NOT_DECOMPILED(0x00017462); return reinterpret_cast<void*>(-1); }
    DWORD XSeekEnd(void*) { NOT_DECOMPILED(0x00012e91); return 0; }
    FArchive* NewXboxFileWriter(void*, FOutputDevice*, DWORD, UBOOL) { NOT_DECOMPILED(0x00012709); return nullptr; }
    UBOOL XCanCacheFile(const TCHAR*) { NOT_DECOMPILED(0x000130e9); return 0; }
    UBOOL XFindSaveGame(FString*, FString*) { NOT_DECOMPILED(0x000151a1); return 0; }
    UBOOL XCreateSaveGame(FString*, FString*) { NOT_DECOMPILED(0x0001513f); return 0; }
    void XMountSplash(const FString&) { NOT_DECOMPILED(0x00014daa); }

    // 0x00014b7f
    void XboxMainLoop(UEngine* Engine)
    {
        GIsRunning = 1;
        DOUBLE OldTime = appSeconds();
        while (GIsRunning && !GIsRequestingExit)
        {
            const DOUBLE NewTime = appSeconds();
            Engine->Tick(static_cast<FLOAT>(NewTime - OldTime));
            OldTime = NewTime;
        }
        GIsRunning = 0;
    }

    // 0x0045a7f0
    FString GXboxCacheDrive;
    // 0x0045a720. set after appInit; read nowhere this file knows of.
    UBOOL GXboxStartedUp = 0;

    struct FXboxLaunchData
    {
        DWORD Magic;       // 0x00
        INT   bSpecial;    // 0x04
        INT   Seconds;     // 0x08
        ANSICHAR Image[0x100]; // 0x0c
        BYTE  Rest[0xB00];
    };
}

// 0x000116ea, the xbox feedback context. events are the xbox name indices.
void XboxFeedbackSerialize(FOutputDevice* Self, INT& WarningCount, const TCHAR* Context, const TCHAR* EventName, FOutputDevice* AuxOut, const TCHAR* Data, INT Event)
{
    TCHAR Temp[1024];
    if (Event == 0x314)
        return;
    if (Event == 0x316)
    {
        appSprintf(Temp, TEXT("--------------------%s--------------------"), Data);
        Data = Temp;
    }
    else if (Event == 0x317)
    {
        appSprintf(Temp, TEXT("%s..."), Data);
        Data = Temp;
    }
    else if (Event == 0x315 || Event == 0x2ff || Event == 0x300 || Event == 0x301)
    {
        if (Context)
        {
            appSprintf(Temp, TEXT("%s : %s, %s"), Context, EventName, Data);
            Data = Temp;
        }
        WarningCount++;
    }
    else if (Event == 0x319)
    {
        appSprintf(Temp, TEXT("%s"), Data);
        printf("%s", Temp);
        printf("\r");
        fflush(stdout);
        return;
    }
    printf("%s", Data);
    printf("\n");
    if (GLog != Self)
        GLog->Serialize(Data, static_cast<EName>(Event));
    if (AuxOut)
        AuxOut->Serialize(Data, static_cast<EName>(Event));
    fflush(stdout);
}

// 0x000129ad. makes the cache folders on the hard disk.
void XboxFileManagerInit(UBOOL& bHasLinearMaps, FString& BasePath)
{
    bHasLinearMaps = !XPathExists(TEXT("D:\\LinearMaps"));
    BasePath = FString(appBaseDir()) * TEXT("..\\");
    static const TCHAR* const Folders[] = { TEXT("Cache"), TEXT("Music"), TEXT("Sounds"), TEXT("Movies"), TEXT("Streams"), TEXT("System") };
    for (INT i = 0; i < 6; i++)
        XCreateDirectory(*(GXboxCacheDrive + Folders[i]));
}

// 0x00012bd7
void XboxFileManagerShutdown(const FFileStats& Total, const FFileStats& HardDisk)
{
    XOutputDebugString(*(FString(TEXT("Total file stats: ")) + Total.Describe() + TEXT("\n")));
    XOutputDebugString(*(FString(TEXT("Total HD file stats: ")) + HardDisk.Describe() + TEXT("\n")));
}

// 0x00011f2b. tree delete on the xbox file manager.
UBOOL XboxDeleteDirectory(const TCHAR* Path, UBOOL RequireExists, UBOOL Tree)
{
    if (!appStrlen(Path))
        return 0;
    const FString Spec = FString(Path) * TEXT("*");
    TArray<FString> Files = GFileManager->FindFiles(*Spec, 1, 0);
    for (INT i = 0; i < Files.Num(); i++)
        if (!GFileManager->Delete(*(FString(Path) * *Files[i]), 1, 1))
            return 0;
    TArray<FString> Directories = GFileManager->FindFiles(*Spec, 0, 1);
    for (INT i = 0; i < Directories.Num(); i++)
        if (!XDeleteDirectory(*(FString(Path) * *Directories[i]), 1, 1))
            return 0;
    return XDeleteDirectory(Path, RequireExists, 0);
}

// 0x00012e91
FArchive* XboxCreateFileWriter(const FString& BasePath, const TCHAR* Filename, DWORD Flags, FOutputDevice* Error)
{
    const FString Path = BasePath * Filename;
    QWORD FreeBytes = 0;
    if (Path.Len() && (*Path)[0] == 'D' && (!XGetDiskFreeSpace(TEXT("D:\\"), &FreeBytes) || FreeBytes < 0x6400000))
    {
        GWarn->Logf(TEXT("Disk space low: %d KB"), static_cast<INT>(FreeBytes >> 10));
        return nullptr;
    }
    const UBOOL bUnbuffered = (Flags & XWriteUnbuffered) || (Path.Len() && (*Path)[0] == 'U');
    if (Flags & XWriteEvenIfReadOnly)
        XDeleteFile(*Path);
    const DWORD Access = bUnbuffered ? 0xc0000000 : 0x40000000;
    const DWORD Disposition = (Flags & XWriteAppend) ? 4 : (2 - ((Flags & XWriteNoReplace) != 0));
    void* File = XCreateFileWrite(*Path, Access, (Flags >> 5) & 1, Disposition);
    if (File == reinterpret_cast<void*>(-1))
    {
        if (Flags & XWriteNoFail)
            GWarn->Logf(TEXT("Failed to create file: %s"), *Path);
        return nullptr;
    }
    DWORD Position = 0;
    if (Flags & XWriteAppend)
        Position = XSeekEnd(File);
    return NewXboxFileWriter(File, Error, Position, bUnbuffered);
}

// 0x00013122. copies a file from the dvd to the cache drive when it is missing or stale.
UBOOL XboxCacheFile(const FString& BasePath, const TCHAR* Filename)
{
    FString CachePath = BasePath * Filename;
    if (!CachePath.Len() || !GXboxCacheDrive.Len() || (*CachePath)[0] != (*GXboxCacheDrive)[0])
        return 1;
    FString DvdPath = CachePath;
    const_cast<TCHAR*>(*DvdPath)[0] = 'D';
    const QWORD DvdTime = GFileManager->GetFileTime(*DvdPath);
    const QWORD CacheTime = GFileManager->GetFileTime(*CachePath);
    if (DvdTime <= CacheTime && GFileManager->FileSize(*CachePath) == GFileManager->FileSize(*DvdPath))
        return 1;
    if (!XCanCacheFile(*DvdPath))
        return 0;
    GLog->Logf(TEXT("Caching file %s to %s:"), *DvdPath, *GXboxCacheDrive);
    if (GWarn)
        GWarn->StatusUpdatef(-1, -1, TEXT(""));
    if (!XboxCopyFileEx(*DvdPath, *CachePath, nullptr, nullptr, 0))
        GWarn->Logf(TEXT("Failed to cache file: %s"), *DvdPath);
    XDeleteFile(*CachePath);
    return 1;
}

// 0x00014bd3. the splash image for the current language, or the plain one.
FString XboxSplashPath()
{
    FString Path = (GXboxCacheDrive + TEXT("splash.raw_")) + UObject::GetLanguage();
    if (GFileManager->FileSize(*Path) >= 0)
        return Path;
    FString Base(appBaseDir());
    INT SystemAt = Base.InStr(TEXT("\\System"));
    if (SystemAt < 0)
        SystemAt = 0;
    Path = Base.Left(SystemAt) + TEXT("\\splash.raw_") + UObject::GetLanguage();
    if (GFileManager->FileSize(*Path) >= 0)
        return Path;
    return GXboxCacheDrive + TEXT("splash.raw");
}

// 0x00015281
INT XboxMain()
{
    GIsStarted = 1;
    GIsRunning = 0;
    switch (XGetLanguage())
    {
    case 1: UObject::SetLanguage(TEXT("int")); GGlobalSettingsSaveName = TEXT("GLOBAL SETTINGS"); break;
    case 2: UObject::SetLanguage(TEXT("jpt")); GGlobalSettingsSaveName = TEXT("GLOBAL SETTINGS"); break;
    case 3: UObject::SetLanguage(TEXT("det")); GGlobalSettingsSaveName = TEXT("EINSTELLUNGEN"); break;
    case 4: UObject::SetLanguage(TEXT("frt")); GGlobalSettingsSaveName = TEXT("PARAMETRES GENERAUX"); break;
    case 5: UObject::SetLanguage(TEXT("est")); GGlobalSettingsSaveName = TEXT("CONFIGURACI\xd3N GENERAL"); break;
    case 6: UObject::SetLanguage(TEXT("itt")); GGlobalSettingsSaveName = TEXT("IMPOSTAZIONI GENERALI"); break;
    case 7: UObject::SetLanguage(TEXT("krt")); GGlobalSettingsSaveName = TEXT("GLOBAL SETTINGS"); break;
    case 8: UObject::SetLanguage(TEXT("cht")); GGlobalSettingsSaveName = TEXT("GLOBAL SETTINGS"); break;
    case 9: UObject::SetLanguage(TEXT("prt")); GGlobalSettingsSaveName = TEXT("GLOBAL SETTINGS"); break;
    default: break;
    }
    XSetFileCacheSize(0x100000);

    FXboxLaunchData Launch;
    DWORD LaunchType = 0;
    FXboxLaunchData* Relaunch = nullptr;
    FLOAT TimeUntilExit = 0.f;
    FLOAT InitialAttract = 0.f;
    UBOOL bLoadSplash = 1;
    if (XGetLaunchInfo(&LaunchType, &Launch) != 0x490)
    {
        if (LaunchType == 0)
        {
            Relaunch = &Launch;
            UBOOL bUnknownLauncher = 1;
            if (Launch.Magic == 0x43445831)
            {
                if (Launch.bSpecial == 1)
                    InitialAttract = 0.1f;
                TimeUntilExit = static_cast<FLOAT>(static_cast<DWORD>(Launch.Seconds)) * 0.001f;
                ANSICHAR Image[0x400];
                strcpy(Image, XboxImagePath(&Launch));
                if (ANSICHAR* Slash = strrchr(Image, '\\'))
                    *Slash = 0;
                appSetBaseDir(*(FString(Image) + TEXT("\\System\\")));
                bUnknownLauncher = 0;
            }
            else
                Relaunch = nullptr;

            if (Launch.Magic == 0x4c410013)
                GLog->Logf(TEXT("** Launched from auto-update."));
            else if (Launch.Magic == 0x646c3031)
                GLog->Logf(TEXT("** Launched from downloader."));
            else if (bUnknownLauncher)
                bLoadSplash = 0;
        }
        else if (LaunchType == 3 && static_cast<ANSICHAR>(Launch.Magic))
            appStrcpy(const_cast<TCHAR*>(appCmdLine()), reinterpret_cast<ANSICHAR*>(&Launch));
    }

    UBOOL bHasLinearMaps = 0;
    FString BasePath;
    XboxFileManagerInit(bHasLinearMaps, BasePath);
    GIsScriptable = 1;
    GIsClient = 1;
    if (bLoadSplash)
        XMountSplash(XboxSplashPath());

    // System.ini is saved in the global settings save, so appInit reads the saved copy too
    FString SaveName = GGlobalSettingsSaveName;
    if (!XFindSaveGame(&SaveName, &GSystemIniDir))
        XCreateSaveGame(&SaveName, &GSystemIniDir);

    appInit(TEXT(""), GLog, GError, GWarn, CreateConfigCacheIni, 1);
    GIsServer = 1;
    GIsClient = !ParseParam(appCmdLine(), TEXT("SERVER"));
    GXboxStartedUp = 1;
    GUseFrontEnd = !ParseParam(appCmdLine(), TEXT("NOUI"));
    DeleteStaleLinearMaps(GSys->bLinearSave);

    if (GSys->bLinearLoad && GFileManager->FileSize(TEXT("../LinearMaps/Entry.ctm")) > 0)
    {
        UObject::LoadPackage(nullptr, TEXT("Entry"), 0);
        // marks every class whose high class flag is clear
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            UClass* Class = Cast<UClass>(GObjObjects[i]);
            if (Class && !(Class->ClassFlags & 0x01000000))
                Class->SetFlags(0x800);
        }
    }

    UClass* EngineClass = UObject::StaticLoadClass(UEngine::StaticClass(), nullptr, TEXT("ini:Engine.Engine.GameEngine"), nullptr, LOAD_NoFail, nullptr);
    GEngine = static_cast<UEngine*>(UObject::StaticConstructObject(EngineClass));
    GLog->Logf(TEXT("Initializing Engine"));
    GEngine->Init();
    GEngine->SetAttractTiming(TimeUntilExit, InitialAttract, 0);
    XSetFileCacheSize(0x10000);
    GLog->Logf(TEXT("Starting Engine"));

    FString ExecCommands;
    if (Parse(appCmdLine(), TEXT("EXEC="), ExecCommands) && GEngine->Client && GEngine->Client->Viewports.Num() && GEngine->Client->Viewports[0])
    {
        const TCHAR* Command = *ExecCommands;
        while (Command)
        {
            TCHAR* Separator = const_cast<TCHAR*>(appStrchr(Command, ';'));
            const TCHAR* Next = nullptr;
            if (Separator)
            {
                Next = Separator + 1;
                *Separator = 0;
            }
            GEngine->Client->Viewports[0]->Exec(Command, *GLog);
            Command = Next;
        }
    }

    FString LinearMaps;
    if (Parse(appCmdLine(), TEXT("MAKELINEAR="), LinearMaps))
    {
        if (UGameEngine* GameEngine = Cast<UGameEngine>(GEngine))
        {
            FString MapSpec = FString(TEXT("../Maps")) * *LinearMaps;
            TArray<FString> Maps = GFileManager->FindFiles(*MapSpec, 1, 0);
            for (INT i = 0; i < Maps.Num(); i++)
            {
                const FString Source = FString(TEXT("../Maps/")) * *Maps[i];
                const FString Linear = FString(TEXT("../LinearMaps/")) * *Maps[i];
                if (GFileManager->GetFileTime(*Linear) < GFileManager->GetFileTime(*Source))
                {
                    FURL URL(*Maps[i]);
                    FString MapError;
                    GameEngine->LoadMap(URL, nullptr, nullptr, MapError, 1);
                }
            }
        }
        GIsRequestingExit = 1;
    }

    XPrecacheFile(TEXT("Z:\\Movies\\Menu_BG.xmv"));
    if (!GIsRequestingExit)
    {
        GLog->Logf(TEXT("Entering Loop"));
        XboxMainLoop(GEngine);
    }

    if (Relaunch)
        XLaunchNewImage(Relaunch->Image, &Launch);
    else
    {
        GLog->Logf(TEXT("Exiting Loop"));
        appPreExit();
        GIsScriptable = 0;
        appExit();
        GIsStarted = 0;
    }
    XboxFileManagerShutdown(GFileManager->GetFileStats(0), GFileManager->GetFileStats(0));
    return 0;
}
