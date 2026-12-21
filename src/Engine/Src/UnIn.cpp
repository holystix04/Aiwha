#include "EngineClasses.h"
#include "UnEngineGlobals.h"

#define CPP_PROPERTY(Name) static_cast<INT>(reinterpret_cast<BYTE*>(&this->Name) - reinterpret_cast<BYTE*>(static_cast<UObject*>(this)))

// 0x00477ac8. the time since the last input tick, set by UViewport::ReadInput.
DOUBLE GInputDeltaTime = 0.0;

// 0x000af150. the level time is passed in; nothing passes while a level loads.
static void UpdateInputDeltaTime(DOUBLE Time)
{
    static DOUBLE LastTime = -1.0; // 0x004311c8
    if (LastTime >= 0.0)
    {
        GInputDeltaTime = Time - LastTime;
        if (GIsLoadingLevel || GInputDeltaTime < 0.0)
            GInputDeltaTime = 0.0;
    }
    else
    {
        GInputDeltaTime = 0.0;
    }
    LastTime = Time;
}

void UViewport::ReadInput(FLOAT DeltaSeconds)
{
    if (DeltaSeconds != -1.f)
    {
        UpdateInput(0, DeltaSeconds);
        UpdateInputDeltaTime(GUnknown462110);
    }
    Input->ReadInput(DeltaSeconds, *GLog);
}

// pc 0x103de950. windrv.dll's window procedure calls it on each mouse button pressed and on the
// last one let go; the engine's MouseDelta takes 8 as the first press and 0x10 as the last release.
UBOOL UViewport::SetDrag(UBOOL NewDrag)
{
    const UBOOL Was = bDragging;
    bDragging = NewDrag;
    if (GIsRunning)
    {
        UClient* Client = static_cast<UClient*>(GetOuter());
        if (NewDrag && !Was)
            Client->Engine->MouseDelta(this, 8, 0.f, 0.f);
        else if (!NewDrag && Was)
            Client->Engine->MouseDelta(this, 0x10, 0.f, 0.f);
    }
    return Was;
}

INT UInput::FKeyTimer::Update(INT State, FLOAT InDelta, FLOAT HoldDelay, FLOAT DoubleTapTime)
{
    if (State == 8)
        return 8;
    INT Result = 0;
    if (Hold == 0.f)
    {
        if (State == 1)
        {
            Hold = HoldDelay > 0.f ? HoldDelay : -1.f;
            Result = 1;
        }
    }
    else if (Hold > 0.f)
    {
        if (State == 0)
        {
            Hold = static_cast<FLOAT>(Hold - GInputDeltaTime);
            Result = Hold < 0.f ? 3 : 2;
        }
        else if (State == 5)
        {
            // let go before the hold delay: a tap, or a double tap inside the tap time
            Hold = 0.f;
            if (Tap > 0.f)
            {
                Result = 7;
                Tap = 0.f;
            }
            else
            {
                Result = 6;
                Tap = DoubleTapTime;
            }
        }
    }
    else
    {
        if (State == 0)
        {
            Result = 2;
        }
        else if (State == 5)
        {
            Result = 5;
            Hold = 0.f;
        }
    }
    Tap = static_cast<FLOAT>(Tap - GInputDeltaTime);
    return Result;
}

INT UInput::FKeyTimer::GetState() const
{
    if (Hold == 0.f)
        return 0;
    if (Hold < 0.f)
        return 1;
    return 3;
}

UInput::FInputReplay::~FInputReplay()
{
    if (Ar)
        delete Ar;
    Ar = NULL;
}

// 0x000af666
void PlayerCalcView(APlayerController* Player, AActor*& ViewActor, FVector& CameraLocation, FRotator& CameraRotation)
{
    struct { AActor* ViewActor; FVector CameraLocation; FRotator CameraRotation; } Parms;
    static FName NAME_PlayerCalcView(TEXT("PlayerCalcView"), FNAME_Intrinsic);
    Parms.ViewActor = ViewActor;
    Parms.CameraLocation = CameraLocation;
    Parms.CameraRotation = CameraRotation;
    Player->ProcessEvent(Player->FindFunctionChecked(NAME_PlayerCalcView), &Parms);
    ViewActor = Parms.ViewActor;
    CameraLocation = Parms.CameraLocation;
    CameraRotation = Parms.CameraRotation;
}

// 0x000af779. both builds import the file from disk as a text buffer in the transient package (the pc's is
// engine 0x103deb80); this used to load it as a package object, which finds nothing.
void UViewport::ExecMacro(const TCHAR* Filename, FOutputDevice& Ar)
{
    UTextBuffer* Text = static_cast<UTextBuffer*>(UFactory::StaticImportObject(Actor->XLevel, UTextBuffer::StaticClass(), UObject::GetTransientPackage(), NAME_None, 0, Filename, nullptr, nullptr, nullptr, GWarn));
    if (!Text)
    {
        Ar.Logf(NAME_ExecWarning, LocalizeError(TEXT("FileNotFound"), TEXT("Core")), Filename);
        return;
    }
    Text->AddToRoot();
    GLog->Logf(TEXT("Execing %s"), Filename);
    const TCHAR* Data = *Text->Text;
    TCHAR Line[256];
    while (ParseLine(&Data, Line, 256, 0))
        Exec(Line, Ar);
    Text->RemoveFromRoot();
    delete Text;
}

// 0x000af510. the xbox also serializes an object at +0x6c, between Console and Canvas, which has no member here.
void UViewport::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    Ar << Console << Canvas << RenDev << Input;
}

