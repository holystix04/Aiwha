// the port viewport manager: one window, split between up to four views as the xbox splits its screen.
#include "EngineClasses.h"
#include "UnRender.h"
#include "UnAudio.h"
#include "UnEngineGlobals.h"
#include "FConfigCacheIni.h"
#include "PortApp.h"
#include "PortGfx.h"
#include "PortSave.h"
#include "PortVideo.h"
#include "UnMovie.h"
#include "GameSpyMgr.h"
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

FMovie* NewPortMovie(const FString& Filename, UBOOL bUseSound);

// the game's text is Latin-1 and the host's clipboard UTF-8. characters past Latin-1 paste as '?'.
static void CopyToHostClipboard(const TCHAR* Str)
{
    std::string Utf8;
    for (; *Str; Str++)
    {
        const unsigned char C = static_cast<unsigned char>(*Str);
        if (C < 0x80)
        {
            Utf8 += static_cast<char>(C);
        }
        else
        {
            Utf8 += static_cast<char>(0xc0 | C >> 6);
            Utf8 += static_cast<char>(0x80 | (C & 0x3f));
        }
    }
    port::SetClipboardText(Utf8.c_str());
}

// pc (core 0x1016b7d0, 0x10170920): the windows message box and ShellExecute, through the host
// port: a run that may not show a box answers OK or Yes and says so; one that may not open a browser opens nothing
static UBOOL AskHost(INT Type, const TCHAR* Text)
{
    const char* Why = nullptr;
    if (!port::DialogsAllowed(&Why))
    {
        GLog->Logf(NAME_Warning, TEXT("Message not shown (%s), answered OK: %s"), Why, Text);
        return 1;
    }
    return port::ShowMessage(Type, Text);
}

static UBOOL OpenOnHost(const TCHAR* URL, const TCHAR* Parms)
{
    const char* Why = nullptr;
    if (!port::DialogsAllowed(&Why))
    {
        GLog->Logf(NAME_Log, TEXT("URL not opened (%s): %s"), Why, URL);
        return 0;
    }
    return port::OpenURL(URL);
}

static FString PasteFromHostClipboard()
{
    const std::string Utf8 = port::ClipboardText();
    std::string Latin;
    for (size_t i = 0; i < Utf8.size();)
    {
        const unsigned char Lead = static_cast<unsigned char>(Utf8[i]);
        unsigned Code = Lead;
        size_t Len = 1;
        if (Lead >= 0xf0)
            Code = Lead & 0x07, Len = 4;
        else if (Lead >= 0xe0)
            Code = Lead & 0x0f, Len = 3;
        else if (Lead >= 0xc0)
            Code = Lead & 0x1f, Len = 2;
        else if (Lead >= 0x80)
            Code = '?';
        for (size_t k = 1; k < Len; k++)
        {
            const unsigned char Next = i + k < Utf8.size() ? static_cast<unsigned char>(Utf8[i + k]) : 0;
            if ((Next & 0xc0) != 0x80)
            {
                // a broken sequence stands for one unknown character
                Code = '?';
                Len = k;
                break;
            }
            Code = Code << 6 | (Next & 0x3f);
        }
        Latin += Code < 0x100 ? static_cast<char>(Code) : '?';
        i += Len;
    }
    return FString(Latin.c_str());
}
void PortDrawFullscreen(UViewport* Viewport, const BYTE* Pixels, INT Width, INT Height);

class UPortClient : public UClient
{
    DECLARE_CLASS(UPortClient, UClient, 0xc, UObject)
public:
    // each pad's buttons and sticks for GetPadState, read by Tick
    struct FPad
    {
        BYTE Buttons[16];
        FVector LeftStick;
        FVector RightStick;
    };
    FPad Pads[4];
    // -1 for the split layout, else the one view shown over the whole window
    INT FullscreenViewport = -1;
    UBOOL bDrawingFullscreenMenu = 0;
    FMovie* FullscreenMovie = nullptr;
    std::vector<BYTE> MoviePixels;
    // the windows client's MouseXMultiplier and MouseYMultiplier; 0 counts as 1
    FLOAT MouseXMultiplier = 1.f;
    FLOAT MouseYMultiplier = 1.f;
    // the windows client's StartupFullscreen (windrv.dll, 0xfc of its client): the window opens full screen
    UBOOL StartupFullscreen = 0;
    // the windows client's UseJoystick (0xf8 of its client, off in the game's ini): the first controller is read
    UBOOL UseJoystick = 0;
    // port: XboxController, off unless the user turns it on: the first controller is read as the xbox read its pads
    UBOOL XboxController = 0;
    // whether the game has the frame full screen (the windows viewport's BLIT_Fullscreen), and the size the frame is
    // drawn at. port: the frame keeps this size and the window shows it scaled to fit, in a window or full screen.
    UBOOL bFullscreen = 0;
    INT ImageX = 640;
    INT ImageY = 480;
    // port: the graphics menu's sizes get the host's own once the menu's class is loaded, and again when the mode or
    // the client's sizes change: the pc's own list, and what they were made for (full screen, then the four sizes)
    TArray<FString> PCMenuResolutions;
    UBOOL bPCMenuResolutionsRead = 0;
    INT MenuResolutionsFor[5] = {-1, 0, 0, 0, 0};

    // the windows client's GameSpy manager (windrv.dll, 0x13c of its client), for the server browsers' GAMESPY
    // commands
    GameSpyMgr* GameSpy = nullptr;

    UPortClient() { memset(static_cast<void*>(Pads), 0, sizeof(Pads)); }
    void Destroy() override
    {
        StopMovie();
        // as the windows client's Destroy (0x11102990)
        delete GameSpy;
        GameSpy = nullptr;
        UClient::Destroy();
    }

    void Init(UEngine* InEngine) override
    {
        Engine = InEngine;
        GClipboardCopyHook = CopyToHostClipboard;
        GClipboardPasteHook = PasteFromHostClipboard;
        GMessageBoxHook = AskHost;
        GLaunchURLHook = OpenOnHost;

        const TCHAR* Section = TEXT("PortDrv.PortClient");
        if (!GConfig->GetFloat(Section, TEXT("MouseXMultiplier"), MouseXMultiplier) || MouseXMultiplier == 0.f)
            MouseXMultiplier = 1.f;
        if (!GConfig->GetFloat(Section, TEXT("MouseYMultiplier"), MouseYMultiplier) || MouseYMultiplier == 0.f)
            MouseYMultiplier = 1.f;
        GConfig->GetBool(Section, TEXT("StartupFullscreen"), StartupFullscreen);
        GConfig->GetBool(Section, TEXT("UseJoystick"), UseJoystick);
        GConfig->GetBool(Section, TEXT("XboxController"), XboxController);
        // the windows client's Init (0x11101ce0) makes its GameSpy manager here
        GameSpy = new GameSpyMgr(InEngine, 0);
        // as the windows client's Init (0x11101ce0): -defaultres puts both sizes at 640x480
        if (ParseParam(appCmdLine(), TEXT("defaultres")))
        {
            WindowedViewportX = FullscreenViewportX = 640;
            WindowedViewportY = FullscreenViewportY = 480;
        }
    }
    void ShowViewportWindows(DWORD ShowFlags, INT DoShow) override {}
    void EnableViewportWindows(DWORD ShowFlags, INT DoEnable) override {}
    void Tick() override;
    UViewport* NewViewport(const FName Name) override;
    void MakeCurrent(UViewport* NewViewport) override {}
    UViewport* GetLastCurrent() override { return Viewports[0]; }
    // the original's player interface is not used: fullscreen movies are the same player the textures use
    BaseMovie* CreateMoviePlayer() override { return nullptr; }
    UBOOL StartMovie(FString Filename, UBOOL bLoop) override;
    void StopMovie() override;
    UBOOL IsMoviePlaying() override { return FullscreenMovie && FullscreenMovie->IsPlaying(); }
    UBOOL UpdateMovie() override;
    UBOOL CreateSaveContainer(FString Name, FString& Container) override;
    UBOOL GetSaveContainer(FString Name, FString& Container) override;
    UBOOL GetSavesAndContainers(FString Path, TArray<FString>& Saves, TArray<FString>& Containers) override;
    UBOOL DeleteSaveAndContainer(FString Name) override;
    // the pc's client (windrv.dll) keeps UClient's own VerifySave and VerifyFile (always 1), disc space figures
    // (all 0) and save pad size (0, engine.dll 0x103561d0 to 0x10356240): a pc save is never padded to a fixed
    // size and nothing is refused for lack of space
    UBOOL CheckPad(BYTE Pad) override { return 1; }
    // the pc's view keeps the keyboard and mouse, so there is no pad to let go of
    void DisassociateViewportPads() override {}
    void GetPadState(BYTE Pad, TArray<BYTE>& Buttons, FVector& LeftStick, FVector& RightStick) override;
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;

    void OpenNewViewport(const FURL& URL);
    void LayoutSplitScreen(UBOOL bSideBySide);
    void UpdateViewports();
    void AddMenuResolutions();
};

class UPortViewport : public UViewport
{
    DECLARE_CLASS(UPortViewport, UViewport, 0x8, UPortClient)
public:
    BYTE bIgnoreInput = 0;
    // the windows viewport's state: whether the game wants the mouse captured (0x1e0), the host mouse
    // buttons last sent, the focus changes seen, and whether the window was full screen at the last tick
    UBOOL bMouseCaptured = 0;
    INT PCMouseButtons = 0;
    INT FocusChanges = 0;
    INT bWasFullscreen = -1;
    // wheel notches the message pump read, for UpdateInput to send, and whether the host holds the pointer
    INT PendingWheel = 0;
    UBOOL bHostCaptured = 0;
    // where the host pointer was at the last pump, so only a move of it counts
    float HostMouseX = -1.f, HostMouseY = -1.f;

