#include <cstdlib>

#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnRender.h"
#include "UnNetBunch.h"
#include "Karma.h"
#include "PortProfile.h"

void KInitActorKarma(AActor* Actor);
void KInitLevelKarma(ULevel* Level);
void KTermLevelKarma(ULevel* Level);
void KTickLevelKarma(ULevel* Level, FLOAT DeltaSeconds);
void KEndLevelTick();
UBOOL KExec(const TCHAR* Cmd, FOutputDevice& Ar);

// 0x000a975c
FArchive& operator<<(FArchive& Ar, FURL& U)
{
    Ar << U.Protocol << U.Host << U.Map << U.Portal << U.Op;
    Ar.Serialize(&U.Port, sizeof(U.Port));
    DWORD Valid = U.Valid;
    Ar.Serialize(&Valid, sizeof(Valid));
    U.Valid = Valid & 1;
    return Ar;
}

/*-----------------------------------------------------------------------------
    ULevelBase.
-----------------------------------------------------------------------------*/

ULevelBase::ULevelBase()
    : URL(nullptr)
{
    Actors.Owner = this;
    Unknown2C = nullptr;
}

void ULevelBase::Destroy()
{
    if (NetDriver)
    {
        delete NetDriver;
        NetDriver = nullptr;
    }
    if (DemoRecDriver)
    {
        delete DemoRecDriver;
        DemoRecDriver = nullptr;
    }
    UObject::Destroy();
}

void ULevelBase::Serialize(FArchive& Ar)
{
    UObject::Serialize(Ar);
    if (Ar.Ver() < 0x99)
    {
        if (!Ar.IsLoading())
            goto Actors;
        Unknown2C = nullptr;
    }
    else
    {
        Ar << Unknown2C;
        if (!Ar.IsLoading())
            goto Actors;
        if (Unknown2C && Unknown2C->GetFName() == FName(TEXT("myLevel"), FNAME_Add))
            Unknown2C = nullptr;
    }
    if (Ar.IsLoading() && !Unknown2C)
        Unknown2C = GetOuter();
Actors:
    if (Ar.Ver() < 0x8b)
    {
        // old packages store the array raw: its count twice, then the elements
        if (!Ar.IsTrans())
        {
            INT Num = Actors.Num();
            INT Max = Num;
            Actors.CountBytes(Ar);
            Ar.Serialize(&Num, sizeof(Num));
            Ar.Serialize(&Max, sizeof(Max));
            if (Ar.IsLoading())
            {
                Actors.Empty(Num);
                Actors.AddZeroed(Num);
            }
            for (INT i = 0; i < Actors.Num(); i++)
                Ar << Actors[i];
        }
    }
    else if (!Ar.IsTrans()) // pc (engine 0x10449515), and the xbox: a transaction leaves the actors out
    {
        Ar << static_cast<TArray<AActor*>&>(Actors);
    }
    Ar << URL;
    if (!Ar.IsLoading() && !Ar.IsSaving())
    {
        Ar << NetDriver;
        Ar << DemoRecDriver;
    }
}

void ULevelBase::NotifyProgress(const TCHAR* Str1, const TCHAR* Str2, FLOAT Seconds)
{
    Engine->SetProgress(Str1, Str2, Seconds);
}

/*-----------------------------------------------------------------------------
    ULevel.
-----------------------------------------------------------------------------*/

ULevel::ULevel()
{
    Unknown1118 = Unknown111C = Unknown1120 = Unknown1124 = 0;
}

void ULevel::Destroy()
{
    if (Hash)
    {
        delete Hash;
        Hash = nullptr;
    }
    for (INT i = 0; i < Unknown1108.Num(); i++)
    {
        FProjectorRenderInfo* Info = static_cast<FProjectorRenderInfo*>(Unknown1108[i]);
        if (--Info->ReferenceCount == 0)
            delete Info;
    }
    if (KarmaWorld && KarmaBridge)
        KTermLevelKarma(this);
    GCoronas.Reset();
    ULevelBase::Destroy();
}

void ULevel::PostLoad()
{
    UObject::PostLoad();
    for (INT i = 0; i < GObjObjects.Num(); i++)
    {
        AActor* Actor = Cast<AActor>(GObjObjects[i]);
        if (!Actor || Actor->GetOuter() != GetOuter())
            continue;
        APlayerController* PC = Cast<APlayerController>(Actor);
        if (!PC || !(PC->ShowFlags & 0x100))
            Actor->XLevel = this;
    }
    if (!GetLevelInfo()->bKNoInit)
        KInitLevelKarma(this);
    Model->BuildRenderData();
}

void ULevel::Serialize(FArchive& Ar)
{
    ULevelBase::Serialize(Ar);
    // the level info's time is written but ignored when read
    FLOAT TimeSeconds = 0.f;
    if (Actors.Num())
        TimeSeconds = GetLevelInfo()->TimeSeconds;
    Ar << Model;
    Ar.Serialize(&TimeSeconds, sizeof(TimeSeconds));
    Ar << FirstDeleted;
    for (INT i = 0; i < 16; i++)
        Ar << TextBlocks[i];
    if (Ar.Ver() > 0x3e)
    {
        Ar << TravelInfo;
    }
    else if (Ar.Ver() >= 0x3d)
    {
        TArray<FString> Keys, Values;
        Ar << Keys << Values;
        TravelInfo = TMap<FString, FString>();
        for (INT i = 0; i < Keys.Num(); i++)
            TravelInfo.Set(Keys[i], Values[i]);
    }
    if (Model && !Ar.IsTrans())
        Ar.Preload(Model);
    if (Ar.IsCountingMem())
    {
        if (Hash)
            Hash->Serialize(Ar);
        StaticMeshBatches.CountBytes(Ar);
        Unknown10F8.CountBytes(Ar);
        for (INT i = 0; i < Unknown10F8.Num(); i++)
            Unknown10F8[i].CountBytes(Ar);
        Unknown1100.CountBytes(Ar);
        for (INT i = 0; i < Unknown1100.Num(); i++)
            Unknown1100[i].CountBytes(Ar);
        Unknown1108.CountBytes(Ar);
        Unknown1110.CountBytes(Ar);
    }
}

void ULevel::Modify(UBOOL DoTransArrays)
{
    UObject::Modify();
    Model->Modify();
}

void ULevel::SetActorCollision(UBOOL bCollision, UBOOL Unknown)
{
    if (bCollision)
    {
        if (Hash)
            return;
        Hash = GNewCollisionHash();
        for (INT i = 0; i < Actors.Num(); i++)
            if (Actors[i] && Actors[i]->bCollideActors)
                Hash->AddActor(Actors[i]);
        return;
    }
    if (!Hash)
        return;
    if (!Unknown)
    {
        for (INT i = 0; i < Actors.Num(); i++)
            if (Actors[i] && Actors[i]->bCollideActors)
                Hash->RemoveActor(Actors[i]);
    }
    delete Hash;
    Hash = nullptr;
}

// 0x00462110 and 0x00462114: the time and delta of the last level tick
FLOAT GUnknown462110;
FLOAT GUnknown462114;

void ULevel::Tick(ELevelTick TickType, FLOAT DeltaSeconds)
{
    ALevelInfo* Info = GetLevelInfo();
    FMemMark MemMark(GMem);
    FMemMark EngineMemMark(GEngineMem);
    // pc (engine 0x1044dac0): the script's runaway counts start again each tick
    GInitRunaway();
    InTick = 1;

    // shadows follow the client's setting
    Info->ShadowsEnabled = GEngine->Client ? GEngine->Client->Shadows : 0;

    // receive what came in
    UBOOL bDemoTick = 0;
    if (DemoRecDriver)
    {
        bDemoTick = static_cast<UDemoRecDriver*>(DemoRecDriver)->UpdateDemoTime(&DeltaSeconds);
        DemoRecDriver->TickDispatch(DeltaSeconds);
        if (DemoRecDriver->ServerConnection)
            TickDemoPlayback(DeltaSeconds);
    }
    if (NetDriver)
    {
        NetDriver->TickDispatch(DeltaSeconds);
        if (NetDriver->ServerConnection)
            TickNetClient(DeltaSeconds);
    }
    if (Hash)
    {
        FPortZone PortHash(PZ_LevelHash);
        Hash->Tick();
    }

    if (DeltaSeconds < 0.0005f || DeltaSeconds >= 0.4f)
        DeltaSeconds = DeltaSeconds < 0.0005f ? 0.0005f : 0.4f;
    if (!GIsBenchmarking)
        DeltaSeconds *= Info->TimeDilation;
    if (!IsPaused())
        Info->TimeSeconds += DeltaSeconds;
    GUnknown462110 = Info->TimeSeconds;
    GUnknown462114 = DeltaSeconds;
    { FPortZone PortTime(PZ_LevelTime); UpdateTime(Info); }

    if (Info->bPlayersOnly)
        TickType = LEVELTICK_ViewportsOnly;
    // a client whose connection isn't open only ticks like a paused level, unless it lost the link and shows that menu
    UBOOL bNoGameTick = TickType == LEVELTICK_TimeOnly || IsPaused();
    if (!bNoGameTick && NetDriver && NetDriver->ServerConnection)
    {
        const INT State = NetDriver->ServerConnection->State;
        if (State != UNetConnection::USOCK_Open && !(State == UNetConnection::USOCK_Closed && Engine->Client->IsLostLinkMenuOpen()))
            bNoGameTick = 1;
    }

    if (bNoGameTick)
    {
        // paused: player controllers with a viewport and actors marked bAlwaysTick still tick
        if (IsPaused())
        {
            NewlySpawned = nullptr;
            INT Updated = 1;
            for (INT i = iFirstDynamicActor; i < Actors.Num(); i++)
            {
                AActor* Actor = Actors[i];
                APlayerController* PC = Cast<APlayerController>(Actor);
                if (PC && Cast<UViewport>(PC->Player))
                {
                    // the local player still reads input while paused, then its axes clear
                    Cast<UViewport>(PC->Player)->ReadInput(DeltaSeconds);
                    PC->PlayerInput->ProcessEvent(PC->PlayerInput->FindFunctionChecked(NAME_PlayerInput), &DeltaSeconds);
                    for (TFieldIterator<UFloatProperty> It(PC->GetClass()); It; ++It)
                    {
                        if (It->PropertyFlags & CPF_Input)
                            *reinterpret_cast<FLOAT*>(reinterpret_cast<BYTE*>(PC) + It->Offset) = 0.f;
                    }
                    PC->bTicked = Ticked;
                }
                else if (Actor)
                {
                    if (Actor->bAlwaysTick && !Actor->bDeleteMe)
                        Actor->Tick(DeltaSeconds, TickType);
                    else
                        Actor->bTicked = Ticked;
                }
            }
            while (NewlySpawned && Updated)
            {
                FActorLink* Link = NewlySpawned;
                NewlySpawned = nullptr;
                Updated = 0;
                for (; Link; Link = Link->Next)
                {
                    AActor* Actor = Link->Actor;
                    if (Actor->bTicked != static_cast<UBOOL>(Ticked) && !Actor->bDeleteMe)
                    {
                        if (Actor->bAlwaysTick)
                            Updated += Actor->Tick(DeltaSeconds, TickType);
                        else
                            Actor->bTicked = Ticked;
                    }
                }
            }
        }
    }
    else
    {
        // tick every dynamic actor once, then the actors they spawn
        NewlySpawned = nullptr;
        INT Updated = 1;
        { FPortZone PortKarma(PZ_Karma); KTickLevelKarma(this, DeltaSeconds); }
        PortZoneEnter(PZ_LevelActors);
        for (INT i = iFirstDynamicActor; i < Actors.Num(); i++)
        {
            AActor* Actor = Actors[i];
            if (Actor && !Actor->bDeleteMe && Actor->bTicked != static_cast<UBOOL>(Actor->XLevel->Ticked))
                Updated += Actor->Tick(DeltaSeconds, TickType);
        }
        while (NewlySpawned && Updated)
        {
            FActorLink* Link = NewlySpawned;
            NewlySpawned = nullptr;
            Updated = 0;
            for (; Link; Link = Link->Next)
            {
                AActor* Actor = Link->Actor;
                if (Actor && !Actor->bDeleteMe && Actor->bTicked != static_cast<UBOOL>(Actor->XLevel->Ticked))
                    Updated += Actor->Tick(DeltaSeconds, TickType);
            }
        }
        PortZoneLeave();
        PortZoneEnter(PZ_LevelCleanup);
        KEndLevelTick();
        PortZoneLeave();
    }

    // port: the particle updates handed to the worker during the tick are finished before anything draws
    PortJoinParticles();
    // send what is due
    PortZoneEnter(PZ_LevelNet);
    if (NetDriver)
    {
        if (!NetDriver->ServerConnection)
            TickNetServer(DeltaSeconds);
        NetDriver->TickFlush();
    }
    if (DemoRecDriver)
    {
        if (!DemoRecDriver->ServerConnection && bDemoTick)
            TickDemoRecord(DeltaSeconds);
        DemoRecDriver->TickFlush();
    }
    PortZoneLeave();

    FPortZone PortCleanup(PZ_LevelCleanup);
    InTick = 0;
    Ticked = !Ticked;
    MemMark.Pop();
    EngineMemMark.Pop();
    CleanupDestroyed(0);
}
// 0x000af666
void PlayerCalcView(APlayerController* Player, AActor*& ViewActor, FVector& CameraLocation, FRotator& CameraRotation);

// 0x0007d13c. name invented. whether a viewport's console is on the lost link menu.
UBOOL UClient::IsLostLinkMenuOpen()
{
    for (INT i = 0; i < Viewports.Num(); i++)
    {
        UConsole* Console = Viewports[i]->Console;
        if (!Console)
            continue;
        if (Console->CurMenu && !appStricmp(Console->CurMenu->GetClass()->GetName(), TEXT("MenuLostLink")))
            return 1;
        if (Console->PrevMenu && !appStricmp(Console->PrevMenu->GetClass()->GetName(), TEXT("MenuLostLink")))
            return 1;
    }
    return 0;
}