// 0x000af873. each line written to the viewport is also handed to the player's interaction master as a message,
// its event number passed as the message life, before it goes to the log. both builds do this (the pc's is
// engine 0x103ddf20); the port's viewport used to only log.
void UViewport::Serialize(const TCHAR* Text, EName Event)
{
    if (InteractionMaster)
        InteractionMaster->MasterProcessMessage(FString(Text), static_cast<FLOAT>(Event));
    GLog->Serialize(Text, Event);
}

// 0x000afdf7. faithful bug: LANSPEED stores into ConfiguredInternetSpeed, as the xbox does.
UBOOL UViewport::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    if (Input && Input->Exec(Cmd, Ar))
        return 1;
    if (RenDev && RenDev->Exec(Cmd, Ar))
        return 1;

    UClient* Client = static_cast<UClient*>(GetOuter());
    ULevel* XLevel = Actor->XLevel;
    ALevelInfo* LevelInfo = Actor->Level;
    if (ParseCommand(&Cmd, TEXT("CHECKPAD")))
    {
        GLog->Log(CheckPad() ? TEXT("CheckPad Found") : TEXT("CheckPad NOT Found"));
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("ISFULLSCREEN")))
    {
        Ar.Log(IsFullscreen() ? TEXT("true") : TEXT("false"));
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("GETPING")))
    {
        Ar.Log(TEXT("0"));
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("INJECT")))
    {
        UNetDriver* Driver = XLevel->NetDriver;
        if (Driver && Driver->ServerConnection)
        {
            Ar.Logf(TEXT("Injecting: %s"), Cmd);
            Driver->ServerConnection->Logf(TEXT("%s"), Cmd);
        }
        return 1;
    }
    const UBOOL bNetSpeed = ParseCommand(&Cmd, TEXT("NETSPEED"));
    const UBOOL bLanSpeed = !bNetSpeed && ParseCommand(&Cmd, TEXT("LANSPEED"));
    if (bNetSpeed || bLanSpeed)
    {
        const INT Speed = appAtoi(Cmd);
        UNetDriver* Driver = XLevel->NetDriver;
        if (Speed < 1800)
            return 1;
        const FLOAT Time = LevelInfo->TimeSeconds;
        APlayerController* Player = Actor;
        if (Time < Player->NextSpeedChange || Time == Player->NextSpeedChange)
            return 1;
        // both builds wait 15 seconds between changes, and save the speed to UPlayer's own config
        if (LevelInfo->NetMode != 0)
            Player->NextSpeedChange = Time + 15.f;
        UPlayer* Defaults = static_cast<UPlayer*>(UPlayer::StaticClass()->GetDefaultObject());
        Defaults->ConfiguredInternetSpeed = Speed;
        Defaults->SaveConfig(0x4000);
        if (!Driver || !Driver->ServerConnection)
            return 1;
        UNetConnection* Connection = Driver->ServerConnection;
        if (!!Connection->URL.HasOption(TEXT("LAN")) != bLanSpeed)
            return 1;
        Connection->CurrentNetSpeed = Min(Speed, Driver->MaxClientRate);
        CurrentNetSpeed = Connection->CurrentNetSpeed;
        Connection->Logf(TEXT("NETSPEED %i"), Speed);
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("SHOWALL")))
    {
        for (INT i = 0; i < XLevel->Actors.Num(); i++)
            if (XLevel->Actors[i])
                XLevel->Actors[i]->bHidden = 0;
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("REPORT")))
    {
        FStringOutputDevice Report;
        Report.Log(TEXT("Report:\r\n"));
        Report.Logf(TEXT("   %s, %s\r\n"), *GBuildLabel, TEXT("Jan 25 2005"));
        Report.Logf(TEXT("   Player class: %s\r\n"), Actor->GetClass()->GetName());
        Report.Logf(TEXT("   URL: %s\r\n"), *XLevel->URL.String());
        Report.Logf(TEXT("   Location: %i %i %i\r\n"), static_cast<INT>(Actor->Location.X), static_cast<INT>(Actor->Location.Y), static_cast<INT>(Actor->Location.Z));
        if (!LevelInfo->Game)
        {
            Report.Log(TEXT("   Network client\r\n"));
        }
        else
        {
            Report.Logf(TEXT("   Game class: %s\r\n"), LevelInfo->Game->GetClass()->GetName());
            // %i with a double, as the xbox passes it
            Report.Logf(TEXT("   Difficulty: %i\r\n"), static_cast<INT>(LevelInfo->Game->GameDifficulty));
        }
        // both builds put the report on the clipboard (the xbox's is an empty stub); nothing is logged
        appClipboardCopy(*Report);
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("SHOT")))
    {
        RenDev->TakeScreenshot(Cmd, this, SizeX, SizeY);
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("SHOWACTORS")))
    {
        if (LevelInfo->NetMode != 0)
            return 0;
        Actor->ShowFlags |= 8;
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("HIDEACTORS")))
    {
        if (LevelInfo->NetMode != 0)
            return 0;
        Actor->ShowFlags &= ~8;
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("RMODE")))
    {
        if (LevelInfo->NetMode != 0)
            return 0;
        const INT Mode = appAtoi(Cmd);
        if (Mode >= 1)
            Actor->RendMap = Mode;
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("BUMP"))) { Client->BumpmappingQuality = static_cast<BYTE>(appAtoi(Cmd)); return 1; }
    if (ParseCommand(&Cmd, TEXT("FRAMEFX"))) { Client->FrameFXDisabled = !Client->FrameFXDisabled; return 1; }
    if (ParseCommand(&Cmd, TEXT("NOHUD"))) { Client->NoHUD = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("HUD"))) { Client->NoHUD = appAtoi(Cmd) == 0; return 1; }
    if (ParseCommand(&Cmd, TEXT("AA"))) { Client->FSAA = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("BLUR"))) { Client->BlurEnabled = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("BLOOMQUALITY")))
    {
        INT Quality = appAtoi(Cmd);
        // anything above 1 becomes 2
        Client->BloomQuality = static_cast<BYTE>(Quality < 0 ? 0 : (Quality > 1 ? 2 : Quality));
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("BLOOM"))) { Client->Bloom = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("BLOOMFILTER"))) { Client->BloomFilter = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("FILMGRAIN"))) { Client->FilmGrain = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("LIGHTOPT"))) { Client->LightOpt = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("HWCULL"))) { Client->HWCull = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("SHADOWS"))) { Client->Shadows = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("SHADOWSPERFRAME"))) { Client->ShadowsPerFrame = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("SHADOWLENGTH"))) { Client->ShadowLength = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("LIGHTENVFLAG"))) { Client->LightEnvFlag = appAtoi(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("DUMPDYNENVLIGHT")))
    {
        INT Count = 0;
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            AActor* Other = Cast<AActor>(GObjObjects[i]);
            if (Other && !Other->bLightDynamicEnv)
                Count++;
        }
        Ar.Logf(TEXT("%d Static Env Only Lights taking up %d bytes"), Count, Count * 0x284);
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("X"))) { Client->X = appAtof(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("Y"))) { Client->Y = appAtof(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("Z"))) { Client->Z = appAtof(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("NODISTORT"))) { Client->NoDistort = appAtoi(Cmd); return 1; }
    if (Parse(Cmd, TEXT("DROPLOD"), Client->DropLODBy))
        return 1;
    if (ParseCommand(&Cmd, TEXT("BUMPSIZE"))) { GCubemapManager->Unknown30 = appAtof(Cmd); return 1; }
    if (ParseCommand(&Cmd, TEXT("REND")))
    {
        if (LevelInfo->NetMode != 0)
            return 0;
        INT* Toggle = nullptr;
        if (ParseCommand(&Cmd, TEXT("DESC"))) Toggle = &Unknown118;
        else if (ParseCommand(&Cmd, TEXT("ANIM"))) Toggle = &Unknown138;
        else if (ParseCommand(&Cmd, TEXT("LIGHT"))) Toggle = &Unknown13C;
        else if (ParseCommand(&Cmd, TEXT("NORMALS"))) Toggle = &Unknown134;
        else if (ParseCommand(&Cmd, TEXT("BONE"))) Toggle = &Unknown12C;
        else if (ParseCommand(&Cmd, TEXT("SKIN"))) Toggle = &Unknown130;
        else if (ParseCommand(&Cmd, TEXT("BOUND"))) Toggle = &Unknown124;
        else if (ParseCommand(&Cmd, TEXT("COLL"))) Toggle = &Unknown128;
        else if (ParseCommand(&Cmd, TEXT("VOLUME")))
        {
            if (ParseCommand(&Cmd, TEXT("ALL")))
            {
                bShowBlockingVolumes = bShowPhysicsVolumes = 1;
                return 1;
            }
            if (ParseCommand(&Cmd, TEXT("NONE")))
            {
                bShowBlockingVolumes = bShowPhysicsVolumes = 0;
                return 1;
            }
            if (ParseCommand(&Cmd, TEXT("BLOCKING")))
            {
                bShowBlockingVolumes = !bShowBlockingVolumes;
                return 1;
            }
            if (!ParseCommand(&Cmd, TEXT("PHYSICS")))
                bShowBlockingVolumes = !bShowBlockingVolumes;
            bShowPhysicsVolumes = !bShowPhysicsVolumes;
            return 1;
        }
        else if (ParseCommand(&Cmd, TEXT("DEFAULT")) || ParseCommand(&Cmd, TEXT("RESET")))
        {
            Unknown118 = Unknown128 = Unknown134 = Unknown12C = 0;
            bShowBlockingVolumes = bShowPhysicsVolumes = 0;
            Unknown14C = 0;
            Unknown150 = 1;
            Unknown124 = 0;
            return 1;
        }
        else
            return 0;
        *Toggle = !*Toggle;
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("SHOW")))
    {
        if (LevelInfo->NetMode != 0)
            return 0;
        static const struct { const TCHAR* Name; DWORD Flag; } ShowFlagNames[] = {
            { TEXT("ACTORS"), 0x8 }, { TEXT("ACTORINFO"), 0x4000000 }, { TEXT("STATICMESHES"), 0x8000 }, { TEXT("TERRAIN"), 0x40000 },
            { TEXT("FOG"), 0x80000 }, { TEXT("SKY"), 0x4 }, { TEXT("CORONAS"), 0x400000 }, { TEXT("PARTICLES"), 0x1000000 },
            { TEXT("BSP"), 0x2000000 }, { TEXT("RADII"), 0x2 }, { TEXT("FLUID"), 0x10000000 }, { TEXT("PROJECTORS"), 0x20000000 },
            { TEXT("FALLBACKMATERIALS"), 0x40000000 }, { TEXT("COLLISION"), 0x80000000 }, { TEXT("KARMA"), 0x8000000 }, { TEXT("KARMAMASS"), 0x2000 },
            { TEXT("COORDS"), 0x10 },
        };
        for (const auto& Entry : ShowFlagNames)
        {
            if (ParseCommand(&Cmd, Entry.Name))
            {
                Actor->ShowFlags ^= Entry.Flag;
                break;
            }
        }
        for (INT i = 0; i < XLevel->Actors.Num(); i++)
            if (XLevel->Actors[i] && XLevel->Actors[i]->bStatic)
                XLevel->Actors[i]->StaticFilterState = 0;
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("ShowCoords")))
    {
        Actor->ShowFlags ^= 0x10;
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("DebugAI")))
    {
        TArray<AActor*> Targets;
        FName Name(NAME_None);
        if (Parse(Cmd, TEXT("Name="), Name))
        {
            for (INT i = 0; i < GObjObjects.Num(); i++)
            {
                APawn* Other = Cast<APawn>(GObjObjects[i]);
                if (Other && !Other->bDeleteMe && Other->GetFName() == Name)
                {
                    Targets.AddUniqueItem(Other);
                    break;
                }
            }
        }
        UClass* Class = nullptr;
        if (ParseObject(Cmd, TEXT("Class="), UClass::StaticClass(), reinterpret_cast<UObject*&>(Class), ANY_PACKAGE))
        {
            for (INT i = 0; i < GObjObjects.Num(); i++)
            {
                AActor* Other = Cast<AActor>(GObjObjects[i]);
                if (Other && !Other->bDeleteMe && (!Class || Other->IsA(Class)))
                    Targets.AddUniqueItem(Other);
            }
        }
        if (Targets.Num() == 0)
        {
            UEngine* FirstEngine = nullptr;
            for (INT i = 0; i < GObjObjects.Num() && !FirstEngine; i++)
                FirstEngine = Cast<UEngine>(GObjObjects[i]);
            if (FirstEngine)
            {
                UGameEngine* GameEngine = Cast<UGameEngine>(GEngine);
                for (AController* C = GameEngine->GLevel->GetLevelInfo()->ControllerList; C; C = C->nextController)
                    if (C->IsAPlayerController() && C->Pawn)
                        Targets.AddUniqueItem(C->Pawn);
            }
        }
        for (INT i = 0; i < Targets.Num(); i++)
        {
            AActor* Target = Targets[i];
            if (Target && (Target->IsA(APawn::StaticClass()) || Target->IsA(AController::StaticClass())))
            {
                APawn* Pawn = Target->IsA(AController::StaticClass()) ? static_cast<AController*>(Target)->Pawn : static_cast<APawn*>(Target);
                FName Dummy(NAME_None);
                if (Pawn)
                {
                    if (Parse(Cmd, TEXT("FOV"), Dummy)) Pawn->bShowFOV = !Pawn->bShowFOV;
                    if (Parse(Cmd, TEXT("Hearing"), Dummy)) Pawn->bShowHearing = !Pawn->bShowHearing;
                    if (Parse(Cmd, TEXT("Pathing"), Dummy)) Pawn->bShowPathing = !Pawn->bShowPathing;
                    if (Parse(Cmd, TEXT("Enemy"), Dummy)) Pawn->bShowEnemy = !Pawn->bShowEnemy;
                    if (Parse(Cmd, TEXT("Focus"), Dummy)) Pawn->bShowFocus = !Pawn->bShowFocus;
                    if (Parse(Cmd, TEXT("Dest"), Dummy)) Pawn->bShowMoveDest = !Pawn->bShowMoveDest;
                    if (Parse(Cmd, TEXT("State"), Dummy)) Pawn->bShowStateTint = !Pawn->bShowStateTint;
                    if (Parse(Cmd, TEXT("All"), Dummy))
                        Pawn->bShowFOV = Pawn->bShowHearing = Pawn->bShowPathing = Pawn->bShowEnemy = Pawn->bShowFocus = Pawn->bShowMoveDest = Pawn->bShowStateTint = 1;
                    if (Parse(Cmd, TEXT("None"), Dummy))
                        Pawn->bShowFOV = Pawn->bShowHearing = Pawn->bShowPathing = Pawn->bShowEnemy = Pawn->bShowFocus = Pawn->bShowMoveDest = Pawn->bShowStateTint = 0;
                }
            }
            FName Dummy2(NAME_None);
            if (Parse(Cmd, TEXT("Stimuli"), Dummy2))
                Actor->ShowFlags ^= 2;
        }
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("CINEMATICS")))
    {
        // both builds read any argument as a number and toggle only without one
        if (appStrlen(Cmd))
            CinematicsMode = appAtoi(Cmd);
        else
            CinematicsMode = !CinematicsMode;
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("CINEMATICSRATIO")))
    {
        CinematicsRatio = appAtof(Cmd);
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("FIXEDVISIBILITY")))
    {
        if (LevelInfo->NetMode != 0)
            return 0;
        Actor->UseFixedVisibility = !Actor->UseFixedVisibility;
        if (Actor->UseFixedVisibility)
        {
            Actor->FixedLocation = Actor->Location;
            Actor->FixedRotation = Actor->Rotation;
            // both builds hand the script the controller as the starting view actor
            AActor* ViewActor = Actor;
            PlayerCalcView(Actor, ViewActor, Actor->FixedLocation, Actor->FixedRotation);
        }
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("TOGGLEREFRAST")))
    {
        bRefRast = !bRefRast;
        RenDev->SetRes(this, SizeX, SizeY, IsFullscreen(), 0, 1);
        return 1;
    }
    if (ParseCommand(&Cmd, TEXT("EXEC")))
    {
        TCHAR Filename[1024];
        if (ParseToken(Cmd, Filename, 1024, 0))
            ExecMacro(Filename, Ar);
        return 1;
    }
    if (Console && Console->ScriptConsoleExec(Cmd, Ar, Actor->Pawn))
        return 1;
    return UPlayer::Exec(Cmd, Ar);
}

