#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnNetBunch.h"
#include "PortProfile.h"

namespace
{
    // the condition script of a replicated function
    DWORD EvalFunctionCondition(AActor* Actor, UFunction* Function)
    {
        DWORD Result = 0;
        FFrame Frame(Actor, Function->GetOwnerClass(), Function->RepOffset, nullptr);
        Frame.Step(Actor, &Result);
        return Result;
    }

    // writes one call into a new bunch on the actor's channel. shared by the client and demo forms.
    void SendFunctionBunch(UFunction* Function, AActor* Actor, void* Parms, FFrame* Stack, UNetConnection* Connection,
        UActorChannel* Channel, FFieldNetCache* FieldCache, FClassNetCache* ClassCache, UBOOL bReliableFlag)
    {
        FOutBunch Bunch(Channel, 0);
        Bunch.WriteInt(FieldCache->FieldNetIndex, ClassCache->GetMaxIndex());
        if (Stack)
        {
            memset(Parms, 0, Function->ParmsSize);
            for (TFieldIterator<UProperty> It(Function); It && (It->PropertyFlags & (CPF_Parm | CPF_ReturnParm)) == CPF_Parm; ++It)
                Stack->Step(Stack->Object, static_cast<BYTE*>(Parms) + It->Offset);
        }
        for (TFieldIterator<UProperty> It(Function); It && (It->PropertyFlags & (CPF_Parm | CPF_ReturnParm)) == CPF_Parm; ++It)
        {
            if (Connection->PackageMap->ObjectToIndex(*It) == INDEX_NONE)
                continue;
            if (!It->IsA(UBoolProperty::StaticClass()))
            {
                const UBOOL bMatches = It->Matches(Parms, nullptr, 0);
                Bunch.WriteBit(!bMatches);
                if (bMatches)
                    continue;
            }
            It->NetSerializeItem(Bunch, Connection->PackageMap, static_cast<BYTE*>(Parms) + It->Offset);
        }
        if (bReliableFlag)
            Bunch.bReliable = 1;
        if (Bunch.IsError())
            GLog->Logf(NAME_DevNet, TEXT("RPC bunch overflowed:%s"), Function->GetName());
        else
            Channel->SendBunch(&Bunch, 1);
    }

    UActorChannel* FindOrOpenChannel(UNetConnection* Connection, AActor* Actor)
    {
        if (UActorChannel** Found = Connection->ActorChannels.Find(Actor))
        {
            if (*Found)
                return *Found;
        }
        return nullptr;
    }
}

// 0x000e9271. records a call into the demo, seen with the roles a client would have.
static void ProcessDemoRecFunction(AActor* Actor, UFunction* Function, void* Parms, FFrame* Stack)
{
    if ((Function->FunctionFlags & 0x2040) != FUNC_Net || Actor->bNetTemporary)
        return;
    const UBOOL bClient = Actor->Level->NetMode == 3;
    if (bClient && Actor->Role == 4)
        return;
    while (Function->SuperField)
        Function = static_cast<UFunction*>(Function->SuperField);

    if (bClient)
        Exchange(Actor->RemoteRole, Actor->Role);
    Actor->bClientDemoRecording = bClient;
    Actor->bDemoRecording = 1;
    const DWORD bSend = EvalFunctionCondition(Actor, Function);
    Actor->bDemoRecording = 0;
    Actor->bClientDemoRecording = 0;
    if (bClient)
        Exchange(Actor->RemoteRole, Actor->Role);
    Actor->bClientDemoNetFunc = 0;
    if (!bSend)
        return;

    UNetDriver* Driver = Actor->XLevel->DemoRecDriver;
    if (Driver->ClientConnections.Num() == 0)
        return;
    UNetConnection* Connection = Driver->ClientConnections[0];
    if (!Connection)
        return;

    GEngineStats.StatNet_RPC.Count++;
    FClassNetCache* ClassCache = Connection->PackageMap->GetClassNetCache(Actor->GetClass());
    FFieldNetCache* FieldCache = ClassCache ? ClassCache->GetFromField(Function) : nullptr;
    if (!FieldCache)
        return;

    UActorChannel* Channel = FindOrOpenChannel(Connection, Actor);
    if (!Channel)
    {
        Channel = static_cast<UActorChannel*>(Connection->CreateChannel(CHTYPE_Actor, 1));
        if (!Channel)
            return;
        Channel->SetChannelActor(Actor);
    }
    if (Channel->OpenPacketId == INDEX_NONE)
        Channel->ReplicateActor();
    SendFunctionBunch(Function, Actor, Parms, Stack, Connection, Channel, FieldCache, ClassCache, 0);
}

