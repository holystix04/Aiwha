// the port viewport manager: one window, split between up to four views as the xbox splits its screen.
#include "EngineClasses.h"
#include "UnRender.h"
#include "UnEngineGlobals.h"
#include "PortApp.h"
#include "PortGfx.h"
#include "UnMovie.h"
#include <cmath>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

FMovie* NewPortMovie(const FString& Filename, UBOOL bUseSound);
void PortDrawFullscreen(UViewport* Viewport, const BYTE* Pixels, INT Width, INT Height);

class UPortClient : public UClient
{
    DECLARE_CLASS(UPortClient, UClient, 0xc, UObject)
public:
    // each pad's buttons and sticks: read by the viewport that owns the pad, else by Tick, as the xbox does
    struct FPad
    {
        BYTE Buttons[16];
        FVector LeftStick;
        FVector RightStick;
        // port: host mouse buttons last sent, only on pad 0, and the pad key a click on a menu hint is holding
        INT MouseButtons;
        INT HintKey;
        // port: whether each stick sent a nonzero value last frame
        UBOOL bLeftSent;
        UBOOL bRightSent;
    };
    FPad Pads[4];
    // -1 for the split layout, else the one view shown over the whole window
    INT FullscreenViewport = -1;
    UBOOL bDrawingFullscreenMenu = 0;
    FMovie* FullscreenMovie = nullptr;
    std::vector<BYTE> MoviePixels;
    // port: frames per second the main loop keeps to, 0 for no limit, and when the last frame ended
    INT FrameLimit = 0;
    DOUBLE LastFrameEnd = 0.0;
    // the pc release's keyboard and mouse, as its windows viewport read them, instead of the xbox's pads
    UBOOL bPCControls = 0;
    // the windows client's MouseXMultiplier and MouseYMultiplier; 0 counts as 1
    FLOAT MouseXMultiplier = 1.f;
    FLOAT MouseYMultiplier = 1.f;

    UPortClient() { memset(static_cast<void*>(Pads), 0, sizeof(Pads)); }
    void Destroy() override
    {
        StopMovie();
        UObject::Destroy();
    }

    void Init(UEngine* InEngine) override
    {
        Engine = InEngine;

        const TCHAR* Section = TEXT("PortDrv.PortClient");
        bPCControls = GIsPCRelease;
        if (!GConfig->GetFloat(Section, TEXT("MouseXMultiplier"), MouseXMultiplier) || MouseXMultiplier == 0.f)
            MouseXMultiplier = 1.f;
        if (!GConfig->GetFloat(Section, TEXT("MouseYMultiplier"), MouseYMultiplier) || MouseYMultiplier == 0.f)
            MouseYMultiplier = 1.f;
        port::SetKeyboardEvents(bPCControls != 0);

        // textures loaded before any client existed left all their mips lazy, and Draw's ResetLoaders would drop them
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            UTexture* Texture = Cast<UTexture>(GObjObjects[i]);
            if (!Texture || Texture->bParametric)
                continue;
            for (INT Mip = Texture->DefaultLOD(); Mip < Texture->Mips.Num(); Mip++)
                Texture->Mips[Mip].DataArray.Load();
        }
    }
    void ShowViewportWindows(DWORD ShowFlags, INT DoShow) override {}
    void EnableViewportWindows(DWORD ShowFlags, INT DoEnable) override {}
    void Tick() override;
    UViewport* NewViewport(const FName Name) override;
    void MakeCurrent(UViewport* NewViewport) override {}
    UViewport* GetLastCurrent() override { return Viewports[0]; }
    // the xbox's player interface is not used: fullscreen movies are the same player the textures use
    BaseMovie* CreateMoviePlayer() override { return nullptr; }
    UBOOL StartMovie(FString Filename, UBOOL bLoop) override;
    void StopMovie() override;
    UBOOL IsMoviePlaying() override { return FullscreenMovie && FullscreenMovie->IsPlaying(); }
    UBOOL UpdateMovie() override;
    UBOOL CreateSaveContainer(FString Name, FString& Container) override;
    UBOOL GetSaveContainer(FString Name, FString& Container) override;
    UBOOL GetSavesAndContainers(FString Path, TArray<FString>& Saves, TArray<FString>& Containers) override;
    UBOOL DeleteSaveAndContainer(FString Name) override;
    UBOOL VerifyFile(FString Name) override { return GFileManager->FileSize(*Name) >= 0; }
    QWORD GetFreeDiscSpace(FString Path) override { return QWORD(1) << 32; }
    QWORD GetProfileDiscSpaceRequired() override { return 0xc000; }
    QWORD GetXboxLiveDiscSpaceRequired() override { return 0x64000; }
    DWORD GetSaveGamePadSize() const override { return 0xeffd8; }
    UBOOL CheckPad(BYTE Pad) override { return bPCControls || port::PadConnected(Pad); }
    void DisassociateViewportPads() override;
    void GetPadState(BYTE Pad, TArray<BYTE>& Buttons, FVector& LeftStick, FVector& RightStick) override;
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;

    void OpenNewViewport(const FURL& URL);
    void LayoutSplitScreen(UBOOL bSideBySide);
    void UpdateViewports();

    // port: the video options menu's settings
    void LoadVideoSettings();
    FString GetVideoSetting(const FString& Key);
    void SetVideoSetting(const FString& Key, const FString& Value);
    void SetResolution(INT X, INT Y);
};