BYTE UInput::FInputReplay::Start(const TCHAR* Name, BYTE bRecord, const TCHAR* InMapName, FOutputDevice& InAr)
{
    if (Ar)
    {
        if (bRecording)
        {
            InAr.Logf(TEXT("Already recording: %s"), *Filename);
            return 0;
        }
        InAr.Logf(TEXT("Already replaying: %s"), *Filename);
        return 0;
    }
    Filename = (GOutDir * Name) + TEXT(".rep");
    Ar = bRecord ? GFileManager->CreateFileWriter(*Filename, 0, GLogDetail) : GFileManager->CreateFileReader(*Filename, 0, GLogDetail);
    if (!Ar)
    {
        InAr.Logf(TEXT("Cannot %s file %s"), bRecord ? TEXT("create") : TEXT("open"), *Filename);
        return 0;
    }

    bRecording = bRecord;
    bHasEvent = 0;
    Frame = 0;
    // the header: an id, a version and the map
    INT Id = 0;
    INT Version = 0;
    FString Map;
    if (bRecord)
    {
        Id = 0x55524550;
        Version = 0x62b4c;
        Map = InMapName;
    }
    Ar->Serialize(&Id, 4);
    Ar->Serialize(&Version, 4);
    if (Id != 0x55524550 || Version != 0x62b4c)
    {
        GWarn->Logf(NAME_Error, TEXT("Invalid replay file: ID = %X, Version = %d"), Id, Version);
        Stop();
        return 0;
    }
    *Ar << Map;
    if (Ar && !bRecording)
    {
        MapName = Map;
        if (Ar->IsLoading())
            NextType = 0;
        Ar->Serialize(&NextType, 1);
    }
    appRandInit(1);
    appSRandInit(1);
    return 1;
}

