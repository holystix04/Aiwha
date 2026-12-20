#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

#include "Core.h"
#include "FConfigCacheIni.h"
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnProfile.h"
#include "PortApp.h"
#include "PortVideo.h"
#include "WinHost.h"

// port: the version and commit, from cmake
#ifndef AIWHA_VERSION
#define AIWHA_VERSION "unknown"
#endif

// the directory as a full path with a slash at its end, since the game changes its working directory to it
static std::string FullDir(std::string Dir)
{
    // windows reads the \" that ends "C:\Game Files\System\" as a quote in the name
    if (!Dir.empty() && Dir.back() == '"')
        Dir.pop_back();
    std::error_code Error;
    const std::filesystem::path Full = std::filesystem::absolute(Dir, Error);
    if (!Error)
        Dir = Full.lexically_normal().generic_string();
    if (!Dir.empty() && Dir.back() != '/')
        Dir += '/';
    return Dir;
}

// port: the folder the program itself is in. installed, that is the game's System folder, as it is for the pc's exe.
static std::string ProgramDir(const char* Argv0)
{
    std::error_code Error;
    std::filesystem::path Program;
#if defined(_WIN32)
    char* Name = nullptr;
    if (_get_pgmptr(&Name) == 0 && Name)
        Program = Name;
#elif !defined(__APPLE__)
    Program = std::filesystem::read_symlink("/proc/self/exe", Error);
#endif
    if (Program.empty())
        Program = std::filesystem::absolute(Argv0, Error);
    return FullDir(Program.parent_path().string());
}

// port: where saves, profiles and changed settings go when no folder is named: the user's own data folder. the pc keeps
// them in GameData\Save, which the port leaves to the original game.
static std::string DefaultUserDir()
{
    const auto Env = [](const char* Name) { const char* Value = getenv(Name); return std::string(Value ? Value : ""); };
#if defined(_WIN32)
    std::string Dir = Env("APPDATA");
    if (Dir.empty() && !Env("USERPROFILE").empty())
        Dir = Env("USERPROFILE") + "/AppData/Roaming";
    return Dir.empty() ? Dir : FullDir(Dir + "/Aiwha");
#elif defined(__APPLE__)
    return Env("HOME").empty() ? std::string() : FullDir(Env("HOME") + "/Library/Application Support/Aiwha");
#else
    // the xdg base directory rules: a path that is not absolute is ignored
    std::string Dir = Env("XDG_DATA_HOME");
    if (Dir.empty() || Dir[0] != '/')
        Dir = Env("HOME").empty() ? std::string() : Env("HOME") + "/.local/share";
    return Dir.empty() ? Dir : FullDir(Dir + "/aiwha");
#endif
}

// port: a value of the port's ini, read before the config cache exists
static std::string PortIniValue(const char* Path, const char* Section, const char* Key)
{
    std::string Text;
    if (FArchive* Reader = GFileManager->CreateFileReader(Path, 0, nullptr))
    {
        Text.resize(Reader->TotalSize());
        if (!Text.empty())
            Reader->Serialize(&Text[0], static_cast<INT>(Text.size()));
        delete Reader;
    }
    const auto Same = [](const std::string& A, const char* B) { return !appStricmp(A.c_str(), B); };
    bool InSection = false;
    size_t Start = 0;
    while (Start < Text.size())
    {
        size_t End = Text.find_first_of("\r\n", Start);
        if (End == std::string::npos)
            End = Text.size();
        const std::string Line = Text.substr(Start, End - Start);
        Start = End + 1;
        if (Line.size() > 2 && Line.front() == '[' && Line.back() == ']')
        {
            InSection = Same(Line.substr(1, Line.size() - 2), Section);
            continue;
        }
        const size_t Equals = Line.find('=');
        if (InSection && Equals != std::string::npos && Same(Line.substr(0, Equals), Key))
            return Line.substr(Equals + 1);
    }
    return std::string();
}

// port: an error that stops the port before the game starts. on windows, with no console, a message box shows it.
static int StartError(const std::string& Text)
{
    fprintf(stderr, "%s\n", Text.c_str());
#if defined(_WIN32)
    winhost::ShowError(Text.c_str());
#endif
    return 1;
}