    // the host's full screen state at the last pump, to see the host leave full screen on its own
    INT bHostWasFullscreen = -1;
    // the key the joystick's hat holds down, 0xd4 to 0xd7 (the windows viewport's 0x1e8), or 0
    INT JoyPovKey = 0;
    // port: for XboxController, the pad's buttons as last sent, and whether each stick sent a nonzero value last frame
    BYTE XboxButtons[16] = {};
    UBOOL bLeftStickSent = 0;
    UBOOL bRightStickSent = 0;

    UPortViewport() {}
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;
    void EndFullscreen();
    void ToggleFullscreen();
    // the windows viewport's TryRenderDevice (0x11107b70) for the device already made: -1 takes the client's size for
    // the mode
    void SetSizeAndMode(INT NewX, INT NewY, UBOOL NewFullscreen, INT ColorBytes, UBOOL bSaveSize);
    void Destroy() override;
    bool CheckPad() override { return true; }
    UBOOL IsFullscreen() override;
    void ResizeViewport(DWORD BlitFlags, INT NewX, INT NewY, INT NewFullscreen) override;
    void OpenWindow(DWORD ParentWindow, UBOOL Temporary, INT NewX, INT NewY, INT OpenX, INT OpenY) override;
    void UpdateInput(UBOOL Reset, FLOAT DeltaSeconds) override;
    void SetMouseCapture(UBOOL Capture, UBOOL Clip, UBOOL FocusOnly) override;
    void IgnoreInput(bool Ignore) override { bIgnoreInput = Ignore; }
    bool IgnoringInput() override { return bIgnoreInput != 0; }
    const TCHAR* GetLocalizedKeyName(BYTE Key) override;

    void PumpPCMessages();
    void UpdatePCInput(UBOOL Reset, FLOAT DeltaSeconds);
    void UpdatePCJoystick(FLOAT DeltaSeconds);
    void UpdateXboxController(FLOAT DeltaSeconds);
};

static void CopyHostName(TCHAR* Result, const char* HostName)
{
    INT i = 0;
    for (; HostName[i] && i < 1023; i++)
        Result[i] = static_cast<TCHAR>(HostName[i]);
    Result[i] = 0;
}

// as the pc's windows viewport (0x11106f40): the keyboard layout's name for the key, else the engine's localized key
// name
const TCHAR* UPortViewport::GetLocalizedKeyName(BYTE Key)
{
    TCHAR* Result = appStaticString1024();
    appStrncpy(Result, TEXT(""), 1024);
    // port: the host's key names stand in for windows' GetKeyNameText, which gave the arrows and the keys above them
    // their keypad names ("Num 4")
    if (const char* HostName = port::KeyName(Key))
    {
        CopyHostName(Result, HostName);
        return Result;
    }
    UGameEngine* GameEngine = Cast<UGameEngine>(GEngine);
    if (GameEngine && Key < ARRAY_COUNT(GameEngine->LocalizedKeyNames))
        appStrncpy(Result, *GameEngine->LocalizedKeyNames[Key], 1024);
    return Result;
}

IMPLEMENT_CLASS(UPortClient, PortDrv)
IMPLEMENT_CLASS(UPortViewport, PortDrv)

// follows the pc's UWindowsClient::StartMovie (windrv 0x111021a0): an .xmv name is the .avi, and a movie not there is
// tried as .mpg for an .avi and as .avi for an .mpg
UBOOL UPortClient::StartMovie(FString Filename, UBOOL bLoop)
{
    StopMovie();
    FString Path = FString(appBaseDir()) + TEXT("../Movies/") + Filename;
    if (Path.Right(4).Caps() == TEXT(".XMV"))
        Path = Path.Left(Path.Len() - 4) + TEXT(".avi");
    if (GFileManager->FileSize(*Path) < 1)
    {
        if (Path.Right(4).Caps() == TEXT(".AVI"))
            Path = Path.Left(Path.Len() - 4) + TEXT(".mpg");
        else if (Path.Right(4).Caps() == TEXT(".MPG"))
            Path = Path.Left(Path.Len() - 4) + TEXT(".avi");
    }
    if (GFileManager->FileSize(*Path) < 1)
    {
        GLog->Logf(NAME_Warning, TEXT("Couldn't open movie file: %s"), *Path);
        return 0;
    }
    FullscreenMovie = NewPortMovie(Path, 1);
    return FullscreenMovie->Play(bLoop);
}

void UPortClient::StopMovie()
{
    if (!FullscreenMovie)
        return;
    FullscreenMovie->StopNow();
    delete FullscreenMovie;
    FullscreenMovie = nullptr;
}

// false once the movie is over; the engine presents the frame after a true
UBOOL UPortClient::UpdateMovie()
{
    if (!FullscreenMovie || !Viewports.Num())
        return 0;
    const INT Width = FullscreenMovie->GetWidth(), Height = FullscreenMovie->GetHeight();
    MoviePixels.resize(Width * Height * 4);
    FullscreenMovie->RenderToRGBAArray(MoviePixels.data());
    if (!FullscreenMovie->IsPlaying())
        return 0;
    UViewport* Viewport = Viewports[0];
    const DOUBLE DrawStart = appSeconds();
    if (!Viewport->Lock())
        return 0;
    PortDrawFullscreen(Viewport, MoviePixels.data(), Width, Height);
    Viewport->Unlock();
    // port: the upload and draw share of a slow movie, every two seconds
    static DOUBLE DrawTime = 0.0, Since = 0.0;
    static INT Draws = 0;
    DrawTime += appSeconds() - DrawStart;
    Draws++;
    if (Since == 0.0)
        Since = DrawStart;
    if (DrawStart - Since >= 2.0)
    {
        GLog->Logf(TEXT("PortMovie: fullscreen upload and draw %.1f ms/frame"), DrawTime * 1000.0 / Draws);
        DrawTime = 0.0;
        Draws = 0;
        Since = DrawStart;
    }
    return 1;
}

void RunAutoTest(UEngine* Engine, UViewport* Viewport);
void RunAiTrace(UViewport* Viewport);

// dev aid: the keys AIWHA_AUTOPILOT holds down (PortAutopilot.cpp). They reach the game as key events, as typing would,
// and the check below that lets go of keys the keyboard no longer holds leaves them alone.
static bool GAutopilotKeys[256];

void PortAutopilotKey(UEngine* Engine, UViewport* Viewport, INT Key, UBOOL bDown)
{
    if (Key < 0 || Key >= 256)
        return;
    GAutopilotKeys[Key] = bDown != 0;
    Engine->InputEvent(Viewport, Key, bDown ? 1 : 5, 0.f);
}
void PortSaveStateCommand(UEngine* Engine, const char* Command);