// 0x001332cb. a closed server connection sends the player to the connection failed menu.
void ULevel::TickNetClient(FLOAT DeltaSeconds)
{
    if (NetDriver->ServerConnection->State != UNetConnection::USOCK_Closed)
        return;

    UViewport* Viewport = Engine->Client->Viewports[0];
    if (appStrstr(*Viewport->TravelURL, TEXT("?XTRAVEL")))
    {
        GLog->Logf(TEXT("Server socket closed [ignored due to travel]"));
        return;
    }

    UGameEngine* GameEngine = CastChecked<UGameEngine>(Engine);
    if (Engine->Client->IsLostLinkMenuOpen() || GameEngine->GPendingLevel)
        return;

    APlayerController* Player = Viewport->Actor;
    if (Player->bBadCDKey)
    {
        Engine->SetClientTravel(Viewport, TEXT("?closed?MENU=XInterfaceCommon.MenuConnectionFailed?MENUARGS=BadCDKey"), 0, 0);
    }
    else if (Player->bMissingContent)
    {
        FString Travel = FString::Printf(TEXT("?closed?MENU=XInterfaceCommon.MenuConnectionFailed?MENUARGS=MissingContent=%s"), *Player->MissingContentName);
        Engine->SetClientTravel(Viewport, *Travel, 0, 0);
    }
    else
    {
        Engine->SetClientTravel(Viewport, TEXT("?closed?MENU=XInterfaceCommon.MenuConnectionFailed"), 0, 0);
    }
}
// 0x00133478
void ULevel::TickNetServer(FLOAT DeltaSeconds)
{
    // an actor whose replicated properties changed is marked for every open connection's channel
    ALevelInfo* Info = GetLevelInfo();
    if (Info && Info->bNetDirty)
    {
        for (INT i = NetDriver->ClientConnections.Num() - 1; i >= 0; i--)
            NetDriver->ClientConnections[i]->SetActorDirty(Info);
        Info->bNetDirty = 0;
    }
    for (INT iActor = iFirstNetRelevantActor; iActor < Actors.Num(); iActor++)
    {
        AActor* Actor = Actors[iActor];
        if (Actor && Actor->bNetDirty)
        {
            for (INT i = NetDriver->ClientConnections.Num() - 1; i >= 0; i--)
                NetDriver->ClientConnections[i]->SetActorDirty(Actor);
            Actor->bNetDirty = 0;
        }
    }

    const INT Updated = ServerTickClients(DeltaSeconds);

    // the title line once a second
    Info = GetLevelInfo();
    if (static_cast<INT>(Info->TimeSeconds - DeltaSeconds) != static_cast<INT>(Info->TimeSeconds))
    {
        const INT NumPlayers = Info->Game ? Info->Game->NumPlayers : NetDriver->ClientConnections.Num();
        GLog->Logf(NAME_Title, LocalizeProgress(TEXT("RunningNet"), TEXT("Engine")), *Info->Title, *URL.Map, NumPlayers);
    }

    // the stat lines each open connection asked for
    if (Updated)
    {
        for (INT i = 0; i < NetDriver->ClientConnections.Num(); i++)
        {
            UNetConnection* Connection = NetDriver->ClientConnections[i];
            if (!Connection->Actor || Connection->State != UNetConnection::USOCK_Open)
                continue;
            if (Connection->UserFlags & 1)
            {
                INT NumActors = 0;
                for (INT iActor = 0; iActor < Actors.Num(); iActor++)
                    NumActors += Actors[iActor] != nullptr;
                const DWORD NumClients = NetDriver->ClientConnections.Num();
                Connection->Actor->eventClientMessage(FString::Printf(TEXT("r=%i cli=%i act=%03.1f (%i) net=%03.1f pv/c=%i rep/c=%i rpc/c=%i"),
                    appRound(Engine->GetMaxTickRate()), NumClients,
                    GEngineStats.StatGame_Actor.DWORD0 * GSecondsPerCycle * 1000.f, NumActors,
                    GEngineStats.StatGame_Net.DWORD0 * GSecondsPerCycle * 1000.f,
                    GEngineStats.StatNet_PV.Count / NumClients,
                    GEngineStats.StatNet_Reps.Count / NumClients,
                    GEngineStats.StatNet_RPC.Count / NumClients), NAME_None);
            }
            if (Connection->UserFlags & 2)
            {
                Connection->Actor->eventClientMessage(FString::Printf(TEXT("snd=%02.1f recv=%02.1f"),
                    static_cast<DWORD>(Connection->Driver->SendCycles) * GSecondsPerCycle * 1000.0,
                    static_cast<DWORD>(Connection->Driver->RecvCycles) * GSecondsPerCycle * 1000.0), NAME_None);
            }
        }
    }
}
// 0x00130f1b
UBOOL AActor::IsNetRelevantFor(APlayerController* RealViewer, AActor* Viewer, const FVector& SrcLocation)
{
    if (bAlwaysRelevant)
        return 1;
    for (AActor* Check = this; Check; Check = Check->Owner)
    {
        if (Check == Viewer)
            return 1;
    }
    for (AActor* Check = this; Check; Check = Check->Owner)
    {
        if (Check == RealViewer)
            return 1;
    }
    if (Viewer == Instigator || RealViewer->bAllActorsRelevant)
        return 1;
    if (AmbientSound)
    {
        const FLOAT Radius = AmbientSound->GetRadius() * 100.f;
        if (Radius * Radius > (Location - Viewer->Location).SizeSquared())
            return 1;
    }

    // what is carried or attached counts as whatever it is on
    if ((Owner && Base == Owner && !bOnlyOwnerSee)
        || (Base && AttachmentBone != NAME_None && Base->Mesh && Base->Mesh->IsA(USkeletalMesh::StaticClass())))
        return Base->IsNetRelevantFor(RealViewer, Viewer, SrcLocation);

    if ((bHidden || bOnlyOwnerSee) && !bBlockPlayers && !AmbientSound)
        return 0;
    if (Region.Zone->bDistanceFog
        && (Location - SrcLocation).SizeSquared() > Region.Zone->DistanceFogEnd * Region.Zone->DistanceFogEnd)
        return 0;
    return XLevel->Model->FastLineCheck(Location, SrcLocation) != 0;
}

// 0x00130b0e. the answer is kept for the rest of the tick, for this viewer.
UBOOL APawn::IsNetRelevantFor(APlayerController* RealViewer, AActor* Viewer, const FVector& SrcLocation)
{
    if (NetRelevancyTime == Level->TimeSeconds && RealViewer == LastRealViewer && Viewer == LastViewer)
        return bCachedRelevant;

    const auto Relevant = [&]() -> UBOOL
    {
        if (bAlwaysRelevant)
            return 1;
        for (AActor* Check = this; Check; Check = Check->Owner)
        {
            if (Check == Viewer)
                return 1;
        }
        for (AActor* Check = this; Check; Check = Check->Owner)
        {
            if (Check == RealViewer)
                return 1;
        }
        if (Viewer == Instigator || RealViewer->bAllActorsRelevant)
            return 1;
        if (AmbientSound)
        {
            const FLOAT Radius = AmbientSound->GetRadius() * 100.f;
            if ((Location - Viewer->Location).SizeSquared() < Radius * Radius)
                return 1;
        }
        if (((bHidden || bOnlyOwnerSee) && !bBlockPlayers && !AmbientSound)
            || (Region.Zone->bDistanceFog
                && Region.Zone->DistanceFogEnd * Region.Zone->DistanceFogEnd < (Location - SrcLocation).SizeSquared()))
            return 0;
        // the head first, then the feet
        const FVector Head(Location.X, Location.Y, Location.Z + CollisionHeight);
        return XLevel->Model->FastLineCheck(Head, SrcLocation) || XLevel->Model->FastLineCheck(Location, SrcLocation);
    };

    return CacheNetRelevancy(Relevant(), RealViewer, Viewer);
}

// 0x00130679
UBOOL APlayerController::IsNetRelevantFor(APlayerController* RealViewer, AActor* Viewer, const FVector& SrcLocation)
{
    return this == RealViewer;
}

namespace
{
    // one actor's place in a connection's send order
    struct FActorPriority
    {
        INT            Priority;
        UActorChannel* Channel;
        AActor*        Actor;

        // 0x001305a0. waits longer rank higher, behind the viewer counts half.
        FActorPriority(const FVector& ViewPos, const FVector& ViewDir, UNetConnection* Connection, UActorChannel* InChannel, AActor* InActor)
            : Channel(InChannel), Actor(InActor)
        {
            FLOAT Time = InChannel ? static_cast<FLOAT>(Connection->Driver->Time - InChannel->Unknown78) : Connection->Driver->SpawnPrioritySeconds;
            if (!InActor->bHidden && 0.f > (ViewDir | (InActor->Location - ViewPos)))
                Time *= 0.5f;
            Priority = appRound(InActor->NetPriority * Time * 65536.f);
        }
    };
}

// 0x00131109. replicates the relevant actors to each client and returns how many went out.
INT ULevel::ServerTickClients(FLOAT DeltaSeconds)
{
    if (NetDriver->ClientConnections.Num() == 0)
        return 0;

    INT Updated = 0;
    FMemMark Mark(GSceneMem);
    const INT ListSize = Actors.Num() - iFirstNetRelevantActor + 2;

    for (INT i = NetDriver->ClientConnections.Num() - 1; i >= 0; i--)
    {
        UNetConnection* Connection = NetDriver->ClientConnections[i];
        if (Connection->Actor && Connection->IsNetReady(0) && Connection->State == UNetConnection::USOCK_Open
            && 1.5 > Connection->Driver->Time - Connection->LastReceiveTime)
        {
            Connection->Viewer = Connection->Actor->GetViewTarget();
            Connection->OwnedConsiderList = reinterpret_cast<AActor**>(GSceneMem.PushBytes(ListSize * sizeof(AActor*), 16));
            Connection->OwnedConsiderListSize = 0;
        }
        else
        {
            Connection->Viewer = nullptr;
        }
    }

    // the actors due an update this tick. owner-only actors go on their owners' lists.
    AActor** ConsiderList = reinterpret_cast<AActor**>(GSceneMem.PushBytes(ListSize * sizeof(AActor*), 16));
    INT ConsiderListSize = 0;
    if (Actors[0] && Actors[0]->RemoteRole != 0)
        ConsiderList[ConsiderListSize++] = Actors[0];

    const FLOAT MaxTickRate = Engine->GetMaxTickRate();
    const FLOAT ServerTickTime = MaxTickRate != 0.f ? 1.f / MaxTickRate : DeltaSeconds;

    for (INT iActor = iFirstNetRelevantActor; iActor < Actors.Num(); iActor++)
    {
        AActor* Actor = Actors[iActor];
        if (!Actor || Actor->RemoteRole == 0)
            continue;
        ALevelInfo* Info = static_cast<ALevelInfo*>(Actors[0]);
        if (!(Info->TimeSeconds > Actor->NetUpdateTime))
            continue;

        Actor->NetUpdateTime = appRand() * ServerTickTime * (1.f / 32767.f) + 1.f / Actor->NetUpdateFrequency + Info->TimeSeconds;

        if (!Actor->bAlwaysRelevant && Actor->bOnlyRelevantToOwner)
        {
            AActor* ActorOwner = Actor->Owner;
            for (INT i = 0; i < NetDriver->ClientConnections.Num(); i++)
            {
                UNetConnection* Connection = NetDriver->ClientConnections[i];
                if (Connection->Viewer && (ActorOwner == Connection->Viewer || ActorOwner == Connection->Actor))
                    Connection->OwnedConsiderList[Connection->OwnedConsiderListSize++] = Actor;
            }
        }
        else
        {
            ConsiderList[ConsiderListSize++] = Actor;
        }
    }

    for (INT i = NetDriver->ClientConnections.Num() - 1; i >= 0; i--)
    {
        UNetConnection* Connection = NetDriver->ClientConnections[i];
        AActor* Viewer = Connection->Viewer;
        if (!Viewer)
            continue;

        APlayerController* RealViewer = Connection->Actor;
        RealViewer->Level->ReplicationViewer = RealViewer;
        RealViewer->Level->ReplicationViewTarget = Viewer;

        static FStatRecord StatPruneActors(TEXT("PruneActors"), TEXT("Render"));

        FMemMark ConnectionMark(GSceneMem);
        NetTag++;
        Connection->TickCount++;

        // temporaries already sent never go again
        for (INT j = 0; j < Connection->SentTemporaries.Num(); j++)
            Connection->SentTemporaries[j]->NetTag = NetTag;

        FVector Location = Viewer->Location;
        FRotator Rotation = RealViewer->Rotation;
        PlayerCalcView(RealViewer, Viewer, Location, Rotation);

        // every other tick the viewpoint is moved ahead by the viewer's speed, clipped against the world
        if (Connection->TickCount & 1)
        {
            const FLOAT Lead = (Connection->TickCount & 2) ? 0.4f : 0.9f;
            FVector Ahead = Viewer->Velocity * Lead;
            if (Viewer->Base)
                Ahead = Ahead + Viewer->Base->Velocity * Lead;
            FCheckResult Hit(1.f);
            Hit.Location = Location + Ahead;
            Viewer->XLevel->Model->LineCheck(Hit, nullptr, Hit.Location, Location, FVector(0.f, 0.f, 0.f), 4, 0);
            Location = Hit.Location;
        }

        INT FinalSortedCount = 0;
        FActorPriority* PriorityList = reinterpret_cast<FActorPriority*>(GSceneMem.PushBytes(ListSize * sizeof(FActorPriority), 16));
        FActorPriority** PriorityRefs = reinterpret_cast<FActorPriority**>(GSceneMem.PushBytes(ListSize * sizeof(FActorPriority*), 16));
        const FVector ViewPos = Viewer->Location;
        const FVector ViewDir = RealViewer->Rotation.Vector();

        FActorPriority* NextPriority = PriorityList;
        auto ConsiderActor = [&](AActor* Actor)
        {
            if (Actor->NetTag == NetTag)
                return;
            UActorChannel** Found = Connection->ActorChannels.Find(Actor);
            UActorChannel* Channel = Found ? *Found : nullptr;
            // nothing dirty to send: the channel stays open without a place in the list
            if (Actor->bOnlyDirtyReplication && Channel && !Channel->Unknown8C && Channel->Recent.Num() && !Channel->UnknownA8.Num())
            {
                Channel->RelevantTime = NetDriver->Time;
                return;
            }
            Actor->NetTag = NetTag;
            *NextPriority = FActorPriority(ViewPos, ViewDir, Connection, Channel, Actor);
            PriorityRefs[FinalSortedCount++] = NextPriority++;
        };

        for (INT j = 0; j < ConsiderListSize; j++)
            ConsiderActor(ConsiderList[j]);
        for (INT j = 0; j < Connection->OwnedConsiderListSize; j++)
            ConsiderActor(Connection->OwnedConsiderList[j]);

        Connection->OwnedConsiderList = nullptr;
        Connection->OwnedConsiderListSize = 0;
        Connection->UnknownE8 = Connection->Driver->Time;

        // 0x00130d37. highest priority first.
        Sort(PriorityRefs, FinalSortedCount, [](FActorPriority* A, FActorPriority* B) { return B->Priority - A->Priority; });

        static FStatRecord StatRelevantTime(TEXT("RelevantTime"), TEXT("Render"));

        for (INT j = 0; j < FinalSortedCount; j++)
        {
            UActorChannel* Channel = PriorityRefs[j]->Channel;
            if (Channel && !Channel->Actor)
                continue;

            AActor* Actor = PriorityRefs[j]->Actor;
            UBOOL bRelevant = 0;
            if (!Actor->bTearOff && (!Channel || NetDriver->Time - Channel->RelevantTime > 1.0))
                bRelevant = Actor->IsNetRelevantFor(RealViewer, Viewer, Location);

            if (!bRelevant)
            {
                if (!Channel)
                    continue;
                if (!(NetDriver->RelevantTimeout > NetDriver->Time - Channel->RelevantTime))
                {
                    // out of view too long. the channel closes, and so do those of bone attachments.
                    Channel->Close();
                    if (Actor->Mesh && Actor->Mesh->IsA(USkeletalMesh::StaticClass()))
                    {
                        for (INT k = 0; k < Actor->Attached.Num(); k++)
                        {
                            AActor* Attachment = Actor->Attached[k];
                            if (!Attachment || Attachment->bAlwaysRelevant || Attachment->AttachmentBone == NAME_None)
                                continue;
                            if (UActorChannel** AttachmentChannel = Connection->ActorChannels.Find(Attachment))
                            {
                                if (*AttachmentChannel)
                                    (*AttachmentChannel)->Close();
                            }
                        }
                    }
                    continue;
                }
            }

            GEngineStats.StatNet_PV.Count++;
            if (!Channel)
            {
                if (Connection->PackageMap->ObjectToIndex(Actor->GetClass()) == INDEX_NONE)
                    continue;
                Channel = static_cast<UActorChannel*>(Connection->CreateChannel(CHTYPE_Actor, 1));
                if (!Channel)
                    continue;
                Channel->SetChannelActor(Actor);
            }
            if (!Connection->IsNetReady(0))
                break;
            if (bRelevant)
                Channel->RelevantTime = appRand() * (1.f / 32767.f) * 0.5f + static_cast<FLOAT>(NetDriver->Time); // pc (engine 0x1044c460): the sum is in float
            if (Channel->IsNetReady(0))
            {
                Channel->ReplicateActor();
                Updated++;
            }
            if (!Connection->IsNetReady(0))
                break;
        }
        ConnectionMark.Pop();
    }
    Mark.Pop();
    return Updated;
}
// 0x000a6b89. after a level swap: viewports get back the camera named after them, or a new view actor, and
// cameras get their saved view settings back. cameras no viewport claimed are destroyed.
void ULevel::ReconcileActors()
{
    GCoronas.Reset();
    for (INT i = 0; i < Actors.Num(); i++)
    {
        AActor* Actor = Actors[i];
        if (Actor && Actor->IsAPlayerController() && static_cast<APlayerController*>(Actor)->Player)
            static_cast<APlayerController*>(Actor)->Player = nullptr;
    }
    UClient* Client = Engine->Client;
    for (INT v = 0; v < Client->Viewports.Num(); v++)
    {
        UViewport* Viewport = Client->Viewports[v];
        if (Viewport->Actor)
            continue;
        for (INT i = 0; i < Actors.Num(); i++)
        {
            ACamera* Camera = Cast<ACamera>(Actors[i]);
            if (!Camera || appStricmp(*Camera->Tag, Viewport->GetName()))
                continue;
            GLog->Logf(NAME_Log, TEXT("Matched Viewport %s"), Viewport->GetName());
            Viewport->Actor = Camera;
            Camera->Player = Viewport;
            break;
        }
    }
    for (INT v = 0; v < Client->Viewports.Num(); v++)
    {
        UViewport* Viewport = Client->Viewports[v];
        if (!Viewport->Actor)
            SpawnViewActor(Viewport);
    }
    for (INT i = 0; i < Actors.Num(); i++)
    {
        ACamera* Camera = Cast<ACamera>(Actors[i]);
        if (!Camera)
            continue;
        UViewport* Viewport = Cast<UViewport>(Camera->Player);
        if (!Viewport)
        {
            DestroyActor(Camera);
            continue;
        }
        Camera->ClearFlags(RF_Transactional);
        APlayerController* Actor = Viewport->Actor;
        Actor->OrthoZoom = Viewport->SavedOrthoZoom;
        Actor->FovAngle = Viewport->SavedFovAngle;
        Actor->ShowFlags = Viewport->SavedShowFlags;
        Actor->RendMap = Viewport->SavedRendMap;
        Actor->Misc1 = Viewport->SavedMisc1;
        Actor->Misc2 = Viewport->SavedMisc2;
    }
}
// 0x000a5f39. each viewport looking at this level keeps its controller's view settings and lets go of it.
void ULevel::RememberActors()
{
    UClient* Client = Engine->Client;
    if (!Client)
        return;
    for (INT i = 0; i < Client->Viewports.Num(); i++)
    {
        UViewport* Viewport = Client->Viewports[i];
        APlayerController* Actor = Viewport->Actor;
        if (Actor->XLevel != this)
            continue;
        Viewport->SavedOrthoZoom = Actor->OrthoZoom;
        Viewport->SavedFovAngle = Actor->FovAngle;
        Viewport->SavedShowFlags = Actor->ShowFlags;
        Viewport->SavedRendMap = Actor->RendMap;
        Viewport->SavedMisc1 = Actor->Misc1;
        Viewport->SavedMisc2 = Actor->Misc2;
        Viewport->Actor = nullptr;
    }
}
UBOOL ULevel::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
    const TCHAR* Str = Cmd;
    if (NetDriver && NetDriver->Exec(Cmd, Ar))
        return 1;
    if (DemoRecDriver && DemoRecDriver->Exec(Cmd, Ar))
        return 1;
    if (ParseCommand(&Cmd, TEXT("SHOWEXTENTLINECHECK")))
        Unknown1120 = !Unknown1120;
    else if (ParseCommand(&Cmd, TEXT("SHOWLINECHECK")))
        Unknown111C = !Unknown111C;
    else if (ParseCommand(&Cmd, TEXT("SHOWPOINTCHECK")))
        Unknown1124 = !Unknown1124;
    else if (ParseCommand(&Str, TEXT("DEBUGREGIONMATRIX")))
    {
        // the xbox tests the whole command for being empty, which it never is
        INT Index = 0;
        if (appStrcmp(Cmd, TEXT("")))
            Index = appAtoi(Str);
        UBitArray2D* Matrix = GetLevelInfo()->RegionConnection[Index];
        GLog->Logf(TEXT("Region Connection Matrix %d, Total regions: %d"), Index, Matrix->NumColumns);
        Matrix->DebugPrint();
    }
    else
    {
        return KExec(Cmd, Ar) != 0;
    }
    return 1;
}
// 0x000a5c16
void ULevel::ShrinkLevel()
{
    Model->ShrinkModel();
}
// port: levels with an emptied actor slot since their last packing (DestroyActor). packing walked every dynamic actor
// each tick, about 600 in the prologue, for frames that destroyed nothing.
static TArray<ULevel*> GLevelsToCompact;