// brings up what has been decompiled so far. grows into the real launcher.
// BASEDIR= names the game's System directory; the game starts there. without it, that is the program's own folder.
// USERDIR= names the folder for saves, settings and other output.
static int GameMain(int argc, char** argv)
{
    // BASEDIR= and USERDIR= are for the port only and stay off the game's command line
    TCHAR CmdLine[4096] = TEXT("");
    std::string BaseDir, UserDir;
    for (int i = 1; i < argc; i++)
    {
        // port: what follows -- is not the port's. steam's launch options put the original game's command there.
        if (!strcmp(argv[i], "--"))
            break;
        if (!strncmp(argv[i], "BASEDIR=", 8))
        {
            BaseDir = FullDir(argv[i] + 8);
            continue;
        }
        if (!strncmp(argv[i], "USERDIR=", 8))
        {
            UserDir = FullDir(argv[i] + 8);
            continue;
        }
        strncat(CmdLine, " ", sizeof(CmdLine) - strlen(CmdLine) - 1);
        strncat(CmdLine, argv[i], sizeof(CmdLine) - strlen(CmdLine) - 1);
    }
    // the dash keeps it from being read as the map, which is the first word
    strncat(CmdLine, " -INI=", sizeof(CmdLine) - strlen(CmdLine) - 1);
    strncat(CmdLine, port::IniName(), sizeof(CmdLine) - strlen(CmdLine) - 1);
    if (BaseDir.empty())
        BaseDir = ProgramDir(argv[0]);

    GIsStarted = 1;
    GIsScriptable = 1;
    GFileManager = CreatePosixFileManager();
    appSetBaseDir(BaseDir.c_str());
    char PortIni[4096];
    snprintf(PortIni, sizeof(PortIni), "%s%s", BaseDir.c_str(), port::IniName());
    if (GFileManager->FileSize(PortIni) < 0)
        return StartError(std::string(PortIni) + " is missing. Install the port beside the game with install.py, or name a copy's System folder with BASEDIR=.");

    // port: the folder for everything the game writes. USERDIR= names it, or UserDir in the port ini's [Aiwha] section,
    // which is read from the System folder as that file's other paths are.
    if (UserDir.empty())
    {
        const std::string Named = PortIniValue(PortIni, "Aiwha", "UserDir");
        if (!Named.empty())
        {
            const std::filesystem::path Path(Named);
            UserDir = FullDir(Path.is_absolute() ? Named : BaseDir + Named);
        }
    }
    if (UserDir.empty())
        UserDir = DefaultUserDir();
    const std::string SaveDir = UserDir + "Save/";
    if (UserDir.empty() || !GFileManager->MakeDirectory(SaveDir.c_str(), 1))
        return StartError("No folder to keep saves and settings in (" + SaveDir + "). Name one with USERDIR=.");
#if defined(_WIN32)
    winhost::UseUserFolder(UserDir.c_str());
#endif

    // port: the game's own folders stay as they were installed. only the user's folders are written.
    {
        std::string Game = FullDir(BaseDir + "..");
        // in the release's layout the installation is the folder GameData is in
        if (Game.size() > 10 && !appStricmp(Game.c_str() + Game.size() - 10, "/GameData/"))
            Game = FullDir(Game + "..");
        appPortProtectFolder(Game.c_str());
        for (const char* Folder : {"Save", "Out", "Cache"})
            appPortWritableFolder((UserDir + Folder).c_str());
    }

    // as the pc's GGlobalSettingsPath (core.dll 0x1017f6e0): changed settings are saved beside the saves, and read
    // back over the ini file in System.
    // port: the pc's are ..\Save and ..\Out beside System. the port's are in the user's folder.
    GSystemIniDir = SaveDir.c_str();
    GSaveRoot = SaveDir.c_str();
    GOutDir = (UserDir + "Out/").c_str();

    appInit(CmdLine, GLog, GError, GWarn, CreateConfigCacheIni, 0);
    GLog->Logf(NAME_Init, TEXT("Aiwha %s"), AIWHA_VERSION);
    // port: [Core.System] names the same folders beside System
    GSys->SavePath = (UserDir + "Save").c_str();
    GSys->CachePath = (UserDir + "Cache").c_str();
    GLog->Logf(NAME_Init, TEXT("User directory: %s"), UserDir.c_str());
    // the game's main (0x00015281) from here. SERVER runs without a client: no viewport, rendering or sound.
    GIsServer = 1;
    GIsClient = !ParseParam(appCmdLine(), TEXT("SERVER"));
    GUseFrontEnd = !ParseParam(appCmdLine(), TEXT("NOUI"));

    // as the pc's WinMain, which set up the video settings before the engine (SetInitialConfiguration, exe 0x109040b0)
    if (GIsClient)
    {
        int DesktopX, DesktopY;
        port::DesktopResolution(DesktopX, DesktopY);
        const FString Section = PortSetInitialConfiguration(nullptr, TEXT("PortDrv.PortClient"), TEXT("Aiwha"), DesktopX, DesktopY);
        if (Section.Len())
        {
            GLog->Logf(NAME_Init, TEXT("First run: video settings from %s, %ix%i"), *Section, DesktopX, DesktopY);
            // port: the client is built into the program, so its class read its settings when it was registered,
            // before this; it reads them again (the pc's windrv.dll was loaded after)
            if (UObject* Client = UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("PortClient")))
                static_cast<UClass*>(Client)->GetDefaultObject()->LoadConfig(1);
        }
    }

    UClass* EngineClass = UObject::StaticLoadClass(UGameEngine::StaticClass(), nullptr, TEXT("ini:Engine.Engine.GameEngine"), nullptr, LOAD_NoFail, nullptr);
    GEngine = static_cast<UEngine*>(UObject::StaticConstructObject(EngineClass));
    GLog->Logf(TEXT("Initializing Engine"));
    GEngine->Init();
    // the xbox has no cd key; its responder leaves every response empty
    struct FNullCDKeyResponder : public ICDKeyResponder
    {
        void GetResponse(const ANSICHAR* Challenge, const ANSICHAR* CDKey, ANSICHAR* Response) override {}
    } CDKeyResponder;
    CDKeyResponseInterface::mpCDKeyInterface = &CDKeyResponder;
    GLog->Logf(TEXT("Starting Engine"));

    // 0x00014b7f, the main loop
    GLog->Logf(TEXT("Entering Loop"));
    GIsRunning = 1;
    DOUBLE OldTime = appSeconds();
    // port: a dev option steps every frame by the same time, so runs of a scene draw the same frames
    const FLOAT FixedStep = port::FixedStep();
    // port: AIWHA_FRAME_MS holds each frame to at least that long, to run at a slow console's frame times
    const char* FrameMsText = getenv("AIWHA_FRAME_MS");
    const DOUBLE MinFrame = FrameMsText ? atof(FrameMsText) / 1000.0 : 0.0;
    // pc (exe 0x10906b90): -FIXEDFPS= ticks every frame by the same time. -RECORDMOVIE, -BENCHMARK and
    // -SECONDS= are not ported.
    FLOAT FixedFps = 0.f;
    Parse(appCmdLine(), TEXT("FIXEDFPS="), FixedFps);
    while (GIsRunning && !GIsRequestingExit)
    {
        if (MinFrame > 0.0 && appSeconds() - OldTime < MinFrame)
            appSleep(static_cast<FLOAT>(MinFrame - (appSeconds() - OldTime)));
        // pc: MessagePump (exe 0x10906020)
        const DOUBLE NewTime = appSeconds();
        FLOAT DeltaTime = static_cast<FLOAT>(NewTime - OldTime);
        if (FixedFps != 0.f)
            DeltaTime = 1.f / FixedFps;
        GEngine->Tick(FixedStep > 0.f ? FixedStep : DeltaTime);
        OldTime = NewTime;
        // pc: sleeps out the rest of the frame when the engine limits its rate, for a server or a client
        // capping its frame rate. the xbox never sleeps here.
        const FLOAT MaxTickRate = GEngine->GetMaxTickRate();
        if (MaxTickRate > 0.f)
        {
            const DOUBLE Rest = 1.0 / MaxTickRate - (appSeconds() - OldTime);
            appSleep(Rest > 0.0 ? static_cast<FLOAT>(Rest) : 0.f);
        }
    }
    GIsRunning = 0;

    GLog->Logf(TEXT("Exiting Loop"));
    appPreExit();
    appExit();
    GIsStarted = 0;
    CDKeyResponseInterface::mpCDKeyInterface = NULL;
    return 0;
}

int main(int argc, char** argv)
{
    // the log stays complete when the process is killed
#if defined(_WIN32)
    winhost::Start();
    // port: windows's c library has no line buffering, and stops the program when given a size of 0 with it
    setvbuf(stdout, nullptr, _IONBF, 0);
#else
    setvbuf(stdout, nullptr, _IOLBF, 0);
#endif
    // a dedicated server has no window, so it needs no event loop
    for (int i = 1; i < argc && strcmp(argv[i], "--"); i++)
    {
        if (!strcmp(argv[i], "--version"))
        {
            printf("Aiwha %s\n", AIWHA_VERSION);
            return 0;
        }
        if (!strcmp(argv[i], "-SERVER"))
            return GameMain(argc, argv);
    }
    return port::RunApp(GameMain, argc, argv);
}