// dev aid: AIWHA_EXEC_SEQ="SAVEGAME a@20,OPEN ?load=a@40" runs console commands at times in seconds.
// "PLAYER <command>" runs one as the player types it, so the player's own exec functions (QuickSave, cheats) are found.
// "SHOT" dumps the next frame into AIWHA_DUMP_DIR. "MOVE x y" puts the pointer at x,y of the view, and "TYPE text"
// types text. "CLICK x y" puts the pointer there too, and presses the left button 0.15 s later, once a menu has focused
// what is under it, and lets it go 0.15 s after that. "KEY k" presses a key, named by its letter or digit or by its
// virtual key code, and lets it go 0.15 s later. both keep to this sequence's clock, where AIWHA_MOUSE_SEQ and
// AIWHA_KEY_SEQ count from the program's start. "SOUNDAT metres sound" plays a sound that far in front of
// the listener, to measure a recording by. "MENU <package.class>" opens that menu, as the game's ClientOpenMenu does.
extern bool GMetalDumpRequest;
static void RunExecSequence(UEngine* Engine)
{
    static double PressAt = 0.0;
    static int PressStep = 0;
    static INT PressKey = 0;
    UViewport* Viewport = Engine->Client && Engine->Client->Viewports.Num() ? Engine->Client->Viewports[0] : nullptr;
    if (PressStep && Viewport && appSeconds() >= PressAt)
    {
        Engine->InputEvent(Viewport, PressKey, PressStep == 1 ? 1 : 5, 0.f);
        PressStep = PressStep == 1 ? 2 : 0;
        PressAt = appSeconds() + 0.15;
    }
    static const std::vector<std::pair<double, std::string>> Items = [] {
        std::vector<std::pair<double, std::string>> Out;
        const char* Text = getenv("AIWHA_EXEC_SEQ");
        std::string Rest = Text ? Text : "";
        while (!Rest.empty())
        {
            const size_t Comma = Rest.find(',');
            const std::string Item = Rest.substr(0, Comma);
            Rest = Comma == std::string::npos ? "" : Rest.substr(Comma + 1);
            const size_t At = Item.rfind('@');
            if (At != std::string::npos)
                Out.emplace_back(atof(Item.c_str() + At + 1), Item.substr(0, At));
        }
        return Out;
    }();
    static const double Start = appSeconds();
    static size_t Next = 0;
    // this runs inside the client's tick, which the engine's tick calls in the middle of joining a server: a command
    // that replaces the pending level there (DISCONNECT, OPEN) frees it under the engine. so wait until it is done.
    if (UGameEngine* Game = Cast<UGameEngine>(Engine))
        if (Game->GPendingLevel)
            return;
    while (Next < Items.size() && appSeconds() - Start >= Items[Next].first)
    {
        GLog->Logf(TEXT("ExecSeq: %s"), Items[Next].second.c_str());
        // "EVENT <tag>" triggers the event from the first player, as a scripted trigger would
        if (Items[Next].second.compare(0, 6, "EVENT ") == 0 && Engine->Client && Engine->Client->Viewports.Num() && Engine->Client->Viewports[0]->Actor)
        {
            APlayerController* PC = Engine->Client->Viewports[0]->Actor;
            PC->eventTriggerEvent(FName(Items[Next].second.c_str() + 6), PC, PC->Pawn);
        }
        else if (Items[Next].second.compare(0, 6, "STATE ") == 0 || Items[Next].second.compare(0, 12, "SQUADHEALTH ") == 0 || Items[Next].second == "CHEATS")
            PortSaveStateCommand(Engine, Items[Next].second.c_str());
        else if (Items[Next].second.compare(0, 5, "GOTO ") == 0 && Viewport && Viewport->Actor && Viewport->Actor->Pawn)
        {
            // "GOTO <actor>" puts the player where that actor stands, or as near above it as the player fits, as a
            // test that starts at a pickup or a door wants; the player walks the last step itself. "GOTO x y z [yaw]"
            // puts it at a place, facing that way
            APawn* Pawn = Viewport->Actor->Pawn;
            ULevel* Level = Viewport->Actor->XLevel;
            const FString Name(Items[Next].second.c_str() + 5);
            FVector Place(0, 0, 0);
            INT Yaw = -1;
            const bool bPlace = sscanf(Items[Next].second.c_str() + 5, "%f %f %f %d", &Place.X, &Place.Y, &Place.Z, &Yaw) >= 3;
            AActor* Target = nullptr;
            for (INT i = 0; i < Level->Actors.Num() && !Target && !bPlace; i++)
                if (Level->Actors[i] && !appStricmp(Level->Actors[i]->GetName(), *Name))
                    Target = Level->Actors[i];
            bool bPlaced = false;
            if (Target)
                Place = Target->Location + FVector(0, 0, Pawn->CollisionHeight);
            for (INT Up = 0; (Target || bPlace) && Up < 8 && !bPlaced; Up++)
                bPlaced = Level->FarMoveActor(Pawn, Place + FVector(0, 0, Up * 32.f)) != 0;
            if (bPlaced && Yaw >= 0)
                Viewport->Actor->SetRotation(FRotator(0, Yaw, 0));
            GLog->Logf(TEXT("ExecSeq: GOTO %s %s, player at %.0f,%.0f,%.0f"), *Name, !Target && !bPlace ? TEXT("found no such actor") : bPlaced ? TEXT("done") : TEXT("found no room"),
                Pawn->Location.X, Pawn->Location.Y, Pawn->Location.Z);
        }
        else if (Items[Next].second == "SHOT")
            GMetalDumpRequest = true;
        else if (Items[Next].second.compare(0, 5, "MENU ") == 0 && Viewport && Viewport->Actor)
        {
            struct { FString Menu; UBOOL bDisconnect; FString Msg1; FString Msg2; } Parms;
            Parms.Menu = FString(Items[Next].second.c_str() + 5);
            Parms.bDisconnect = 0;
            static FName NAME_ClientOpenMenu(TEXT("ClientOpenMenu"), FNAME_Intrinsic);
            Viewport->Actor->ProcessEvent(Viewport->Actor->FindFunctionChecked(NAME_ClientOpenMenu), &Parms);
        }
        else if (Items[Next].second.compare(0, 5, "MOVE ") == 0 && Viewport)
        {
            // "MOVE x y" puts the pointer at x,y of the view without pressing anything, for hovering
            FLOAT X = 0.f, Y = 0.f;
            sscanf(Items[Next].second.c_str() + 5, "%f %f", &X, &Y);
            Engine->MousePosition(Viewport, 0, X, Y);
        }
        else if (Items[Next].second.compare(0, 8, "SOUNDAT ") == 0 && Viewport && Engine->Audio)
        {
            FLOAT Metres = 0.f;
            char Name[256] = "";
            sscanf(Items[Next].second.c_str() + 8, "%f %255s", &Metres, Name);
            USound* Sound = Cast<USound>(UObject::StaticLoadObject(USound::StaticClass(), nullptr, Name, nullptr, 0, nullptr));
            if (Sound)
            {
                const UAudioParams* Params = Sound->GetParams();
                const FVector Place = Engine->Audio->GetListener(0)->Location + Viewport->Actor->Rotation.Vector() * (Metres * 100.f);
                const INT Id = Engine->Audio->PlayUSound(nullptr, Sound, Place, 0, -1.f, 0, 1.f);
                ULevel* Level = Viewport->Actor->XLevel;
                GLog->Logf(TEXT("SoundAt: %f metres, %s"), Metres,
                    Level->IsAudibleAt(Place, Engine->Audio->GetListener(0)->Location, nullptr) ? TEXT("in the open") : TEXT("through other zones"));
                GLog->Logf(TEXT("SoundAt: %s id %d radius %f volume %f to %f pitch %f to %f, no place %d no falloff %d no occlusion %d"), Sound->GetPathName(), Id,
                    Params->Radius, Params->MinVolume, Params->MaxVolume, Params->MinPitch, Params->MaxPitch, (INT)Params->NonPositional,
                    (INT)Params->bDisable3DFalloff, (INT)Params->bDisable3DOcclusion);
            }
        }
        else if (Items[Next].second.compare(0, 5, "TYPE ") == 0 && Viewport)
        {
            // "TYPE text" types the text's characters, as the host's text input does: the text is utf-8, and each
            // character reaches the game as one byte of windows-1252, or not at all when that code page lacks it
            port::ScriptText(Items[Next].second.c_str() + 5);
        }
        else if (Items[Next].second.compare(0, 6, "CLICK ") == 0 && Viewport)
        {
            FLOAT X = 0.f, Y = 0.f;
            sscanf(Items[Next].second.c_str() + 6, "%f %f", &X, &Y);
            Engine->MousePosition(Viewport, 0, X, Y);
            PressKey = 0x01;
            PressStep = 1;
            PressAt = appSeconds() + 0.15;
        }
        else if ((Items[Next].second.compare(0, 5, "HOLD ") == 0 || Items[Next].second.compare(0, 8, "RELEASE ") == 0) && Viewport)
        {
            // "HOLD k" holds a key or a mouse button (0x01, 0x02, 0x04) down at the host, as a hand would, until
            // "RELEASE k"; the sweep of keys the keyboard no longer holds leaves it alone, where KEY's press is let go
            const bool bDown = Items[Next].second[0] == 'H';
            const std::string Name = Items[Next].second.substr(bDown ? 5 : 8);
            port::ScriptKey(Name.size() == 1 ? toupper(static_cast<unsigned char>(Name[0])) : static_cast<INT>(strtol(Name.c_str(), nullptr, 0)), bDown);
        }
        else if (Items[Next].second.compare(0, 5, "LOOK ") == 0)
        {
            // "LOOK dx dy" moves the mouse by that many raw counts, once, as the host's relative motion
            FLOAT X = 0.f, Y = 0.f;
            sscanf(Items[Next].second.c_str() + 5, "%f %f", &X, &Y);
            port::ScriptMotion(X, Y);
        }
        else if (Items[Next].second.compare(0, 4, "KEY ") == 0 && Viewport)
        {
            const std::string Name = Items[Next].second.substr(4);
            PressKey = Name.size() == 1 ? toupper(static_cast<unsigned char>(Name[0])) : static_cast<INT>(strtol(Name.c_str(), nullptr, 0));
            PressStep = 2;
            PressAt = appSeconds() + 0.15;
            Engine->InputEvent(Viewport, PressKey, 1, 0.f);
        }
        else if (Items[Next].second.compare(0, 7, "PLAYER ") == 0 && Engine->Client && Engine->Client->Viewports.Num())
        {
            if (!Engine->Client->Viewports[0]->Exec(Items[Next].second.c_str() + 7, *GLog))
                GLog->Logf(NAME_Warning, TEXT("ExecSeq: no one answered \"%s\""), Items[Next].second.c_str());
        }
        // the engine alone answers few commands: SETRES, AA and the player's own go to the viewport, with PLAYER
        else if (!Engine->Exec(Items[Next].second.c_str(), *GLog))
            GLog->Logf(NAME_Warning, TEXT("ExecSeq: the engine did not answer \"%s\"; the viewport's and the player's commands need PLAYER before them"),
                Items[Next].second.c_str());
        Next++;
    }
}

// 0x002350fc, eventHandleInputBack
static void MenuHandleInputBack(AMenu* Menu)
{
    Menu->ProcessEvent(Menu->FindFunctionChecked(NAME_HandleInputBack), nullptr);
}

// 0x00234f29, eventRemoveInteraction
static void RemoveInteraction(UInteractionMaster* Master, UConsole* Console)
{
    static FName NAME_RemoveInteraction(TEXT("RemoveInteraction"), FNAME_Intrinsic);
    struct { UConsole* Interaction; } Parms{Console};
    Master->ProcessEvent(Master->FindFunctionChecked(NAME_RemoveInteraction), &Parms);
}

// 0x00234ff8. name invented. detail settings for one player.
static void SetFullScreenDetail(UViewport* Viewport)
{
    GLog->Logf(TEXT("SetFullScreenDetail!"));
    UClient* Client = static_cast<UClient*>(Viewport->GetOuter());
    Client->DropLODBy = 1;
    Client->NoDynamicLights = 0;
    Client->Coronas = 1;
    Client->Decals = 1;
    Viewport->RenDev->DetailTextures = 1;
    Client->DecoLayers = 1;
}

// 0x0023502e. name invented. detail settings for split screen.
static void SetSplitScreenDetail(UViewport* Viewport)
{
    GLog->Logf(TEXT("SetSplitScreenDetail!"));
    UClient* Client = static_cast<UClient*>(Viewport->GetOuter());
    Client->DropLODBy = 1;
    Client->Coronas = 0;
    Client->NoDynamicLights = 1;
    Client->Decals = 0;
    Viewport->RenDev->DetailTextures = 0;
    Client->DecoLayers = 0;
}

// screen area and text inset of one split view
static void SetSplitView(UViewport* Viewport, BYTE Region, INT SizeX, INT SizeY, INT OriginX, INT OriginY, FLOAT InsetX, FLOAT InsetY)
{
    Viewport->UnknownDC = Region;
    Viewport->SizeX = SizeX;
    Viewport->SizeY = SizeY;
    Viewport->Unknown88 = OriginX;
    Viewport->Unknown8C = OriginY;
    Viewport->UnknownD0 = SizeX * InsetX;
    Viewport->UnknownD4 = SizeY * InsetY;
}