void ULevel::CompactActors()
{
    INT Pending = 0;
    if (!GLevelsToCompact.FindItem(this, Pending))
        return;
    GLevelsToCompact.Remove(Pending);
    // packs the live dynamic actors down over the empty slots; one marked deleted but still listed is dropped
    INT c = iFirstDynamicActor;
    for (INT i = iFirstDynamicActor; i < Actors.Num(); i++)
    {
        AActor* Actor = Actors[i];
        if (!Actor)
            continue;
        if (Actor->bDeleteMe)
        {
            GLog->Logf(TEXT("Undeleted %s"), Actor->GetFullName());
            continue;
        }
        if (c != i)
            Actors.ModifyItem(c);
        Actors[c++] = Actors[i];
    }
    if (c != Actors.Num())
    {
        Actors.Remove(c, Actors.Num() - c);
    }
}
UBOOL ULevel::Listen(FString& Error)
{
    if (NetDriver)
    {
        Error = LocalizeError(TEXT("NetAlready"), TEXT("Engine"));
        return 0;
    }

    UClass* NetDriverClass = StaticLoadClass(UNetDriver::StaticClass(), nullptr, TEXT("ini:Engine.Engine.NetworkDevice"), nullptr, LOAD_NoFail, nullptr);
    NetDriver = static_cast<UNetDriver*>(StaticConstructObject(NetDriverClass, GetTransientPackage(), NAME_None, 0, nullptr, GError));
    if (!NetDriver->InitListen(this, URL, Error))
    {
        GLog->Logf(TEXT("Failed to listen: %s"), *Error);
        delete NetDriver;
        NetDriver = nullptr;
        return 0;
    }

    // internet servers send at most the internet rate, unless it is unusably low
    static UBOOL LanPlay = ParseParam(appCmdLine(), TEXT("lanplay"));
    if (!LanPlay && NetDriver->MaxInternetClientRate < NetDriver->MaxClientRate && NetDriver->MaxInternetClientRate > 2500)
        NetDriver->MaxClientRate = NetDriver->MaxInternetClientRate;

    UGameEngine* GameEngine = CastChecked<UGameEngine>(Engine);
    GameEngine->BuildServerMasterMap(NetDriver, this);

    // the server actors, each optionally followed by Key=Value config properties
    for (INT i = 0; i < GameEngine->ServerActors.Num(); i++)
    {
        TCHAR Str[240];
        const TCHAR* Ptr = *GameEngine->ServerActors[i];
        if (!ParseToken(Ptr, Str, ARRAY_COUNT(Str), 1))
            continue;
        GLog->Logf(TEXT("Spawning: %s"), Str);
        UClass* HelperClass = StaticLoadClass(AActor::StaticClass(), nullptr, Str, nullptr, LOAD_NoFail, nullptr);
        AActor* Actor = SpawnActor(HelperClass);
        while (Actor && ParseToken(Ptr, Str, ARRAY_COUNT(Str), 1))
        {
            TCHAR* Value = appStrchr(Str, '=');
            if (!Value)
                continue;
            *Value++ = 0;
            for (TFieldIterator<UProperty> It(Actor->GetClass()); It; ++It)
            {
                if (appStricmp(It->GetName(), Str) == 0 && (It->PropertyFlags & CPF_Config))
                    It->ImportText(Value, reinterpret_cast<BYTE*>(Actor) + It->Offset, 0);
            }
        }
    }

    // listen server with a client, else dedicated server
    GetLevelInfo()->NetMode = Engine->Client ? 2 : 1;
    GetLevelInfo()->NextSwitchCountdown = NetDriver->ServerTravelPause;
    return 1;
}

UBOOL ULevel::IsServer()
{
    // a client's drivers have a server connection
    if (NetDriver && NetDriver->ServerConnection)
        return 0;
    if (DemoRecDriver && DemoRecDriver->ServerConnection)
        return 0;
    return 1;
}

// pc (engine 0x10447ce0): asks whether the level info's net mode is 1 (dedicated server). the xbox's (0x000a67e4)
// reads bDedicatedServer from the level info's game replication info.
UBOOL ULevel::IsDedicatedServer()
{
    ALevelInfo* Info = GetLevelInfo();
    return Info && Info->NetMode == 1;
}

namespace
{
    // whether Other is Actor or one of its bases
    UBOOL IsBaseChainOf(const AActor* Actor, const AActor* Other)
    {
        for (const AActor* A = Actor; A; A = A->Base)
            if (A == Other)
                return 1;
        return 0;
    }

    // a vector in the frame of a rotation, and back out of one
    FVector WorldToLocal(const FVector& V, const FRotator& R)
    {
        const FMatrix M = FRotationTranslationMatrix(R, FVector(0.f, 0.f, 0.f));
        return FVector(V.X * M.M[0][0] + V.Y * M.M[0][1] + V.Z * M.M[0][2], V.X * M.M[1][0] + V.Y * M.M[1][1] + V.Z * M.M[1][2],
            V.X * M.M[2][0] + V.Y * M.M[2][1] + V.Z * M.M[2][2]);
    }
    FVector LocalToWorld(const FVector& V, const FRotator& R)
    {
        const FMatrix M = FRotationTranslationMatrix(R, FVector(0.f, 0.f, 0.f));
        return FVector(V.X * M.M[0][0] + V.Y * M.M[1][0] + V.Z * M.M[2][0], V.X * M.M[0][1] + V.Y * M.M[1][1] + V.Z * M.M[2][1],
            V.X * M.M[0][2] + V.Y * M.M[1][2] + V.Z * M.M[2][2]);
    }
}

namespace
{
    // port: every 30 s, the classes that called MoveActor most and their physics, to find what piles up over a level
    void PortCountMove(AActor* Actor)
    {
        // keyed by the class's name, which outlives the class across level changes (a class pointer can be freed)
        static TMap<INT, INT> Calls;
        static TMap<INT, INT> Physics;
        static DOUBLE Next = 0.0;
        const INT Key = Actor->GetClass()->GetFName().GetIndex();
        INT* Count = Calls.Find(Key);
        if (Count)
            (*Count)++;
        else
            Calls.Set(Key, 1);
        Physics.Set(Key, Actor->Physics);
        // reading the clock can be a system call, so it is read every 256 moves
        static INT Moves = 0;
        if ((++Moves & 255) != 0)
            return;
        const DOUBLE Now = appSeconds();
        if (Now < Next)
            return;
        const UBOOL bFirst = Next == 0.0;
        Next = Now + 30.0;
        if (bFirst)
        {
            Calls.Empty();
            return;
        }
        // the eight largest, picked from the map's pairs
        INT Total = 0;
        for (INT i = 0; i < Calls.Num(); i++)
            Total += Calls.ValueAt(i);
        FString Line;
        TArray<INT> Used;
        for (INT n = 0; n < 8; n++)
        {
            INT Best = INDEX_NONE;
            for (INT i = 0; i < Calls.Num(); i++)
            {
                INT Seen;
                if (!Used.FindItem(i, Seen) && (Best == INDEX_NONE || Calls.ValueAt(i) > Calls.ValueAt(Best)))
                    Best = i;
            }
            if (Best == INDEX_NONE)
                break;
            Used.AddItem(Best);
            const INT Name = Calls.KeyAt(Best);
            const INT* Phys = Physics.Find(Name);
            Line += FString::Printf(TEXT("%s %d (phys %d), "), FName::GetEntry(Name) ? FName::GetEntry(Name)->Name : TEXT("?"), Calls.ValueAt(Best), Phys ? *Phys : -1);
        }
        GLog->Logf(TEXT("moves in 30 s: %d; %s"), Total, *Line);
        Calls.Empty();
        Physics.Empty();
    }
}

namespace
{
    // port: every 30 s, the classes whose line checks were most, with how many had an extent, for the line checks zone
    void PortCountLineCheck(AActor* Source, UBOOL bExtent)
    {
        static TMap<INT, INT> Calls;
        static TMap<INT, INT> Boxes;
        static DOUBLE Next = 0.0;
        const INT Key = Source ? Source->GetClass()->GetFName().GetIndex() : 0;
        if (INT* Count = Calls.Find(Key))
            (*Count)++;
        else
            Calls.Set(Key, 1);
        if (bExtent)
        {
            if (INT* Count = Boxes.Find(Key))
                (*Count)++;
            else
                Boxes.Set(Key, 1);
        }
        static INT Checks = 0;
        if ((++Checks & 255) != 0)
            return;
        const DOUBLE Now = appSeconds();
        if (Now < Next)
            return;
        const UBOOL bFirst = Next == 0.0;
        Next = Now + 30.0;
        if (!bFirst)
        {
            INT Total = 0;
            for (INT i = 0; i < Calls.Num(); i++)
                Total += Calls.ValueAt(i);
            FString Line;
            TArray<INT> Used;
            for (INT n = 0; n < 10; n++)
            {
                INT Best = INDEX_NONE;
                for (INT i = 0; i < Calls.Num(); i++)
                {
                    INT Seen;
                    if (!Used.FindItem(i, Seen) && (Best == INDEX_NONE || Calls.ValueAt(i) > Calls.ValueAt(Best)))
                        Best = i;
                }
                if (Best == INDEX_NONE)
                    break;
                Used.AddItem(Best);
                const INT Name = Calls.KeyAt(Best);
                const INT* Box = Boxes.Find(Name);
                Line += FString::Printf(TEXT("%s %d (%d boxes), "), !Name ? TEXT("none") : FName::GetEntry(Name) ? FName::GetEntry(Name)->Name : TEXT("?"),
                    Calls.ValueAt(Best), Box ? *Box : 0);
            }
            GLog->Logf(TEXT("line checks in 30 s: %d; %s"), Total, *Line);
        }
        Calls.Empty();
        Boxes.Empty();
    }
}