// 0x000e96c1. true when the call must not run here because it was sent.
UBOOL AActor::ProcessRemoteFunction(UFunction* Function, void* Parms, FFrame* Stack)
{
    if ((Function->FunctionFlags & 0x2000) || bDeleteMe)
        return 0;

    UBOOL bAbsorb = Role < 3 && !(Function->FunctionFlags & (FUNC_Simulated | FUNC_Native));

    if (XLevel->DemoRecDriver)
    {
        if (XLevel->DemoRecDriver->ServerConnection)
            return bAbsorb;
        ProcessDemoRecFunction(this, Function, Parms, Stack);
    }

    const BYTE NetMode = Level->NetMode;
    if (NetMode == 0)
        return 0;
    if (!(Function->FunctionFlags & FUNC_Net))
        return bAbsorb;

    APlayerController* Top = GetTopPlayerController();
    UNetConnection* Connection = nullptr;
    if (Role == 4)
    {
        if (!Top)
            return bAbsorb;
        Connection = Cast<UNetConnection>(Top->Player);
        if (!Connection)
            return bAbsorb;
    }

    while (Function->SuperField)
        Function = static_cast<UFunction*>(Function->SuperField);

    if (!EvalFunctionCondition(this, Function))
        return bAbsorb;

    if (Level->NetMode == 1 || Level->NetMode == 2)
    {
        bAbsorb = 1;
    }
    else
    {
        bAbsorb = 0;
        Connection = XLevel->NetDriver->ServerConnection;
    }

    if (!Connection)
        return 1;
    if (!(Function->FunctionFlags & 0x80) && !Connection->IsNetReady(0))
        return 1;

    GEngineStats.StatNet_RPC.Count++;
    FClassNetCache* ClassCache = Connection->PackageMap->GetClassNetCache(GetClass());
    if (!ClassCache)
        return 1;
    FFieldNetCache* FieldCache = ClassCache->GetFromField(Function);
    if (!FieldCache)
        return 1;

    UActorChannel* Channel = FindOrOpenChannel(Connection, this);
    if (!Channel)
    {
        if (!bAbsorb)
            return 1;
        Channel = static_cast<UActorChannel*>(Connection->CreateChannel(CHTYPE_Actor, 1));
        if (!Channel)
            return 1;
        Channel->SetChannelActor(this);
    }
    if (Channel->OpenPacketId == INDEX_NONE)
    {
        if (!bAbsorb)
            return 1;
        Channel->ReplicateActor();
    }
    SendFunctionBunch(Function, this, Parms, Stack, Connection, Channel, FieldCache, ClassCache, Function->FunctionFlags & 0x80);
    return 1;
}

