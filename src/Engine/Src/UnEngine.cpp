#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnRender.h"

FMemStack           GEngineMem;
FMemCache           GCache;
UEngine*            GEngine;
UCubemapManager*    GCubemapManager;
UAudioSubsystem*    GAudioSubsystem;
UBOOL (*GMenuPadHintAt)(UViewport* Viewport, FLOAT X, FLOAT Y, INT& PadKey) = nullptr;
UTexture* (*GPortKeyIcon)(UHelmet* Helmet, INT Key) = nullptr;
const TCHAR* (*GPortKeyName)(INT Key) = nullptr;
const TCHAR* (*GPortKeyNote)(INT Key) = nullptr;
const FPortAimAssist* GPortAimAssist = nullptr;
const TCHAR* GPortConsoleName = nullptr;

const TCHAR* PortConsoleText(const TCHAR* Text, FString& Buffer)
{
    if (!GPortConsoleName || !Text || !appStrfind(Text, TEXT("xbox")))
        return Text;
    Buffer = TEXT("");
    for (const TCHAR* P = Text; *P;)
    {
        if (appStrnicmp(P, TEXT("xbox"), 4) == 0)
        {
            Buffer += GPortConsoleName;
            P += 4;
        }
        else
        {
            const TCHAR One[2] = {*P++, 0};
            Buffer += One;
        }
    }
    return *Buffer;
}
UBOOL               GIMuseStarted;
ALevelInfo*         GIMuseLevelInfo;
APawn*              GIMusePlayerPawn;
FStatGraph*         GStatGraph;
FCoronaRender       GCoronas;
FTempLineBatcher*   GTempLineBatcher;
UGlobalTempObjects* GGlobalTempObjects;
UBOOL               GIsLoadingLevel;
UBOOL               GUseFrontEnd;

// 0x000a3fe2
void UEngine::Init()
{
    FURL::StaticInit();
    GEngineMem.Init(65536);
    GCache.Init(CacheSizeMegs * 1024 * 1024, 4096);
    if (!GStatGraph)
        GStatGraph = new FStatGraph;
    if (!GTempLineBatcher)
        GTempLineBatcher = new FTempLineBatcher;
    Cylinder = new(GetTransientPackage()) UPrimitive;
    Cylinder->AddToRoot();
    GGlobalTempObjects = new(GetTransientPackage()) UGlobalTempObjects;
    GLog->Logf(NAME_Init, TEXT("Unreal engine initialized"));
}

void UEngine::Destroy()
{
    RemoveFromRoot();
    Audio = nullptr;
    Client = nullptr;
    FURL::StaticExit();
    GEngineMem.Exit();
    GCache.Exit(1);
    if (GStatGraph)
    {
        delete GStatGraph;
        GStatGraph = nullptr;
    }
    if (GTempLineBatcher)
    {
        delete GTempLineBatcher;
        GTempLineBatcher = nullptr;
    }
    Super::Destroy();
}