// moves an actor, stopping at the first thing that blocks it, and drags its attached actors along.
// returns whether it moved at all.
UBOOL ULevel::MoveActor(AActor* Actor, const FVector& Delta, const FRotator& NewRotation, FCheckResult& Hit, UBOOL Test,
    UBOOL IgnorePawns, UBOOL bIgnoreBases, UBOOL bNoFail, DWORD ExtraNodeFlags)
{
    FPortZone PortZone(PZ_MoveActor);
    if (GPortProfileOn)
        PortCountMove(Actor);
    if (Actor->bStatic || !Actor->bMovable)
        return 0;

    // actors with nothing attached that only turn, or that don't collide, just move
    const UBOOL bNoAttached = Actor->Attached.Num() == 0;
    UBOOL bSimple = bNoAttached;
    if (Delta.IsZero())
    {
        if (Actor->Rotation == NewRotation)
            return 1;
        if (bNoAttached && Actor->GetPrimitive()->UseCylinderCollision(Actor))
        {
            Actor->Rotation = NewRotation;
            if (Test)
                return 1;
            Actor->UpdateRelativeRotation();
            Actor->ClearRenderData();
            return 1;
        }
    }
    if (bSimple && !Actor->bCollideActors && !Actor->bCollideWorld)
    {
        Actor->Location = Actor->Location + Delta;
        if (Actor->Base && Actor->AttachmentBone == NAME_None)
            Actor->RelativeLocation = Actor->Location - Actor->Base->Location;
        if (!Test)
            Actor->ClearRenderData();
        if (Actor->Rotation == NewRotation)
            return 1;
        Actor->Rotation = NewRotation;
        if (Test)
            return 1;
        Actor->UpdateRelativeRotation();
        return 1;
    }

    FMemMark Mark(GMem);
    Hit = FCheckResult(1.f);

    // trace a little further than the move so the actor stops short of what it hits
    FLOAT DeltaSize = 0.f;
    FVector DeltaDir = Delta;
    if (fabsf(Delta.X) >= 0.0001f || fabsf(Delta.Y) >= 0.0001f || fabsf(Delta.Z) >= 0.0001f)
    {
        DeltaSize = Delta.Size();
        DeltaDir = Delta * (1.f / DeltaSize);
    }
    const FVector TestAdjust = DeltaDir * 2.f;
    const FVector TestDelta = Delta + TestAdjust;

    UBOOL bHitSomething = 0;
    FCheckResult* FirstHit = nullptr;
    UBOOL bTouchNotify = 1;
    if (Actor->bCollideActors || Actor->bCollideWorld)
    {
        if (!(Actor->bCollideActors && Actor->IsEncroacher()) && DeltaSize != 0.f)
        {
            bTouchNotify = 0;
            DWORD TraceFlags = 0;
            if (Actor->bCollideActors)
                TraceFlags = (IgnorePawns ? 0 : 0x1) | 0x18;
            if (Actor->bCollideWorld)
                TraceFlags |= 0x86;
            ALevelInfo* Info = Actor->bCollideWorld ? GetLevelInfo() : nullptr;
            const FVector Extent(Actor->CollisionRadius, Actor->CollisionRadius, Actor->CollisionHeight);
            FirstHit = MultiLineCheck(GMem, Actor->Location + TestDelta, Actor->Location, Extent, Info, TraceFlags | ExtraNodeFlags, Actor);
            if (Actor->bCollideWorld || Actor->bBlockActors || Actor->bBlockPlayers)
            {
                for (FCheckResult* Test2 = FirstHit; Test2; Test2 = Test2->GetNext())
                {
                    if ((bIgnoreBases && IsBaseChainOf(Actor, Test2->Actor)) || IsBaseChainOf(Test2->Actor, Actor))
                        continue;
                    bHitSomething = 1;
                    if (Actor->IsBlockedBy(Test2->Actor))
                    {
                        Hit = *Test2;
                        break;
                    }
                }
            }
        }
    }

    // stop at the hit
    FVector FinalDelta = Delta;
    if (Hit.Time < 1.f && !bNoFail)
    {
        const FLOAT DistanceToHit = (DeltaSize + 2.f) * Hit.Time;
        if (DistanceToHit > 2.f)
        {
            FinalDelta = TestDelta * Hit.Time - TestAdjust;
            Hit.Time = (DistanceToHit - 2.f) / DeltaSize;
        }
        else
        {
            FinalDelta = FVector(0.f, 0.f, 0.f);
            Hit.Time = 0.f;
        }
    }

    // an encroacher fails the move if it would push into something that won't move
    if (!Test && !bNoFail && Actor->bCollideActors && Actor->IsEncroacher()
        && CheckEncroachment(Actor, Actor->Location + FinalDelta, NewRotation, bTouchNotify))
    {
        Mark.Pop();
        return 0;
    }
    if (Actor->bCollideActors && Hash)
    {
        FPortZone HashZone(PZ_MoveHash);
        Hash->RemoveActor(Actor);
    }

    Actor->Location = Actor->Location + FinalDelta;
    const FRotator OldRotation = Actor->Rotation;
    Actor->Rotation = NewRotation;

    if (!Test && Actor->Attached.Num() > 0)
    {
        FRotator RotationDelta(0, 0, 0);
        if (Actor->Rotation != OldRotation)
            RotationDelta = FRotator((Actor->Rotation.Pitch & 0xfffc) - (OldRotation.Pitch & 0xfffc),
                (Actor->Rotation.Yaw & 0xfffc) - (OldRotation.Yaw & 0xfffc), (Actor->Rotation.Roll & 0xfffc) - (OldRotation.Roll & 0xfffc));

        for (INT i = 0; i < Actor->Attached.Num(); i++)
        {
            AActor* Other = Actor->Attached[i];
            if (!Other)
                continue;
            FCheckResult AttachHit(1.f);
            if (Other->AttachmentBone == NAME_None)
            {
                FRotator OtherRotation = Other->Rotation + RotationDelta;
                FVector OffsetDelta(0.f, 0.f, 0.f);
                if (Actor->Rotation != OldRotation)
                {
                    // pawns turn their controller too, and keep their roll unless they crawl
                    APawn* Pawn = Other->IsAPawn() ? Cast<APawn>(Other) : nullptr;
                    if (Pawn)
                    {
                        INT ControllerRoll = 0;
                        if (Pawn->Controller)
                        {
                            ControllerRoll = Pawn->Controller->Rotation.Roll;
                            Pawn->Controller->Rotation = Pawn->Controller->Rotation + RotationDelta;
                        }
                        if (!Pawn->bCrawler)
                        {
                            OtherRotation.Roll = Other->Rotation.Roll;
                            if (Pawn->Controller)
                                Pawn->Controller->Rotation.Roll = ControllerRoll;
                        }
                    }
                    // the attached actor's offset turns with the base
                    const FVector Offset = Other->RelativeLocation;
                    OffsetDelta = LocalToWorld(WorldToLocal(Offset, OldRotation), Actor->Rotation) - Offset;
                }
                MoveActor(Other, OffsetDelta + FinalDelta, OtherRotation, AttachHit, 0, 0, 1, 0, 0);
            }

            if (!bNoFail && Other->IsBlockedBy(Actor))
            {
                // an attached actor that ends up inside its base can stop the base's move
                FCheckResult Test2(1.f);
                UBOOL bOverlap;
                if (Other->Brush && Other->IsAVolume())
                {
                    const FVector Extent(Actor->CollisionRadius, Actor->CollisionRadius, Actor->CollisionHeight);
                    bOverlap = !Other->GetPrimitive()->PointCheck(Test2, Other, Actor->Location, Extent, 0);
                }
                else
                {
                    const FVector Extent(Other->CollisionRadius, Other->CollisionRadius, Other->CollisionHeight);
                    bOverlap = !Actor->GetPrimitive()->PointCheck(Test2, Actor, Other->Location, Extent, 0);
                }
                if (bOverlap && Actor->eventEncroachingOn(Other))
                {
                    Actor->Location = Actor->Location - FinalDelta;
                    Actor->Rotation = OldRotation;
                    if (Actor->bCollideActors && Hash)
                        Hash->AddActor(Actor);
                    for (INT j = 0; j < Actor->Attached.Num(); j++)
                        if (Actor->Attached[j])
                            MoveActor(Actor->Attached[j], FinalDelta * -1.f, Actor->Attached[j]->Rotation, AttachHit, 0, 0, 1, 0, 0);
                    Mark.Pop();
                    return 0;
                }
            }
        }
        if (!InTick && Actor->MeshInstance)
            Actor->MeshInstance->UpdateAttachments();
    }

    if (!Test && !Actor->bOnlyDrawIfAttached)
    {
        if (Actor->Base && Actor->AttachmentBone == NAME_None)
            Actor->RelativeLocation = Actor->Location - Actor->Base->Location;
        if (Actor->Rotation != OldRotation)
            Actor->UpdateRelativeRotation();
    }

    if (Actor->bCollideActors && Hash)
    {
        FPortZone HashZone(PZ_MoveHash);
        Hash->AddActor(Actor);
    }

    // a karma model that isn't driven by a body follows the actor
    if (McdModel* Model = Actor->getKModel())
    {
        if (!McdModelGetBody(Model) && !Actor->bStatic
            && (!Actor->IsAPawn() || NewRotation.Pitch != OldRotation.Pitch || NewRotation.Roll != OldRotation.Roll))
        {
            KU2METransform(McdModelGetTransformPtr(Model), Actor->Location, Actor->Rotation);
            if (static_cast<BYTE>(McdModelGetGeometry(Model)->TypeId))
                McdModelUpdate(Model);
        }
    }

    if (!Test)
    {
        AActor* HitActor = Hit.Actor;
        if (HitActor && !HitActor->bWorldGeometry && !IsBaseChainOf(Actor, HitActor))
        {
            HitActor->NotifyBumpEx(Actor);
            Actor->NotifyBumpEx(Hit.Actor);
        }

        FPortZone TouchZone(PZ_MoveTouch);
        // touch what was passed through on the way
        if (bHitSomething || !Actor->bBlockActors || !Actor->bBlockPlayers)
        {
            for (FCheckResult* Test2 = FirstHit; Test2 && Test2->Time < Hit.Time; Test2 = Test2->GetNext())
            {
                if ((!bIgnoreBases || !Actor->IsJoinedTo(Test2->Actor)) && !Actor->IsBlockedBy(Test2->Actor) && Actor != Test2->Actor)
                    Actor->BeginTouch(Test2->Actor);
            }
        }

        // untouch what it no longer overlaps
        for (INT i = 0; i < Actor->Touching.Num();)
        {
            if (Actor->Touching[i] && !Actor->IsOverlapping(Actor->Touching[i]))
                Actor->EndTouch(Actor->Touching[i], 0);
            else
                i++;
        }
    }

    Actor->SetZone(Test, 0);
    Mark.Pop();
    if (!Test)
        Actor->ClearRenderData();
    return Hit.Time > 0.f;
}

// 0x000a65df. InIgnore is passed by the caller and never read.
UBOOL ULevel::ToFloor(AActor* InActor, UBOOL InAlign, AActor* InIgnore)
{
    FVector Extent(InActor->CollisionRadius, InActor->CollisionRadius, InActor->CollisionHeight);
    if (Extent.X == 0.f && Extent.Y == 0.f && Extent.Z == 0.f && InActor->DrawType == 8
        && InActor->StaticMesh)
    {
        FBox Box = InActor->StaticMesh->GetRenderBoundingBox(nullptr);
        FLOAT Height = Box.Max.Z - Box.Min.Z;
        FSphere Sphere = InActor->StaticMesh->GetRenderBoundingSphere(nullptr);
        Extent = FVector(Sphere.W, Sphere.W, Height * 0.5f);
    }

    FCheckResult Hit(1.f);
    FVector End(InActor->Location.X, InActor->Location.Y, InActor->Location.Z - 524288.f);
    if (SingleLineCheck(Hit, InActor, End, InActor->Location, 0x86, Extent))
        return 0;

    if (Hit.Actor == Actors[0])
    {
        // landed on the level: the bsp has to have room at the hit point
        FCheckResult PointHit(1.f);
        if (!Hit.Actor->XLevel->Model->PointCheck(PointHit, nullptr, Hit.Location, Extent, 0))
            return 0;
    }

    FarMoveActor(InActor, Hit.Location);
    if (InAlign)
    {
        InActor->Rotation = Hit.Normal.Rotation();
        InActor->Rotation.Pitch -= 0x4000;
    }
    return 1;
}

// 0x00129074
UBOOL ULevel::FarMoveActor(AActor* Actor, const FVector& DestLocation, UBOOL Test, UBOOL bNoCheck, UBOOL bAttachedMove)
{
    if (Actor->bStatic || !Actor->bMovable)
        return 0;
    if (Actor->bCollideActors && Hash)
        Hash->RemoveActor(Actor);

    FVector OldLocation = Actor->Location;
    FVector NewLocation = DestLocation;
    UBOOL Result = 1;
    if (!bNoCheck && (Actor->bCollideWorld || (Actor->bCollideWhenPlacing && GetLevelInfo()->NetMode != 3)))
        Result = FindSpot(FVector(Actor->CollisionRadius, Actor->CollisionRadius, Actor->CollisionHeight), NewLocation);
    if (Result && !Test && !bNoCheck)
        Result = !CheckEncroachment(Actor, NewLocation, Actor->Rotation, 1);

    // when the checks above moved the actor, return without moving it or putting it back in the hash
    if (Actor->Location != OldLocation && !Test)
        return Result;

    if (Result)
    {
        if (!Test)
        {
            Actor->bJustTeleported = 1;
            if (!bAttachedMove)
                Actor->SetBase(nullptr, FVector(0.f, 0.f, 1.f), 1);
            for (INT i = 0; i < Actor->Attached.Num(); i++)
            {
                AActor* Other = Actor->Attached[i];
                if (Other && Other->AttachmentBone == NAME_None)
                    FarMoveActor(Other, Other->Location + NewLocation - Actor->Location, 0, bNoCheck, 1);
            }
        }
        if (Actor->OctreeNodes.Num() > 0 && Hash)
            Hash->RemoveActor(Actor);
        Actor->Location = NewLocation;
    }
    if (Actor->bCollideActors && Hash)
        Hash->AddActor(Actor);
    if (Result)
        Actor->SetZone(Test, 0);
    if (!InTick && Actor->MeshInstance)
        Actor->MeshInstance->UpdateAttachments();
    if (!Test)
        Actor->ClearRenderData();
    return Result;
}

INT ULevel::GetActorIndex(AActor* Actor)
{
    // port: from the end, where actors spawned in play are (an actor is listed once, so the index is the same); from
    // the start it walked the level's thousands of placed actors for every bolt destroyed
    for (INT i = Actors.Num() - 1; i >= 0; i--)
        if (Actors[i] == Actor)
            return i;
    GError->Logf(TEXT("Actor not found: %s"), Actor->GetFullName());
    return -1;
}