UBOOL UInput::FInputReplay::Stop()
{
    if (Ar)
        delete Ar;
    Ar = NULL;
    NextType = 0;
    bPaused = 0;
    bHasEvent = 0;
    return 1;
}

UBOOL UInput::FInputReplay::Sync(FLOAT& DeltaSeconds)
{
    if (Ar)
    {
        if (bRecording)
        {
            NextType = 10;
            INT Random = appRand();
            if (Ar->IsLoading())
                NextType = 0;
            Ar->Serialize(&NextType, 1);
            Ar->Serialize(&DeltaSeconds, 4);
            Ar->Serialize(&Random, 2);
            Ar->Flush();
        }
        else
        {
            if (NextType != 10)
            {
                GLog->Logf(NAME_Error, TEXT("Replay sync error, frame %d"), Frame);
                Stop();
                return 0;
            }
            const SWORD Random = static_cast<SWORD>(appRand());
            SWORD Recorded;
            Ar->Serialize(&DeltaSeconds, 4);
            Ar->Serialize(&Recorded, 2);
            if (Unknown18 > 0)
                Unknown18--;
            if (Ar->IsLoading())
                NextType = 0;
            Ar->Serialize(&NextType, 1);
            if (NextType == 11)
            {
                FString Skipped;
                *Ar << Skipped;
                if (Ar->IsLoading())
                    NextType = 0;
                Ar->Serialize(&NextType, 1);
            }
            if (Recorded != Random && Frame > 0)
            {
                GLog->Logf(NAME_Error, TEXT("Replay random-number inconsistency, frame %d"), Frame);
                Frame = -Frame;
            }
        }
    }
    Frame += Frame < 0 ? -1 : 1;
    return 1;
}