UBOOL UEngine::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (GSys && GSys->Exec(Cmd, Ar))
        return 1;
    if (UObject::StaticExec(Cmd, Ar))
        return 1;
    if (GCache.Exec(Cmd, Ar))
        return 1;
    if (GExec && GExec->Exec(Cmd, Ar))
        return 1;
    // the client's commands
    if (Client && Client->Exec(Cmd, Ar))
        return 1;
    if (Audio && Audio->Exec(Cmd, Ar))
        return 1;
    if (GStatGraph && GStatGraph->Exec(Cmd, Ar))
        return 1;

    if (ParseCommand(&Cmd, TEXT("FLUSH")))
    {
        Flush(1);
        Ar.Log(TEXT("Flushed engine caches"));
    }
    else if (ParseCommand(&Cmd, TEXT("STAT")))
    {
        if (ParseCommand(&Cmd, TEXT("DEFAULT")) || ParseCommand(&Cmd, TEXT("RESET")))
        {
            GEngineStats.Unknown0 = 0;
            GEngineStats.Unknown4 = 0;
            GEngineStats.Unknown1 = 0;
            GEngineStats.Unknown2 = 0;
            GEngineStats.Unknown5 = 0;
            GEngineStats.Unknown3 = 0;
            GStats = FStats();
            GStats.Clear();
        }
        else if (ParseCommand(&Cmd, TEXT("AVG")))
            GStats.Unknown4 = appAtof(Cmd);
        else if (ParseCommand(&Cmd, TEXT("PEAK")))
            GStats.Unknown1 = !GStats.Unknown1;
        else if (ParseCommand(&Cmd, TEXT("HIST")))
            GStats.Unknown2 = !GStats.Unknown2;
        else if (ParseCommand(&Cmd, TEXT("FPS")))
            GEngineStats.Unknown2 = !GEngineStats.Unknown2;
        else if (ParseCommand(&Cmd, TEXT("PAWNS")))
            GEngineStats.Unknown3 = !GEngineStats.Unknown3;
        else if (ParseCommand(&Cmd, TEXT("MAIN")))
            GEngineStats.Unknown1 = !GEngineStats.Unknown1;
        else if (ParseCommand(&Cmd, TEXT("HIGH")))
            GEngineStats.Unknown4 = !GEngineStats.Unknown4;
        else if (ParseCommand(&Cmd, TEXT("MEM")))
            GEngineStats.Unknown0 = !GEngineStats.Unknown0;
        else if (ParseCommand(&Cmd, TEXT("NET")))
            GEngineStats.Unknown5 = !GEngineStats.Unknown5;
        else if (FStatRecord* Record = FStatRecord::Main().FindStat(Cmd, true))
            Record->DWORD20 = Record->DWORD20 ? 0 : ~0u;
    }
    else if (ParseCommand(&Cmd, TEXT("CRACKURL")))
    {
        FURL URL(nullptr, Cmd, TRAVEL_Absolute);
        if (URL.Valid)
        {
            Ar.Logf(TEXT("     Protocol: %s"), *URL.Protocol);
            Ar.Logf(TEXT("         Host: %s"), *URL.Host);
            Ar.Logf(TEXT("         Port: %i"), URL.Port);
            Ar.Logf(TEXT("          Map: %s"), *URL.Map);
            Ar.Logf(TEXT("   NumOptions: %i"), URL.Op.Num());
            for (INT i = 0; i < URL.Op.Num(); i++)
                Ar.Logf(TEXT("     Option %i: %s"), i, *URL.Op[i]);
            Ar.Logf(TEXT("       Portal: %s"), *URL.Portal);
            Ar.Logf(TEXT("       String: '%s'"), *URL.String());
        }
        else
        {
            Ar.Logf(TEXT("BAD URL"));
        }
    }
    else if (ParseCommand(&Cmd, TEXT("TVSAFEZONE")))
    {
        GEngineStats.Unknown6 = !GEngineStats.Unknown6;
    }
    else
    {
        return 0;
    }
    return 1;
}

void UEngine::Flush(UBOOL AllowPrecache)
{
    GCache.Flush();
    if (Client)
        Client->Flush(AllowPrecache);
}

// 0x000a3b24
void UEngine::UpdateGamma()
{
    if (Client)
        Client->UpdateGamma();
}

void UEngine::InitAudio()
{
    if (UseSound && GIsClient && !ParseParam(appCmdLine(), TEXT("NOSOUND")))
    {
        UClass* AudioClass = StaticLoadClass(UAudioSubsystem::StaticClass(), nullptr, TEXT("ini:Engine.Engine.AudioDevice"), nullptr, LOAD_NoFail, nullptr);
        Audio = static_cast<UAudioSubsystem*>(StaticConstructObject(AudioClass));
        if (!Audio->Init())
        {
            GLog->Logf(NAME_Error, TEXT("Audio initialization failed."));
            delete Audio;
            Audio = nullptr;
        }
    }
}

UBOOL UEngine::Key(UViewport* Viewport, BYTE iKey, TCHAR Unicode)
{
    if (GIsRunning && Client->InteractionMaster)
        return Client->InteractionMaster->MasterProcessKeyType(Viewport, iKey, Unicode);
    return 0;
}