UBOOL ULevel::DestroyActor(AActor* Actor, UBOOL bNetForce)
{
    if (Actor->bStatic || Actor->bNoDelete)
        return 0;
    FPortZone PortZone(PZ_DestroyActor, Actor->GetClass()->GetFName().GetIndex(), 0);
    if (Actor->bDeleteMe)
        return 1;
    // only the authority destroys actors, unless forced or the actor is temporary
    if (Actor->Role != 4 && !bNetForce && !Actor->bNetTemporary)
        return 0;

    // a remote player's controller closes its connection first (sets bPendingDestroy, closes channel 0, returns 0)
    if (Actor->IsAPlayerController())
    {
        APlayerController* PC = Cast<APlayerController>(Actor);
        UNetConnection* Connection = PC ? Cast<UNetConnection>(PC->Player) : nullptr;
        if (Connection && Connection->Channels[0] && Connection->State != UNetConnection::USOCK_Closed)
        {
            PC->bPendingDestroy = 1;
            Connection->Channels[0]->Close();
            return 0;
        }
    }

    // the xbox also tells an object at 0x00459600; nothing ever sets it
    const INT ActorIndex = GetActorIndex(Actor);
    Actors.ModifyItem(ActorIndex);
    Actor->Modify();

    // the script events may destroy it again; the inner call finishes the job
    Actor->bPendingDelete = 1;
    if (Actor->GetStateFrame() && Actor->GetStateFrame()->StateNode)
    {
        Actor->eventEndState();
        if (Actor->bDeleteMe)
            return 1;
    }
    Actor->eventDestroyed();
    Actor->PostScriptDestroyed();

    if (Actor->Base)
    {
        Actor->SetBase(nullptr, FVector(0, 0, 1), 1);
        if (Actor->bDeleteMe)
            return 1;
    }
    for (INT i = 0; i < Actor->Attached.Num(); i++)
        if (Actor->Attached[i])
            Actor->Attached[i]->SetBase(nullptr, FVector(0, 0, 1), 1);
    if (Actor->bDeleteMe)
        return 1;
    for (INT i = 0; i < Actor->Touching.Num(); i++)
    {
        AActor* Other = Actor->Touching[i];
        INT OtherIndex = 0;
        if (Other && Other->Touching.FindItem(Actor, OtherIndex))
        {
            Actor->EndTouch(Other, 1);
            i--;
            if (Actor->bDeleteMe)
                return 1;
        }
    }
    if (Actor->Owner)
    {
        Actor->Owner->eventLostChild(Actor);
        if (Actor->bDeleteMe)
            return 1;
    }

    if (NetDriver)
        NetDriver->NotifyActorDestroyed(Actor);
    if (DemoRecDriver && !DemoRecDriver->ServerConnection)
        DemoRecDriver->NotifyActorDestroyed(Actor);
    if (Hash && Actor->bCollideActors)
        Hash->RemoveActor(Actor);
    Actor->ClearRenderData();
    if (ActorIndex >= 0)
        Actors[ActorIndex] = nullptr;
    GLevelsToCompact.AddUniqueItem(this);
    Actor->bDeleteMe = 1;
    // stops the actor's sounds
    if (Engine->Audio)
        Engine->Audio->NoteDestroy(Actor);
    Actor->ConditionalDestroy();

    // CleanupDestroyed deletes it later
    Actor->Deleted = FirstDeleted;
    FirstDeleted = Actor;
    return 1;
}

void ULevel::CleanupDestroyed(UBOOL bForce)
{
    if (!bForce)
        CompactActors();
    if (!FirstDeleted)
        return;
    // without bForce, waits until 128 actors are waiting
    if (!bForce)
    {
        INT Count = 0;
        for (AActor* Actor = FirstDeleted; Actor; Actor = Actor->Deleted)
            Count++;
        if (Count < 128)
            return;
    }

    // clear every reference to them, then delete them
    for (INT i = 0; i < Actors.Num(); i++)
    {
        if (AActor* Actor = Actors[i])
        {
            Actor->GetClass()->CleanupDestroyed(reinterpret_cast<BYTE*>(Actor));
            Actor->FixupSubObjectPointers();
        }
    }
    while (FirstDeleted)
    {
        AActor* Actor = FirstDeleted;
        FirstDeleted = Actor->Deleted;
        if (Actor->MeshInstance)
        {
            delete Actor->MeshInstance;
            Actor->MeshInstance = nullptr;
        }
        delete Actor;
    }
}

AActor* ULevel::SpawnActor(UClass* Class, FName InName, const FVector& Location, FRotator Rotation, AActor* Template,
    UBOOL bNoCollisionFail, UBOOL bRemoteOwned, AActor* Owner, APawn* Instigator)
{
    FPortZone PortZone(PZ_SpawnActor, Class ? Class->GetFName().GetIndex() : 0, 0);
    FVector NewLocation = Location;
    if (!Class)
    {
        GLog->Logf(NAME_Warning, TEXT("SpawnActor failed because no class was specified"));
        return nullptr;
    }
    if (Class->ClassFlags & CLASS_Abstract)
    {
        GLog->Logf(NAME_Warning, TEXT("SpawnActor failed because class %s is abstract"), Class->GetName());
        return nullptr;
    }
    if (!Class->IsChildOf(AActor::StaticClass()))
    {
        GLog->Logf(NAME_Warning, TEXT("SpawnActor failed because %s is not an actor class"), Class->GetName());
        return nullptr;
    }
    AActor* Default = static_cast<AActor*>(Class->GetDefaultObject());
    if (Default->bStatic || Default->bNoDelete)
    {
        GLog->Logf(NAME_Warning, TEXT("SpawnActor failed because class %s has bStatic or bNoDelete"), Class->GetName());
        return nullptr;
    }
    // high detail actors are left out at low detail and on dedicated servers
    if (Default->bHighDetail)
    {
        ALevelInfo* Info = GetLevelInfo();
        if (Info->DetailMode == 0 || Info->bDropDetail || Info->NetMode == 1)
            return nullptr;
    }
    if (!Template)
        Template = Default;

    // find a spot the actor fits; clients do not check actors that only collide when placed
    if ((Template->bCollideWorld || (Template->bCollideWhenPlacing && GetLevelInfo()->NetMode != 3)) && !bNoCollisionFail)
    {
        const FVector Extent(Template->CollisionRadius, Template->CollisionRadius, Template->CollisionHeight);
        if (!FindSpot(Extent, NewLocation))
            return nullptr;
    }

    // the new slot is recorded for undo
    const INT iActor = Actors.AddZeroed();
    AActor* Actor = static_cast<AActor*>(StaticConstructObject(Class, GetOuter(), InName, 0, Template, GError));
    Actors[iActor] = Actor;
    Actor->SetFlags(RF_Transactional);
    Actor->Tag = Class->GetFName();
    Actor->Region.Zone = GetLevelInfo();
    Actor->Region.iLeaf = INDEX_NONE;
    Actor->Region.ZoneNumber = 0;
    Actor->Level = GetLevelInfo();
    Actor->XLevel = this;
    Actor->bTicked = !Ticked;
    if (bRemoteOwned)
        Exchange(Actor->Role, Actor->RemoteRole);
    if (Actor->Brush)
        Actor->Brush = nullptr;
    Actor->Location = NewLocation;
    Actor->Rotation = Rotation;
    if (Actor->bCollideActors && Hash)
        Hash->AddActor(Actor);
    Actor->CurrentPhysicsVolume = GetLevelInfo()->CurrentPhysicsVolume;
    Actor->SetOwner(Owner);
    Actor->bSelected = 0;
    Actor->Instigator = Instigator;
    KInitActorKarma(Actor);

    Actor->InitExecution();
    Actor->Spawned();
    Actor->eventPreBeginPlay();
    if (Actor->bDeleteMe)
        return nullptr;
    Actor->eventBeginPlay();
    if (Actor->bDeleteMe)
        return nullptr;
    Actor->SetZone(iActor == 0, 1);
    Actor->ClearRenderData();

    if (!bNoCollisionFail)
    {
        if (Actor->bCollideActors && Hash)
            Hash->RemoveActor(Actor);
        if (CheckEncroachment(Actor, Actor->Location, Actor->Rotation, 1))
        {
            DestroyActor(Actor);
            return nullptr;
        }
        if (Actor->bCollideActors && Hash)
            Hash->AddActor(Actor);
    }

    Actor->eventPostBeginPlay();
    Actor->eventPostLoadBeginPlay();
    Actor->Unknown14C();
    if (Actor->bDeleteMe)
        return nullptr;
    Actor->PostBeginPlay();
    Actor->eventSetInitialState();

    // physics 0 is none, 5 is rotating
    if (!Actor->Base && Actor->bCollideWorld && Actor->bShouldBaseAtStartup && (Actor->Physics == 0 || Actor->Physics == 5))
        Actor->FindBase();

    if (InTick)
    {
        FActorLink* Link = reinterpret_cast<FActorLink*>(GEngineMem.PushBytes(sizeof(FActorLink), 16));
        Link->Actor = Actor;
        Link->Next = NewlySpawned;
        NewlySpawned = Link;
    }
    if (!bRemoteOwned)
        Actor->eventPostNetBeginPlay();
    return Actor;
}

// 0x00128849
ABrush* ULevel::SpawnBrush()
{
    return static_cast<ABrush*>(SpawnActor(ABrush::StaticClass()));
}
// 0x00128898. the viewport takes the free camera named after it, or a new one.
void ULevel::SpawnViewActor(UViewport* Viewport)
{
    for (INT i = 0; i < Actors.Num(); i++)
    {
        ACamera* Camera = Cast<ACamera>(Actors[i]);
        if (Camera && !Camera->Player && Viewport->GetFName() == Camera->Tag)
        {
            Viewport->Actor = Camera;
            break;
        }
    }
    if (!Viewport->Actor)
    {
        ACamera* Camera = static_cast<ACamera*>(SpawnActor(ACamera::StaticClass(), NAME_None, FVector(-500.f, -300.f, 300.f), FRotator(0, 0, 0), nullptr, 1));
        Viewport->Actor = Camera;
        Camera->ViewTarget = Camera;
        Camera->Tag = Viewport->GetFName();
    }
    APlayerController* Actor = Viewport->Actor;
    if (!Actor->PlayerInput)
    {
        Actor->eventInitInputSystem();
        if (!Actor->PlayerInput)
            Actor->PlayerInput = Cast<UPlayerInput>(StaticConstructObject(UPlayerInput::StaticClass(), Actor, NAME_None, 0, nullptr, GError));
    }
    Actor->SetFlags(0x300000);
    Actor->ClearFlags(1);
    Actor->Player = Viewport;
    Actor->ShowFlags = 0x33c6844d;
    Actor->RendMap = 5;
    Actor->SetZone(0, 1);
}

// an actor carried over from the last level, its travel properties still as text lines
struct FTravelActor
{
    AActor* Actor;
    FString Name;
    TArray<FString> Lines;

    // 0x0012d06a
    FTravelActor(AActor* InActor, const TCHAR* InName) : Actor(InActor), Name(InName) {}
};

// the characters of a travel property name: letters, the latin-1 letters, digits and _
static UBOOL IsTravelNameChar(TCHAR C)
{
    SBYTE c = (SBYTE)C;
    return (c > '@' && c < '[') || (c > -0x41 && c < -0x30) || (c > -0x30 && c < -0x29) || (c > -0x29 && c < -0x22)
        || c == -0x76 || c == -0x72 || c == -2 || (c > '`' && c < '{') || (c > -0x21 && c < -0x10) || (c > -0x10 && c < -9)
        || (c > -9 && c < -2) || c == -0x66 || c == -0x62 || c == -0x22 || (c > '/' && c < ':') || c == '_';
}

// 0x0012dbbf. logs the player in through the game, possesses the new controller and brings its travelling
// inventory over from TravelInfo.
APlayerController* ULevel::SpawnPlayActor(UPlayer* Player, BYTE RemoteRole, const FURL& URL, FString& Error)
{
    Error = TEXT("");
    UPackageMap* PackageMap = NULL;
    if (UNetConnection* Connection = Cast<UNetConnection>(Player))
        PackageMap = Connection->PackageMap;
    TCHAR Options[1024] = {};
    for (INT i = 0; i < URL.Op.Num(); i++)
    {
        appStrcat(Options, TEXT("?"));
        appStrcat(Options, *URL.Op[i]);
    }
    INT SavedActorCount = Actors.Num();
    APlayerController* Actor = GetLevelInfo()->Game->eventLogin(FString(*URL.Portal), FString(Options), Error);
    if (!Actor)
    {
        GLog->Logf(NAME_Warning, TEXT("Login failed: %s"), *Error);
        return NULL;
    }
    // on xbox live the connection's challenge response names the player
    if (UNetDriver::GetNetworkState() == 2)
    {
        Actor->Gamertag = URL.GetOption(TEXT("XGAMERTAG="), TEXT(""));
        if (!Actor->Gamertag.Len())
            GLog->Logf(TEXT("No Gamertag/XUID specified in CHALLENGE response."));
        else
        {
            for (TCHAR* C = (TCHAR*)*Actor->Gamertag; *C; C++)
                if (*C == '_')
                    *C = ' ';
            Actor->xuid = URL.GetOption(TEXT("XUID="), TEXT(""));
            Actor->Skill = appAtoi(URL.GetOption(TEXT("SKILL="), TEXT("")));
            FStringOutputDevice Out;
            Engine->Client->Exec(*FString::Printf(TEXT("XLIVE IS_GUEST %s"), *Actor->xuid), Out);
            Actor->bIsGuest = Out == TEXT("TRUE");
            GLog->Logf(TEXT("Extracted gamertag/xuid[g] from CHALLENGE response: %s/%s[%d]"), *Actor->Gamertag, *Actor->xuid, Actor->bIsGuest);
        }
    }
    // travelling inventory is only taken by a controller spawned just now, outside .cts maps
    UBOOL bAcceptTravel = SavedActorCount != Actors.Num();
    FString MapCaps = URL.Map.Caps();
    if (MapCaps.InStr(TEXT(".CTS"), 1) >= 0)
        bAcceptTravel = 0;
    if (!Actor->bShouldTravelInv)
        bAcceptTravel = 0;
    Actor->SetPlayer(Player);
    Actor->Role = 4; // ROLE_Authority
    Actor->RemoteRole = RemoteRole;
    Actor->ShowFlags = 0x334cc80c;
    Actor->RendMap = 5;
    GetLevelInfo()->Game->eventPostLogin(Actor);
    if (!Actor->Pawn)
        return Actor;
    Actor->eventTravelPreAccept();
    Actor->Pawn->eventTravelPreAccept();
    const TCHAR* TravelStr = NULL;
    if (bAcceptTravel)
    {
        const TCHAR* Name = URL.GetOption(TEXT("NAME="), *FURL::DefaultName);
        if (Name)
        {
            if (FString* Found = TravelInfo.Find(FString(Name)))
                TravelStr = **Found;
        }
        // standalone, the first traveller's will do
        if (!TravelStr && GetLevelInfo()->NetMode == 0 && TravelInfo.Num() > 0)
            TravelStr = *TravelInfo.ValueAt(0);
    }
    TArray<FTravelActor> Travellers;
    TCHAR ClassName[256], ActorName[256], Line[256];
    while (TravelStr && Parse(TravelStr, TEXT("CLASS="), ClassName, 256) && Parse(TravelStr, TEXT("NAME="), ActorName, 256))
    {
        FTravelActor* Traveller = NULL;
        UClass* Class = StaticLoadClass(AActor::StaticClass(), NULL, ClassName, NULL, 0x22, PackageMap);
        if (Class)
        {
            AActor* Travelling = Actor->Pawn;
            if (!Class->IsChildOf(APawn::StaticClass()))
                Travelling = SpawnActor(Class, NAME_None, Actor->Pawn->Location, Actor->Pawn->Rotation, NULL, 1, 0, Actor->Pawn, NULL);
            if (Travelling)
                Traveller = new (&Travellers[Travellers.Add(1)]) FTravelActor(Travelling, ActorName);
        }
        // the lines after the header, up to }, are its properties
        ParseLine(&TravelStr, Line, 256, 1);
        ParseLine(&TravelStr, Line, 256, 1);
        while (ParseLine(&TravelStr, Line, 256, 1) && appStrcmp(Line, TEXT("}")))
            if (Traveller)
                new (&Traveller->Lines[Traveller->Lines.Add(1)]) FString(Line);
    }
    INT NumTravellers = Travellers.Num();
    for (INT t = 0; t < NumTravellers; t++)
    {
        FTravelActor& Traveller = Travellers[t];
        for (INT l = 0; l < Traveller.Lines.Num(); l++)
        {
            const TCHAR* Str = *Traveller.Lines[l];
            while (*Str == ' ')
                Str++;
            TCHAR VarName[256];
            TCHAR* Out = VarName;
            while (IsTravelNameChar(*Str))
                *Out++ = *Str++;
            *Out = 0;
            INT Index = 0;
            if (*Str == '[')
            {
                const TCHAR* Digits = Str + 1;
                Index = appAtoi(Digits);
                while (*Digits > '/' && *Digits < ':')
                    Digits++;
                Str = Digits + 1;
                if (*Digits != ']')
                    continue;
            }
            if (*Str != '=')
                continue;
            for (TFieldIterator<UProperty> It(Traveller.Actor->GetClass()); It; ++It)
            {
                if (!(It->PropertyFlags & CPF_Travel) || appStricmp(It->GetName(), VarName) || Index >= It->ArrayDim)
                    continue;
                BYTE* Data = (BYTE*)Traveller.Actor + It->Offset + Index * It->GetElementSize();
                UObjectProperty* ObjectProp = Cast<UObjectProperty>(*It);
                if (ObjectProp && ObjectProp->PropertyClass->IsChildOf(AActor::StaticClass()))
                {
                    // an actor reference names another traveller
                    for (INT k = 0; k < NumTravellers; k++)
                    {
                        if (Travellers[k].Name == Str + 1)
                        {
                            *(AActor**)Data = Travellers[k].Actor;
                            break;
                        }
                    }
                }
                else
                    It->ImportText(Str + 1, Data, 0);
            }
        }
    }
    for (INT t = 0; t < NumTravellers; t++)
        Travellers[t].Actor->eventTravelPreAccept();
    GetLevelInfo()->Game->eventAcceptInventory(Actor->Pawn);
    for (INT t = 0; t < NumTravellers; t++)
        Travellers[t].Actor->eventTravelPostAccept();
    Actor->eventTravelPostAccept();
    return Actor;
}