UBOOL UInput::FInputReplay::ReadEvent(INT* Event, UBOOL bAll)
{
    if (!Ar)
        return 0;
    if (bRecording)
    {
        // writes the event
        if (Ar->IsLoading())
            Event[0] = 0;
        Ar->Serialize(&Event[0], 1);
        if (Ar->IsLoading())
            Event[1] = 0;
        Ar->Serialize(&Event[1], 1);
        if (Event[0] == 8 || Event[0] == 9)
            Ar->Serialize(&Event[2], 4);
        return 1;
    }
    if (Ar->AtEnd())
    {
        Stop();
        return 0;
    }
    if (NextType == 0 || NextType == 10 || (!bAll && NextType == 9))
    {
        bHasEvent = 0;
        return 0;
    }
    Event[0] = NextType;
    if (Ar->IsLoading())
        Event[1] = 0;
    Ar->Serialize(&Event[1], 1);
    if (Event[0] == 8 || Event[0] == 9)
        Ar->Serialize(&Event[2], 4);
    else
        Event[2] = 0;
    if (Ar->IsLoading())
        NextType = 0;
    Ar->Serialize(&NextType, 1);
    bHasEvent = 1;
    return 1;
}

UInput::UInput()
{
    InputKeys = static_cast<UEnum*>(StaticFindObjectChecked(UEnum::StaticClass(), ANY_PACKAGE, TEXT("EInputKey")));
}

void UInput::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << InputKeys;
}