UBOOL UEngine::InputEvent(UViewport* Viewport, INT iKey, INT State, FLOAT Delta)
{
    if (!GIsRunning)
        return 0;
    if (Client->InteractionMaster && Client->InteractionMaster->MasterProcessKeyEvent(Viewport, iKey, State, Delta))
        return 1;
    return Viewport->Input->Process(*GLog, iKey, State, Delta, 1);
}

// 0x000a3b36
void UEngine::RestoreGamma()
{
    if (Client)
        Client->RestoreGamma();
}

// 0x00198d20. name invented. the new line starts with an empty history.
static void AddGraphLine(FStatGraph& Graph, const FString& Name, FColor Color, FLOAT YMin, FLOAT YMax)
{
    const INT Index = Graph.Lines.AddZeroed();
    FStatGraphLine& Line = Graph.Lines[Index];
    Line.bHidden = 0;
    Line.History.AddZeroed(256);
    Line.Head = 0;
    Line.Color = Color;
    Line.Name = Name;
    Line.bAutoScale = 0;
    Line.YMin = YMin;
    Line.YMax = YMax;
    Line.Unknown24 = 0.2f;
    Graph.LineMap.Set(*Line.Name, Index);
}

// 0x00199057
void FStatGraph::AddDataPoint(const FString& Name, FLOAT Value, UBOOL bCreate)
{
    INT* Found = LineMap.Find(Name);
    if (!Found)
    {
        if (!bCreate)
            return;
        FColor Color(FGetHSV(static_cast<BYTE>(Lines.Num() * 40 % 255), 0x80, 0xff));
        Color.A = 255;
        // 0x00198fec. the auto scaled form.
        AddGraphLine(*this, Name, Color, 0.f, 0.f);
        Lines[*LineMap.Find(Name)].bAutoScale = 1;
        Found = LineMap.Find(Name);
        if (!Found)
            return;
    }
    FStatGraphLine& Line = Lines[*Found];
    Line.History[Line.Head] = Value;
    if (++Line.Head > 255)
        Line.Head = 0;
    if (Line.bAutoScale)
    {
        Line.YMin = Value < Line.YMin ? Value : Line.YMin;
        Line.YMax = Line.YMax < Value ? Value : Line.YMax;
    }
}

