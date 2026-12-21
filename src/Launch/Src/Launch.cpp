#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#if !defined(_WIN32)
#include <csignal>
#include <spawn.h>
extern char** environ;
#endif

#include "Core.h"
#include "FConfigCacheIni.h"
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnProfile.h"
#include "PortApp.h"
#include "PortVideo.h"
#include "PortWatchdog.h"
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

// port: the program itself, as a full path
static std::string ProgramPath(const char* Argv0)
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
    return Program.string();
}

// port: the folder the program itself is in. installed, that is the game's System folder, as it is for the pc's exe.
static std::string ProgramDir(const char* Argv0)
{
    return FullDir(std::filesystem::path(ProgramPath(Argv0)).parent_path().string());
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

// port: what RELAUNCH needs to start the program again: the program and its folders, which stay off the game's
// command line
static std::string GProgramPath, GRelaunchBaseDir, GRelaunchUserDir;

// the words of a command line, split at spaces as a c runtime splits one, a quoted part kept whole without its quotes
static std::vector<std::string> SplitCommandLine(const char* Text)
{
    std::vector<std::string> Words;
    std::string Word;
    bool bInWord = false, bQuoted = false;
    for (const char* C = Text; *C; C++)
    {
        if (*C == '"')
        {
            bQuoted = !bQuoted;
            bInWord = true;
        }
        else if (!bQuoted && isspace(static_cast<unsigned char>(*C)))
        {
            if (bInWord)
                Words.push_back(Word);
            Word.clear();
            bInWord = false;
        }
        else
        {
            Word += *C;
            bInWord = true;
        }
    }
    if (bInWord)
        Words.push_back(Word);
    return Words;
}

// port: RELAUNCH's host side. the pc (core 0x101737d0) ran its own exe through ShellExecute in appBaseDir, with what
// followed RELAUNCH as the whole command line. the port runs itself again in the same game and user folders, named
// with BASEDIR= and USERDIR= since the port's game folder is not always the program's.
static UBOOL Relaunch(const TCHAR* Parms)
{
    std::vector<std::string> Args = {"BASEDIR=" + GRelaunchBaseDir, "USERDIR=" + GRelaunchUserDir};
    for (const std::string& Word : SplitCommandLine(Parms))
        Args.push_back(Word);
    std::string Shown;
    for (const std::string& Arg : Args)
        Shown += " " + Arg;
    GLog->Logf(TEXT("Relaunching %s%s"), GProgramPath.c_str(), Shown.c_str());
#if defined(_WIN32)
    unsigned long Error = 0;
    const unsigned long Pid = winhost::StartProgram(GProgramPath.c_str(), Args, GRelaunchBaseDir.c_str(), Error);
    if (!Pid)
    {
        GLog->Logf(NAME_Warning, TEXT("Relaunch failed: error %lu"), Error);
        return 0;
    }
    GLog->Logf(TEXT("Relaunched as process %lu"), Pid);
    return 1;
#else
    std::vector<char*> Argv;
    Argv.push_back(const_cast<char*>(GProgramPath.c_str()));
    for (std::string& Arg : Args)
        Argv.push_back(&Arg[0]);
    Argv.push_back(nullptr);
    // the new program is on its own: it outlives this one and keeps none of its sockets or other files open
    posix_spawn_file_actions_t Actions;
    posix_spawn_file_actions_init(&Actions);
#if defined(__GLIBC__) && (__GLIBC__ > 2 || __GLIBC_MINOR__ >= 34)
    posix_spawn_file_actions_addclosefrom_np(&Actions, 3);
#endif
    // the game thread blocks signals such as SIGTERM, and the new program would keep them blocked
    posix_spawnattr_t Attributes;
    posix_spawnattr_init(&Attributes);
    sigset_t NoSignals, AllSignals;
    sigemptyset(&NoSignals);
    sigfillset(&AllSignals);
    posix_spawnattr_setsigmask(&Attributes, &NoSignals);
    posix_spawnattr_setsigdefault(&Attributes, &AllSignals);
    short Flags = POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF;
#if defined(POSIX_SPAWN_SETSID)
    Flags |= POSIX_SPAWN_SETSID;
#endif
    posix_spawnattr_setflags(&Attributes, Flags);
    pid_t Pid = 0;
    const int Result = posix_spawn(&Pid, GProgramPath.c_str(), &Actions, &Attributes, Argv.data(), environ);
    posix_spawnattr_destroy(&Attributes);
    posix_spawn_file_actions_destroy(&Actions);
    if (Result != 0)
    {
        GLog->Logf(NAME_Warning, TEXT("Relaunch failed: %s"), strerror(Result));
        return 0;
    }
    GLog->Logf(TEXT("Relaunched as process %i"), static_cast<INT>(Pid));
    return 1;
#endif
}

// dev aid for multiplayer tests on a dedicated server, in src/Port/Common/PortNetTest.cpp
void RunServerTest(UEngine* Engine);

// port: an error that stops the port before the game starts. on windows, with no console, a message box shows it.
static int StartError(const std::string& Text)
{
    fprintf(stderr, "%s\n", Text.c_str());
#if defined(_WIN32)
    winhost::ShowError(Text.c_str());
#endif
    return 1;
}

// pc (exe 0x10908690): WinMain's language for the system's locale, before appInit, which the ini's [Engine.Engine]
// Language then overrides unless it is "multi". null keeps the default.
// port: the locale's two-letter language code in place of the windows LCID's primary language.
static const TCHAR* LocaleLanguage(const char* Code)
{
    static const struct { const char* Code; const TCHAR* Ext; } Languages[] = {
        { "ZH", TEXT("cht") }, { "DE", TEXT("det") }, { "EN", TEXT("int") }, { "ES", TEXT("est") }, { "FR", TEXT("frt") },
        { "IT", TEXT("itt") }, { "JA", TEXT("jpt") }, { "KO", TEXT("krt") }, { "PT", TEXT("prt") },
    };
    for (const auto& L : Languages)
        if (Code && !strcmp(Code, L.Code))
            return L.Ext;
    return nullptr;
}

// pc (exe 0x10908690): WinMain's sizes for full screen from the command line, such as -640x480
static UBOOL CommandLineResolution(FString& X, FString& Y)
{
    static const struct { const TCHAR* Param; const TCHAR* X; const TCHAR* Y; } Sizes[] = {
        { TEXT("320x240"), TEXT("320"), TEXT("240") }, { TEXT("512x384"), TEXT("512"), TEXT("384") },
        { TEXT("640x480"), TEXT("640"), TEXT("480") }, { TEXT("800x600"), TEXT("800"), TEXT("600") },
        { TEXT("1024x768"), TEXT("1024"), TEXT("768") }, { TEXT("1280x960"), TEXT("1280"), TEXT("960") },
        { TEXT("1280x1024"), TEXT("1280"), TEXT("1024") }, { TEXT("1600x1200"), TEXT("1600"), TEXT("1200") },
    };
    // each is tested in turn, so the last one given in this order wins
    UBOOL Found = 0;
    for (const auto& S : Sizes)
    {
        if (ParseParam(appCmdLine(), S.Param))
        {
            X = S.X;
            Y = S.Y;
            Found = 1;
        }
    }
    return Found;
}

// pc (exe 0x10903da0): the log file, which LOG= or ABSLOG= names. each line is the event's name and the text, and
// titles are left out. it passes everything on to the log it stands in front of.
// port: the pc always kept one, SWRepublicCommando.log in System unless LOG= named another there. the port writes
// none of the game's folders, so LOG= is in the user's Out folder, and without LOG= or ABSLOG= there is no file (on
// windows Aiwha.log keeps the log when there is no console, src/Launch/Src/WinHost.cpp).
class FOutputDeviceLogFile : public FOutputDevice
{
public:
    FOutputDevice* Next = nullptr;
    FArchive* File = nullptr;

    void Serialize(const TCHAR* Text, EName Event) override
    {
        Next->Serialize(Text, Event);
        if (!File || Event == NAME_Title || FName::SafeSuppressed(Event))
            return;
        Write(FName::SafeString(Event));
        Write(TEXT(": "));
        Write(Text);
        Write(TEXT("\n"));
        // port: the pc's writer held 4 KB at most. the port's holds megabytes, so a crash would leave an empty log.
        File->Flush();
    }

    // pc (exe 0x10902000)
    void Flush() override
    {
        if (File)
            File->Flush();
    }

    void Write(const TCHAR* Text)
    {
        File->Serialize(const_cast<TCHAR*>(Text), appStrlen(Text) * sizeof(TCHAR));
    }
};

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
    GProgramPath = ProgramPath(argv[0]);
    GRelaunchBaseDir = BaseDir;
    GRelaunchUserDir = UserDir;
    GRelaunchHook = Relaunch;

    // port: the game's own folders stay as they were installed. only the user's folders are written.
    {
        std::string Game = FullDir(BaseDir + "..");
        // in the release's layout the installation is the folder GameData is in
        if (Game.size() > 10 && !appStricmp(Game.c_str() + Game.size() - 10, "/GameData/"))
            Game = FullDir(Game + "..");
        appPortProtectFolder(Game.c_str());
        for (const char* Folder : {"Save", "Out", "Cache", "ScreenShots"})
            appPortWritableFolder((UserDir + Folder).c_str());
    }

    // as the pc's GGlobalSettingsPath (core.dll 0x1017f6e0): changed settings are saved beside the saves, and read
    // back over the ini file in System.
    // port: the pc's are ..\Save and ..\Out beside System. the port's are in the user's folder.
    GSystemIniDir = SaveDir.c_str();
    GSaveRoot = SaveDir.c_str();
    GOutDir = (UserDir + "Out/").c_str();

    // pc (exe 0x10903da0): LOG= or ABSLOG= names a log file. port: LOG= in the user's Out folder, not in System.
    static FOutputDeviceLogFile LogFile;
    {
        TCHAR Name[1024] = TEXT("");
        FString Path;
        if (Parse(CmdLine, TEXT("LOG="), Name, ARRAY_COUNT(Name)))
        {
            // a first run has no Out folder yet
            GFileManager->MakeDirectory((UserDir + "Out").c_str(), 1);
            Path = FString((UserDir + "Out/").c_str()) + Name;
        }
        else if (Parse(CmdLine, TEXT("ABSLOG="), Name, ARRAY_COUNT(Name)))
            Path = Name;
        if (Path.Len())
        {
            LogFile.File = GFileManager->CreateFileWriter(*Path, 0, nullptr);
            LogFile.Next = GLog;
            if (LogFile.File)
            {
                GLog = &LogFile;
                GLog->Logf(TEXT("Log file open, %s"), appTimestamp(1, 1));
            }
            else
                GLog->Logf(TEXT("Could not open the log file %s"), *Path);
        }
    }

    // pc (exe 0x10908690): the locale's language, before appInit
    if (const TCHAR* Language = LocaleLanguage(port::SystemLanguage()))
        UObject::SetLanguage(Language);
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
    // pc (exe 0x10908690): a server, or a client given -LAZY, loads objects' data only when it is needed
    GLazyLoad = !GIsClient || ParseParam(appCmdLine(), TEXT("LAZY"));

    // as the pc's WinMain, which set up the video settings before the engine (SetInitialConfiguration, exe 0x109040b0)
    const TCHAR* ClientSection = TEXT("PortDrv.PortClient");
    UBOOL ClientConfigChanged = 0;
    if (GIsClient)
    {
        int DesktopX, DesktopY;
        port::DesktopResolution(DesktopX, DesktopY);
        const FString Section = PortSetInitialConfiguration(nullptr, ClientSection, TEXT("Aiwha"), DesktopX, DesktopY);
        if (Section.Len())
        {
            GLog->Logf(NAME_Init, TEXT("First run: video settings from %s, %ix%i"), *Section, DesktopX, DesktopY);
            ClientConfigChanged = 1;
        }
    }
    // pc (exe 0x10908690): -640x480 and the other sizes are saved as the size for full screen, for client and server
    // alike. port: in the port's client section, [PortDrv.PortClient], in place of [WinDrv.WindowsClient].
    {
        FString X, Y;
        if (CommandLineResolution(X, Y))
        {
            GConfig->SetString(ClientSection, TEXT("FullscreenViewportX"), *X);
            GConfig->SetString(ClientSection, TEXT("FullscreenViewportY"), *Y);
            ClientConfigChanged = 1;
        }
    }
    // port: the client is built into the program, so its class read its settings when it was registered, before
    // this; it reads them again (the pc's windrv.dll was loaded after)
    if (ClientConfigChanged)
        if (UObject* Client = UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("PortClient")))
            static_cast<UClass*>(Client)->GetDefaultObject()->LoadConfig(1);

    // pc: InitEngine (exe 0x10903880). [FirstRun] FirstRun keeps the newest engine version that has run; -FirstRun
    // counts as none. nothing reads it but this.
    const DOUBLE StartTime = appSeconds();
    INT FirstRun = 0;
    GConfig->GetInt(TEXT("FirstRun"), TEXT("FirstRun"), FirstRun);
    if (ParseParam(appCmdLine(), TEXT("FirstRun")))
        FirstRun = 0;
    if (FirstRun < ENGINE_VERSION)
        FirstRun = ENGINE_VERSION;
    GConfig->SetInt(TEXT("FirstRun"), TEXT("FirstRun"), FirstRun);

    UClass* EngineClass = UObject::StaticLoadClass(UGameEngine::StaticClass(), nullptr, TEXT("ini:Engine.Engine.GameEngine"), nullptr, LOAD_NoFail, nullptr);
    GEngine = static_cast<UEngine*>(UObject::StaticConstructObject(EngineClass));
    GLog->Logf(TEXT("Initializing Engine"));
    GEngine->Init();
    GLog->Logf(TEXT("Startup time: %f seconds"), appSeconds() - StartTime);
    // the xbox has no cd key; its responder leaves every response empty
    struct FNullCDKeyResponder : public ICDKeyResponder
    {
        void GetResponse(const ANSICHAR* Challenge, const ANSICHAR* CDKey, ANSICHAR* Response) override {}
    } CDKeyResponder;
    CDKeyResponseInterface::mpCDKeyInterface = &CDKeyResponder;
    GLog->Logf(TEXT("Starting Engine"));

    // pc (exe 0x10908690): -EXEC= runs a console command on the first viewport before the main loop
    {
        FString Command;
        UClient* Client = GEngine->Client;
        if (Parse(appCmdLine(), TEXT("EXEC="), Command) && Client && Client->Viewports.Num() && Client->Viewports[0])
            Client->Viewports[0]->Exec(*Command, *GLog);
    }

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
    // port: dev aid, AIWHA_WATCHDOG (src/Core/Src/PortWatchdog.cpp)
    PortWatchdogStart();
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
        PortWatchdogFrame();
        // port: dev aid, AIWHA_SERVERTEST (src/Port/Common/PortNetTest.cpp)
        if (!GIsClient)
            RunServerTest(GEngine);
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
    // pc (exe 0x10908690): the sound stops before the engine shuts down
    if (GEngine->Audio)
        GEngine->Audio->Stop();
    appPreExit();
    appExit();
    GIsStarted = 0;
    CDKeyResponseInterface::mpCDKeyInterface = NULL;
    if (LogFile.File)
    {
        GLog = LogFile.Next;
        delete LogFile.File;
        LogFile.File = nullptr;
    }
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
        // as ParseParam reads it, whatever its case: the host menu's dedicated server relaunches with -server
        if (!appStricmp(argv[i], "-SERVER"))
            return GameMain(argc, argv);
    }
    return port::RunApp(GameMain, argc, argv);
}