void UInput::StaticInitInput()
{
    FArchive ArDummy;

    // the alias struct
    UStruct* AliasStruct = new(StaticClass(), TEXT("Alias")) UStruct(nullptr);
    AliasStruct->PropertiesSize = sizeof(FAlias);
    // port: the members need 8-byte alignment on 64-bit targets
    AliasStruct->MinAlignment = alignof(FAlias);
    new(AliasStruct, TEXT("Alias"), RF_Public) UNameProperty(static_cast<INT>(offsetof(FAlias, Alias)), TEXT(""), CPF_Config);
    new(AliasStruct, TEXT("Command"), RF_Public) UStrProperty(static_cast<INT>(offsetof(FAlias, Command)), TEXT(""), CPF_Config);
    AliasStruct->Link(ArDummy, 0);

    // the alias list and a binding per key, named without the IK_
    UInput* Default = nullptr;
    UStructProperty* AliasesProperty = new(StaticClass(), TEXT("Aliases"), RF_Public)
        UStructProperty(static_cast<INT>(reinterpret_cast<BYTE*>(&Default->Aliases) - reinterpret_cast<BYTE*>(static_cast<UObject*>(Default))),
            TEXT("Aliases"), CPF_Config, AliasStruct);
    AliasesProperty->ArrayDim = ARRAY_COUNT(Default->Aliases);
    UEnum* Keys = static_cast<UEnum*>(StaticFindObjectChecked(UEnum::StaticClass(), ANY_PACKAGE, TEXT("EInputKey")));
    for (INT i = 1; i < ARRAY_COUNT(Default->Bindings); i++)
    {
        if (Keys->Names[i] != NAME_None)
        {
            const INT Offset = static_cast<INT>(reinterpret_cast<BYTE*>(&Default->Bindings[i]) - reinterpret_cast<BYTE*>(static_cast<UObject*>(Default)));
            new(StaticClass(), FName(*Keys->Names[i] + 3, FNAME_Add), RF_Public) UStrProperty(Offset, TEXT("RawKeys"), CPF_Config);
        }
    }
    StaticClass()->Link(ArDummy, 0);
    StaticClass()->GetDefaultObject()->LoadConfig(1);
}

UInput::FInputProperties* UInput::GetInputProperties(UClass* Class, FMemCache::FCacheItem*& Item)
{
    const QWORD CacheId = static_cast<QWORD>(Class ? Class->GetIndex() : 0) * 256 + 0x1f;
    FInputProperties* Result = reinterpret_cast<FInputProperties*>(GCache.Get(CacheId, Item, 16));
    if (!Result)
    {
        INT Count = 0;
        for (TFieldIterator<UProperty> It(Class); It; ++It)
        {
            if (It->PropertyFlags & CPF_Input)
                Count++;
        }
        Result = reinterpret_cast<FInputProperties*>(GCache.Create(CacheId, Item,
            static_cast<INT>(offsetof(FInputProperties, Properties) + Count * sizeof(UProperty*)), 16));
        Result->Num = Count;
        UProperty** Out = Result->Properties;
        for (TFieldIterator<UProperty> It(Class); It; ++It)
        {
            if (It->PropertyFlags & CPF_Input)
                *Out++ = *It;
        }
    }
    return Result;
}

void UInput::Init(UViewport* InViewport)
{
    Viewport = InViewport;
    ResetInput();
    GLog->Logf(NAME_Init, TEXT("Input system initialized for %s"), Viewport->GetName());
}

UBOOL UInput::Process(FOutputDevice& Ar, INT iKey, INT State, FLOAT InDelta, BYTE bExec)
{
    UPlayerInput* PlayerInput = Viewport->Actor->PlayerInput;
    const INT NewState = KeyTimers[iKey].Update(State, InDelta, PlayerInput->ButtonHoldDelay, PlayerInput->DoubleTapThreshold);
    if (!bExec || !NewState || !Bindings[iKey].Len())
        return 0;

    Unknown38 = 0.0;
    Action = NewState;
    Delta = InDelta;
    ExecInputCommands(*Bindings[iKey], Ar);
    // a tap or double tap also releases, and a long hold also holds
    if (NewState == 6 || NewState == 7 || NewState == 3)
    {
        Action = NewState == 3 ? 2 : 5;
        Unknown38 = 0.0;
        Delta = InDelta;
        ExecInputCommands(*Bindings[iKey], Ar);
    }
    Action = 0;
    Unknown38 = 0.0;
    Delta = 0.f;
    return 1;
}

void UInput::DirectAxis(INT iKey, FLOAT Length, FLOAT InDelta)
{
    Process(*GLog, iKey, 8, Length, 1);
}

void UInput::ReadInput(FLOAT DeltaSeconds, FOutputDevice& Ar)
{
    if (!GIsRunning)
        return;
    FMemCache::FCacheItem* Item = nullptr;
    FInputProperties* Properties = GetInputProperties(Viewport->Actor->GetClass(), Item);
    if (DeltaSeconds > 0.f)
    {
        for (INT i = 0; i < 255; i++)
            Process(*GLog, i, 0, DeltaSeconds, 1);
        // played back input
        if (Replay.Ar && !Replay.bRecording)
        {
            INT Event[3];
            while (Replay.ReadEvent(Event, 0))
                GEngine->InputEvent(Viewport, Event[1], Event[0], *reinterpret_cast<FLOAT*>(&Event[2]));
        }
    }
    else
    {
        for (INT i = 0; i < Properties->Num; i++)
        {
            if (Cast<UFloatProperty>(Properties->Properties[i]))
                *reinterpret_cast<FLOAT*>(reinterpret_cast<BYTE*>(Viewport->Actor) + Properties->Properties[i]->Offset) = 0.f;
        }
    }
    Item->Unlock();
}