// 0x00199134
UBOOL FStatGraph::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (ParseCommand(&Cmd, TEXT("GRAPH")))
    {
        if (ParseCommand(&Cmd, TEXT("SHOW")))
        {
            bLineGraphHidden = !bLineGraphHidden;
            return 1;
        }
        if (ParseCommand(&Cmd, TEXT("KEY")))
        {
            bKeyHidden = !bKeyHidden;
            return 1;
        }
        if (ParseCommand(&Cmd, TEXT("LOCKSCALE")))
        {
            bLockScale = !bLockScale;
            return 1;
        }
        if (ParseCommand(&Cmd, TEXT("RESCALE")))
        {
            // 0x001982d0. the auto scaled lines measure their whole history again.
            for (INT i = 0; i < Lines.Num(); i++)
            {
                FStatGraphLine& Line = Lines[i];
                if (!Line.bAutoScale)
                    continue;
                Line.YMin = 0.f;
                Line.YMax = 0.f;
                for (INT j = 0; j < 256; j++)
                {
                    Line.YMin = Line.YMin <= Line.History[j] ? Line.YMin : Line.History[j];
                    Line.YMax = Line.YMax < Line.History[j] ? Line.History[j] : Line.YMax;
                }
            }
            return 1;
        }
        if (ParseCommand(&Cmd, TEXT("HIDE")))
        {
            bLineGraphHidden = 1;
            return 1;
        }
        if (ParseCommand(&Cmd, TEXT("UNHIDE")))
        {
            bLineGraphHidden = 0;
            return 1;
        }

        FString RemoveName;
        // 0x001987ff. faithful: a name with no line crashes on the xbox.
        if (Parse(Cmd, TEXT("REMOVESTAT="), RemoveName))
            Lines[*LineMap.Find(RemoveName)].bHidden = 1;
        Parse(Cmd, TEXT("XRANGE="), XRange);
        Parse(Cmd, TEXT("XSIZE="), XSize);
        Parse(Cmd, TEXT("YSIZE="), YSize);
        Parse(Cmd, TEXT("XPOS="), XPos);
        Parse(Cmd, TEXT("YPOS="), YPos);
        Parse(Cmd, TEXT("ALPHA="), BackgroundAlpha);
        Parse(Cmd, TEXT("FILTER="), Filter);
        if (Filter == TEXT("None"))
            Filter = TEXT("");

        FString AddName;
        Parse(Cmd, TEXT("ADDSTAT="), AddName);
        if (FStatRecord* Stat = FStatRecord::Main().FindStat(*AddName, true))
        {
            INT Index;
            if (!LineStats.FindItem(Stat, Index))
            {
                LineStats.AddItem(Stat);
                AddDataPoint(Stat->GetFullName(), Stat->Pad1 * static_cast<FLOAT>(GSecondsPerCycle), 1);
            }
            else
            {
                // faithful: lines are keyed by full name, so a short name with no line crashes on the xbox
                Lines[*LineMap.Find(AddName)].bHidden = 0;
            }
        }
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("BARGRAPH")))
    {
        if (ParseCommand(&Cmd, TEXT("SHOW")))
        {
            bBarGraphShown = !bBarGraphShown;
            return 1;
        }
        if (ParseCommand(&Cmd, TEXT("HIDE")))
        {
            bBarGraphShown = 0;
            return 1;
        }
        if (ParseCommand(&Cmd, TEXT("UNHIDE")))
        {
            bBarGraphShown = 1;
            return 1;
        }
        if (ParseCommand(&Cmd, TEXT("ADDSTAT")))
        {
            FString Name;
            Parse(Cmd, TEXT("="), Name);
            if (FStatRecord* Stat = FStatRecord::Main().FindStat(*Name, true))
            {
                INT Index;
                if (BarStats.FindItem(Stat, Index))
                {
                    BarStats.Remove(Index);
                    BarMap.Remove(*Name);
                }
                BarStats.AddItem(Stat);
                FStatGraphBar Bar = { Stat, 0.f, 0 };
                Parse(Cmd, TEXT("MAX="), Bar.Max);
                Parse(Cmd, TEXT("SMALL="), Bar.Small);
                BarMap.Set(*Name, Bar);
            }
            return 1;
        }
        if (ParseCommand(&Cmd, TEXT("REMOVESTAT")))
        {
            FString Name;
            Parse(Cmd, TEXT("="), Name);
            if (FStatRecord* Stat = FStatRecord::Main().FindStat(*Name, true))
            {
                INT Index;
                if (BarStats.FindItem(Stat, Index))
                {
                    BarStats.Remove(Index);
                    BarMap.Remove(*Name);
                }
                if (BarStats.Num() == 0)
                    bBarGraphShown = 0;
            }
            return 1;
        }
    }
    return 0;
}

