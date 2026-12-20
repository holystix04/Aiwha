#include <cstdio>
#include <cstring>

#include "Core.h"
#include "FConfigCacheIni.h"
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnProfile.h"
#include "PortApp.h"

// brings up what has been decompiled so far. grows into the real launcher.
// BASEDIR= names the game's System directory, with a trailing slash; the game starts there.
static int GameMain(int argc, char** argv)
{
    // BASEDIR= is for the port only and stays off the game's command line
    TCHAR CmdLine[4096] = TEXT("");
    const TCHAR* BaseDir = nullptr;
    for (int i = 1; i < argc; i++)
    {
        if (!strncmp(argv[i], "BASEDIR=", 8))
        {
            BaseDir = argv[i] + 8;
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
    if (BaseDir)
        appSetBaseDir(BaseDir);
    // found loose, in the vita's package or on the disc image, as every file is
    char PortIni[4096];
    snprintf(PortIni, sizeof(PortIni), "%s%s", BaseDir ? BaseDir : "", port::IniName());
    if (GFileManager->FileSize(PortIni) < 0)
    {
        fprintf(stderr, "%s is missing, run tools/make_port_ini.py\n", PortIni);
        return 1;
    }

    // as 0x00015281: the system ini is saved in the global settings save, found or made before appInit so the saved
    // copy is read too. the folder is named like the mac client's save containers, the hex of the save name.
    GGlobalSettingsSaveName = TEXT("GLOBAL SETTINGS");
    FString SettingsFolder;
    for (const TCHAR* C = *GGlobalSettingsSaveName; *C; C++)
        SettingsFolder += FString::Printf(TEXT("%02x"), static_cast<BYTE>(*C));
    GSystemIniDir = FString(TEXT("U:\\UDATA")) * *SettingsFolder;
    GFileManager->MakeDirectory(*GSystemIniDir, 1);

    appInit(CmdLine, GLog, GError, GWarn, CreateConfigCacheIni, 0);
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
    // port: DELTASQUAD_FRAME_MS holds each frame to at least that long, to run at a slow console's frame times
    const char* FrameMsText = getenv("DELTASQUAD_FRAME_MS");
    const DOUBLE MinFrame = FrameMsText ? atof(FrameMsText) / 1000.0 : 0.0;
    while (GIsRunning && !GIsRequestingExit)
    {
        if (MinFrame > 0.0 && appSeconds() - OldTime < MinFrame)
            appSleep(static_cast<FLOAT>(MinFrame - (appSeconds() - OldTime)));
        const DOUBLE NewTime = appSeconds();
        GEngine->Tick(FixedStep > 0.f ? FixedStep : static_cast<FLOAT>(NewTime - OldTime));
        OldTime = NewTime;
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