void UInput::ResetInput()
{
    for (INT i = 0; i < ARRAY_COUNT(KeyTimers); i++)
        KeyTimers[i] = FKeyTimer();
    for (TFieldIterator<UByteProperty> It(Viewport->Actor->GetClass()); It; ++It)
    {
        if (It->PropertyFlags & CPF_Input)
            *(reinterpret_cast<BYTE*>(Viewport->Actor) + It->Offset) = 0;
    }
    for (TFieldIterator<UFloatProperty> It(Viewport->Actor->GetClass()); It; ++It)
    {
        if (It->PropertyFlags & CPF_Input)
            *reinterpret_cast<FLOAT*>(reinterpret_cast<BYTE*>(Viewport->Actor) + It->Offset) = 0.f;
    }
    Unknown38 = 0.0;
    Action = 0;
    Delta = 0.f;
    Viewport->UpdateInput(1, 0.f);
}

const TCHAR* UInput::GetKeyName(INT Key) const
{
    if (Key >= 0 && Key < 255 && appStrlen(*InputKeys->Names[Key]) > 3)
        return *InputKeys->Names[Key] + 3;
    return TEXT("");
}

const TCHAR* UInput::GetLocalizedKeyName(INT Key)
{
    if (Key < 0 || Key >= 255)
        return TEXT("");
    TCHAR* Result = appStaticString1024();
    appStrncpy(Result, Viewport->GetLocalizedKeyName(static_cast<BYTE>(Key)), 1024);
    if (!appStrcmp(Result, TEXT("UNKNOWN")))
        appStrncpy(Result, GetKeyName(Key), 1024);
    return appStrupr(Result);
}

UBOOL UInput::FindKeyName(const TCHAR* KeyName, INT& iKey) const
{
    TCHAR Temp[256];
    appSprintf(Temp, TEXT("IK_%s"), KeyName);
    FName Name(Temp, FNAME_Find);
    if (Name == NAME_None)
        return 0;
    return InputKeys->Names.FindItem(Name, iKey);
}

BYTE* UInput::FindButtonName(UObject* Object, const TCHAR* ButtonName) const
{
    FName Button(ButtonName, FNAME_Find);
    if (Button == NAME_None)
        return nullptr;
    FMemCache::FCacheItem* Item;
    FInputProperties* Properties = GetInputProperties(Object->GetClass(), Item);
    INT i;
    for (i = 0; i < Properties->Num; i++)
    {
        if (Properties->Properties[i]->GetFName() == Button && Cast<UByteProperty>(Properties->Properties[i]))
            break;
    }
    Item->Unlock();
    if (i < Properties->Num)
        return reinterpret_cast<BYTE*>(Object) + Properties->Properties[i]->Offset;
    return nullptr;
}

FLOAT* UInput::FindAxisName(UObject* Object, const TCHAR* ButtonName) const
{
    FName Axis(ButtonName, FNAME_Find);
    if (Axis == NAME_None)
        return nullptr;
    FMemCache::FCacheItem* Item;
    FInputProperties* Properties = GetInputProperties(Object->GetClass(), Item);
    INT i;
    for (i = 0; i < Properties->Num; i++)
    {
        if (Properties->Properties[i]->GetFName() == Axis && Cast<UFloatProperty>(Properties->Properties[i]))
            break;
    }
    Item->Unlock();
    if (i < Properties->Num)
        return reinterpret_cast<FLOAT*>(reinterpret_cast<BYTE*>(Object) + Properties->Properties[i]->Offset);
    return nullptr;
}

void UInput::ExecInputCommands(const TCHAR* Cmd, FOutputDevice& Ar)
{
    TCHAR Line[256];
    while (ParseLine(&Cmd, Line, ARRAY_COUNT(Line)))
    {
        const TCHAR* Str = Line;
        // OnDown and OnUp only run while the named key is down or up, and end the binding
        INT KeyState;
        if (ParseCommand(&Str, TEXT("OnDown")))
            KeyState = 1;
        else
            KeyState = ParseCommand(&Str, TEXT("OnUp")) ? 0 : -1;
        if (KeyState >= 0)
        {
            FString KeyName;
            INT Key;
            if (!ParseToken(Str, KeyName, 0) || !FindKeyName(*KeyName, Key) || KeyDown(Key) != KeyState)
                continue;
        }

        UBOOL bViewport;
        UBOOL bRun = 1;
        if (ParseCommand(&Str, TEXT("OnRelease")))
            bViewport = bRun = Action == 5;
        else if (ParseCommand(&Str, TEXT("OnPressHold")))
            bViewport = bRun = Action == 3;
        else if (ParseCommand(&Str, TEXT("OnTap")))
            bViewport = bRun = Action == 6;
        else if (ParseCommand(&Str, TEXT("OnDoubleTap")))
            bViewport = bRun = Action == 7;
        else
            bViewport = Action == 1;
        if (bRun)
        {
            if (bViewport)
                Viewport->Exec(Str, Ar);
            else
                Exec(Str, Ar);
        }
        if (KeyState >= 0)
            return;
    }
}