// 0x00199616
void FStatGraph::Render(UViewport* Viewport, FRenderInterface* RI)
{
    FCanvasUtil CanvasUtil(&Viewport->RenderTarget, RI);
    UCanvas* Canvas = Viewport->Canvas;
    // port: the canvas width, which is the 4:3 layout width on a wide screen. this runs every frame before the hud.
    Canvas->SetClip(0, 0, Canvas->SizeX, Viewport->SizeY);

    if (!bLineGraphHidden)
    {
        for (INT i = 0; i < LineStats.Num(); i++)
        {
            FStatRecord* Stat = LineStats[i];
            AddDataPoint(Stat->GetFullName(), Stat->Pad1 * static_cast<FLOAT>(GSecondsPerCycle) * 1000.f, 1);
        }

        static UConstantColor* BackgroundColor = nullptr; // 0x004ab4bc
        static UFinalBlend* BackgroundBlend = nullptr;    // 0x004ab4b8
        if (!BackgroundColor)
        {
            BackgroundColor = static_cast<UConstantColor*>(UObject::StaticConstructObject(UConstantColor::StaticClass()));
            BackgroundColor->AddToRoot();
        }
        if (!BackgroundBlend)
        {
            BackgroundBlend = static_cast<UFinalBlend*>(UObject::StaticConstructObject(UFinalBlend::StaticClass()));
            BackgroundBlend->AddToRoot();
        }
        BackgroundColor->Color = FColor(BackgroundAlpha, BackgroundAlpha, BackgroundAlpha, 255);
        BackgroundBlend->Material = BackgroundColor;
        BackgroundBlend->FrameBufferBlending = 1;

        const FPlane White(1.f, 1.f, 1.f, 1.f);
        const FPlane NoFog(0.f, 0.f, 0.f, 0.f);
        Canvas->DrawTile(BackgroundBlend, XPos - 12.f, YPos + 12.f, XSize + 24.f, 0.f - (YSize + 24.f), 0.f, 0.f, 0.f, 0.f, 1.f, White, NoFog);
        if (!bKeyHidden)
            Canvas->DrawTile(BackgroundBlend, XPos + XSize + 20.f, YPos + 12.f, 124.f, 0.f - (YSize + 24.f), 0.f, 0.f, 0.f, 0.f, 1.f, White, NoFog);

        const FLOAT ZeroY = YPos - ZeroYRatio * YSize;
        CanvasUtil.DrawLine(XPos, YPos, XPos, YPos - YSize, FColor(255, 255, 255, 255));
        CanvasUtil.DrawLine(XPos, ZeroY, XPos + XSize, ZeroY, FColor(255, 255, 255, 255));

        const UBOOL bFilter = Filter.Len() > 0;
        auto IsHidden = [&](const FStatGraphLine& Line)
        {
            return Line.bHidden || (bFilter && Line.Name.Caps().InStr(*Filter.Caps()) == INDEX_NONE);
        };

        FLOAT LockedMin = 0.f;
        FLOAT LockedMax = 0.f;
        if (bLockScale)
        {
            for (INT i = 0; i < Lines.Num(); i++)
            {
                if (IsHidden(Lines[i]))
                    continue;
                if (Lines[i].YMin < LockedMin)
                    LockedMin = Lines[i].YMin;
                if (LockedMax < Lines[i].YMax)
                    LockedMax = Lines[i].YMax;
            }
        }

        INT KeyY = 0;
        for (INT i = 0; i < Lines.Num(); i++)
        {
            const FStatGraphLine& Line = Lines[i];
            if (IsHidden(Line))
                continue;

            if (!bKeyHidden)
            {
                TCHAR Text[1024];
                appSprintf(Text, TEXT("%s: %f"), *Line.Name, static_cast<DOUBLE>(Line.YMax));
                Canvas->CurX = XPos + XSize + 32.f;
                Canvas->CurY = YPos - YSize + static_cast<FLOAT>(KeyY);
                Canvas->DrawColor = Line.Color;
                Canvas->WrappedPrintf(Canvas->SmallFont, 0, Text);
            }

            FLOAT ScaleBelow = 1000000000.f;
            FLOAT ScaleAbove = 1000000000.f;
            if (Line.YMin < -0.001f)
                ScaleBelow = 0.f - (ZeroYRatio * YSize) / (bLockScale ? LockedMin : Line.YMin);
            if (Line.YMax > 0.001f)
                ScaleAbove = ((1.f - ZeroYRatio) * YSize) / (bLockScale ? LockedMax : Line.YMax);
            const FLOAT Scale = ScaleAbove < ScaleBelow ? ScaleAbove : ScaleBelow;

            INT Index = Line.Head - 1;
            if (Index == -1)
                Index = 255;
            INT Previous = Index;
            FLOAT PreviousX = XPos + XSize;
            FLOAT X = PreviousX;
            while (X > XPos && Index != Line.Head)
            {
                CanvasUtil.DrawLine(X, ZeroY - Line.History[Index] * Scale, PreviousX, ZeroY - Line.History[Previous] * Scale, Line.Color);
                Previous = Index;
                if (--Index == -1)
                    Index = 255;
                PreviousX = X;
                X -= XSize / XRange;
            }
            KeyY += 10;
        }
    }

    if (bBarGraphShown)
    {
        if (!BarMaterial1 || !BarMaterial2)
        {
            BarMaterial1 = Cast<UMaterial>(UObject::StaticLoadObject(UMaterial::StaticClass(), nullptr, TEXT("Engine.Bar1"), nullptr, 0x4000002, nullptr));
            BarMaterial1->SetFlags(0x4000000);
            BarMaterial2 = Cast<UMaterial>(UObject::StaticLoadObject(UMaterial::StaticClass(), nullptr, TEXT("Engine.Bar2"), nullptr, 0x4000002, nullptr));
            BarMaterial2->SetFlags(0x4000000);
        }

        const INT SizeX = Canvas->Viewport->SizeX;
        const INT SizeY = Canvas->Viewport->SizeY;
        Canvas->DrawColor = FColor(255, 255, 255, 255);
        const INT BarX = SizeX - 270;
        INT Row = SizeY - 40;
        INT BarY = SizeY - 30;

        for (INT i = 0; i < BarStats.Num(); i++)
        {
            FStatRecord* Stat = BarStats[i];
            const FString FullName = Stat->GetFullName();
            const FStatGraphBar* Bar = BarMap.Find(FullName);
            FString Label = FullName;

            FLOAT Value;
            if (Stat->Pad1 == 0)
            {
                Value = static_cast<FLOAT>(Stat->Pad2);
            }
            else
            {
                Value = Stat->Pad1 * static_cast<FLOAT>(GSecondsPerCycle) * 1000.f;
                Label += TEXT(" ms");
            }

            INT Length = Bar->Max == 0.f ? 0 : static_cast<INT>((Value / Bar->Max) * 150.f);
            if (Length < 1)
                Length = 1;
            else if (Length > 255)
                Length = 255;

            Canvas->CurX = static_cast<FLOAT>(SizeX - 280);
            const FLOAT BarTop = static_cast<FLOAT>(BarY);
            Canvas->Font = Canvas->SmallFont;
            Canvas->CurY = BarTop;
            Canvas->DrawTextJustified(2, 0.f, BarTop, static_cast<FLOAT>(SizeX - 280), BarTop + 18.f, TEXT("%s"), *Label);

            const FLOAT RowY = static_cast<FLOAT>(Row);
            Canvas->CurX = static_cast<FLOAT>(BarX);
            Canvas->CurY = RowY;
            Canvas->WrappedPrintf(Canvas->SmallFont, 0, *FString::Printf(TEXT("%f"), static_cast<DOUBLE>(Value)));
            Canvas->CurX = static_cast<FLOAT>(SizeX - 120);
            Canvas->CurY = RowY;
            Canvas->WrappedPrintf(Canvas->SmallFont, 0, *FString::Printf(TEXT("%f"), static_cast<DOUBLE>(Bar->Max)));

            const FPlane Color(Canvas->DrawColor.R * (1.f / 255.f), Canvas->DrawColor.G * (1.f / 255.f), Canvas->DrawColor.B * (1.f / 255.f), Canvas->DrawColor.A * (1.f / 255.f));
            const FPlane NoFog(0.f, 0.f, 0.f, 0.f);
            Canvas->DrawTile(Bar->Small ? BarMaterial1 : BarMaterial2, static_cast<FLOAT>(BarX), BarTop, static_cast<FLOAT>(Length), 12.f, 0.f, 0.f, static_cast<FLOAT>(Length), 12.f, Canvas->Z, Color, NoFog);

            BarY -= 30;
            Row -= 30;
        }

        Canvas->CurX = static_cast<FLOAT>(BarX);
        Canvas->CurY = static_cast<FLOAT>(Row);
        Canvas->WrappedPrintf(Canvas->SmallFont, 0, *FString::Printf(TEXT("Stat Bar Graphs")));
    }
}

void UEngine::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    Ar << Cylinder << Client << Audio << GRenDev;
}

void UGlobalTempObjects::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    if (Ar.IsUnknown12())
        ClearGlobalObjects();
}

void UGlobalTempObjects::ClearGlobalObjects()
{
    for (INT i = 0; i < GlobalObjects.Num(); i++)
        *GlobalObjects[i] = nullptr;
    GlobalObjects.Empty();
}

void UGlobalTempObjects::Destroy()
{
    UObject::Destroy();
    ClearGlobalObjects();
}