// as the xbox's 0x00235181
void UPortClient::LayoutSplitScreen(UBOOL bSideBySide)
{
    const FLOAT Near = 0.075f;
    const FLOAT Far = -0.075f;
    const FLOAT Side = 0.05f;
    const FLOAT OtherSide = -0.05f;

    INT Active[4] = { 0, 1, 2, 3 };
    INT ActiveCount = 0;
    INT MenuIndex = -1;
    for (INT i = 0; i < Viewports.Num(); i++)
    {
        Viewports[i]->UnknownDC = 0;
        UConsole* Console = Cast<UConsole>(Viewports[i]->Console);
        if (Console && Console->CurMenu && Console->CurMenu->bFullscreenOnly)
            MenuIndex = i;
    }
    for (INT i = 0; i < Viewports.Num() && ActiveCount < 4; i++)
    {
        if (Viewports[i]->UnknownD8 == 0)
            Active[ActiveCount++] = i;
    }
    if (MenuIndex >= 0)
    {
        // faithful: indexes the active list by viewport number, not by its position in that list
        Active[0] = Active[Min(MenuIndex, 3)];
        ActiveCount = 1;
    }

    // port: the frame's size, which is the windowed size in a window and the full screen size full screen
    const INT W = ImageX;
    const INT H = ImageY;
    UViewport* A = ActiveCount > 0 ? Viewports[Active[0]] : nullptr;
    UViewport* B = ActiveCount > 1 ? Viewports[Active[1]] : nullptr;
    UViewport* C = ActiveCount > 2 ? Viewports[Active[2]] : nullptr;
    UViewport* D = ActiveCount > 3 ? Viewports[Active[3]] : nullptr;

    if (ActiveCount == 1)
    {
        SetSplitView(A, 1, W, H, 0, 0, 0.f, 0.f);
    }
    else if (ActiveCount == 2)
    {
        if (!bSideBySide)
        {
            SetSplitView(A, 2, W, H / 2, 0, 0, 0.f, Near);
            SetSplitView(B, 5, W, H / 2, 0, H / 2, 0.f, Far);
        }
        else
        {
            SetSplitView(A, 8, W / 2, H, 0, 0, 0.f, Near);
            SetSplitView(B, 9, W / 2, H, W / 2, 0, 0.f, Far);
        }
    }
    else if (ActiveCount == 3)
    {
        if (!bSideBySide)
        {
            SetSplitView(A, 2, W, H / 2, 0, 0, 0.f, Near);
            SetSplitView(B, 6, W / 2, H / 2, 0, H / 2, Side, Far);
            SetSplitView(C, 7, W / 2, H / 2, W / 2, H / 2, OtherSide, Far);
        }
        else
        {
            SetSplitView(A, 8, W / 2, H, 0, 0, 0.f, Near);
            SetSplitView(B, 7, W / 2, H / 2, W / 2, H / 2, Side, Far);
            SetSplitView(C, 4, W / 2, H / 2, W / 2, 0, OtherSide, Far);
        }
    }
    else if (ActiveCount == 4)
    {
        SetSplitView(A, 3, W / 2, H / 2, 0, 0, Side, Near);
        SetSplitView(D, 4, W / 2, H / 2, W / 2, 0, OtherSide, Near);
        SetSplitView(B, 6, W / 2, H / 2, 0, H / 2, Side, Far);
        SetSplitView(C, 7, W / 2, H / 2, W / 2, H / 2, OtherSide, Far);
    }
}

// as the xbox's 0x00235ae1
void UPortClient::UpdateViewports()
{
    if (GIsRunning && Viewports[0]->Actor)
    {
        const INT Count = Viewports.Num();
        if (Count == 1 && Coronas != 1)
            SetFullScreenDetail(Viewports[0]);
        else if (Count > 1 && Coronas != 0)
            SetSplitScreenDetail(Viewports[0]);
    }
    if (FullscreenViewport == -1)
    {
        LayoutSplitScreen((FLOAT)ImageX > 640.f);
        return;
    }
    for (INT i = 0; i < Viewports.Num(); i++)
    {
        UViewport* Viewport = Viewports[i];
        if (i == FullscreenViewport)
        {
            Viewport->SizeX = ImageX;
            Viewport->SizeY = ImageY;
            Viewport->UnknownDC = 1;
        }
        else
        {
            Viewport->SizeX = 0;
            Viewport->SizeY = 0;
            Viewport->UnknownDC = 0;
        }
        Viewport->Unknown88 = 0;
        Viewport->Unknown8C = 0;
        Viewport->UnknownD0 = 0.f;
        Viewport->UnknownD4 = 0.f;
    }
}

// as the xbox's 0x002366fe
void UPortClient::OpenNewViewport(const FURL& URL)
{
    UGameEngine* GameEngine = Cast<UGameEngine>(Engine);
    if (GameEngine->GLevel->GetLevelInfo()->NetMode == 3 /* NM_Client */)
    {
        GLog->Logf(TEXT("UXboxClient::OpenNewViewport with NM_Client!"));
        UViewport* Client2 = NewViewport(NAME_None);
        Client2->RenDev = Viewports[0]->RenDev;
        return;
    }
    UViewport* Viewport = NewViewport(NAME_None);
    Viewport->RenDev = Viewports[0]->RenDev;
    FString Error;
    if (!GameEngine->GLevel->SpawnPlayActor(Viewport, 2, URL, Error))
        GError->Logf(TEXT("%s"), *Error);
    Viewport->Input->Init(Viewport);
    Viewport->OpenWindow(1, 0, -1, -1, -1, -1);
    UInteraction* Console = InteractionMaster->eventAddInteraction(TEXT("ini:Engine.Engine.Console"), Viewport);
    if (Console)
    {
        Viewport->Console = Cast<UConsole>(Console);
        Console->ViewportOwner = Viewport;
    }
}

// port: the graphics menu's sizes (CTGraphicsOptionsPCMenu's Options[2] in its defaults) get the host's, so the menu
// shows the size the game runs at and can set it. the pc's list is fixed and stops at 1600x1200. the menu reads the
// list when it opens and sets the window's and full screen sizes from it alike, so it is made for the mode the game is
// in: in a window the desktop's size, the wide sizes that fit it and the client's two; full screen the desktop's size,
// the smaller sizes of its shape and the client's full screen size. the pc's own sizes stay in both.
void UPortClient::AddMenuResolutions()
{
    MenuResolutionsFor[0] = bFullscreen ? 1 : 0;
    MenuResolutionsFor[1] = WindowedViewportX;
    MenuResolutionsFor[2] = WindowedViewportY;
    MenuResolutionsFor[3] = FullscreenViewportX;
    MenuResolutionsFor[4] = FullscreenViewportY;
    UClass* MenuClass = UObject::StaticLoadClass(AActor::StaticClass(), nullptr, TEXT("XInterfaceCTMenus.CTGraphicsOptionsPCMenu"), nullptr,
        LOAD_Quiet, nullptr);
    if (!MenuClass)
        return;
    UStructProperty* Options = FindField<UStructProperty>(MenuClass, TEXT("Options"));
    UArrayProperty* ItemsProperty = Options ? FindField<UArrayProperty>(Options->Struct, TEXT("Items")) : nullptr;
    if (!ItemsProperty || Options->ArrayDim < 3)
        return;
    BYTE* Defaults = reinterpret_cast<BYTE*>(MenuClass->GetDefaultObject());
    TArray<FString>* Items = reinterpret_cast<TArray<FString>*>(Defaults + Options->Offset + 2 * Options->GetElementSize() + ItemsProperty->Offset);
    if (!bPCMenuResolutionsRead)
    {
        PCMenuResolutions = *Items;
        bPCMenuResolutionsRead = 1;
    }
    *Items = PCMenuResolutions;
    int DesktopX, DesktopY;
    port::DesktopResolution(DesktopX, DesktopY);
    PortAddMenuResolutions(*Items, bFullscreen ? PortFullscreenResolutions(DesktopX, DesktopY, FullscreenViewportX, FullscreenViewportY)
        : PortExtraResolutions(DesktopX, DesktopY, WindowedViewportX, WindowedViewportY, FullscreenViewportX, FullscreenViewportY));
    FString List;
    for (INT i = 0; i < Items->Num(); i++)
        List += (*Items)[i] + TEXT(" ");
    GLog->Logf(NAME_Init, TEXT("Menu resolutions (%s): %s"), bFullscreen ? TEXT("full screen") : TEXT("window"), *List);
}

// the split screen commands of the xbox's 0x0023712e; the rest go to the base
UBOOL UPortClient::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    const TCHAR* Str = Cmd;
    if (ParseCommand(&Str, TEXT("ADDSPLIT")))
    {
        INT Index = 0;
        if (!Parse(Str, TEXT("INDEX="), Index))
        {
            GLog->Logf(TEXT("ADDSPLIT failed, gamepad index not specified!"));
            return 1;
        }
        ULevel* Level = Cast<UGameEngine>(Engine)->GLevel;
        if (Level->GetLevelInfo()->NetMode == 3 /* NM_Client */)
        {
            GLog->Logf(TEXT("UXboxClient::OpenNewViewport with NM_Client!"));
            Level->Exec(*FString::Printf(TEXT("NETSPLIT GAMEPAD=%d"), Index), *GLog);
            return 1;
        }
        FURL DefaultURL(nullptr);
        DefaultURL.LoadURLConfig(TEXT("DefaultPlayer"), TEXT("User"));
        FURL URL(&DefaultURL, Str, TRAVEL_Partial);
        URL.AddOption(TEXT("WasInvited=true"));
        OpenNewViewport(URL);
        Viewports[Viewports.Num() - 1]->GamePadIndex = (BYTE)Index;
        UpdateViewports();
        return 1;
    }
    if (ParseCommand(&Str, TEXT("CLEARSPLIT")))
    {
        FullscreenViewport = -1;
        for (INT i = 1; i < Viewports.Num(); i++)
            Viewports[i]->UnknownD8 = 1;
        return 1;
    }
    if (ParseCommand(&Str, TEXT("DEFAULTGAMEPAD")))
    {
        Ar.Logf(TEXT("%u"), (DWORD)Viewports[0]->GamePadIndex);
        return 1;
    }
    if (ParseCommand(&Str, TEXT("FULLSCREENVIEWPORT")))
    {
        FullscreenViewport = appAtoi(Str);
        UpdateViewports();
        return 1;
    }
    if (ParseCommand(&Str, TEXT("NUMVIEWPORTS")))
    {
        Ar.Logf(TEXT("%u"), (DWORD)Viewports.Num());
        return 1;
    }
    if (UClient::Exec(Cmd, Ar))
        return 1;
    // the windows client's Exec (0x11101410) hands GAMESPY to its manager
    Str = Cmd;
    if (!ParseCommand(&Str, TEXT("GAMESPY")))
        return 0;
    return GameSpy ? GameSpy->Exec(Str, Ar) : 1;
}

