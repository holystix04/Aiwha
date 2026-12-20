#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>

#include "Core.h"
#include "FConfigCacheIni.h"
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnProfile.h"
#include "PortApp.h"

// the directory as a full path with a slash at its end, since the game changes its working directory to it
static std::string FullBaseDir(std::string Dir)
{
    // windows reads the \" that ends "C:\Game Files\System\" as a quote in the name
    if (!Dir.empty() && Dir.back() == '"')
        Dir.pop_back();
    std::error_code Error;
    const std::filesystem::path Full = std::filesystem::absolute(Dir, Error);
    if (!Error)
        Dir = Full.generic_string();
    if (!Dir.empty() && Dir.back() != '/')
        Dir += '/';
    return Dir;
}

// brings up what has been decompiled so far. grows into the real launcher.
// BASEDIR= names the game's System directory; the game starts there.
static int GameMain(int argc, char** argv)
{
    // BASEDIR= is for the port only and stays off the game's command line
    TCHAR CmdLine[4096] = TEXT("");
    std::string BaseDir;
    for (int i = 1; i < argc; i++)
    {
        if (!strncmp(argv[i], "BASEDIR=", 8))
        {
            BaseDir = FullBaseDir(argv[i] + 8);
            continue;
        }
        strncat(CmdLine, " ", sizeof(CmdLine) - strlen(CmdLine) - 1);
        strncat(CmdLine, argv[i], sizeof(CmdLine) - strlen(CmdLine) - 1);
    }
    // the dash keeps it from being read as the map, which is the first word
    strncat(CmdLine, " -INI=", sizeof(CmdLine) - strlen(CmdLine) - 1);
    strncat(CmdLine, port::IniName(), sizeof(CmdLine) - strlen(CmdLine) - 1);

    GIsStarted = 1;
    GIsScriptable = 1;
    GFileManager = CreatePosixFileManager();
    appSetBaseDir(BaseDir.c_str());
    char PortIni[4096];
    snprintf(PortIni, sizeof(PortIni), "%s%s", BaseDir.c_str(), port::IniName());
    if (GFileManager->FileSize(PortIni) < 0)
    {
        fprintf(stderr, "%s is missing, run tools/make_port_ini.py\n", PortIni);
        return 1;
    }

    // as the pc's GGlobalSettingsPath (core.dll 0x1017f6e0): changed settings are saved beside the saves, and read
    // back over the ini file in System
    GSystemIniDir = TEXT("../Save/");

    appInit(CmdLine, GLog, GError, GWarn, CreateConfigCacheIni, 0);
    // the pc's installer makes this folder
    GFileManager->MakeDirectory(*GSystemIniDir, 1);
    // the game's main (0x00015281) from here. SERVER runs without a client: no viewport, rendering or sound.
    GIsServer = 1;
    GIsClient = !ParseParam(appCmdLine(), TEXT("SERVER"));
    GUseFrontEnd = !ParseParam(appCmdLine(), TEXT("NOUI"));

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
    setvbuf(stdout, nullptr, _IOLBF, 0);
    // a dedicated server has no window, so it needs no event loop
    for (int i = 1; i < argc; i++)
    {
        if (!strcmp(argv[i], "-SERVER"))
            return GameMain(argc, argv);
    }
    return port::RunApp(GameMain, argc, argv);
}