class UPortViewport : public UViewport
{
    DECLARE_CLASS(UPortViewport, UViewport, 0x8, UPortClient)
public:
    BYTE bIgnoreInput = 0;
    // the pc release's windows viewport state: whether the game wants the mouse captured (0x1e0), the host mouse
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

    UPortViewport() {}
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;
    void Destroy() override;
    bool CheckPad() override { return true; }
    UBOOL IsFullscreen() override;
    void ResizeViewport(DWORD BlitFlags, INT NewX, INT NewY, INT NewFullscreen) override;
    void OpenWindow(DWORD ParentWindow, UBOOL Temporary, INT NewX, INT NewY, INT OpenX, INT OpenY) override;
    void Serialize(const TCHAR* Data, EName MsgType) override { GLog->Serialize(Data, MsgType); }
    void UpdateInput(UBOOL Reset, FLOAT DeltaSeconds) override;
    void SetMouseCapture(UBOOL Capture, UBOOL Clip, UBOOL FocusOnly) override;
    void UpdateMouse(UPortClient::FPad* State, FLOAT DeltaSeconds);
    void IgnoreInput(bool Ignore) override { bIgnoreInput = Ignore; }
    bool IgnoringInput() override { return bIgnoreInput != 0; }
    const TCHAR* GetLocalizedKeyName(BYTE Key) override;

    UBOOL PCControls() const { return static_cast<UPortClient*>(GetOuter())->bPCControls; }
    void PumpPCMessages();
    void UpdatePCInput(UBOOL Reset, FLOAT DeltaSeconds);
};

static void CopyHostName(TCHAR* Result, const char* HostName)
{
    INT i = 0;
    for (; HostName[i] && i < 1023; i++)
        Result[i] = static_cast<TCHAR>(HostName[i]);
    Result[i] = 0;
}