// as the xbox's 0x00237dd8: pads no view owns are read here, views marked for removal go, and the views draw
// with fullscreen menus over the plain ones, presenting after the last
void UPortClient::Tick()
{
    if (port::QuitRequested() && !GIsRequestingExit)
        appRequestExit(0);
    // the pc's window messages, which its main loop ran between frames
    if (Viewports.Num())
        static_cast<UPortViewport*>(Viewports[0])->PumpPCMessages();
    if (GIsRunning && (MenuResolutionsFor[0] != (bFullscreen ? 1 : 0) || MenuResolutionsFor[1] != WindowedViewportX
            || MenuResolutionsFor[2] != WindowedViewportY || MenuResolutionsFor[3] != FullscreenViewportX
            || MenuResolutionsFor[4] != FullscreenViewportY))
        AddMenuResolutions();

    // port: every pad is read here for GetPadState; the view's own joystick is read again by UpdateInput
    for (INT Pad = 0; Pad < 4; Pad++)
    {
        port::PadState State;
        port::ReadPad(Pad, &State);
        const FLOAT Scale = 1.f / 32768.f;
        Pads[Pad].LeftStick = FVector(State.LeftX * Scale, State.LeftY * Scale, 0.f);
        Pads[Pad].RightStick = FVector(State.RightX * Scale, State.RightY * Scale, 0.f);
        for (INT i = 0; i < 8; i++)
            Pads[Pad].Buttons[i] = State.Analog[i];
        for (INT i = 0; i < 8; i++)
            Pads[Pad].Buttons[8 + i] = (State.Digital & (1 << i)) ? 0xff : 0;
    }

    if (Viewports.Num() > 1)
    {
        UBOOL bFullscreenMenu = 0;
        for (INT i = 0; i < Viewports.Num(); i++)
        {
            UViewport* Viewport = Viewports[i];
            if (i != 0 && Viewport->UnknownD8 == 1)
            {
                Viewport->RenDev = nullptr;
                GLog->Logf(TEXT("!! Destroying viewport %d !!"), i);
                if (Viewport->Console)
                {
                    AMenu* Menu = Viewport->Console->CurMenu;
                    if (Menu)
                        Menu->XLevel->DestroyActor(Menu, 0);
                    RemoveInteraction(InteractionMaster, Viewport->Console);
                }
                delete Viewport;
                i--;
                UpdateViewports();
                if (Viewports.Num() > 0 && Viewports[0]->Actor && Viewports[0]->Actor->PlayerReplicationInfo)
                {
                    UGameEngine* GameEngine = CastChecked<UGameEngine>(Engine);
                    APlayerReplicationInfo* PRI = Viewports[0]->Actor->PlayerReplicationInfo;
                    GameEngine->LastURL.AddOption(*FString::Printf(TEXT("Character=%s"), *PRI->CharacterName));
                    GLog->Logf(TEXT("Updating LASTURL with new character: %s"), *PRI->CharacterName);
                }
                continue;
            }
            if (!bDrawingFullscreenMenu && Viewport->SizeX == ImageX && Viewport->SizeY == ImageY && Viewports.Num() > 1)
            {
                GLog->Logf(TEXT("*** Doh!  Lost a switch to mbDrawingFullscreenMenu!"));
                bDrawingFullscreenMenu = 1;
            }
            UConsole* Console = Viewports[i]->Console;
            if (bFullscreenMenu || (Console && Console->CurMenu && Console->CurMenu->bFullscreenOnly))
                bFullscreenMenu = 1;
        }
        if (bFullscreenMenu != bDrawingFullscreenMenu)
        {
            UpdateViewports();
            bDrawingFullscreenMenu = bFullscreenMenu;
        }
    }

    TArray<UViewport*> DrawList;
    for (INT i = 0; i < Viewports.Num(); i++)
    {
        UViewport* Viewport = Viewports[i];
        if (!Viewport->Actor || !Viewport->SizeX || !Viewport->SizeY || Viewport->UnknownD8 == 1)
            continue;
        UConsole* Console = Cast<UConsole>(Viewport->Console);
        AMenu* Menu = Console ? Console->CurMenu : nullptr;
        if (!Menu || !Menu->bFullscreenOnly)
        {
            DrawList.Insert(0, 1, sizeof(UViewport*));
            DrawList[0] = Viewport;
            continue;
        }
        INT Slot = 0;
        for (; Slot < DrawList.Num(); Slot++)
        {
            UConsole* OtherConsole = Cast<UConsole>(DrawList[Slot]->Console);
            AMenu* Other = OtherConsole ? OtherConsole->CurMenu : nullptr;
            if (!Other || !Other->bFullscreenOnly)
                continue;
            if (Other->FullscreenPriority == Menu->FullscreenPriority && Other->FullscreenPriority < 0)
            {
                if (Other->FullScreenOnlyTime > Menu->FullScreenOnlyTime)
                {
                    MenuHandleInputBack(Menu);
                    DrawList.Insert(0, 1, sizeof(UViewport*));
                    DrawList[0] = Viewport;
                }
                else
                {
                    MenuHandleInputBack(Other);
                    DrawList.AddItem(Viewport);
                }
                break;
            }
            if (Other->FullscreenPriority > Menu->FullscreenPriority)
            {
                DrawList.Insert(Slot, 1, sizeof(UViewport*));
                DrawList[Slot] = Viewport;
                break;
            }
        }
        if (Slot == DrawList.Num())
            DrawList.AddItem(Viewport);
    }

    for (INT i = 0; i < DrawList.Num(); i++)
    {
        UViewport* Viewport = DrawList[i];
        Viewport->UnknownDD = 0;
        if (i == 0)
            Viewport->UnknownDD = 1;
        if (i == DrawList.Num() - 1)
            Viewport->UnknownDD |= 4;
        Engine->Draw(Viewport, i == DrawList.Num() - 1, nullptr, nullptr);
    }
    // the windows client's Tick (0x11102ad0) ticks its GameSpy manager after its viewports
    if (GameSpy)
        GameSpy->Tick(0.f);
    RunExecSequence(Engine);
    RunAutoTest(Engine, Viewports.Num() ? Viewports[0] : nullptr);
    RunAiTrace(Viewports.Num() ? Viewports[0] : nullptr);
}

UViewport* UPortClient::NewViewport(const FName Name)
{
    return Cast<UPortViewport>(StaticConstructObject(UPortViewport::StaticClass(), this, Name));
}

// same steps as the xbox viewport, since the base has no Destroy of its own
void UPortViewport::Destroy()
{
    UClient* Client = static_cast<UClient*>(GetOuter());
    UAudioSubsystem* Audio = Client->Engine->Audio;
    if (Audio && Audio->Viewport == this)
    {
        Audio->SetViewport(nullptr);
        Client->Engine->Audio->Stop();
    }
    if (Input)
        delete Input;
    if (Console)
        delete Console;
    if (Canvas)
        delete Canvas;
    if (RenDev)
    {
        if (RenDev == Client->Engine->GRenDev)
            RenDev->Flush(this);
        else
        {
            RenDev->Exit(this);
            delete RenDev;
        }
        RenDev = nullptr;
    }
    Client->Viewports.RemoveItem(this);
    if (GIsRunning && Actor)
    {
        Actor->Player = nullptr;
        if (Actor->RendMap != 20 && Actor->RendMap != 21 && Actor->RendMap != 35)
            Actor->XLevel->DestroyActor(Actor, 1);
        Actor = nullptr;
    }
    UObject::Destroy();
}

// the pc's UWindowsClient keeps a save in a folder with the save's name in SavePath: PortSave.cpp
UBOOL UPortClient::CreateSaveContainer(FString Name, FString& Container)
{
    return PortCreateSaveContainer(GSys->SavePath, Name, Container);
}

UBOOL UPortClient::GetSaveContainer(FString Name, FString& Container)
{
    return PortGetSaveContainer(GSys->SavePath, Name, Container);
}

UBOOL UPortClient::GetSavesAndContainers(FString Path, TArray<FString>& Saves, TArray<FString>& Containers)
{
    return PortGetSavesAndContainers(GSys->SavePath, Path, Saves, Containers);
}

UBOOL UPortClient::DeleteSaveAndContainer(FString Name)
{
    return PortDeleteSaveAndContainer(GSys->SavePath, Name);
}

void UPortClient::GetPadState(BYTE Pad, TArray<BYTE>& Buttons, FVector& LeftStick, FVector& RightStick)
{
    if (Pad >= 4 || !port::PadConnected(Pad))
        return;
    if (Buttons.Num() < 16)
        Buttons.AddZeroed(16 - Buttons.Num());
    for (INT i = 0; i < 16; i++)
        Buttons[i] = Pads[Pad].Buttons[i];
    LeftStick = Pads[Pad].LeftStick;
    RightStick = Pads[Pad].RightStick;
}