UBOOL UInput::Exec(const TCHAR* Str, FOutputDevice& Ar)
{
    TCHAR Temp[256];
    static UBOOL InAlias = 0; // 0x00477bbc

    // the xbox reads Viewport->Actor only once a command matches: a new split viewport runs commands before Input->Init
    if (ParseCommand(&Str, TEXT("BUTTON")))
    {
        // the controller's button, or its pawn's
        if (Viewport->Actor && ParseToken(Str, Temp, ARRAY_COUNT(Temp), 0))
        {
            BYTE* Button = FindButtonName(Viewport->Actor, Temp);
            if (!Button && Viewport->Actor->Pawn)
                Button = FindButtonName(Viewport->Actor->Pawn, Temp);
            if (Button)
            {
                if (Action == 1)
                    *Button = 1;
                else if (Action == 5 && *Button)
                    *Button = 0;
                return 1;
            }
        }
        Ar.Log(TEXT("Bad Button command"));
        return 1;
    }
    if (ParseCommand(&Str, TEXT("PULSE")))
    {
        if (Viewport->Actor && ParseToken(Str, Temp, ARRAY_COUNT(Temp), 0))
        {
            BYTE* Button = FindButtonName(Viewport->Actor, Temp);
            if (!Button && Viewport->Actor->Pawn)
                Button = FindButtonName(Viewport->Actor->Pawn, Temp);
            if (Button)
            {
                if (Action == 1)
                    *Button = 1;
                return 1;
            }
        }
        Ar.Log(TEXT("Bad Button command"));
        return 1;
    }
    if (ParseCommand(&Str, TEXT("TOGGLE")))
    {
        BYTE* Button;
        if (Viewport->Actor && ParseToken(Str, Temp, ARRAY_COUNT(Temp), 0) && (Button = FindButtonName(Viewport->Actor, Temp)) != nullptr)
        {
            if (Action == 1)
                *Button ^= 0x80;
            return 1;
        }
        Ar.Log(TEXT("Bad Toggle command"));
        return 1;
    }
    if (ParseCommand(&Str, TEXT("AXIS")))
    {
        FLOAT* Axis;
        if (Viewport->Actor && ParseToken(Str, Temp, ARRAY_COUNT(Temp), 0) && (Axis = FindAxisName(Viewport->Actor, Temp)) != nullptr)
        {
            FLOAT Speed = 1.f;
            if (!Parse(Str, TEXT("SPEEDBASE="), Speed))
                Parse(Str, TEXT("SPEED="), Speed);
            if (Action == 8)
                Speed *= Delta;
            else if (Action != 2)
                return 1;
            *Axis += Speed;
            return 1;
        }
        Ar.Logf(TEXT("%s Bad Axis command"), Str);
        return 1;
    }
    if (ParseCommand(&Str, TEXT("COUNT")))
    {
        BYTE* Count;
        if (Viewport->Actor && ParseToken(Str, Temp, ARRAY_COUNT(Temp), 0) && (Count = FindButtonName(Viewport->Actor, Temp)) != nullptr)
        {
            (*Count)++;
            return 1;
        }
        Ar.Logf(TEXT("%s Bad Count command"), Str);
        return 1;
    }
    if (ParseCommand(&Str, TEXT("KEYNAME")))
    {
        Ar.Log(GetKeyName(appAtoi(Str)));
        return 1;
    }
    if (ParseCommand(&Str, TEXT("LOCALIZEDKEYNAME")))
    {
        Ar.Log(GetLocalizedKeyName(appAtoi(Str)));
        return 1;
    }
    if (ParseCommand(&Str, TEXT("KEYBINDING")))
    {
        INT Key;
        if (FindKeyName(Str, Key) && Bindings[Key].Len())
            Ar.Log(*Bindings[Key]);
        return 1;
    }
    if (ParseCommand(&Str, TEXT("BINDKEY")))
    {
        FString KeyName;
        INT Key;
        if (ParseToken(Str, KeyName, 0) && FindKeyName(*KeyName, Key))
            Bindings[Key] = Str;
        return 1;
    }

    // an alias runs its command as a binding
    if (!InAlias && ParseToken(Str, Temp, ARRAY_COUNT(Temp), 0))
    {
        FName Name(Temp, FNAME_Find);
        if (Name != NAME_None)
        {
            for (INT i = 0; i < ARRAY_COUNT(Aliases); i++)
            {
                if (Aliases[i].Alias == Name)
                {
                    InAlias = 1;
                    ExecInputCommands(*Aliases[i].Command, Ar);
                    InAlias = 0;
                    return 1;
                }
            }
        }
    }
    return 0;
}

BYTE UInput::KeyDown(INT i)
{
    return KeyTimers[Clamp(i, 0, 254)].GetState() != 0;
}

INT UInput::FindKeyForBinding(const TCHAR* Command)
{
    for (INT i = 0; i < 255; i++)
    {
        if (!appStricmp(*Bindings[i], Command))
            return i;
    }
    return 0;
}

UBOOL UInput::FindKeysForBinding(const TCHAR* Command, TArray<INT>& Keys)
{
    UBOOL Found = 0;
    for (INT i = 0; i < 255; i++)
    {
        if (!appStricmp(*Bindings[i], Command))
        {
            Keys.AddItem(i);
            Found = 1;
        }
    }
    return Found;
}

UBOOL UViewport::Lock(BYTE* HitData, INT* HitSize)
{
    LockTime = GUnknown462110;
    FrameCount++;
    bHitTesting = HitData != nullptr;
    RI = RenDev->Lock(this, HitData, HitSize);
    Unknown188 = (Actor && Actor->RendMap == 8) ? 16 : 1;
    return RI != nullptr;
}

void UViewport::Unlock()
{
    RenDev->Unlock(RI);
}

void UViewport::Present()
{
    RenDev->Present(this);
    Unknown7C = 0;
    LastUpdateTime = LockTime;
}