// as 0x0023828b, except a pad key the host names itself takes that name. the pc release names keys as its windows
// viewport did (0x11106f40): the keyboard layout's name for the key, else the engine's localized key name.
const TCHAR* UPortViewport::GetLocalizedKeyName(BYTE Key)
{
    TCHAR* Result = appStaticString1024();
    appStrncpy(Result, TEXT(""), 1024);
    if (PCControls())
    {
        // port: the host's key names stand in for windows' GetKeyNameText, which gave the arrows and the keys above
        // them their keypad names ("Num 4")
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
    if (const char* HostName = port::ButtonKeyName(Key))
    {
        CopyHostName(Result, HostName);
        return Result;
    }
    UGameEngine* GameEngine = Cast<UGameEngine>(GEngine);
    if (!GameEngine)
        return Result;
    // the xbox reads entry Key + 55, which for the 16 pad keys runs on into the button names that follow the table
    const FString& Name = (Key >= 0xc8 && Key <= 0xd7) ? GameEngine->LocalizedXboxButtonNames[Key - 0xc8] : GameEngine->LocalizedKeyNames[Key];
    appStrncpy(Result, *Name, 1024);
    return Result;
}

IMPLEMENT_CLASS(UPortClient, PortDrv)
IMPLEMENT_CLASS(UPortViewport, PortDrv)

// follows the pc's UWindowsClient::StartMovie (windrv 0x111021a0): an .xmv name is the .avi, and a movie not there is
// tried as .mpg for an .avi and as .avi for an .mpg. the movie player falls back to the xbox's .xmv.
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
    // port: the xbox release's movies are .xmv
    if (GFileManager->FileSize(*Path) < 1)
        Path = Path.Left(Path.Len() - 4) + TEXT(".xmv");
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

// dev aid: AIWHA_EXEC_SEQ="SAVEGAME a@20,OPEN ?load=a@40" runs console commands at times in seconds
static void RunExecSequence(UEngine* Engine)
{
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
    while (Next < Items.size() && appSeconds() - Start >= Items[Next].first)
    {
        GLog->Logf(TEXT("ExecSeq: %s"), Items[Next].second.c_str());
        // "EVENT <tag>" triggers the event from the first player, as a scripted trigger would
        if (Items[Next].second.compare(0, 6, "EVENT ") == 0 && Engine->Client && Engine->Client->Viewports.Num() && Engine->Client->Viewports[0]->Actor)
        {
            APlayerController* PC = Engine->Client->Viewports[0]->Actor;
            PC->eventTriggerEvent(FName(Items[Next].second.c_str() + 6), PC, PC->Pawn);
        }
        else
            Engine->Exec(Items[Next].second.c_str(), *GLog);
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

    const INT W = WindowedViewportX;
    const INT H = WindowedViewportY;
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
        LayoutSplitScreen((FLOAT)WindowedViewportX > 640.f);
        return;
    }
    for (INT i = 0; i < Viewports.Num(); i++)
    {
        UViewport* Viewport = Viewports[i];
        if (i == FullscreenViewport)
        {
            Viewport->SizeX = WindowedViewportX;
            Viewport->SizeY = WindowedViewportY;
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

// the split screen commands of the xbox's 0x0023712e; the rest go to the base
// port: the video settings, kept in the host's settings file beside the game's ini files
static const TCHAR* const GVideoSection = TEXT("Video");

static FString Trimmed(const TCHAR* Str)
{
    while (*Str == ' ')
        Str++;
    FString Result(Str);
    while (Result.Len() && Result.Right(1) == TEXT(" "))
        Result = Result.Left(Result.Len() - 1);
    return Result;
}

// the file is made before the config cache first reads it: a missing file is cached as one never to save
static FString VideoIni()
{
    const FString Path = FString(appBaseDir()) + port::SettingsName();
    if (GFileManager->FileSize(*Path) < 0)
        appSaveStringToFile(FString(TEXT("[Video]\r\n")), *Path);
    return Path;
}

// the resolutions the options menu offers for each aspect ratio
static const struct
{
    const TCHAR* Aspect;
    INT Sizes[8][2];
} GVideoModes[] = {
    {TEXT("4:3"), {{640, 480}, {800, 600}, {1024, 768}, {1280, 960}, {1440, 1080}, {1600, 1200}, {1920, 1440}, {2048, 1536}}},
    {TEXT("16:10"), {{1280, 800}, {1440, 900}, {1680, 1050}, {1920, 1200}, {2560, 1600}, {2880, 1800}}},
    {TEXT("16:9"), {{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3200, 1800}, {3840, 2160}}},
    {TEXT("21:9"), {{2560, 1080}, {3440, 1440}, {5120, 2160}}},
};

static FString DefaultAspectText()
{
    FString Text;
    for (const char* C = port::DefaultAspect(); *C; C++)
        Text += FString::Printf(TEXT("%c"), static_cast<TCHAR>(*C));
    return Text;
}

static FString DefaultResolutionText()
{
    int X, Y;
    port::DefaultResolution(X, Y);
    return FString::Printf(TEXT("%d X %d"), X, Y);
}

// the host's own size leads its aspect's list when the table lacks it
static FString VideoResolutions(const FString& Aspect)
{
    FString List;
    const FString Own = DefaultResolutionText();
    if (Aspect == DefaultAspectText())
        List = Own;
    for (const auto& Mode : GVideoModes)
    {
        if (Aspect != Mode.Aspect)
            continue;
        for (const auto& Size : Mode.Sizes)
        {
            if (!Size[0])
                break;
            const FString Text = FString::Printf(TEXT("%d X %d"), Size[0], Size[1]);
            if (Text == Own && List == Own)
                continue;
            List += FString::Printf(TEXT("%s%s"), List.Len() ? TEXT(",") : TEXT(""), *Text);
        }
    }
    return List;
}

static FString ReadVideoSetting(const TCHAR* Key, const TCHAR* Default)
{
    FString Value;
    if (!GConfig->GetString(GVideoSection, Key, Value, *VideoIni()))
        Value = Default;
    return Value;
}

// the config cache would write a changed ini to the xbox's override directory, so the file is written here
static void WriteVideoSetting(const TCHAR* Key, const FString& Value)
{
    const FString Path = VideoIni();
    // the cache keeps an old value that reads as the same number ("16:9" and "16:10" both read as 16), so it is
    // cleared first
    GConfig->SetString(GVideoSection, Key, TEXT(""), *Path);
    GConfig->SetString(GVideoSection, Key, *Value, *Path);
    FString Text = FString::Printf(TEXT("[%s]\r\n"), GVideoSection);
    for (const TCHAR* Name : {TEXT("DisplayMode"), TEXT("AspectRatio"), TEXT("ResX"), TEXT("ResY"), TEXT("FrameLimit"), TEXT("VSync"),
             TEXT("FramesAhead")})
    {
        FString Saved;
        if (GConfig->GetString(GVideoSection, Name, Saved, *Path))
            Text += FString::Printf(TEXT("%s=%s\r\n"), Name, *Saved);
    }
    appSaveStringToFile(Text, *Path);
}

void UPortClient::SetResolution(INT X, INT Y)
{
    if (X < 320 || Y < 240 || !Viewports.Num() || !Engine->GRenDev)
        return;
    Engine->GRenDev->SetRes(Viewports[0], X, Y, 1, 0, 1);
    UpdateViewports();
}

// applies what the last session saved. the window opens at the saved size, so only the rest is set here.
void UPortClient::LoadVideoSettings()
{
    FrameLimit = appAtoi(*ReadVideoSetting(TEXT("FrameLimit"), TEXT("0")));
    port::gfx::SetFramesAhead(appAtoi(*ReadVideoSetting(TEXT("FramesAhead"), TEXT("1"))));
    port::gfx::SetVSync(ReadVideoSetting(TEXT("VSync"), TEXT("ON")) == TEXT("ON"));
    if (ReadVideoSetting(TEXT("DisplayMode"), TEXT("WINDOWED")) == TEXT("FULLSCREEN"))
        port::gfx::SetFullscreen(true);
}

FString UPortClient::GetVideoSetting(const FString& Key)
{
    if (Key == TEXT("DisplayMode"))
        return port::gfx::IsFullscreen() ? TEXT("FULLSCREEN") : TEXT("WINDOWED");
    if (Key == TEXT("AspectRatio"))
        return ReadVideoSetting(TEXT("AspectRatio"), *DefaultAspectText());
    if (Key == TEXT("Resolution"))
        return FString::Printf(TEXT("%d X %d"), WindowedViewportX, WindowedViewportY);
    if (Key == TEXT("FrameLimit"))
        return FrameLimit ? FString::Printf(TEXT("%d"), FrameLimit) : FString(TEXT("UNLIMITED"));
    if (Key == TEXT("VSync"))
        return ReadVideoSetting(TEXT("VSync"), TEXT("ON"));
    if (Key == TEXT("FramesAhead"))
        return ReadVideoSetting(TEXT("FramesAhead"), TEXT("1"));
    return TEXT("");
}

void UPortClient::SetVideoSetting(const FString& Key, const FString& Value)
{
    if (Key == TEXT("DisplayMode"))
    {
        port::gfx::SetFullscreen(Value == TEXT("FULLSCREEN"));
        WriteVideoSetting(TEXT("DisplayMode"), Value);
    }
    else if (Key == TEXT("AspectRatio"))
    {
        WriteVideoSetting(TEXT("AspectRatio"), Value);
    }
    else if (Key == TEXT("Resolution"))
    {
        const INT X = appAtoi(*Value);
        const INT Split = Value.InStr(TEXT("X"));
        const INT Y = Split >= 0 ? appAtoi(*Value.Mid(Split + 1)) : 0;
        SetResolution(X, Y);
        WriteVideoSetting(TEXT("ResX"), FString::Printf(TEXT("%d"), X));
        WriteVideoSetting(TEXT("ResY"), FString::Printf(TEXT("%d"), Y));
    }
    else if (Key == TEXT("FrameLimit"))
    {
        FrameLimit = appAtoi(*Value);
        WriteVideoSetting(TEXT("FrameLimit"), FString::Printf(TEXT("%d"), FrameLimit));
    }
    else if (Key == TEXT("VSync"))
    {
        port::gfx::SetVSync(Value == TEXT("ON"));
        WriteVideoSetting(TEXT("VSync"), Value);
    }
    else if (Key == TEXT("FramesAhead"))
    {
        port::gfx::SetFramesAhead(appAtoi(*Value));
        WriteVideoSetting(TEXT("FramesAhead"), Value);
    }
}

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
    // port: the size the game draws at, as "SETRES 1280x720"; the window scales the image to fit
    if (ParseCommand(&Str, TEXT("SETRES")))
    {
        const INT X = appAtoi(Str);
        const TCHAR* Text = appStrchr(Str, 'x');
        if (!Text)
            Text = appStrchr(Str, 'X');
        const INT Y = Text ? appAtoi(Text + 1) : 0;
        SetResolution(X, Y);
        return 1;
    }
    // port: what the video options menu reads and changes. GET answers with the value as the menu shows it.
    if (ParseCommand(&Str, TEXT("PORTVIDEO")))
    {
        if (ParseCommand(&Str, TEXT("GET")))
        {
            Ar.Log(*GetVideoSetting(Trimmed(Str)));
            return 1;
        }
        if (ParseCommand(&Str, TEXT("SET")))
        {
            FString Key;
            if (ParseToken(Str, Key, 0))
                SetVideoSetting(Key, Trimmed(Str));
            return 1;
        }
        // whether the options menu offers video options at all
        if (ParseCommand(&Str, TEXT("AVAILABLE")))
        {
            Ar.Log(TEXT("1"));
            return 1;
        }
        // whether the game options menu offers the frames ahead setting
        if (ParseCommand(&Str, TEXT("FRAMESAHEAD")))
        {
            Ar.Log(port::gfx::FramesAheadAvailable() ? TEXT("1") : TEXT("0"));
            return 1;
        }
        if (ParseCommand(&Str, TEXT("RESOLUTIONS")))
        {
            Ar.Log(*VideoResolutions(Trimmed(Str)));
            return 1;
        }
        // the value restore defaults picks, which follows the host's screen
        if (ParseCommand(&Str, TEXT("DEFAULT")))
        {
            const FString Key = Trimmed(Str);
            if (Key == TEXT("DisplayMode"))
                Ar.Log(TEXT("WINDOWED"));
            else if (Key == TEXT("AspectRatio"))
                Ar.Log(*DefaultAspectText());
            else if (Key == TEXT("Resolution"))
                Ar.Log(*DefaultResolutionText());
            else if (Key == TEXT("FrameLimit"))
                Ar.Log(TEXT("UNLIMITED"));
            else if (Key == TEXT("VSync"))
                Ar.Log(TEXT("ON"));
            else if (Key == TEXT("FramesAhead"))
                Ar.Log(TEXT("1"));
            return 1;
        }
        return 0;
    }
    if (ParseCommand(&Str, TEXT("TOGGLEFULLSCREEN")))
    {
        port::gfx::SetFullscreen(!port::gfx::IsFullscreen());
        return 1;
    }
    return UClient::Exec(Cmd, Ar);
}

// as the xbox's 0x00237dd8: pads no view owns are read here, views marked for removal go, and the views draw
// with fullscreen menus over the plain ones, presenting after the last
void UPortClient::Tick()
{
    if (port::QuitRequested() && !GIsRequestingExit)
        appRequestExit(0);
    // the pc's window messages, which its main loop ran between frames
    if (bPCControls && Viewports.Num())
        static_cast<UPortViewport*>(Viewports[0])->PumpPCMessages();

    for (INT Pad = 0; Pad < 4; Pad++)
    {
        UBOOL bOwned = 0;
        for (INT i = 0; i < Viewports.Num(); i++)
        {
            if (Viewports[i]->GamePadIndex == Pad)
                bOwned = 1;
        }
        if (bOwned)
            continue;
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
            if (!bDrawingFullscreenMenu && Viewport->SizeX == WindowedViewportX && Viewport->SizeY == WindowedViewportY && Viewports.Num() > 1)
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
    RunExecSequence(Engine);
    RunAutoTest(Engine, Viewports.Num() ? Viewports[0] : nullptr);
    RunAiTrace(Viewports.Num() ? Viewports[0] : nullptr);

    // port: the frame rate limit sleeps out the rest of each frame's time
    if (FrameLimit > 0)
    {
        const DOUBLE Target = LastFrameEnd + 1.0 / FrameLimit;
        const DOUBLE Now = appSeconds();
        if (Now < Target)
            appSleep(static_cast<FLOAT>(Target - Now));
    }
    LastFrameEnd = appSeconds();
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

// each save is a folder under UDATA in the save root; its name is hex so any save name is a legal folder name
static FString SaveFolderName(const FString& Name)
{
    FString Out;
    for (const TCHAR* C = *Name; *C; C++)
        Out += FString::Printf(TEXT("%02x"), static_cast<BYTE>(*C));
    return Out;
}

static FString SaveNameFromFolder(const FString& Folder)
{
    FString Out;
    const TCHAR* C = *Folder;
    while (C[0] && C[1])
    {
        const TCHAR Pair[3] = {C[0], C[1], 0};
        const TCHAR Char[2] = {static_cast<TCHAR>(strtol(Pair, nullptr, 16)), 0};
        Out += Char;
        C += 2;
    }
    return Out;
}

static const TCHAR* const GSaveFolder = TEXT("UDATA");

// containers are relative to the save root, as the game's callers expect
static FString SaveContainer(const FString& Folder)
{
    return FString(GSaveFolder) * *Folder;
}

static FString SaveHostPath(const FString& Container)
{
    return FString(*GSys->SavePath) * *Container;
}

static TArray<FString> FindSaveFolders()
{
    return GFileManager->FindFiles(*(SaveHostPath(GSaveFolder) * TEXT("*")), 0, 1);
}

UBOOL UPortClient::CreateSaveContainer(FString Name, FString& Container)
{
    Container = SaveContainer(SaveFolderName(Name));
    return GFileManager->MakeDirectory(*SaveHostPath(Container), 1);
}

UBOOL UPortClient::GetSaveContainer(FString Name, FString& Container)
{
    const FString Folder = SaveFolderName(Name);
    TArray<FString> Found = FindSaveFolders();
    for (INT i = 0; i < Found.Num(); i++)
    {
        if (appStricmp(*Found[i], *Folder) == 0)
        {
            Container = SaveContainer(Folder);
            return 1;
        }
    }
    return 0;
}

UBOOL UPortClient::GetSavesAndContainers(FString Path, TArray<FString>& Saves, TArray<FString>& Containers)
{
    TArray<FString> Found = FindSaveFolders();
    for (INT i = 0; i < Found.Num(); i++)
    {
        const FString Name = SaveNameFromFolder(Found[i]);
        if (appStrnicmp(*Name, *Path, Path.Len()) == 0)
        {
            Saves.AddItem(Name);
            Containers.AddItem(SaveContainer(Found[i]));
        }
    }
    return 1;
}

UBOOL UPortClient::DeleteSaveAndContainer(FString Name)
{
    const FString Host = SaveHostPath(SaveContainer(SaveFolderName(Name)));
    TArray<FString> Files = GFileManager->FindFiles(*(Host * TEXT("*")), 1, 0);
    for (INT i = 0; i < Files.Num(); i++)
        GFileManager->Delete(*(Host * *Files[i]), 0, 1);
    return GFileManager->DeleteDirectory(*Host);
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

// the xbox stick response at 0x23830d: dead zone, then eight (x, y) pairs, then exponent and scale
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

// as the xbox's 0x00235c22: frees the controllers that viewports claim, for pad selection to run again
void UPortClient::DisassociateViewportPads()
{
    // the pc's client has none: its one view keeps the keyboard and mouse
    if (bPCControls)
        return;
    for (INT i = 0; i < Viewports.Num(); i++)
    {
        UViewport* Viewport = Viewports[i];
        if (Viewport->GamePadIndex < 0xfb)
        {
            for (INT j = 0; j < 16; j++)
                Pads[Viewport->GamePadIndex].Buttons[j] = 0;
            Viewport->GamePadIndex -= 5;
        }
        else
        {
            Viewport->GamePadIndex = 0xff;
        }
    }
}

// port: the host pointer in this view's canvas pixels. a view no pad holds yet gets only the position, so the menu
// under it is in step before the click that claims it.
void UPortViewport::UpdateMouse(UPortClient::FPad* State, FLOAT DeltaSeconds)
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    port::MouseState Mouse;
    port::ReadMouse(&Mouse);
    if (bIgnoreInput)
        return;
    if (Mouse.Inside)
    {
        FLOAT X = Mouse.X * Client->WindowedViewportX - Unknown88;
        const FLOAT Y = Mouse.Y * Client->WindowedViewportY - Unknown8C;
        // the 2D is laid out in a 4:3 width and re-anchored on a wide screen
        if (Canvas && Canvas->pCanvasUtil)
            X = Canvas->pCanvasUtil->PortScreenToLayoutX(X, Y);
        if (X != WindowsMouseX || Y != WindowsMouseY)
            Client->Engine->MousePosition(this, Mouse.Buttons, X, Y);
    }
    if (!State)
        return;
    // keys 1, 2 and 4 are the left, right and middle buttons; 236 and 237 the wheel. 1 presses, 5 releases.
    static const struct { INT Bit; BYTE Key; } Buttons[] = {
        {port::MOUSE_Left, 1}, {port::MOUSE_Right, 2}, {port::MOUSE_Middle, 4},
    };
    for (const auto& Button : Buttons)
    {
        const UBOOL bDown = (Mouse.Buttons & Button.Bit) != 0;
        if (bDown == ((State->MouseButtons & Button.Bit) != 0))
            continue;
        State->MouseButtons ^= Button.Bit;
        // a left click on a menu's A, B, X or Y hint is that pad button
        INT PadKey = 0;
        if (Button.Bit == port::MOUSE_Left && bDown && GMenuPadHintAt && GMenuPadHintAt(this, WindowsMouseX, WindowsMouseY, PadKey))
            State->HintKey = PadKey;
        if (Button.Bit == port::MOUSE_Left && State->HintKey)
        {
            Client->Engine->InputEvent(this, State->HintKey, bDown ? 1 : 5, DeltaSeconds);
            if (!bDown)
                State->HintKey = 0;
            continue;
        }
        Client->Engine->InputEvent(this, Button.Key, bDown ? 1 : 5, DeltaSeconds);
    }
    for (INT i = 0; i < abs(Mouse.Wheel); i++)
    {
        const BYTE Key = Mouse.Wheel > 0 ? 236 : 237;
        Client->Engine->InputEvent(this, Key, 1, DeltaSeconds);
        Client->Engine->InputEvent(this, Key, 5, DeltaSeconds);
    }
}

// the xbox pad read at 0x2384b7. an unclaimed view (above 0xfa) is claimed by the first pad with a button down;
// a pad that was just let go (marked as its index minus 5) must release every button before it claims again.
void UPortViewport::UpdateInput(UBOOL Reset, FLOAT DeltaSeconds)
{
    if (!Input->Viewport || !Actor || !Actor->PlayerInput)
        return;
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    // the pc release: the keyboard and mouse as its windows viewport read them. a controller still plays as pad 0.
    if (Client->bPCControls)
        UpdatePCInput(Reset, DeltaSeconds);
    if (GamePadIndex > 0xfa)
    {
        for (INT Index = 0; Index < 4; Index++)
        {
            const BYTE Released = static_cast<BYTE>(Index - 5);
            UBOOL bPressed = 0;
            if (port::PadConnected(Index))
            {
                port::PadState Probe;
                port::ReadPad(Index, &Probe);
                bPressed = Probe.Digital != 0;
                for (INT i = 0; i < 8 && !bPressed; i++)
                    bPressed = Probe.Analog[i] != 0;
                // port: a click claims the view for pad 0, as a button would
                if (Index == 0 && !bPressed)
                {
                    port::MouseState Mouse;
                    port::ReadMouse(&Mouse);
                    bPressed = Mouse.Buttons != 0;
                }
                if (bPressed && GamePadIndex != Released)
                    GamePadIndex = static_cast<BYTE>(Index);
            }
            if (GamePadIndex < 0xfb)
            {
                memset(Client->Pads[Index].Buttons, 0, sizeof(Client->Pads[Index].Buttons));
                break;
            }
            if (GamePadIndex == Released && !bPressed)
                GamePadIndex = 0xff;
        }
    }
    // port: the pc build's windows mouse path drives the menus. the pointer belongs to the view pad 0 plays, or to the
    // first view while no pad holds it. a host without a pointer has none, as on the xbox: otherwise the console puts
    // the menu's mouse back over the old item every tick and pad focus never moves.
    if (!Client->bPCControls)
    {
        bWindowsMouseAvailable = port::HasPointer() && (GamePadIndex == 0 || (GamePadIndex >= 4 && Client->Viewports[0] == this));
        if (bWindowsMouseAvailable)
            UpdateMouse(GamePadIndex == 0 ? &Client->Pads[0] : nullptr, DeltaSeconds);
    }
    // port: which pad the view listens to, for logs from hardware
    static BYTE LoggedPad = 0xfe;
    if (GamePadIndex != LoggedPad)
    {
        GLog->Logf(TEXT("PortInput: view pad index %u"), static_cast<unsigned>(GamePadIndex));
        LoggedPad = GamePadIndex;
    }
    if (GamePadIndex >= 4)
        return;
    UPortClient::FPad& State = Client->Pads[GamePadIndex];
    UPlayerInput* Player = Actor->PlayerInput;

    port::PadState Pad;
    port::ReadPad(GamePadIndex, &Pad);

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

        BYTE& Previous = State.Buttons[Key];
        if (!Previous)
        {
            if (!bDown)
                continue;
            // only one dpad direction at a time
            if (Key >= 8 && Key < 12 && (State.Buttons[8] || State.Buttons[9] || State.Buttons[10] || State.Buttons[11]))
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
    State.LeftStick = FVector(Pad.LeftX * Scale, Pad.LeftY * Scale, 0.f);
    State.RightStick = FVector(Pad.RightX * Scale, Pad.RightY * Scale, 0.f);

    Player->JoyMaxTimerX += DeltaSeconds;
    Player->JoyMaxTimerY += DeltaSeconds;
    Player->JoyMaxTimerU += DeltaSeconds;
    Player->JoyMaxTimerV += DeltaSeconds;

    FVector Left = State.LeftStick;
    FVector Direction = FVector(Left.X, Left.Y, 0.f).SafeNormal();
    FLOAT X = Left.X, Y = Left.Y;
    ApplyStickCurve(X, Direction.X, Player->JoyResponseCurveX, Player->JoyDeadZone, Player->JoyTimeToMaxX, &Player->JoyMaxTimerX, Player->JoyAccelX, Player->JoySensitivityXY);
    ApplyStickCurve(Y, Direction.Y, Player->JoyResponseCurveY, Player->JoyDeadZone, Player->JoyTimeToMaxY, &Player->JoyMaxTimerY, Player->JoyAccelY, Player->JoySensitivityXY);
    // port: a key drops the stick from full to zero in one frame, where a real stick passes through small values on
    // its way back; the menus need one of those to see the release, so a release sends one zero
    const UBOOL bLeftMoved = X != 0.f || Y != 0.f;
    if ((bLeftMoved || State.bLeftSent) && !bIgnoreInput)
    {
        Client->Engine->InputEvent(this, 0xf0, 8, X);
        Client->Engine->InputEvent(this, 0xf1, 8, Y);
    }
    State.bLeftSent = bLeftMoved;

    FVector Right = State.RightStick;
    Direction = FVector(Right.X, Right.Y, 0.f).SafeNormal();
    FLOAT U = Right.X, V = Right.Y;
    // port: the host can shape the look itself; the game's sensitivity still scales it
    float LookX, LookY;
    if (port::LookResponse(Right.X, Right.Y, DeltaSeconds, LookX, LookY))
    {
        U = LookX * Player->JoySensitivityUV;
        V = LookY * Player->JoySensitivityUV;
    }
    else
    {
        ApplyStickCurve(U, Direction.X, Player->JoyResponseCurveU, Player->JoyDeadZone, Player->JoyTimeToMaxU, &Player->JoyMaxTimerU, Player->JoyAccelU, Player->JoySensitivityUV);
        ApplyStickCurve(V, Direction.Y, Player->JoyResponseCurveV, Player->JoyDeadZone, Player->JoyTimeToMaxV, &Player->JoyMaxTimerV, Player->JoyAccelV, Player->JoySensitivityUV);
    }
    const UBOOL bRightMoved = U != 0.f || V != 0.f;
    if ((bRightMoved || State.bRightSent) && !bIgnoreInput)
    {
        Client->Engine->InputEvent(this, 0xe8, 8, U);
        Client->Engine->InputEvent(this, 0xe9, 8, V);
    }
    State.bRightSent = bRightMoved;
}

UBOOL UPortViewport::IsFullscreen()
{
    // the xbox's is always full screen; the pc's tells, and its menus and mouse capture follow
    return PCControls() ? port::gfx::IsFullscreen() : 1;
}

// as the pc's 0x111070e0: captured, the pointer is hidden and held in the window and only its motion counts. a capture
// for the focus only waits for the window to have it.
void UPortViewport::SetMouseCapture(UBOOL Capture, UBOOL Clip, UBOOL FocusOnly)
{
    if (!PCControls() || (FocusOnly && !port::HasFocus(nullptr)))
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
        }
        if (Actor)
            Input->ResetInput();
    }

    // as ResizeViewport (0x11107fe0): a windowed view has the windows mouse, and going full screen captures the mouse,
    // where the menus draw their own pointer and move it by the mouse axes
    const INT bFullscreen = port::gfx::IsFullscreen() ? 1 : 0;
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
                port::gfx::SetFullscreen(!port::gfx::IsFullscreen());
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
    FLOAT X = Mouse.X * Client->WindowedViewportX - Unknown88;
    const FLOAT Y = Mouse.Y * Client->WindowedViewportY - Unknown8C;
    // the 2D is laid out in a 4:3 width and re-anchored on a wide screen
    if (Canvas && Canvas->pCanvasUtil)
        X = Canvas->pCanvasUtil->PortScreenToLayoutX(X, Y);
    if (X != WindowsMouseX || Y != WindowsMouseY)
        Client->Engine->MousePosition(this, Mouse.Buttons, X, Y);
}

// the pc's windows viewport (0x11105ec0) takes SETMOUSE, which a menu sends to put the pointer on the widget it focuses,
// by moving the windows cursor there; the WM_MOUSEMOVE that follows tells the engine. port: the host pointer stays where
// it is (wayland lets no program move it), and the engine is told at once.
UBOOL UPortViewport::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    const TCHAR* Str = Cmd;
    if (PCControls() && ParseCommand(&Str, TEXT("SETMOUSE")))
    {
        const INT X = appAtoi(Str);
        while (appIsDigit(*Str) || *Str == '-')
            Str++;
        while (*Str == ' ' || *Str == '\t')
            Str++;
        const INT Y = appAtoi(Str);
        if (!bIgnoreInput)
            static_cast<UPortClient*>(GetOuter())->Engine->MousePosition(this, PCMouseButtons, (FLOAT)X, (FLOAT)Y);
        return 1;
    }
    return UViewport::Exec(Cmd, Ar);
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
    float MotionX, MotionY;
    port::ReadMouseMotion(MotionX, MotionY);
    const INT ChangedButtons = Mouse.Buttons ^ PCMouseButtons;
    PCMouseButtons = Mouse.Buttons;
    if (bIgnoreInput)
        return;

    // port: one event a frame for each axis carries the frame's motion, where directinput sent one per reading. the
    // bindings add them up, so it comes to the same.
    if (DeltaSeconds > 0.f)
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
        const int Held = port::KeyHeld(Key);
        if (Held < 0)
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

void UPortViewport::ResizeViewport(DWORD BlitFlags, INT NewX, INT NewY, INT NewFullscreen)
{
    UClient* Client = static_cast<UClient*>(GetOuter());
    SizeX = NewX;
    SizeY = NewY;
    Client->WindowedViewportX = NewX;
    Client->WindowedViewportY = NewY;
    Client->FullscreenViewportX = NewX;
    Client->FullscreenViewportY = NewY;
}

void UPortViewport::OpenWindow(DWORD ParentWindow, UBOOL Temporary, INT NewX, INT NewY, INT OpenX, INT OpenY)
{
    UPortClient* Client = static_cast<UPortClient*>(GetOuter());
    RenDev = Client->Engine->GRenDev;
    if (ParentWindow == 1)
        return;
    // port: the window opens at the size the video options saved
    int DefaultX, DefaultY;
    port::DefaultResolution(DefaultX, DefaultY);
    const INT ResX = Max(320, appAtoi(*ReadVideoSetting(TEXT("ResX"), *FString::Printf(TEXT("%d"), DefaultX))));
    const INT ResY = Max(240, appAtoi(*ReadVideoSetting(TEXT("ResY"), *FString::Printf(TEXT("%d"), DefaultY))));
    if (!RenDev->Init() || !RenDev->SetRes(this, ResX, ResY, 1, 0, 1))
        GError->Logf(TEXT("Couldn't create render device!"));
    else
    {
        Client->LoadVideoSettings();
        if (GIsRunning)
            Actor->XLevel->DetailChange(RenDev->SuperHighDetailActors ? 2 : (RenDev->HighDetailActors != 0));
    }
    // the pc's view keeps pad 0, which the viewport's constructor gave it
    if (Client->bPCControls)
        return;
    // as the xbox's 0x00238b71: the first pad pressed claims the view, unless the command line names one
    INT Index = INDEX_NONE;
    Client->Viewports.FindItem(this, Index);
    GamePadIndex = 0xff;
    INT Pad = 0;
    if (Parse(appCmdLine(), *FString::Printf(TEXT("VP%d="), Index), Pad))
        GamePadIndex = (BYTE)Pad;
}

// InternalConstruct skips abstract classes without a word
static_assert(!std::is_abstract_v<UPortClient> && !std::is_abstract_v<UPortViewport>);