// 0x00132b0d
UBOOL APlayerController::Tick(FLOAT DeltaSeconds, ELevelTick TickType)
{
    FPortZone PortZone(PZ_ControllerTick, GetClass()->GetFName().GetIndex(), 0);
    bTicked = XLevel->Ticked;
    TimeSinceLastFogChange += DeltaSeconds;
    GetViewTarget();

    if (RemoteRole == 3 && !LocalPlayerController())
    {
        // the server's side of a remote player: idle kicks, then catching up its pawn
        if (PlayerReplicationInfo)
        {
            AGameInfo* Game = Level->Game;
            const UBOOL bCanIdle = (!Pawn || (Level->bKickLiveIdlers && Pawn->Physics == 1)) && bShortConnectTimeOut
                && (!PlayerReplicationInfo->bOnlySpectator || ViewTarget == this)
                && !Level->Pauser
                && (!Game || (!Game->bWaitingToStartMatch && !Game->bGameEnded))
                && !PlayerReplicationInfo->bAdmin;
            if (bCanIdle)
            {
                if (Game && 0.f < Game->MaxIdleTime)
                {
                    const FLOAT Idle = Level->TimeSeconds - LastActiveTime;
                    if (Idle > Game->MaxIdleTime - 10.f)
                    {
                        if (Idle > Game->MaxIdleTime)
                        {
                            struct { APlayerController* PC; } Parms = { this };
                            static FName NAME_KickIdler(TEXT("KickIdler"), FNAME_Intrinsic);
                            Game->ProcessEvent(Game->FindFunctionChecked(NAME_KickIdler), &Parms);
                            LastActiveTime = (Level->TimeSeconds - Level->Game->MaxIdleTime) + 3.f;
                        }
                        else
                        {
                            static FName NAME_KickWarning(TEXT("KickWarning"), FNAME_Intrinsic);
                            ProcessEvent(FindFunctionChecked(NAME_KickWarning), nullptr);
                        }
                    }
                }
            }
            else
            {
                LastActiveTime = Level->TimeSeconds;
            }
        }

        if (Pawn && !Pawn->bDeleteMe && Pawn->Physics != 0 && Pawn->Physics != 13)
        {
            const FLOAT MaxWait = 0.25f <= DeltaSeconds + 0.06f ? DeltaSeconds + 0.06f : 0.25f;
            const FLOAT Waited = Level->TimeSeconds - ServerTimeStamp;
            if (MaxWait < Waited && ServerTimeStamp != 0.f)
            {
                if (Pawn->Velocity.X != 0.f || Pawn->Velocity.Y != 0.f || Pawn->Velocity.Z != 0.f)
                    Pawn->performPhysics(Waited);
                ServerTimeStamp = Level->TimeSeconds;
                TimeMargin = 0.f;
                MaxTimeMargin = Level->MaxTimeMargin;
            }
        }

        if (ViewTarget != Pawn && ViewTarget && ViewTarget->IsAPawn())
        {
            APawn* Target = Cast<APawn>(ViewTarget);
            if (Target)
            {
                AActor* RotationSource = Target;
                if (Target->Controller && Target->Controller->IsA(APlayerController::StaticClass()))
                    RotationSource = Target->Controller;
                TargetViewRotation = RotationSource->Rotation;
                TargetEyeHeight = Target->BaseEyeHeight;
                if (Target->Weapon)
                    TargetWeaponViewOffset = Target->Weapon->PlayerViewOffset;
            }
        }

        ProcessState(DeltaSeconds);
        UpdateTimers(DeltaSeconds);
        if (0.f < PendingAdjustment.TimeStamp)
        {
            static FName NAME_SendClientAdjustment(TEXT("SendClientAdjustment"), FNAME_Intrinsic);
            ProcessEvent(FindFunctionChecked(NAME_SendClientAdjustment), nullptr);
        }
    }
    else if (Role > 1)
    {
        if (IsA(ACamera::StaticClass()) && !(ShowFlags & 0x800))
            return 1;
        if (Player && (PlayerInput || (eventInitInputSystem(), PlayerInput)))
        {
            UViewport* Viewport = Cast<UViewport>(Player);
            if (Viewport)
            {
                FPortZone InputZone(PZ_PlayerInput);
                Viewport->ReadInput(DeltaSeconds);
            }
            // 0x001322ae
            if (IsProbing(NAME_PlayerTick))
                ProcessEvent(FindFunctionChecked(NAME_PlayerTick), &DeltaSeconds);
            if (Viewport)
            {
                FPortZone InputZone(PZ_PlayerInput);
                Viewport->ReadInput(-1.f);
            }
        }
        ProcessState(DeltaSeconds);
        UpdateTimers(DeltaSeconds);
        if (bDeleteMe)
            return 1;
        if (Physics != 0 && Role != 3)
            performPhysics(DeltaSeconds);
    }

    // a server recording a demo keeps the view of its own player current
    if (XLevel->DemoRecDriver && XLevel->DemoRecDriver->ServerConnection && Role == 4 && !bBehindView)
    {
        if (APawn* Target = Cast<APawn>(ViewTarget))
        {
            TargetViewRotation = Rotation;
            TargetEyeHeight = Target->EyeHeight;
            if (Target->Weapon)
                TargetWeaponViewOffset = Target->Weapon->PlayerViewOffset;
        }
    }
    return 1;
}

// 0x001306c9
void AController::eventMonitoredPawnAlert()
{
    static FName NAME_MonitoredPawnAlert(TEXT("MonitoredPawnAlert"), FNAME_Intrinsic);
    ProcessEvent(FindFunctionChecked(NAME_MonitoredPawnAlert), nullptr);
}

