    // 0x0010cc72, slot 0xfc. keeps the floor for walking.
    void SetBase(AActor* NewBase, const FVector& NewFloor, UBOOL bNotifyActor) override;
    // 0x001052e1, slot 0xd4
    void PostNetSend() override;
    // 0x000eb7be, slot 0x124
    UBOOL Unknown124(FLOAT LastUpdate) override;
    // 0x000eb692, slot 0x94
    UBOOL PlayerControlled() override;
    enum ETestMoveResult
    {
        TESTMOVE_Stopped = 0,
        TESTMOVE_Moved = 1,
        TESTMOVE_Fell = 2,
        TESTMOVE_HitGoal = 5,
    };

    // 0x00130b0e
    UBOOL IsNetRelevantFor(APlayerController* RealViewer, AActor* Viewer, const FVector& SrcLocation) override;
    // 0x00130685. CT's name.
    UBOOL CacheNetRelevancy(UBOOL bIsRelevant, APlayerController* RealViewer, AActor* Viewer)
    {
        bCachedRelevant = bIsRelevant;
        NetRelevancyTime = Level->TimeSeconds;
        LastRealViewer = RealViewer;
        LastViewer = Viewer;
        return bIsRelevant;
    }
    // slot 0x1f4. CT's name.
    virtual UBOOL HurtByVolume(AActor* P);
    UBOOL ValidAnchor();
    ETestMoveResult HitGoal(AActor* GoalActor);
    ETestMoveResult walkMove(FVector Delta, FCheckResult& Hit, AActor* GoalActor, FLOAT threshold);
    ETestMoveResult flyMove(FVector Delta, AActor* GoalActor, FLOAT threshold);
    ETestMoveResult swimMove(FVector Delta, AActor* GoalActor, FLOAT threshold);
    ETestMoveResult FindJumpUp(FVector Delta);
    FVector SuggestJumpVelocity(FVector Dest, FLOAT XYSpeed, FLOAT BaseZSpeed);
    UBOOL jumpLanding(FVector TestVel, UBOOL bMoveActor);
    UBOOL FindBestJump(FVector Dest);
    INT walkReachable(const FVector& Dest, INT reachFlags, AActor* GoalActor);
    INT flyReachable(const FVector& Dest, INT reachFlags, AActor* GoalActor);
    INT swimReachable(const FVector& Dest, INT reachFlags, AActor* GoalActor);
    INT Reachable(FVector Dest, AActor* GoalActor);
    // slot 0x1ec. CT's name.
    virtual INT pointReachable(FVector Dest, INT bKnowVisible);
    // slot 0x1f0. CT's name.
    virtual INT actorReachable(AActor* Goal, UBOOL bKnowVisible, UBOOL bNoAnchorCheck);
    // 0x00032743
    UBOOL IsAPawn() override { return 1; }
    INT* GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel) override;
    // 0x000eb641
    APawn* GetPlayerPawn() const override;
    // 0x000ed673, a jump to 0x00179c7f.
    void PostScriptDestroyed() override;
    // 0x000eb755
    UBOOL ShouldTrace(AActor* SourceActor, DWORD TraceFlags) override;
    // 0x000ebc36. hurt pawns (health level below 2) limp when health affects gameplay.
    UBOOL UseWoundedAnims() const { return HealthAffectsGameplay && HealthLevel < 2; }
    // 0x0011a057
    void physFalling(FLOAT DeltaTime, INT Iterations) override;
    // 0x00112cfd
    UBOOL physRootMotion(FLOAT DeltaTime) override;
    // 0x0012c059. the controller hears about the bump first.
    void NotifyBumpEx(AActor* Other) override;
    // 0x000f059e. a controller that handles AnimEnd gets it instead of the pawn.
    void NotifyAnimEnd(INT Channel) override;
    // 0x0012c908. also tracks the head volume and tells the controller.
    void SetZone(UBOOL bTest, UBOOL bForceRefresh) override;
    // 0x00129ce3
    void eventHeadVolumeChange(APhysicsVolume* NewHeadVolume)
    {
        if (IsProbing(FName(NAME_HeadVolumeChange)))
        {
            struct { APhysicsVolume* NewHeadVolume; } Parms{NewHeadVolume};
            ProcessEvent(FindFunctionChecked(FName(NAME_HeadVolumeChange)), &Parms);
        }
    }
    // 0x000eb673. CT's name. no health left, and not merely incapacitated.
    virtual UBOOL IsDead() const;
    // 0x000326c2. CT's name. under one point of health, so dead or incapacitated.
    virtual UBOOL AppearsDead() const { return Health < 1.f; }
    // 0x000cbcf2. CT's name.
    UBOOL IsIncapacitated() const { return bIncapacitated && Health < 1.f; }
    // 0x000eb6f0. CT's name. the team of the player replication info, else TeamIndex; 255 for none.
    INT GetTeamIndex() const;
    // 0x000ebe1c. CT's name. what the pawn's team thinks of the other team; 0 when either has no team.
    BYTE GetRelationTowards(INT OtherTeam) const;
    // 0x000ed504. CT's name. made by the instigator, or the pawn itself when it has none.
    using AActor::GenerateStimulus;
    UStimulus* GenerateStimulus(BYTE Type, const FVector& InLocation) override;
    // 0x000326a8. CT's name. the controller receives it.
    void ReceiveStimulus(UStimulus* Stimulus) override;
    // 0x000ed765. CT's name. 1 towards nobody.
    BYTE GetRelationTowards(const APawn* Other) const;
    // 0x000ed58c. CT's name. the audio table's sound for the cue, unless one played for the cue under MinInterval
    // seconds ago; bMarkPlayed records it as played now.
    USound* GetSoundFromCue(BYTE Cue, FLOAT MinInterval, UBOOL bMarkPlayed);
    void StopTalking();
    // 0x000cbcad
    UBOOL eventIsDeadOrIncapacitated()
    {
        static FName NAME_IsDeadOrIncapacitated(TEXT("IsDeadOrIncapacitated"), FNAME_Intrinsic);
        // port: Pawn's own body is "return HealthLevel == 0", so a pawn whose class keeps it skips the script call
        // (called for every bot every tick). the checks are ProcessEvent's own early returns.
        static UFunction* const PawnOwn = APawn::StaticClass()->GetDefaultObject()->FindFunction(NAME_IsDeadOrIncapacitated);
        UFunction* const Function = FindFunctionChecked(NAME_IsDeadOrIncapacitated);
        if (Function == PawnOwn)
            return GIsScriptable && !IsPendingKill() && HealthLevel == 0;
        struct { UBOOL ReturnValue; } Parms{0};
        ProcessEvent(Function, &Parms);
        return Parms.ReturnValue;
    }
    // 0x00202d5d
    void eventBleedOut()
    {
        ProcessEvent(FindFunctionChecked(FName(NAME_BleedOut)), nullptr);
    }
    // 0x000fd80b. CT's name. alive and not on a squad marker.
    UBOOL IsAvailable() const { return !AppearsDead() && !SquadMarker; }
    // 0x00143359. CT's name.
    ANavigationPoint* GetAnchor() override;
    // 0x000ed615. CT's name. plays the cue's sound for everyone but the owner, as speech while the controller is in combat.
    USound* PlayOwnedCue(BYTE Cue, FLOAT MinInterval);
    // 0x0011481c. CT's name.
    void processHitWall(const FVector& HitNormal, AActor* HitActor, BYTE Unknown) override;
    // 0x000ef55a. CT's name. a way around the wall in front: a step to either side, else a jump.
    UBOOL PickWallAdjust(const FVector& WallHitNormal);
    // 0x000ec780. CT's name.
    UBOOL Pick3DWallAdjust(const FVector& WallHitNormal);
    // 0x00111dbe. CT's name. true when the pawn fits crouched from Start to Dest; it then starts crouching.
    UBOOL CanCrouchWalk(const FVector& Start, const FVector& Dest);
    // 0x00117cb4. CT's name.
    void processLanded(const FVector& HitNormal, AActor* HitActor, FLOAT RemainingTime, INT Iterations) override;
    // 0x00112f2d. CT's name. a spider lines up with its floor and the controller's view.
    FRotator FindSlopeRotation(const FVector& FloorNormal, const FRotator& NewRotation) override;
    // 0x00117b87. CT's name. carries on moving for the rest of the tick in the new physics mode.
    void startNewPhysics(FLOAT DeltaTime, INT Iterations);
    // 0x000eb6ac. CT's name.
    UBOOL IsHumanControlled() const;
    // 0x000eb6ce. CT's name.
    UBOOL IsLocallyControlled() const;
    // 0x00110184. CT's name. a karma model without a body follows the pawn.
    void UpdateSphyll();
    // 0x001113c2. CT's name.
    void stepUp(const FVector& GravDir, const FVector& DesiredDir, const FVector& Delta, FCheckResult& Hit) override;
    // 0x00113799. the controller hears of the wall first.
    void SmoothHitWall(FVector HitNormal, AActor* HitActor, BYTE MaterialHit) override;
    // 0x001141bf. CT's name. accelerates towards AccelDir up to MaxSpeed, with friction and braking.
    void calcVelocity(const FVector& AccelDir, FLOAT DeltaTime, FLOAT MaxSpeed, FLOAT Friction, INT bFluid, INT bBrake,
        INT bBuoyant);
    // 0x00111192. CT's name. the speed scale for moving along Dir: crouched, wounded or walking, the weapon's, and
    // slower backwards and sideways.
    FLOAT SpeedFactor(const FVector& Dir) const;
    // 0x00110874. CT's name. the weapon's speed for human players, else 1.
    FLOAT GetWeaponSpeedModifier() const;
    // 0x00113bf7. CT's name. the move with ledges the pawn should not walk off taken out.
    FVector CheckForLedges(const FVector& AccelDir, const FVector& Delta, const FVector& GravDir, INT& bCheckedFall,
        INT& bMustJump);
    // 0x000fd7c5
    void eventSetWalking(UBOOL bNewIsWalking)
    {
        static FName NAME_SetWalking(TEXT("SetWalking"), FNAME_Intrinsic);
        struct { UBOOL bNewIsWalking; } Parms{bNewIsWalking};
        ProcessEvent(FindFunctionChecked(NAME_SetWalking), &Parms);
    }
    // 0x00116bb8. CT's name.
    void physWalking(FLOAT DeltaTime, INT Iterations);
    // 0x00118446. CT's name.
    void physSwimming(FLOAT DeltaTime, INT Iterations);
    // 0x00115895. CT's name.
    void physFlying(FLOAT DeltaTime, INT Iterations);
    // 0x0011943e. CT's name.
    void physSpider(FLOAT DeltaTime, INT Iterations);
    // 0x00118f43. CT's name.
    void startSwimming(const FVector& OldLocation, const FVector& OldVelocity, FLOAT TimeTick, FLOAT RemainingTime, INT Iterations);
    // 0x00115fe8. CT's name. moves by Delta; on leaving the water it moves back to the surface and returns the
    // fraction of the move that was out of the water.
    FLOAT Swim(const FVector& Delta, FCheckResult& Hit);
    // 0x0011309a. CT's name. the first water surface on the line from OutOfWater back to InWater.
    FVector findWaterLine(const FVector& InWater, const FVector& OutOfWater);
    // 0x0011659b. CT's name. looks 35 units down and to each side for something to cling to and bases on it; falls
    // and returns false when there is nothing.
    UBOOL findNewFloor(const FVector& OldLocation, FLOAT DeltaTime, FLOAT RemainingTime, INT Iterations);
    // 0x001121c7. CT's name. a spider meeting a wall either climbs onto it or slides along it, staying on its floor.
    void SpiderstepUp(const FVector& DesiredDir, const FVector& Delta, FCheckResult& Hit);
    // 0x00113708
    void eventModifyVelocity(FLOAT DeltaTime, FVector OldVelocity)
    {
        if (IsProbing(FName(NAME_ModifyVelocity)))
        {
            struct { FLOAT DeltaTime; FVector OldVelocity; } Parms{DeltaTime, OldVelocity};
            ProcessEvent(FindFunctionChecked(FName(NAME_ModifyVelocity)), &Parms);
        }
    }
    // 0x0004532c
    UBOOL eventGoRagDoll(UClass* DamageType, FVector HitLocation)
    {
        static FName NAME_GoRagDoll(TEXT("GoRagDoll"), FNAME_Intrinsic);
        struct { UClass* DamageType; FVector HitLocation; UBOOL ReturnValue; } Parms{DamageType, HitLocation, 0};
        ProcessEvent(FindFunctionChecked(NAME_GoRagDoll), &Parms);
        return Parms.ReturnValue;
    }
    // 0x0013270c
    void TickSpecial(FLOAT DeltaSeconds) override;
    // 0x000f016e. aims the spine and the neck at the view. true when a bone was turned.
    UBOOL UpdateAim(FLOAT DeltaTime);
    // 0x000f2179. picks the movement animation for this tick.
    void UpdateMovementAnimation(FLOAT DeltaTime);
    // 0x000ebb91
    void eventChangeAnimation()
    {
        static FName NAME_ChangeAnimation(TEXT("ChangeAnimation"), FNAME_Intrinsic);
        ProcessEvent(FindFunctionChecked(NAME_ChangeAnimation), nullptr);
    }
    // 0x000eb718. CT's name. the EHealthLevel for a fraction of full health: red at none, orange below a half,
    // yellow below 0.91, else green.
    BYTE CalcHealthLevel(FLOAT HealthRatio);
    // 0x000eb82b. CT's name.
    FLOAT GetMaxSpeed() const;
    // 0x000ebfd4. CT's name. the controller's time limit for a move of MoveSize.
    void setMoveTimer(FLOAT MoveSize);
    // 0x000edea6. CT's name. Dir is the way to the destination, GoalActor what stands there if anything.
    UBOOL ReachedDestination(const FVector& Dir, AActor* GoalActor);
    // 0x000eb7e1. CT's name.
    void SetAnchor(ANavigationPoint* NewAnchor);
    // 0x000ed7ea. CT's name. also resets animation channels 1 and 2 and makes NavPt the anchor.
    void SnapToNavPt(ANavigationPoint* NavPt) override;
    // 0x000f06ee. CT's name. steers towards Dest; true when the move is over.
    virtual UBOOL moveToward(const FVector& Dest, AActor* GoalActor);
    // 0x000f651f. CT's name. adds the links from End back to Start to Path; the length of the path, negative for none.
    FLOAT FindPath(ANavigationPoint* Start, ANavigationPoint* End, TArray<UReachSpec*>& Path, UBOOL bIgnoreBlocked);
    // 0x000ed550. whether the audio table has a sound list for the cue.
    UBOOL HasCue(BYTE Cue) const;
    // 0x00032712. CT's name. the eyes.
    FVector LOSTestLocation() const override { return FVector(Location.X, Location.Y, Location.Z + BaseEyeHeight); }
    // 0x000ebde0. CT's name. the player replication info's team when it has one, else TeamIndex.
    void SetTeamIndex(INT NewTeam);
    // 0x000eb84b (name invented). the reach flags this pawn can follow; 256 (R_FORCED) is always on.
    INT calcMoveFlags() const;
    // 0x000edb00. CT's name. shrinks to the crouch size unless that would leave it inside something.
    void Crouch(UBOOL bClientSimulation);
    // 0x000edd17 (name invented). stands back up unless that would leave it inside something.
    void UnCrouch(UBOOL bClientSimulation);
    // 0x00118cef
    void performPhysics(FLOAT DeltaSeconds) override;
    // 0x0011103f (name invented). evens out pitch and roll; the yaw comes from the controller.
    void physicsPawnRotation(FLOAT DeltaTime);
    // 0x000ebafd
    void eventEndCrouch(FLOAT HeightAdjust)
    {
        static FName NAME_EndCrouch(TEXT("EndCrouch"), FNAME_Intrinsic);
        struct { FLOAT HeightAdjust; } Parms{HeightAdjust};
        ProcessEvent(FindFunctionChecked(NAME_EndCrouch), &Parms);
    }
    // 0x000ebb47
    void eventStartCrouch(FLOAT HeightAdjust)
    {
        static FName NAME_StartCrouch(TEXT("StartCrouch"), FNAME_Intrinsic);
        struct { FLOAT HeightAdjust; } Parms{HeightAdjust};
        ProcessEvent(FindFunctionChecked(NAME_StartCrouch), &Parms);
    }
    // 0x00045388
    void eventDoMeleeAttack(FName AttackBone, FVector BoneOffset)
    {
        static FName NAME_DoMeleeAttack(TEXT("DoMeleeAttack"), FNAME_Intrinsic);
        struct { FName AttackBone; FVector BoneOffset; } Parms{AttackBone, BoneOffset};
        ProcessEvent(FindFunctionChecked(NAME_DoMeleeAttack), &Parms);
    }
    // 0x000f3015. the team beacon and name above a pawn on another player's screen (name invented).
    void DrawTeamBeacon(class FSceneNode* Node);
    // 0x001323a6. a pawn another machine controls: moves smoothly and falls on its own.
    void TickSimulated(FLOAT DeltaSeconds) override;
    // 0x00130e87
    FVector eventEyePosition()
    {
        struct { FVector ReturnValue; } Parms;
        Parms.ReturnValue = FVector(0.f, 0.f, 0.f);
        ProcessEvent(FindFunctionChecked([]() { static const FName Name(TEXT("EyePosition"), FNAME_Add); return Name; }()), &Parms);
        return Parms.ReturnValue;
    }
    // 0x0010ad6d. a simulated pawn nudged up out of the world if needed, then smoothed toward its new spot.
    void PostNetReceiveLocation() override;
    void PreNetReceive() override;
    void PostNetReceive() override;
    void eventSetAnimAction(FName NewAction);
    // 0x0012fdf6. CT's name.
    void RenderEditorSelected(class FLevelSceneNode* SceneNode, class FRenderInterface* RI, struct FActorRenderData* Data) override;
    // 0x00128160
    void CheckForErrors() override;
    // 0x000f18af
    void DebugOutputSelf(FOutputDevice& Ar) override;
    // 0x00132aba, slot 0x78. a pawn ticks its controller first.
    UBOOL Tick(FLOAT DeltaTime, ELevelTick TickType) override;
    // 0x000eb8b9
    FLOAT GetNetPriority(FVector& ViewPos, FVector& ViewDir, AActor* Sent, FLOAT Time, FLOAT Lag) override;
    // 0x000326ee, pc 0x10321790. the actor's lines, then its controller's.
    void DebugOutput(FOutputDevice& Ar) override;
    // 0x000326d7, pc 0x10321770
    void DebugWindowSizeGet(INT& Width, INT& Height) const override { Width = 0x200; Height = 0x190; }