// a spot near Location where a box of Extent fits: as it is, then through CheckSlice, then pushed away from the sides
// that block it
UBOOL ULevel::FindSpot(const FVector& Extent, FVector& Location)
{
    FCheckResult Hit(1.f);
    if (!EncroachingWorldGeometry(Hit, Location, Extent, 0, GetLevelInfo()))
        return 1;
    if (Extent.IsZero())
        return 0;

    const FVector StartLocation = Location;
    INT bKeepTrying = 1;
    if (CheckSlice(Location, Extent, bKeepTrying))
        return 1;
    if (!bKeepTrying)
        return 0;

    // test the four corners with a half size box; move towards the ones that are clear, at most two
    INT NumClear = 0;
    Location = StartLocation;
    const FVector HalfExtent(Extent.X * 0.5f, Extent.Y * 0.5f, 1.f);
    for (INT i = -1; i < 2; i += 2)
    {
        for (INT j = -1; j < 2; j += 2)
        {
            if (NumClear >= 2)
                continue;
            const FLOAT DeltaX = (FLOAT)i * Extent.X * 0.55f;
            const FLOAT DeltaY = (FLOAT)j * Extent.Y * 0.55f;
            if (!EncroachingWorldGeometry(Hit, FVector(StartLocation.X + DeltaX, StartLocation.Y + DeltaY, StartLocation.Z), HalfExtent, 0, GetLevelInfo()))
            {
                NumClear++;
                Location.X += DeltaX;
                Location.Y += DeltaY;
            }
        }
    }
    if (!NumClear)
        return 0;
    // one clear corner: go twice as far
    if (NumClear == 1)
        Location = Location * 2.f - StartLocation;

    // the way there must be open, and the spot clear
    SingleLineCheck(Hit, nullptr, Location, StartLocation, 0x86, FVector(0.f, 0.f, 0.f));
    if (Hit.Actor || EncroachingWorldGeometry(Hit, Location, Extent, 0, GetLevelInfo()))
        return 0;
    // then slide back towards the start, stopping at whatever is in the way
    const FVector Back = StartLocation + (StartLocation - Location) * 0.2f;
    SingleLineCheck(Hit, nullptr, Back, Location, 0x86, Extent);
    if (Hit.Actor)
        Location = Hit.Location;
    return 1;
}

// whether a box of Extent fits at Location once moved up or down onto what is below a thin slice of it. bKeepTrying
// is set when the slice itself is blocked.
UBOOL ULevel::CheckSlice(FVector& Location, const FVector& Extent, INT& bKeepTrying)
{
    FCheckResult Hit(1.f);
    const FVector SliceExtent(Extent.X, Extent.Y, 1.f);
    bKeepTrying = 0;
    if (EncroachingWorldGeometry(Hit, Location, SliceExtent, 0, GetLevelInfo()))
    {
        bKeepTrying = 1;
        return 0;
    }

    // the slice dropped through the box's full height
    SingleLineCheck(Hit, nullptr, Location - FVector(0.f, 0.f, 2.f * Extent.Z), Location, 0x86, SliceExtent);
    const FVector Normal = Hit.Normal;
    if (Hit.Actor)
    {
        if (Hit.Time <= 0.5f)
        {
            // the floor is in the lower half: stand on it
            const FLOAT Raise = (0.5f - Hit.Time) * 2.f;
            Location = FVector(Location.X + Raise * 0.f, Location.Y + Raise * 0.f, Extent.Z * Raise + Location.Z + 1.f);
            if (!EncroachingWorldGeometry(Hit, Location, Extent, 0, GetLevelInfo()))
                return 1;
            Location = FVector(Location.X + Normal.X * Extent.X, Location.Y + Normal.Y * Extent.X, Location.Z + Extent.X * 0.f);
            return !EncroachingWorldGeometry(Hit, Location, Extent, 0, GetLevelInfo());
        }
        const FLOAT Lower = Hit.Time * 2.f - 1.f;
        Location = FVector(Location.X - Lower * 0.f, Location.Y - Lower * 0.f, Location.Z - Extent.Z * Lower + 1.f);
    }
    else
    {
        Location.Z -= Extent.Z;
    }

    if (!EncroachingWorldGeometry(Hit, Location, Extent, 0, GetLevelInfo()))
    {
        // settle back up against whatever is above
        SingleLineCheck(Hit, nullptr, FVector(Location.X, Location.Y, Location.Z + Extent.Z), Location, 0x86, Extent);
        if (Hit.Actor)
            Location = Hit.Location;
        return 1;
    }
    Location = FVector(Location.X + Normal.X * Extent.X, Location.Y + Normal.Y * Extent.X, Location.Z + Extent.X * 0.f);
    return !EncroachingWorldGeometry(Hit, Location, Extent, 0, GetLevelInfo());
}

UBOOL ULevel::CheckEncroachment(AActor* Actor, const FVector& TestLocation, const FRotator& TestRotation, UBOOL bTouchNotify)
{
    FPortZone PortZone(PZ_Encroach);
    if (!Actor->bCollideActors && !Actor->bBlockActors && !Actor->bBlockPlayers)
        return 0;

    // an encroacher carries what it hits along: these map a point from where it is to where it would be
    FMatrix WorldToLocal;
    FMatrix TestLocalToWorld;
    if (Actor->IsEncroacher())
    {
        WorldToLocal = Actor->WorldToLocal();
        const FVector OldLocation = Actor->Location;
        const FRotator OldRotation = Actor->Rotation;
        Actor->Location = TestLocation;
        Actor->Rotation = TestRotation;
        TestLocalToWorld = Actor->LocalToWorld();
        Actor->Location = OldLocation;
        Actor->Rotation = OldRotation;
    }

    FMemMark Mark(GMem);
    FCheckResult* FirstHit = Hash ? Hash->ActorEncroachmentCheck(GMem, Actor, TestLocation, TestRotation, 0x9f, 0) : nullptr;
    for (FCheckResult* Test = FirstHit; Test; Test = Test->GetNext())
    {
        AActor* Other = Test->Actor;
        if (Other == Actor || Other == GetLevelInfo() || Other->IsJoinedTo(Actor) || !Actor->IsBlockedBy(Other))
            continue;

        // an encroacher pushes what isn't one out of its way, except a karma body (physics 13) and pawns
        if (Actor->IsEncroacher() && !Other->IsEncroacher() && !(Actor->Physics == 13 && Other->IsA(APawn::StaticClass())))
        {
            FVector PushVect = TestLocation - Actor->Location;
            if (TestRotation != Actor->Rotation)
            {
                const FVector& Point = Other->Location;
                PushVect = (TestLocalToWorld.TransformFVector(WorldToLocal.TransformFVector(Point)) - Point) * 1.5f + PushVect;
            }
            Other->moveSmooth(PushVect);

            // whether the pushed actor is clear of the moved one
            const FVector OldLocation = Actor->Location;
            const FRotator OldRotation = Actor->Rotation;
            Actor->Location = TestLocation;
            Actor->Rotation = TestRotation;
            FCheckResult Hit(1.f);
            UBOOL bClear;
            if (Other->Brush && Other->IsAVolume())
                bClear = Other->GetPrimitive()->PointCheck(Hit, Other, Actor->Location,
                    FVector(Actor->CollisionRadius, Actor->CollisionRadius, Actor->CollisionHeight), 0);
            else
                bClear = Actor->GetPrimitive()->PointCheck(Hit, Actor, Other->Location,
                    FVector(Other->CollisionRadius, Other->CollisionRadius, Other->CollisionHeight), 0);
            Actor->Location = OldLocation;
            Actor->Rotation = OldRotation;
            if (bClear)
            {
                // moves it back towards the encroacher, which now stands at the test location
                Actor->Location = TestLocation;
                const FVector BackVect = PushVect * -1.f;
                MoveActor(Other, BackVect, Other->Rotation, Hit, 0, 0, 0, 0, 0);
                Actor->Location = OldLocation;
                continue;
            }
        }
        if (Actor->eventEncroachingOn(Other))
        {
            Mark.Pop();
            return 1;
        }
    }

    // untouch what the actor no longer overlaps
    if (bTouchNotify)
    {
        for (INT i = 0; i < Actor->Touching.Num();)
        {
            if (Actor->Touching[i] && !Actor->IsOverlapping(Actor->Touching[i]))
                Actor->EndTouch(Actor->Touching[i], 0);
            else
                i++;
        }
    }
    // what blocks the actor is told it is encroached on; the rest is touched
    for (FCheckResult* Test = FirstHit; Test; Test = Test->GetNext())
    {
        AActor* Other = Test->Actor;
        if (Other == Actor || Other->IsJoinedTo(Actor) || Other == GetLevelInfo())
            continue;
        if (Actor->IsBlockedBy(Other))
            Other->eventEncroachedBy(Actor);
        else if (bTouchNotify)
            Actor->BeginTouch(Other);
    }
    Mark.Pop();
    return 0;
}

// the hit nearest Location; true for none
UBOOL ULevel::SinglePointCheck(FCheckResult& Hit, const FVector& Location, const FVector& Extent, DWORD ExtraNodeFlags,
    ALevelInfo* Level, UBOOL bActors)
{
    FMemMark Mark(GMem);
    FCheckResult* Check = MultiPointCheck(GMem, Location, Extent, ExtraNodeFlags, Level, bActors, 0, 0);
    if (!Check)
    {
        Mark.Pop();
        return 1;
    }
    Hit = *Check;
    for (Check = Check->GetNext(); Check; Check = Check->GetNext())
        if ((Check->Location - Location).SizeSquared() < (Hit.Location - Location).SizeSquared())
            Hit = *Check;
    Mark.Pop();
    return 0;
}

// true when the box overlaps world geometry; Hit gets the first overlap
UBOOL ULevel::EncroachingWorldGeometry(FCheckResult& Hit, const FVector& Location, const FVector& Extent,
    DWORD ExtraNodeFlags, ALevelInfo* Level)
{
    FMemMark Mark(GMem);
    UBOOL bHit = 1;
    if (FCheckResult* Check = MultiPointCheck(GMem, Location, Extent, ExtraNodeFlags, Level, 1, 1, 1))
        Hit = *Check;
    else
        bHit = 0;
    Mark.Pop();
    return bHit;
}

// the first hit, skipping hits on level surfaces with poly flag 0x80 when TraceFlags has 0x100; true for none
UBOOL ULevel::SingleLineCheck(FCheckResult& Hit, AActor* SourceActor, const FVector& End, const FVector& Start,
    DWORD TraceFlags, const FVector& Extent)
{
    FPortZone PortZone(PZ_LineCheck, SourceActor ? SourceActor->GetClass()->GetFName().GetIndex() : 0, 0);
    FMemMark Mark(GMem);
    // 0x400 asks for one result
    FCheckResult* First = MultiLineCheck(GMem, End, Start, Extent, (TraceFlags & 4) ? GetLevelInfo() : nullptr, TraceFlags | 0x400, SourceActor);
    while (First && First->Actor == Actors[0] && (TraceFlags & 0x100) && (Model->Surfs[Model->Nodes[First->Item].iSurf].PolyFlags & 0x80))
        First = First->GetNext();
    if (First)
    {
        Hit = *First;
    }
    else
    {
        Hit.Actor = nullptr;
        Hit.Time = 1.f;
    }
    Mark.Pop();
    return First == nullptr;
}

// port: here and in MultiLineCheck the pc (engine 0x104440b0, 0x10444580) walks all 64 zone slots. those past the
// level's zones only give the level info again, and ListZoneTerrains always leaves its own terrain list empty.
// the level's model, then each terrain whose hit lies in its own zone, then the actors (only world geometry when
// bOnlyWorldGeometry). the actor check replaces the list built so far. bSingleResult stops at the first hit.
FCheckResult* ULevel::MultiPointCheck(FMemStack& Mem, const FVector& Location, const FVector& Extent,
    DWORD ExtraNodeFlags, ALevelInfo* Level, UBOOL bActors, UBOOL bOnlyWorldGeometry, UBOOL bSingleResult)
{
    FPortZone PortZone(PZ_PointCheck);
    FCheckResult* Result = nullptr;
    // debug boxes
    if (Unknown1124 && GTempLineBatcher)
    {
        FBox Box;
        Box.Min = Location - Extent;
        Box.Max = Location + Extent;
        Box.IsValid = 1;
        FColor Color;
        Color.B = 255;
        Color.G = 128;
        Color.R = 0;
        Color.A = 255;
        GTempLineBatcher->AddBox(Box, Color);
    }
    if (Level)
    {
        FCheckResult Hit(1.f);
        if (!Level->XLevel->Model->PointCheck(Hit, nullptr, Location, Extent, 0))
        {
            Hit.Next = nullptr;
            Result = new(Mem.PushBytes(sizeof(FCheckResult), 16)) FCheckResult(Hit);
            Result->Actor = Level;
            if (bSingleResult)
                return Result;
        }
    }
    for (INT iZone = 0; iZone < Model->NumZones; iZone++)
    {
        AZoneInfo* Zone = static_cast<AZoneInfo*>(GetZoneActor(iZone));
        if (!Zone || !Zone->bTerrainZone)
            continue;
        for (INT i = 0; i < Zone->Terrains.Num(); i++)
        {
            FCheckResult Hit(1.f);
            if (Zone->Terrains[i]->PointCheck(Hit, Location, Extent, 0) || Model->PointRegion(GetLevelInfo(), Hit.Location).Zone != Zone)
                continue;
            Hit.Next = Result;
            Result = new(Mem.PushBytes(sizeof(FCheckResult), 16)) FCheckResult(Hit);
            Result->Actor = Zone->Terrains[i];
            if (bSingleResult)
                return Result;
        }
    }
    if (bActors && Hash)
        Result = Hash->ActorPointCheck(Mem, Location, Extent, bOnlyWorldGeometry ? 0x86 : 0x9f, ExtraNodeFlags, bSingleResult);
    return Result;
}