// 0x001307fa. a controller whose pawn is parked and unseen for over five seconds skips its tick, offline only.
UBOOL AController::Tick(FLOAT DeltaTime, ELevelTick TickType)
{
    FPortZone PortZone(PZ_ControllerTick, GetClass()->GetFName().GetIndex(), 0);
    if (bStasis || TickType == 1)
    {
        bTicked = XLevel->Ticked;
        return 1;
    }
    if (Pawn && (Pawn->bStasis || Pawn->IsIncapacitated()) && (Pawn->Physics == 0 || Pawn->Physics == 5)
        && Level->TimeSeconds - Pawn->LastRenderTime > 5.f && Level->NetMode == 0)
    {
        bTicked = XLevel->Ticked;
        return 1;
    }

    bTicked = XLevel->Ticked;
    if (Role > 1)
        TickAuthoritative(DeltaTime);

    if (Pawn)
    {
        if (Pawn->bEnableTurn || Pawn->bEnableAim || Pawn->bEnableHead)
        {
            FPortZone FocusZone(PZ_FocusRotation);
            Pawn->DesiredRotation = GetFocusRotation();
            Rotation = Pawn->DesiredRotation;
        }
        else
        {
            Rotation = Pawn->Rotation;
        }
    }

    APawn* Watched = MonitoredPawn;
    if (!Watched)
        return 1;

    const FLOAT QuarterSq = MonitorMaxDistSq * 0.25f;
    UBOOL bAlert = !Pawn || Watched->bDeleteMe || !Watched->Controller;
    if (!bAlert)
    {
        const FLOAT PawnDistSq = (Watched->Location - Pawn->Location).SizeSquared();
        bAlert = PawnDistSq > MonitorMaxDistSq || QuarterSq < (Watched->Location - MonitorStartLoc).SizeSquared();
        if (!bAlert && Watched->GroundSpeed * 0.6f < Watched->Velocity.SizeSquared())
            bAlert = (Watched->Velocity | (MonitorStartLoc - Pawn->Location)) > 0.f && QuarterSq < PawnDistSq;
    }
    if (bAlert)
        eventMonitoredPawnAlert();
    return 1;
}

// 0x001323a6
void APawn::TickSimulated(FLOAT DeltaSeconds)
{
    Acceleration = Velocity;
    const FLOAT SizeSquared = Velocity.SizeSquared();
    if (SizeSquared != 0.f)
        Acceleration = Velocity * (1.f / appSqrt(SizeSquared));

    if (CurrentPhysicsVolume->bWaterVolume)
        Physics = 3;
    else
        Physics = bSimulateGravity ? 1 : 4;

    moveSmooth(Velocity * DeltaSeconds);

    if (bSimulateGravity && !bSimGravityDisabled)
    {
        FCheckResult Hit(1.f);
        UBOOL bTraced = 0;
        FVector End;
        FVector Extent;
        if (Velocity.Z == 0.f)
        {
            End = FVector(Location.X, Location.Y, Location.Z - CollisionHeight * 1.5f);
            Extent = FVector(CollisionRadius, CollisionRadius, 4.f);
            bTraced = 1;
        }
        else if (Velocity.Z < 0.f)
        {
            End = FVector(Location.X, Location.Y, Location.Z - 8.f);
            Extent = FVector(CollisionRadius, CollisionRadius, CollisionHeight);
            bTraced = 1;
        }

        if (bTraced)
            XLevel->SingleLineCheck(Hit, this, End, Location, 0xdf, Extent);
        if (bTraced && Hit.Time != 1.f && Hit.Normal.Z >= 0.7f)
        {
            Velocity.Z = 0.f;
        }
        else
        {
            if (Velocity.Z == 0.f)
                Velocity.Z = CurrentPhysicsVolume->Gravity.Z * 0.15f;
            Velocity = Velocity + CurrentPhysicsVolume->Gravity * 0.5f * DeltaSeconds;
            Physics = 2;
        }
    }
    eventTick(DeltaSeconds);
}

// 0x00132f90
void ALineOfSightTrigger::TickAuthoritative(FLOAT DeltaSeconds)
{
    AActor::TickAuthoritative(DeltaSeconds);
    if (bEnabled && !bTriggered && SeenActor && SeenActor->LastRenderTime >= OldTickTime)
    {
        for (AController* C = Level->ControllerList; C; C = C->nextController)
        {
            if (!C->LocalPlayerController())
                continue;
            APlayerController* PC = Cast<APlayerController>(C);
            if (bRequiresHeadlamp && !(PC->Pawn && PC->Pawn->Flashlight && PC->Pawn->Flashlight->bIsOn))
                continue;

            FVector Dir = SeenActor->Location - PC->ViewTarget->Location;
            FLOAT DistSq = Dir.SizeSquared();
            if (!(MaxViewDist * MaxViewDist > DistSq))
                continue;

            // only the first local player in range is tested.
            Dir = Dir * (1.f / appSqrt(DistSq));
            if ((PC->Rotation.Vector() | Dir) > RequiredViewDir)
            {
                FCheckResult Hit(1.f);
                FVector ViewPoint(0.f, 0.f, 0.f);
                if (APawn* ViewPawn = Cast<APawn>(PC->ViewTarget))
                    ViewPoint = ViewPawn->eventEyePosition();
                ViewPoint = ViewPoint + PC->ViewTarget->Location;
                XLevel->SingleLineCheck(Hit, this, SeenActor->Location, ViewPoint, 0x286, FVector(0.f, 0.f, 0.f));
                if (!Hit.Actor || Hit.Actor == SeenActor)
                    eventPlayerSeesMe(PC);
            }
            break;
        }
    }
    OldTickTime = Level->TimeSeconds;
}