// as the pc's windows viewport (0x11107340): the keyboard and mouse, then the joystick when the client's UseJoystick
// is set. port: XboxController reads the controller the xbox's way in the joystick's place. it wins over UseJoystick:
// both send the keys 200 to 215, the same key from different buttons, so together each press would be two.
void UPortViewport::UpdateInput(UBOOL Reset, FLOAT DeltaSeconds)
{
    if (!Input->Viewport || !Actor || !Actor->PlayerInput)
        return;
    UpdatePCInput(Reset, DeltaSeconds);
    if (GamePadIndex != 0)
        return;
    if (static_cast<UPortClient*>(GetOuter())->XboxController)
        UpdateXboxController(DeltaSeconds);
    else if (static_cast<UPortClient*>(GetOuter())->UseJoystick && !bIgnoreInput)
        UpdatePCJoystick(DeltaSeconds);
}

// port: for XboxController, the xbox stick response at 0x23830d: dead zone, then eight (x, y) pairs, then exponent
// and scale
static void ApplyStickCurve(FLOAT& Value, FLOAT Direction, const FLOAT* Points, FLOAT DeadZone, FLOAT Ramp, FLOAT* Timer, FLOAT Exponent, FLOAT Scale)
{
    const FLOAT Sign = Value >= 0.f ? 1.f : -1.f;
    FLOAT Magnitude = Value * Sign;
    FLOAT Dir = fabsf(Direction);
    if (Dir != 0.f)
        Magnitude /= Dir;
    if (!(DeadZone < Magnitude))
    {
        Value = 0.f;
        return;
    }
    FLOAT PrevX = 0.f, PrevY = 0.f;
    for (INT i = 0; i < 8; i++)
    {
        const FLOAT X = Points[i * 2];
        FLOAT Y = Points[i * 2 + 1];
        if (Magnitude <= X || 1.f <= X)
        {
            if (1.f <= X && X < Magnitude)
                Magnitude = X;
            if (X != PrevX)
            {
                if (Dir == 0.f)
                    Dir = 1.f;
                const FLOAT T = (Magnitude - PrevX) / (X - PrevX);
                Y = (1.f - T) * PrevY + T * Y;
                if (X < 1.f || Ramp <= 0.f)
                {
                    if (Timer)
                        *Timer = 0.f;
                }
                else if (Timer && *Timer < Ramp)
                {
                    Y = *Timer / Ramp * (Y - PrevY) + PrevY;
                }
                if (Exponent != 1.f)
                    Y = powf(Y, Exponent);
                Value = Y * Sign * Dir * Scale;
                return;
            }
        }
        PrevX = X;
        PrevY = Y;
    }
    if (Exponent != 1.f)
        Magnitude = powf(Magnitude, Exponent);
    Value = Magnitude * Sign * Dir * Scale;
}

// port: the controller as the xbox's viewport read its pad at 0x2384b7: the buttons past the player input's dead zones
// as the keys 200 to 215, GameA to GameRStick, and the sticks through its response curves as JoyX, JoyY, JoyU and JoyV.
// the pc has none of this. its console still moves its menus by these keys, but its user.ini binds none of them.
void UPortViewport::UpdateXboxController(FLOAT DeltaSeconds)
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    UPlayerInput* Player = Actor->PlayerInput;

    port::PadState Pad;
    port::ReadPad(0, &Pad);

    for (INT Key = 0; Key < 16; Key++)
    {
        UBOOL bDown;
        if (Key < 8)
        {
            const FLOAT DeadZone = Key < 6 ? Player->ButtonDeadZone : Player->TriggerDeadZone;
            bDown = static_cast<FLOAT>(Pad.Analog[Key]) > DeadZone * 255.f;
        }
        else
        {
            bDown = (Pad.Digital & (1 << (Key - 8))) != 0;
        }

        BYTE& Previous = XboxButtons[Key];
        if (!Previous)
        {
            if (!bDown)
                continue;
            // only one dpad direction at a time
            if (Key >= 8 && Key < 12 && (XboxButtons[8] || XboxButtons[9] || XboxButtons[10] || XboxButtons[11]))
                continue;
            if (!bIgnoreInput)
                Client->Engine->InputEvent(this, 200 + Key, 1, DeltaSeconds);
            Previous = 1;
        }
        else if (!bDown)
        {
            if (!bIgnoreInput)
                Client->Engine->InputEvent(this, 200 + Key, 5, DeltaSeconds);
            Previous = 0;
        }
    }

    const FLOAT Scale = 1.f / 32768.f;
    Player->JoyMaxTimerX += DeltaSeconds;
    Player->JoyMaxTimerY += DeltaSeconds;
    Player->JoyMaxTimerU += DeltaSeconds;
    Player->JoyMaxTimerV += DeltaSeconds;

    const FVector Left(Pad.LeftX * Scale, Pad.LeftY * Scale, 0.f);
    FVector Direction = FVector(Left.X, Left.Y, 0.f).SafeNormal();
    FLOAT X = Left.X, Y = Left.Y;
    ApplyStickCurve(X, Direction.X, Player->JoyResponseCurveX, Player->JoyDeadZone, Player->JoyTimeToMaxX, &Player->JoyMaxTimerX, Player->JoyAccelX, Player->JoySensitivityXY);
    ApplyStickCurve(Y, Direction.Y, Player->JoyResponseCurveY, Player->JoyDeadZone, Player->JoyTimeToMaxY, &Player->JoyMaxTimerY, Player->JoyAccelY, Player->JoySensitivityXY);
    // port: a key drops the stick from full to zero in one frame, where a real stick passes through small values on
    // its way back; the menus need one of those to see the release, so a release sends one zero
    const UBOOL bLeftMoved = X != 0.f || Y != 0.f;
    if ((bLeftMoved || bLeftStickSent) && !bIgnoreInput)
    {
        Client->Engine->InputEvent(this, 0xf0, 8, X);
        Client->Engine->InputEvent(this, 0xf1, 8, Y);
    }
    bLeftStickSent = bLeftMoved;

    const FVector Right(Pad.RightX * Scale, Pad.RightY * Scale, 0.f);
    Direction = FVector(Right.X, Right.Y, 0.f).SafeNormal();
    FLOAT U = Right.X, V = Right.Y;
    ApplyStickCurve(U, Direction.X, Player->JoyResponseCurveU, Player->JoyDeadZone, Player->JoyTimeToMaxU, &Player->JoyMaxTimerU, Player->JoyAccelU, Player->JoySensitivityUV);
    ApplyStickCurve(V, Direction.Y, Player->JoyResponseCurveV, Player->JoyDeadZone, Player->JoyTimeToMaxV, &Player->JoyMaxTimerV, Player->JoyAccelV, Player->JoySensitivityUV);
    const UBOOL bRightMoved = U != 0.f || V != 0.f;
    if ((bRightMoved || bRightStickSent) && !bIgnoreInput)
    {
        Client->Engine->InputEvent(this, 0xe8, 8, U);
        Client->Engine->InputEvent(this, 0xe9, 8, V);
    }
    bRightStickSent = bRightMoved;
}

// the pc read the first game controller directinput found, as a DIJOYSTATE2 with every axis ranged 0 to 65535 and no
// dead zone of its own. buttons 1 to 12 are the keys 200 to 211 and the first hat is 212 to 215 for up, right, down and
// left. the engine still names those keys for the xbox's pad, GameA to GameRStick, so the names in user.ini do not
// match the buttons. the axes go to the input as they are, centred and scaled to -0.5 to 0.5, each frame: x JoyX, y
// JoyY, z JoyZ, rx JoyR, ry JoyU, rz JoyV and the two sliders. they go straight to the input (its DirectAxis), past
// the console and the menus. a binding's DeadZone and Speed do the rest. the game's own bindings have none of these.
// port: sdl's controller is read as windows' directinput saw an xbox controller: a, b, x, y, the left and right
// shoulders, back, start and the two stick presses as buttons 1 to 10, the pad as the hat, the left stick as x and
// y, the triggers together on z (the left one up, the right one down), the right stick as rx and ry. it has no rz or
// sliders, which directinput left at 0, the low end.
void UPortViewport::UpdatePCJoystick(FLOAT DeltaSeconds)
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    if (!port::PadPresent(0))
        return;
    port::PadState Pad;
    port::ReadPad(0, &Pad);
    const UBOOL Buttons[12] = {
        Pad.Analog[port::PAD_A] != 0, Pad.Analog[port::PAD_B] != 0, Pad.Analog[port::PAD_X] != 0, Pad.Analog[port::PAD_Y] != 0,
        Pad.Analog[port::PAD_White] != 0, Pad.Analog[port::PAD_Black] != 0,
        (Pad.Digital & port::PAD_Back) != 0, (Pad.Digital & port::PAD_Start) != 0,
        (Pad.Digital & port::PAD_LeftThumb) != 0, (Pad.Digital & port::PAD_RightThumb) != 0, 0, 0,
    };
    for (INT i = 0; i < 12; i++)
    {
        const INT Key = 200 + i;
        if (!Input->KeyDown(Key) && Buttons[i])
            Client->Engine->InputEvent(this, Key, 1, DeltaSeconds);
        else if (Input->KeyDown(Key) && !Buttons[i])
            Client->Engine->InputEvent(this, Key, 5, DeltaSeconds);
    }

    // the hat in hundredths of a degree, clockwise from up, or none
    const bool bUp = (Pad.Digital & port::PAD_DpadUp) != 0, bDown = (Pad.Digital & port::PAD_DpadDown) != 0;
    const bool bLeft = (Pad.Digital & port::PAD_DpadLeft) != 0, bRight = (Pad.Digital & port::PAD_DpadRight) != 0;
    INT Angle = -1;
    if (bUp && bRight) Angle = 4500;
    else if (bDown && bRight) Angle = 13500;
    else if (bDown && bLeft) Angle = 22500;
    else if (bUp && bLeft) Angle = 31500;
    else if (bUp) Angle = 0;
    else if (bRight) Angle = 9000;
    else if (bDown) Angle = 18000;
    else if (bLeft) Angle = 27000;
    INT PovKey = 0;
    if (Angle >= 0)
        PovKey = Angle < 4500 ? 0xd4 : Angle < 13500 ? 0xd5 : Angle < 22500 ? 0xd6 : Angle < 31500 ? 0xd7 : 0xd4;
    if (PovKey != JoyPovKey)
    {
        if (JoyPovKey)
            Client->Engine->InputEvent(this, JoyPovKey, 5, DeltaSeconds);
        if (PovKey)
            Client->Engine->InputEvent(this, PovKey, 1, DeltaSeconds);
        JoyPovKey = PovKey;
    }

    // sdl's sticks run -32768 to 32767 with y down, as directinput's do from 0 to 65535; port::PadState holds y up
    const auto Raw = [](INT Centred) { return Clamp(Centred + 32768, 0, 65535); };
    const INT Triggers = (static_cast<INT>(Pad.Analog[port::PAD_LeftTrigger]) - static_cast<INT>(Pad.Analog[port::PAD_RightTrigger])) * 32767 / 255;
    const INT Axes[8] = { Raw(Pad.LeftX), Raw(-Pad.LeftY), Raw(Triggers), Raw(Pad.RightX), Raw(-Pad.RightY), 0, 0, 0 };
    static const BYTE Keys[8] = { 0xf0, 0xf1, 0xf2, 0xf3, 0xe8, 0xe9, 0xea, 0xeb };
    for (INT i = 0; i < 8; i++)
        Input->DirectAxis(Keys[i], (static_cast<FLOAT>(Axes[i]) - 32768.f) * (1.f / 65535.f), DeltaSeconds);
}