namespace
{
    // 0x001283c7
    int CompareHits(const void* A, const void* B)
    {
        const FLOAT TimeA = static_cast<const FCheckResult*>(A)->Time;
        const FLOAT TimeB = static_cast<const FCheckResult*>(B)->Time;
        return TimeA < TimeB ? -1 : TimeA > TimeB ? 1 : 0;
    }
}

// 0x000844aa. name invented. the zone's actor, or the level info for none.
AActor* ULevel::GetZoneActor(INT iZone)
{
    return Model->Zones[iZone].ZoneActor ? static_cast<AActor*>(Model->Zones[iZone].ZoneActor) : Actors[0];
}

// hits on the level's bsp, its terrain and its actors, sorted by time. each hit shortens the rest of the trace.
FCheckResult* ULevel::MultiLineCheck(FMemStack& Mem, const FVector& End, const FVector& Start, const FVector& Size,
    ALevelInfo* LevelInfo, DWORD TraceFlags, AActor* SourceActor)
{
    FPortZone PortZone(PZ_LineCheck, SourceActor ? SourceActor->GetClass()->GetFName().GetIndex() : 0, 0);
    if (GPortProfileOn)
        PortCountLineCheck(SourceActor, !Size.IsZero());
    // port: each record is set up when it is used; the xbox sets up all 64 for every trace
    alignas(FCheckResult) BYTE HitStorage[64 * sizeof(FCheckResult)];
    FCheckResult* const Hits = reinterpret_cast<FCheckResult*>(HitStorage);
    new(&Hits[0]) FCheckResult;
    INT NumHits = 0;
    FVector TraceEnd = End;
    FLOAT Dilation = 1.f;
    // TRACE_Level
    if ((TraceFlags & 4) && LevelInfo && !LevelInfo->XLevel->Model->LineCheck(Hits[0], nullptr, TraceEnd, Start, Size, 0, TraceFlags))
    {
        Hits[0].Actor = LevelInfo;
        const FLOAT Dist = (Hits[0].Location - Start).Size();
        Dilation = Min(1.f, ((Dist + 5.f) * Hits[0].Time) / (Dist + 0.0001f));
        TraceEnd = Start + (End - Start) * Dilation;
        NumHits = 1;
    }
    // 0x200 stops at the first hit
    if (!(NumHits && (TraceFlags & 0x200)))
    {
        if (TraceFlags & 4)
        {
            for (INT iZone = 0; iZone < Model->NumZones; iZone++)
            {
                AZoneInfo* Zone = static_cast<AZoneInfo*>(GetZoneActor(iZone));
                if (!Zone || !Zone->bTerrainZone)
                    continue;
                for (INT i = 0; i < Zone->Terrains.Num(); i++)
                {
                    FCheckResult& Hit = *new(&Hits[NumHits]) FCheckResult;
                    if (Zone->Terrains[i]->LineCheck(Hit, TraceEnd, Start, Size, TraceFlags, 0) || Model->PointRegion(GetLevelInfo(), Hit.Location).Zone != Zone)
                        continue;
                    ATerrainInfo* Terrain = Zone->Terrains[i];
                    Hit.Actor = Terrain;
                    Hit.Time *= Dilation;
                    // the first layer's material and its surface type, else the terrain's, its zone's or its level's
                    if (Cast<ATerrainInfo>(Terrain))
                    {
                        Hit.Material = Terrain->Layers[0].Texture;
                        if (Hit.Material)
                            Hit.TypeOfMaterial = Hit.Material->TypeOfMaterial;
                        if (!Hit.TypeOfMaterial)
                        {
                            Hit.TypeOfMaterial = Terrain->TypeOfMaterial;
                            if (!Hit.TypeOfMaterial)
                            {
                                if (Terrain->Region.Zone)
                                    Hit.TypeOfMaterial = Terrain->Region.Zone->ZoneDefaultMaterial;
                                if (!Hit.TypeOfMaterial)
                                    Hit.TypeOfMaterial = Terrain->Level->ZoneDefaultMaterial;
                            }
                        }
                    }
                    const FLOAT Dist = (Hit.Location - Start).Size();
                    Dilation = Min(1.f, ((Dist + 20.f) * Hit.Time) / (Dist + 0.0001f));
                    TraceEnd = Start + (End - Start) * Dilation;
                    NumHits++;
                }
            }
        }
        // the actor traces: 0x1 pawns, 0x2 movers, 0x8 volumes, 0x10 world geometry, 0x80 others
        if ((!NumHits || !(TraceFlags & 0x200)) && (TraceFlags & 0x9b) && Hash)
        {
            FCheckResult* ActorHits;
            {
                FPortZone PortOctree(PZ_LineOctree);
                ActorHits = Hash->ActorLineCheck(Mem, TraceEnd, Start, Size, TraceFlags, 0, SourceActor);
            }
            for (FCheckResult* Hit = ActorHits; Hit && NumHits < 64; Hit = Hit->GetNext())
            {
                Hit->Time *= Dilation;
                new(&Hits[NumHits++]) FCheckResult(*Hit);
            }
        }
    }

    FCheckResult* Result = nullptr;
    if (NumHits)
    {
        // pc (engine 0x10444580): appQsort, so hits at the same time keep the order the pc leaves them in
        if (NumHits > 1)
            appQsort(Hits, NumHits, sizeof(FCheckResult), CompareHits);
        Result = reinterpret_cast<FCheckResult*>(Mem.PushBytes(NumHits * static_cast<INT>(sizeof(FCheckResult)), 16));
        for (INT i = 0; i < NumHits; i++)
        {
            new(&Result[i]) FCheckResult(Hits[i]);
            Result[i].Next = i + 1 < NumHits ? &Result[i + 1] : nullptr;
        }
    }
    // debug lines
    if (Unknown111C && Size.IsZero() && GTempLineBatcher)
    {
        GTempLineBatcher->AddLine(Start, TraceEnd, Result ? FColor(0x80, 0xff, 0x00, 0xff) : FColor(0x40, 0x40, 0xff, 0xff));
    }
    else if (Unknown1120 && !Size.IsZero() && GTempLineBatcher)
    {
        const FColor Color = Result ? FColor(0xff, 0xff, 0x00, 0xff) : FColor(0x40, 0x40, 0xff, 0xff);
        GTempLineBatcher->AddLine(Start, TraceEnd, Color);
        FBox Box;
        Box.Min = TraceEnd - Size;
        Box.Max = TraceEnd + Size;
        Box.IsValid = 1;
        GTempLineBatcher->AddBox(Box, Color);
    }
    return Result;
}

void ULevel::DetailChange(BYTE NewDetail)
{
    GCoronas.Reset();
    GetLevelInfo()->DetailMode = NewDetail;
    if (GetLevelInfo()->Game)
        GetLevelInfo()->Game->eventDetailChange();
    for (INT i = 0; i < Actors.Num(); i++)
        if (Actors[i])
            Actors[i]->StaticFilterState = 0;
}

// 0x001319f7
void UNetConnection::SetActorDirty(AActor* DirtyActor)
{
    if (!Actor || State != USOCK_Open)
        return;
    if (UActorChannel** Channel = ActorChannels.Find(DirtyActor))
    {
        if (*Channel)
            (*Channel)->Unknown8C = 1;
    }
}

// 0x00131a24. every actor goes to the demo's one connection. recording on a client swaps the roles while it replicates.
INT ULevel::TickDemoRecord(FLOAT DeltaSeconds)
{
    UNetConnection* Connection = DemoRecDriver->ClientConnections[0];
    for (INT iActor = iFirstNetRelevantActor; iActor < Actors.Num(); iActor++)
    {
        AActor* Actor = Actors[iActor];
        const UBOOL bClientRecord = static_cast<ALevelInfo*>(Actors[0])->NetMode == 3;
        if (!Actor)
            continue;
        if (!((bClientRecord && Actor->bTearOff) || Actor->RemoteRole != 0 || (bClientRecord && Actor->Role != 0 && Actor->Role != 4)))
            continue;
        INT SentIndex;
        if (Actor->bNetTemporary && Connection->SentTemporaries.FindItem(Actor, SentIndex))
            continue;
        if (!Actor->bStatic && static_cast<AActor*>(Actor->GetClass()->GetDefaultObject())->bStatic)
            continue;

        UActorChannel** Found = Connection->ActorChannels.Find(Actor);
        UActorChannel* Channel = Found ? *Found : nullptr;
        if (!Channel)
        {
            if (Connection->PackageMap->ObjectToIndex(Actor->GetClass()) == INDEX_NONE)
                continue;
            Channel = static_cast<UActorChannel*>(Connection->CreateChannel(CHTYPE_Actor, 1));
            // faithful: the xbox sets the actor before checking the channel
            Channel->SetChannelActor(Actor);
            if (!Channel)
                continue;
        }
        if (!Channel->IsNetReady(0))
            continue;

        Actor->bDemoRecording = 1;
        Actor->bNetDirty = 1;
        Actor->bClientDemoRecording = bClientRecord;
        UBOOL bTornOff = 0;
        if (bClientRecord)
        {
            if (Actor->bTearOff && Actor->Role == 4 && Actor->RemoteRole == 0)
            {
                bTornOff = 1;
                Actor->RemoteRole = 2;
            }
            else
            {
                const BYTE Saved = Actor->RemoteRole;
                Actor->RemoteRole = Actor->Role;
                Actor->Role = Saved;
            }
        }
        Channel->ReplicateActor();
        if (bClientRecord)
        {
            if (bTornOff)
            {
                Actor->RemoteRole = 0;
            }
            else
            {
                const BYTE Saved = Actor->RemoteRole;
                Actor->RemoteRole = Actor->Role;
                Actor->Role = Saved;
            }
        }
        Actor->bDemoRecording = 0;
        Actor->bClientDemoRecording = 0;
    }
    return 1;
}

// 0x00131be5
INT ULevel::TickDemoPlayback(FLOAT DeltaSeconds)
{
    ALevelInfo* Info = static_cast<ALevelInfo*>(Actors[0]);
    // 3 is the connecting action
    if (Info->LevelAction == 3 && DemoRecDriver->ServerConnection->State != UNetConnection::USOCK_Pending)
    {
        Info->LevelAction = 0;
        Engine->SetProgress(TEXT(""), TEXT(""), 0.f);
    }
    if (DemoRecDriver->ServerConnection->State == UNetConnection::USOCK_Closed
        && !static_cast<UDemoRecDriver*>(DemoRecDriver)->bLoop
        && !Engine->Client->IsLostLinkMenuOpen())
    {
        Engine->SetClientTravel(Engine->Client->Viewports[0], TEXT("?entry"), 0, 0);
    }
    return 1;
}

void ULevel::UpdateTime(ALevelInfo* Info)
{
    appSystemTime(Info->Year, Info->Month, Info->DayOfWeek, Info->Day, Info->Hour, Info->Minute, Info->Second,
        Info->Millisecond);
}

UBOOL ULevel::IsPaused()
{
    // a pause takes PauseDelay seconds to start
    ALevelInfo* Info = GetLevelInfo();
    return Info->Pauser && Info->PauseDelay <= Info->TimeSeconds;
}
// 0x000a6eea. faithful bug: the xbox passes Acronym by value, so LONE= gets its length
// and the optional %s gets bLonePlayer, which drops Optional.
void ULevel::WelcomePlayer(UNetConnection* Connection, TCHAR* Optional)
{
    Connection->PackageMap->Copy(Connection->Driver->MasterMap);
    Connection->SendPackageMap();
    ALevelInfo* LevelInfo = GetLevelInfo();
    FString& Acronym = LevelInfo->Game->Acronym;
    const INT AcronymNum = Acronym.Len() ? Acronym.Len() + 1 : 0;
    if (Optional[0])
        Connection->Logf(TEXT("WELCOME LEVEL=%s GAMETYPE=%s LONE=%i %s"), GetOuter()->GetName(), *Acronym, AcronymNum, (const TCHAR*)(PTRINT)LevelInfo->bLonePlayer);
    else
        Connection->Logf(TEXT("WELCOME LEVEL=%s GAMETYPE=%s LONE=%i"), GetOuter()->GetName(), *Acronym, AcronymNum);
    Connection->FlushNet();
}
// 0x000a7c6b. each zone's terrains.
void ListZoneTerrains(ULevel* Level)
{
    UModel* Model = Level->Model;
    if (!Model)
        return;
    for (INT i = 0; i < 64; i++)
        if (Model->Zones[i].ZoneActor)
            static_cast<AZoneInfo*>(Model->Zones[i].ZoneActor)->Terrains.Empty();
    for (INT i = 0; i < Level->Actors.Num(); i++)
    {
        AActor* Actor = Level->Actors[i];
        if (!Actor || Actor->bDeleteMe || !Actor->IsA(ATerrainInfo::StaticClass()))
            continue;
        Actor->SetZone(1, 0);
        if (Level->Actors[i]->Region.Zone)
        {
            ATerrainInfo* Terrain = Cast<ATerrainInfo>(Level->Actors[i]);
            Level->Actors[i]->Region.Zone->Terrains.AddUniqueItem(Terrain);
        }
    }
    if (Level->Actors[0])
        static_cast<AZoneInfo*>(Level->Actors[0])->Terrains.Empty();
}

// 0x0019bc03. returns the element's index, or INDEX_NONE for an empty section.
static INT AddBatchElement(FStaticMeshBatch& Batch, AActor* Actor, INT iSection)
{
    const FStaticMeshSection& Section = Actor->StaticMesh->Sections[iSection];
    if (!Section.NumPrimitives)
        return INDEX_NONE;
    const INT Index = Batch.Elements.Add();
    FStaticMeshBatchElement& Element = Batch.Elements[Index];
    Element.Actor = Actor;
    Element.iSection = iSection;
    Element.FirstIndex = Batch.Indices.Size >> 1;
    Element.NumTriangles = Section.NumPrimitives;
    Element.MinIndex = static_cast<_WORD>(Batch.Vertices.Size / Batch.Vertices.Stride);
    Element.MaxIndex = static_cast<_WORD>(Element.MinIndex - Section.MinVertexIndex + Section.MaxVertexIndex);
    Batch.Indices.Size += Section.NumPrimitives * 6;
    Batch.Vertices.Size += (Section.MaxVertexIndex - Section.MinVertexIndex + 1) * Batch.Vertices.Stride;
    return Index;
}