// 0x001051b9. bitwise compare of three ints, used for vectors and rotators.
static UBOOL NetTripleChanged(const void* A, const void* B)
{
    const INT* X = (const INT*)A;
    const INT* Y = (const INT*)B;
    return X[0] != Y[0] || X[1] != Y[1] || X[2] != Y[2];
}

#define DOREP3(Cls, Name) if (NetTripleChanged(&Name, &((Cls*)Recent)->Name)) REP_PROP(Cls, Name, 0)

// 0x00107ce6
INT* AMover::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AActor::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(AMover) && Role == 4)
    {
        DOREP3(AMover, SimOldPos)
        DOREP(AMover, SimOldRotPitch)
        DOREP(AMover, SimOldRotYaw)
        DOREP(AMover, SimOldRotRoll)
        DOREP3(AMover, SimInterpolate)
        DOREP3(AMover, RealPosition)
        DOREP3(AMover, RealRotation)
        DOREP3(AActor, Velocity)
    }
    return Ptr;
}

// 0x00108267
INT* ALevelInfo::GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel)
{
    Ptr = AActor::GetOptimizedRepList(Recent, Retire, Ptr, Map, Channel);
    if (NATIVE_REP(ALevelInfo) && Role == 4)
    {
        if (bNetDirty)
        {
            DOREPO(ALevelInfo, Pauser)
            DOREP(ALevelInfo, TimeDilation)
            DOREP(ALevelInfo, DefaultGravity)
        }
        if (Role == 4 && bNetInitial)
        {
            DOREP(ALevelInfo, KarmaTimeScale)
            DOREP(ALevelInfo, RagdollTimeScale)
            DOREP(ALevelInfo, KarmaGravScale)
            DOREPO(ALevelInfo, GRI)
        }
    }
    return Ptr;
}

// 0x0010ad6d
void APawn::PostNetReceiveLocation()
{
    if (Role != 2)
    {
        AActor::PostNetReceiveLocation();
        return;
    }

    FCheckResult Hit(1.f);
    FVector Extent(CollisionRadius, CollisionRadius, CollisionHeight);
    UBOOL bSimGravity = 0;
    if (XLevel->EncroachingWorldGeometry(Hit, SavedLocation, Extent, 0, Level))
    {
        AActor* Default = (AActor*)GetClass()->GetDefaultObject();
        if (CollisionRadius == Default->CollisionRadius)
            SetCollisionSize(CollisionRadius - 1.f, CollisionHeight - 1.f);
    }
    else if (Velocity.X != 0.f || Velocity.Y != 0.f || Velocity.Z != 0.f)
    {
        SavedLocation.Z += 2.f;
        bSimGravity = 1;
    }
    bSimGravityDisabled = !bSimGravity;

    FVector OldLocation = Location;
    XLevel->FarMoveActor(this, SavedLocation, 0, 1, 1);
    if (!bSimGravityDisabled)
    {
        FVector Delta = OldLocation - Location;
        FLOAT DistSq = Delta.SizeSquared();
        FLOAT Dist = appSqrt(DistSq);
        if (Dist > 4.f)
        {
            FLOAT Move = Dist * 0.5f;
            if (CollisionRadius < Move)
                Move = CollisionRadius;
            if (DistSq != 0.f)
                Delta = Delta * (1.f / Dist);
            moveSmooth(Delta * Move);
        }
    }
}

// 0x00132aba
UBOOL APawn::Tick(FLOAT DeltaTime, ELevelTick TickType)
{
    if (Controller && !Controller->bDeleteMe && Controller->bTicked != (DWORD)Controller->XLevel->Ticked)
        Controller->Tick(DeltaTime, TickType);
    return AActor::Tick(DeltaTime, TickType);
}

// 0x001090e2
FLOAT AActor::GetNetPriority(FVector& ViewPos, FVector& ViewDir, AActor* Sent, FLOAT Time, FLOAT Lag)
{
    if (!bAlwaysRelevant)
        return Time * NetPriority;
    return Min(NetUpdateFrequency * 0.1f, 1.f) * NetPriority * Time;
}