// the windows viewport's BLIT_Fullscreen (0x11105380): what the game set, whether or not the host shows it yet
UBOOL UPortViewport::IsFullscreen()
{
    return static_cast<UPortClient*>(GetOuter())->bFullscreen;
}

// as the pc's 0x111070e0: captured, the pointer is hidden and held in the window and only its motion counts. a capture
// for the focus only waits for the window to have it.
void UPortViewport::SetMouseCapture(UBOOL Capture, UBOOL Clip, UBOOL FocusOnly)
{
    if (FocusOnly && !port::HasFocus(nullptr))
        return;
    if ((Capture != 0) != (bHostCaptured != 0))
        GLog->Logf(TEXT("PortInput: mouse %s"), Capture ? TEXT("captured") : TEXT("released"));
    bHostCaptured = Capture != 0;
    port::SetMouseCapture(bHostCaptured != 0);
    bMouseCaptured = Capture;
}

// the pc's window messages (0x11108760), once a tick as its main loop ran them: focus, full screen, keys and typed
// characters, and the pointer while it is free
void UPortViewport::PumpPCMessages()
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());

    // WM_SETFOCUS takes the mouse back if the game had it; WM_KILLFOCUS lets it go but remembers. both reset the input.
    int Changes;
    const bool bFocus = port::HasFocus(&Changes);
    if (Changes != FocusChanges)
    {
        FocusChanges = Changes;
        if (bFocus)
        {
            if (bMouseCaptured)
                SetMouseCapture(1, 1, 0);
        }
        else
        {
            const UBOOL bWanted = bMouseCaptured;
            SetMouseCapture(0, 0, 0);
            bMouseCaptured = bWanted;
            // the pc also ends a drag on WM_ACTIVATE, WM_CANCELMODE and WM_ENTERMENULOOP; here all of them are this
            SetDrag(0);
        }
        if (Actor)
            Input->ResetInput();
    }

    // port: the host left full screen on its own (a window manager's key, say), so the game goes back to a window too
    const INT bHostFullscreen = port::gfx::IsFullscreen() ? 1 : 0;
    if (bHostWasFullscreen == 1 && !bHostFullscreen && Client->bFullscreen)
        EndFullscreen();
    bHostWasFullscreen = bHostFullscreen;

    // as ResizeViewport (0x11107fe0): a windowed view has the windows mouse, and going full screen captures the mouse,
    // where the menus draw their own pointer and move it by the mouse axes
    const INT bFullscreen = Client->bFullscreen ? 1 : 0;
    if (bFullscreen != bWasFullscreen)
    {
        bWindowsMouseAvailable = !bFullscreen;
        if (bFullscreen)
            SetMouseCapture(1, 1, 0);
        // port: back in a window over a menu, the pointer is let go at once instead of at the next pause
        else if (bWasFullscreen == 1 && bShowWindowsMouse)
            SetMouseCapture(0, 0, 0);
        bWasFullscreen = bFullscreen;
    }

    // WM_KEYDOWN and WM_SYSKEYDOWN, with delta 0; alt+enter is the window's own. WM_CHAR goes to Key, except enter.
    port::KeyEvent Event;
    while (port::ReadKeyEvent(&Event))
    {
        if (bIgnoreInput)
            continue;
        switch (Event.Type)
        {
        case port::KEY_Down:
            if (Event.Code == 0x0d && Event.Alt)
                ToggleFullscreen();
            else
                Client->Engine->InputEvent(this, Event.Code, 1, 0.f);
            break;
        case port::KEY_Up:
            Client->Engine->InputEvent(this, Event.Code, 5, 0.f);
            break;
        case port::KEY_Char:
            if (Event.Code != 0x0d)
                Client->Engine->Key(this, static_cast<BYTE>(Event.Code), static_cast<TCHAR>(Event.Code));
            break;
        }
    }

    // WM_MOUSEMOVE: the pointer's place when it moves, unless the mouse is captured or the view is full screen
    port::MouseState Mouse;
    port::ReadMouse(&Mouse);
    PendingWheel += Mouse.Wheel;
    if (bIgnoreInput || bFullscreen || bHostCaptured || !Mouse.Inside || (Mouse.X == HostMouseX && Mouse.Y == HostMouseY))
        return;
    HostMouseX = Mouse.X;
    HostMouseY = Mouse.Y;
    const FLOAT X = Mouse.X * Client->ImageX - Unknown88;
    const FLOAT Y = Mouse.Y * Client->ImageY - Unknown8C;
    if (X != WindowsMouseX || Y != WindowsMouseY)
        Client->Engine->MousePosition(this, Mouse.Buttons, X, Y);
}

// the pc's windows viewport (0x11105ec0) takes SETMOUSE, which a menu sends to put the pointer on the widget it focuses,
// by moving the windows cursor there; the WM_MOUSEMOVE that follows tells the engine. port: the host pointer stays where
// it is (wayland lets no program move it), and the engine is told at once.
UBOOL UPortViewport::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (UViewport::Exec(Cmd, Ar))
        return 1;
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    const TCHAR* Str = Cmd;
    // the rest of the windows viewport's commands, in its order
    if (ParseCommand(&Str, TEXT("GETSYSTEMLANGUAGE")))
    {
        // port: the two letters of the user's locale, as windows' LOCALE_SABBREVLANGNAME gave them
        Ar.Log(port::SystemLanguage());
        return 1;
    }
    if (ParseCommand(&Str, TEXT("ENDFULLSCREEN")))
    {
        if (Client->bFullscreen)
            EndFullscreen();
        return 1;
    }
    if (ParseCommand(&Str, TEXT("TOGGLEFULLSCREEN")))
    {
        ToggleFullscreen();
        return 1;
    }
    // the input method editor is the host's; there is nothing to turn on or off
    if (ParseCommand(&Str, TEXT("TOGGLEIME")))
        return 1;
    if (ParseCommand(&Str, TEXT("GETCURRENTRES")))
    {
        Ar.Log(*PortResolutionText(SizeX, SizeY));
        return 1;
    }
    if (ParseCommand(&Str, TEXT("GETCURRENTCOLORDEPTH")))
    {
        Ar.Logf(TEXT("%i"), (ColorBytes ? ColorBytes : 2) * 8);
        return 1;
    }
    if (ParseCommand(&Str, TEXT("GETCOLORDEPTHS")))
    {
        Ar.Log(TEXT("32"));
        return 1;
    }
    if (ParseCommand(&Str, TEXT("GETCURRENTRENDERDEVICE")))
    {
        if (RenDev)
            Ar.Log(RenDev->GetClass()->GetPathName());
        return 1;
    }
    // SETRES keeps the size as the mode's own; TEMPSETRES does not, and puts the client's sizes back after
    const UBOOL bSetRes = ParseCommand(&Str, TEXT("SETRES"));
    if (bSetRes || ParseCommand(&Str, TEXT("TEMPSETRES")))
    {
        const FPortResolution Size = PortParseResolution(Str);
        // the pc also kept full screen for a device that could only draw full screen; the port's device never is one
        UBOOL bNewFullscreen = Client->bFullscreen;
        if (Size.Mode != -1)
            bNewFullscreen = Size.Mode;
        const INT SavedX = bNewFullscreen ? Client->FullscreenViewportX : Client->WindowedViewportX;
        const INT SavedY = bNewFullscreen ? Client->FullscreenViewportY : Client->WindowedViewportY;
        if (Size.X && Size.Y && RenDev)
            SetSizeAndMode(Size.X, Size.Y, bNewFullscreen, PortColorBytes(Size.Depth), bSetRes);
        if (!bSetRes)
        {
            if (bNewFullscreen)
            {
                Client->FullscreenViewportX = SavedX;
                Client->FullscreenViewportY = SavedY;
            }
            else
            {
                Client->WindowedViewportX = SavedX;
                Client->WindowedViewportY = SavedY;
            }
            Client->SaveConfig();
        }
        return 1;
    }
    if (ParseCommand(&Str, TEXT("SETMOUSE")))
    {
        const INT X = appAtoi(Str);
        while (appIsDigit(*Str) || *Str == '-')
            Str++;
        while (*Str == ' ' || *Str == '\t')
            Str++;
        const INT Y = appAtoi(Str);
        if (!bIgnoreInput)
            Client->Engine->MousePosition(this, PCMouseButtons, (FLOAT)X, (FLOAT)Y);
        return 1;
    }
    return 0;
}