// 0x000a8815. builds what the renderer keeps per zone and leaf, and the static mesh batches.
void ULevel::BuildRenderData()
{
    ListZoneTerrains(this);

    for (INT i = 0; i < Model->NumZones; i++)
    {
        AZoneInfo* Zone = Cast<AZoneInfo>(GetZoneActor(i));
        const FPlane Color = FGetHSV(Zone->AmbientHue, Zone->AmbientSaturation, Zone->AmbientBrightness);
        Zone->AmbientVector = FVector(Color.X, Color.Y, Color.Z);
    }

    for (INT i = 0; i < Model->UnknownA4.Num(); i++)
        Unknown10F8.AddZeroed();

    for (INT i = 0; i < Actors.Num(); i++)
    {
        AActor* Actor = Actors[i];
        if (!Actor || !Actor->bStatic)
            continue;
        if (!Actor->ActorRenderData)
            Actor->ActorRenderData = new FActorRenderData(Actor);
        if (Actor->ActorRenderData->Revision != Actor->RenderRevision)
            Actor->UpdateRenderData();
        for (INT l = 0; l < Actor->Leaves.Num(); l++)
            Unknown10F8[Actor->Leaves[l]].AddItem(Actor);
    }

    for (INT i = 0; i < Model->NumZones; i++)
        Unknown1100.AddZeroed();

    for (INT i = 0; i < Actors.Num(); i++)
    {
        AActor* Actor = Actors[i];
        if (!Actor || !Actor->bStatic || Actor->bHidden || Actor->DrawType != 8 || !Actor->StaticMesh)
            continue;
        if (Actor->Projectors.Num() != 0 || Actor->bDontBatch || !Engine->UseStaticMeshBatching)
            continue;
        UStaticMesh* Mesh = Actor->StaticMesh;
        for (INT s = 0; s < Mesh->Sections.Num(); s++)
        {
            UMaterial* Material = Actor->GetSkin(s);
            if (!Material)
                Material = Mesh->Materials[s].Material;
            if (!Material)
                Material = static_cast<UMaterial*>(UMaterial::StaticClass()->GetDefaultObject())->DefaultMaterial;

            INT iBatch = INDEX_NONE;
            for (INT b = 0; b < StaticMeshBatches.Num() && iBatch == INDEX_NONE; b++)
            {
                const FStaticMeshBatch& Batch = StaticMeshBatches[b];
                if (Batch.Material == Material && (!Actor->bDisableSorting || !Batch.bSorted) && Batch.Vertices.Size < 0x80000)
                    iBatch = b;
            }
            if (iBatch == INDEX_NONE)
            {
                iBatch = StaticMeshBatches.Add();
                new (&StaticMeshBatches[iBatch]) FStaticMeshBatch(Material, Actor->bDisableSorting);
            }
            const INT iElement = AddBatchElement(StaticMeshBatches[iBatch], Actor, s);
            const INT iReference = Actor->StaticSectionBatches.Add();
            Actor->StaticSectionBatches[iReference].BatchIndex = iBatch;
            Actor->StaticSectionBatches[iReference].ElementIndex = iElement;
        }
    }

    INT VertexBytes = 0;
    INT IndexBytes = 0;
    for (INT b = 0; b < StaticMeshBatches.Num(); b++)
    {
        FStaticMeshBatch& Batch = StaticMeshBatches[b];
        VertexBytes += Batch.Vertices.Size;
        IndexBytes += Batch.Indices.Size;
        // the array may have moved them
        Batch.Vertices.Batch = &Batch;
        Batch.Indices.Batch = &Batch;
    }
    GLog->Logf(TEXT("Static mesh batches: %u vertex bytes, %u index bytes"), VertexBytes, IndexBytes);
    Unknown1118 = 1;
}

// 0x000a5fc9. movers always count as heard; otherwise the source's SoundOcclusion picks the test: 0 and 2 the bsp,
// 3 a trace that also hits static meshes, anything else no test.
UBOOL ULevel::IsAudibleAt(const FVector& SourceLocation, const FVector& ListenerLocation, AActor* Source)
{
    BYTE Occlusion = 0;
    if (Source)
        Occlusion = Source->IsA(AMover::StaticClass()) ? 1 : Source->SoundOcclusion;
    if (Occlusion == 0 || Occlusion == 2)
        return Model->FastLineCheck(SourceLocation, ListenerLocation);
    if (Occlusion == 3)
    {
        FCheckResult Hit(1.f);
        return SingleLineCheck(Hit, Source, SourceLocation, ListenerLocation, 0x286, FVector(0.f, 0.f, 0.f));
    }
    return 1;
}

// sound carries 0.85 as far per portal squared between the zones.
FLOAT ULevel::CalculateRadiusMultiplier(INT Unknown1, INT Unknown2)
{
    const INT Distance = ZoneDist[Unknown1][Unknown2];
    return (FLOAT)pow(0.85, (DOUBLE)(Distance * Distance));
}

// 0x0011d772
INT UGameEngine::ChallengeResponse(INT Challenge)
{
    return (Challenge >> 16) ^ (Challenge * 0xed) ^ (Challenge << 16) ^ static_cast<INT>(0x93fe92ce);
}

// 0x000a6de2
// pc (engine 0x10447d00): the messages name the level itself
EAcceptConnection ULevel::NotifyAcceptingConnection()
{
    if (NetDriver->ServerConnection)
    {
        GLog->Logf(NAME_DevNet, TEXT("NotifyAcceptingConnection: Client refused"));
        return ACCEPTC_Reject;
    }
    if (GetLevelInfo()->NextURL != TEXT(""))
    {
        GLog->Logf(NAME_DevNet, TEXT("NotifyAcceptingConnection: Server %s refused"), GetName());
        return ACCEPTC_Ignore;
    }
    GLog->Logf(NAME_DevNet, TEXT("NotifyAcceptingConnection: Server %s accept"), GetName());
    return ACCEPTC_Accept;
}

// 0x000a6e7e
// pc (engine 0x10445d80): the line names the level itself
void ULevel::NotifyAcceptedConnection(UNetConnection* Connection)
{
    GLog->Logf(static_cast<EName>(0x313), TEXT("Open %s %s %s"), GetName(), appTimestamp(1, 1), *Connection->LowLevelGetRemoteAddress());
}

// 0x000a5c53
UBOOL ULevel::NotifyAcceptingChannel(UChannel* Channel)
{
    if (Channel->Connection->Driver->ServerConnection)
    {
        if (Channel->ChType != 2)
        {
            GLog->Logf(NAME_DevNet, TEXT("Client refusing unwanted channel of type %i"), Channel->ChType);
            return 0;
        }
        return 1;
    }
    if (Channel->ChIndex == 0 && Channel->ChType == 1)
    {
        GLog->Logf(NAME_DevNet, TEXT("NotifyAcceptingChannel Control %i server %s: Accepted"), Channel->ChIndex, GetFullName());
        return 1;
    }
    if (Channel->ChType == 3)
    {
        GLog->Logf(NAME_DevNet, TEXT("NotifyAcceptingChannel File %i server %s: Accepted"), Channel->ChIndex, GetFullName());
        return 1;
    }
    GLog->Logf(NAME_DevNet, TEXT("NotifyAcceptingChannel %i %i server %s: Refused"), Channel->ChType, Channel->ChIndex, GetFullName());
    return 0;
}

// 0x000a7b1f
static void GameInfoPreLogin(AGameInfo* Game, const FString& Options, const FString& Address, FString& Error, FString& FailCode)
{
    struct { FString Options; FString Address; FString Error; FString FailCode; } Parms;
    static FName NAME_PreLogin(TEXT("PreLogin"), FNAME_Intrinsic);
    Parms.Options = Options;
    Parms.Address = Address;
    Game->ProcessEvent(Game->FindFunctionChecked(NAME_PreLogin), &Parms);
    Error = Parms.Error;
    FailCode = Parms.FailCode;
}

// 0x000a7d4b
void ULevel::NotifyReceivedText(UNetConnection* Connection, const TCHAR* Text)
{
    if (ParseCommand(&Text, TEXT("USERFLAG")))
    {
        Connection->UserFlags = appAtoi(Text);
        return;
    }
    if (NetDriver->ServerConnection)
    {
        GLog->Logf(NAME_DevNet, TEXT("Level client received: %s"), Text);
        TCHAR URL[304];
        const TCHAR* Travel;
        if (ParseCommand(&Text, TEXT("FAILURE")))
        {
            if (Engine->Client->IsLostLinkMenuOpen())
                return;
            appSprintf(URL, TEXT("?closed?MENU=XInterfaceCommon.MenuConnectionFailed?MENUARGS=%s"), Text);
            Travel = URL;
        }
        else if (ParseCommand(&Text, TEXT("BRAWL")))
        {
            GLog->Logf(TEXT("The client has failed one of the MD5 tests"));
            Travel = TEXT("?closed?MENU=XInterfaceCommon.MenuConnectionFailed");
        }
        else
        {
            return;
        }
        Engine->SetClientTravel(Engine->Client->Viewports[0], Travel, 0, 0);
        return;
    }

    GLog->Logf(NAME_DevNet, TEXT("Level server received: %s"), Text);
    if (ParseCommand(&Text, TEXT("GETMAPFILE")))
    {
        Connection->Logf(TEXT("MAPFILE FILE=%s"), GetOuter()->GetName());
        Connection->FlushNet();
        return;
    }
    if (ParseCommand(&Text, TEXT("MAPFILE")))
    {
        FString File;
        Parse(Text, TEXT("FILE="), File);
        Engine->Client->Exec(*FString::Printf(TEXT("XLIVE PROCESS_MAPFILE %s"), *File), *GLog);
        return;
    }
    if (ParseCommand(&Text, TEXT("HELLO")))
    {
        INT MinVer = 0xdb;
        INT Ver = 0xdb;
        Parse(Text, TEXT("MINVER="), MinVer);
        Parse(Text, TEXT("VER="), Ver);
        // both builds test, answer and cap with the engine version (2226), not the negotiation version (2000)
        if (Ver < ENGINE_MIN_NET_VERSION || MinVer > ENGINE_VERSION)
        {
            Connection->Logf(TEXT("UPGRADE MINVER=%i VER=%i"), ENGINE_MIN_NET_VERSION, ENGINE_VERSION);
            Connection->FlushNet();
            Connection->State = UNetConnection::USOCK_Closed;
            return;
        }
        Connection->NegotiatedVer = Min<INT>(Ver, ENGINE_VERSION);
        UGameEngine* GameEngine = CastChecked<UGameEngine>(Engine);
        Connection->Challenge = static_cast<INT>(appCycles());
        Connection->Logf(TEXT("CHALLENGE VER=%i CHALLENGE=%i STATS=%i SEC=%i"), Connection->NegotiatedVer, Connection->Challenge, GetLevelInfo()->Game->bEnableStatLogging ? 1 : 0, GameEngine->bCheatProtection ? 1 : 0);
        Connection->FlushNet();
        return;
    }
    if (ParseCommand(&Text, TEXT("NETSPEED")))
    {
        INT Speed = appAtoi(Text);
        Speed = Speed < 1800 ? 1800 : Min(Speed, NetDriver->MaxClientRate);
        Connection->CurrentNetSpeed = Speed;
        GLog->Logf(TEXT("Client netspeed is %i"), Speed);
        return;
    }
    if (ParseCommand(&Text, TEXT("HAVE")))
    {
        FGuid Guid{};
        Parse(Text, TEXT("GUID="), Guid);
        for (INT i = 0; i < Connection->PackageMap->List.Num(); i++)
            if (Connection->PackageMap->List[i].Guid == Guid)
                Parse(Text, TEXT("GEN="), Connection->PackageMap->List[i].RemoteGeneration);
        return;
    }
    if (ParseCommand(&Text, TEXT("SKIP")))
    {
        FGuid Guid{};
        Parse(Text, TEXT("GUID="), Guid);
        if (Connection->PackageMap)
        {
            for (INT i = 0; i < Connection->PackageMap->List.Num(); i++)
            {
                if (Connection->PackageMap->List[i].Guid == Guid)
                {
                    GLog->Logf(TEXT("User skipped download of '%s'"), *Connection->PackageMap->List[i].URL);
                    Connection->PackageMap->RemovePackage(i);
                    return;
                }
            }
        }
        return;
    }
    if (ParseCommand(&Text, TEXT("LOGIN")))
    {
        INT Response = 0;
        if (Parse(Text, TEXT("RESPONSE="), Response) && CastChecked<UGameEngine>(Engine)->ChallengeResponse(Connection->Challenge) == Response)
        {
            // pc (engine 0x10448940): cleared first, for a login without a url
            TCHAR Request[1024] = {};
            FString Error, FailCode;
            Connection->UnknownF8 = 1;
            Parse(Text, TEXT("URL="), Request, 1024);
            Connection->RequestURL = Request;
            GLog->Logf(NAME_DevNet, TEXT("Login request: %s"), *Connection->RequestURL);
            const TCHAR* Options = Request;
            while (*Options && *Options != '?')
                Options++;
            GameInfoPreLogin(GetLevelInfo()->Game, Options, Connection->LowLevelGetRemoteAddress(), Error, FailCode);
            if (Error != TEXT(""))
            {
                GLog->Logf(NAME_DevNet, TEXT("PreLogin failure: %s (%s)"), *Error, *FailCode);
                Connection->Logf(TEXT("FAILURE %s"), *Error);
                if (*FailCode)
                    Connection->Logf(TEXT("FAILCODE %s"), *FailCode);
                Connection->FlushNet();
                Connection->State = UNetConnection::USOCK_Closed;
                return;
            }
            WelcomePlayer(Connection, const_cast<TCHAR*>(TEXT("")));
            return;
        }
        GLog->Logf(NAME_DevNet, TEXT("Client %s failed CHALLENGE."), *Connection->LowLevelGetRemoteAddress());
        Connection->Logf(TEXT("FAILURE CHALLENGE"));
        Connection->FlushNet();
        Connection->State = UNetConnection::USOCK_Closed;
        return;
    }
    if (ParseCommand(&Text, TEXT("JOIN")) && !Connection->Actor)
    {
        Connection->Unknown3E74 = 1;
        Connection->PackageMap->Compute();
        FString Error;
        GLog->Logf(NAME_DevNet, TEXT("Join request: %s"), *Connection->RequestURL);
        Connection->Actor = SpawnPlayActor(Connection, 3, FURL(nullptr, *Connection->RequestURL, TRAVEL_Absolute), Error);
        if (!Connection->Actor)
        {
            GLog->Logf(NAME_DevNet, TEXT("Join failure: %s"), *Error);
            Connection->Logf(TEXT("FAILURE %s"), *Error);
            Connection->FlushNet();
            Connection->State = UNetConnection::USOCK_Closed;
        }
        else
        {
            GLog->Logf(NAME_DevNet, TEXT("Join succeeded: %s"), *Connection->Actor->PlayerReplicationInfo->PlayerName);
        }
        return;
    }
    if (ParseCommand(&Text, TEXT("BADBOY")))
        GLog->Logf(TEXT("[POSSIBLE CHEAT] %s"), Text);
}

// 0x000a5d1b. only a server sends files.
UBOOL ULevel::NotifySendingFile(UNetConnection* Connection, FGuid GUID)
{
    if (!NetDriver->ServerConnection)
    {
        GLog->Logf(NAME_DevNet, TEXT("Client requested file: Allowed"));
        return 1;
    }
    GLog->Logf(NAME_DevNet, TEXT("Server requested file: Refused"));
    return 0;
}

void ULevel::NotifyReceivedFile(UNetConnection* Connection, INT PackageIndex, const TCHAR* Error, UBOOL Skipped)
{
    GError->Logf(TEXT("Level received unexpected file"));
}

void ULevelSummary::PostLoad()
{
    UObject::PostLoad();
    const TCHAR* Localized = Localize(TEXT("LevelInfo0"), TEXT("Title"), GetOuter()->GetName(), nullptr, 1);
    if (*Localized)
        Title = Localized;
}

void UTerrainPrimitive::Serialize(FArchive& Ar)
{
    UPrimitive::Serialize(Ar);
    Ar << Info;
}

void UModel::Illuminate(AActor* Owner, UBOOL bChangedOnly)
{
    GError->Logf(TEXT("Console called UModel::Illuminate!"));
}