// the console whose menu draws its own pointer and moves it by the mouse axes: a menu is up and there is no windows
// mouse, which is the case full screen. the script's Menuing state is what takes the axes.
static UConsole* AxisPointerConsole(UViewport* Viewport)
{
    static const FName NAME_Menuing(TEXT("Menuing"), FNAME_Intrinsic);
    UConsole* Console = Viewport->bWindowsMouseAvailable ? nullptr : Cast<UConsole>(Viewport->Console);
    if (!Console || !Console->bUIEnabled || !Console->CurMenu || Console->CurMenu->TravelMenu != Console->CurMenu)
        return nullptr;
    const FStateFrame* Frame = Console->GetStateFrame();
    return Frame && Frame->StateNode && Frame->StateNode->GetFName() == NAME_Menuing ? Console : nullptr;
}

// as the pc's 0x11107340: the mouse as directinput read it (its motion as counts a second, its buttons and wheel), then
// a sweep that lets go of keys the keyboard no longer holds, and on a reset with the focus presses the ones it does
void UPortViewport::UpdatePCInput(UBOOL Reset, FLOAT DeltaSeconds)
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    UEngine* Engine = Client->Engine;

    port::MouseState Mouse;
    port::ReadMouse(&Mouse);
    const INT Wheel = Mouse.Wheel + PendingWheel;
    PendingWheel = 0;
    const UConsole* PointerConsole = AxisPointerConsole(this);
    port::SetPointerMotion(PointerConsole != nullptr);
    float MotionX, MotionY;
    port::ReadMouseMotion(MotionX, MotionY);
    const INT ChangedButtons = Mouse.Buttons ^ PCMouseButtons;
    PCMouseButtons = Mouse.Buttons;
    // as windrv.dll's window procedure (0x11108760): pressing the left, right or middle button in the window
    // starts a drag, and letting go of the last of them ends it, in a window only (its blit flags' fullscreen bit)
    const INT DragButtons = port::MOUSE_Left | port::MOUSE_Right | port::MOUSE_Middle;
    if (ChangedButtons & Mouse.Buttons & DragButtons)
    {
        if (Mouse.Inside)
            SetDrag(1);
    }
    else if ((ChangedButtons & DragButtons) && !(Mouse.Buttons & DragButtons) && !IsFullscreen())
        SetDrag(0);
    if (bIgnoreInput)
        return;

    // port: one event a frame for each axis carries the frame's motion, where directinput sent one per reading. the
    // bindings add them up, so it comes to the same.
    if (PointerConsole)
    {
        // port: a menu's pointer goes where the desktop's would. the menuing script moves it by an axis times 0.015 of
        // an 800 by 600 screen's units, and times the last frame's length over 0.01667 s when that was longer. fed
        // counts a second, as the pc feeds it, that is one speed up to 60 frames a second and a faster one the higher
        // the rate above it, uneven with the frames, of a mouse's raw counts. so the axis gets what the script's sum
        // turns back into the pointer's own movement.
        const FLOAT Slow = PointerConsole->LastElapsedFrameTime > 0.01667f ? PointerConsole->LastElapsedFrameTime / 0.01667f : 1.f;
        const FLOAT PerUnit = 1.f / (0.015f * Slow);
        if (MotionX != 0.f)
            Engine->InputEvent(this, 0xe4, 8, MotionX * 800.f * PerUnit * Client->MouseXMultiplier);
        if (MotionY != 0.f)
            Engine->InputEvent(this, 0xe5, 8, 0.f - MotionY * 600.f * PerUnit * Client->MouseYMultiplier);
    }
    else if (DeltaSeconds > 0.f)
    {
        if (MotionX != 0.f)
            Engine->InputEvent(this, 0xe4, 8, MotionX / DeltaSeconds * Client->MouseXMultiplier);
        if (MotionY != 0.f)
            Engine->InputEvent(this, 0xe5, 8, 0.f - MotionY / DeltaSeconds * Client->MouseYMultiplier);
    }
    // MouseW in directinput's 120 a notch, then a press and release of MouseWheelUp or MouseWheelDown
    for (INT i = 0; i < abs(Wheel); i++)
    {
        Engine->InputEvent(this, 0xe7, 8, Wheel > 0 ? 120.f : -120.f);
        const INT Key = Wheel > 0 ? 0xec : 0xed;
        Engine->InputEvent(this, Key, 1, DeltaSeconds);
        Engine->InputEvent(this, Key, 5, DeltaSeconds);
    }
    // LeftMouse, RightMouse, MiddleMouse, Mouse4 and Mouse5
    static const struct { INT Bit; BYTE Key; } Buttons[] = {
        {port::MOUSE_Left, 0x01}, {port::MOUSE_Right, 0x02}, {port::MOUSE_Middle, 0x04}, {port::MOUSE_X1, 0xc1}, {port::MOUSE_X2, 0xc2},
    };
    for (const auto& Button : Buttons)
    {
        if (ChangedButtons & Button.Bit)
            Engine->InputEvent(this, Button.Key, (Mouse.Buttons & Button.Bit) ? 1 : 5, DeltaSeconds);
    }

    // the keyboard's keys only: the mouse's are its own, and a controller's are not the keyboard's
    const UBOOL bPressHeld = Reset && port::HasFocus(nullptr);
    for (INT Key = 0; Key < 255; Key++)
    {
        if (Key == 0x01 || Key == 0x02 || Key == 0x04 || (Key >= 0xc1 && Key <= 0xc5))
            continue;
        if (!bPressHeld && !Input->KeyDown(Key))
            continue;
        const int Held = port::KeyHeld(Key);
        if (Held < 0 || GAutopilotKeys[Key])
            continue;
        if (Input->KeyDown(Key))
        {
            if (!Held)
                Engine->InputEvent(this, Key, 5, DeltaSeconds);
        }
        else if (bPressHeld && Held)
        {
            Engine->InputEvent(this, Key, 1, DeltaSeconds);
        }
    }
}

// as the windows viewport's ResizeViewport (0x11107fe0), for what the game sees: -1 takes the client's size for the mode,
// the width is made even, the view takes the size, and a size kept (the last argument, bSaveSize in SetRes) goes into
// the client's windowed or full screen size and the client's config is saved. a window has the windows mouse.
void UPortViewport::ResizeViewport(DWORD BlitFlags, INT NewX, INT NewY, INT bSaveSize)
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    const UBOOL bNewFullscreen = (BlitFlags & 1) != 0;
    if (NewX == -1)
    {
        NewX = bNewFullscreen ? Client->FullscreenViewportX : Client->WindowedViewportX;
        NewY = bNewFullscreen ? Client->FullscreenViewportY : Client->WindowedViewportY;
    }
    NewX = (NewX + 1) & ~1;
    SizeX = NewX;
    SizeY = NewY;
    Client->ImageX = NewX;
    Client->ImageY = NewY;
    Client->bFullscreen = bNewFullscreen;
    bWindowsMouseAvailable = !bNewFullscreen;
    if (bSaveSize && NewX && NewY)
    {
        if (bNewFullscreen)
        {
            Client->FullscreenViewportX = NewX;
            Client->FullscreenViewportY = NewY;
        }
        else
        {
            Client->WindowedViewportX = NewX;
            Client->WindowedViewportY = NewY;
        }
        Client->SaveConfig();
    }
    Client->UpdateViewports();
}

void UPortViewport::SetSizeAndMode(INT NewX, INT NewY, UBOOL NewFullscreen, INT ColorBytes, UBOOL bSaveSize)
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    if (NewX == -1)
        NewX = NewFullscreen ? Client->FullscreenViewportX : Client->WindowedViewportX;
    if (NewY == -1)
        NewY = NewFullscreen ? Client->FullscreenViewportY : Client->WindowedViewportY;
    // port: no size below the window's least
    NewX = Max(NewX, 320);
    NewY = Max(NewY, 240);
    if (!RenDev->SetRes(this, NewX, NewY, NewFullscreen, ColorBytes, bSaveSize))
        GLog->Logf(TEXT("Couldn't set the resolution to %ix%i"), NewX, NewY);
}

// as the windows viewport's EndFullscreen (0x11107ee0): back to a window at the client's windowed size
void UPortViewport::EndFullscreen()
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    GLog->Logf(TEXT("EndFullscreen"));
    if (RenDev && Client->bFullscreen)
        SetSizeAndMode(Client->WindowedViewportX, Client->WindowedViewportY, 0, 0, 0);
}

// as the windows viewport's ToggleFullscreen (0x11105760), which alt+enter and TOGGLEFULLSCREEN run: full screen at the
// client's full screen size, or back to a window
void UPortViewport::ToggleFullscreen()
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    if (Client->bFullscreen)
        EndFullscreen();
    else if (RenDev)
        SetSizeAndMode(-1, -1, 1, 0, 1);
}

// as the windows viewport's OpenWindow (0x11106650) and TryRenderDevice (0x11107b70): the window opens at the client's
// windowed size, or full screen at its full screen size when StartupFullscreen is set and -windowed is not given
void UPortViewport::OpenWindow(DWORD ParentWindow, UBOOL Temporary, INT NewX, INT NewY, INT OpenX, INT OpenY)
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    RenDev = Client->Engine->GRenDev;
    if (ParentWindow == 1)
        return;
    const UBOOL bStartFullscreen = Client->StartupFullscreen && !ParseParam(appCmdLine(), TEXT("windowed"));
    const INT StartX = bStartFullscreen ? Client->FullscreenViewportX : (NewX != -1 ? NewX : Client->WindowedViewportX);
    const INT StartY = bStartFullscreen ? Client->FullscreenViewportY : (NewY != -1 ? NewY : Client->WindowedViewportY);
    if (!RenDev->Init() || !RenDev->SetRes(this, Max(StartX, 320), Max(StartY, 240), bStartFullscreen, 0, 1))
        GError->Logf(TEXT("Couldn't create render device!"));
    else if (GIsRunning)
        Actor->XLevel->DetailChange(RenDev->SuperHighDetailActors ? 2 : (RenDev->HighDetailActors != 0));
}

// InternalConstruct skips abstract classes without a word
static_assert(!std::is_abstract_v<UPortClient> && !std::is_abstract_v<UPortViewport>);
