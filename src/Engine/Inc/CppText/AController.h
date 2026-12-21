    // 0x000fdb03. CT's name. the pawn's desired rotation follows at once.
    void SetFocus(AActor* NewFocus);
    // 0x000fd48e. CT's name. the desired rotation, the pawn's own when focused on itself, or towards the focus.
    FRotator GetFocusRotation();
    // 0x000fdc2b. CT's name.
    virtual UBOOL WantsLedgeCheck();
    // slot 0x224 (name invented). whether a latent MoveToward may end; only ACTBot says no.
    virtual UBOOL ScriptedGoalsFinished() { return 1; }
    // 0x00102a24 (name invented). points the pawn at Target and starts the move timer. CTGame's goals move this way.
    void MoveToActor(AActor* Target, FLOAT Offset, UBOOL bWalk);
    // 0x00102751
    void eventPrepareForMove(ANavigationPoint* Goal, UReachSpec* Path)
    {
        if (IsProbing(FName(NAME_PrepareForMove)))
        {
            struct { ANavigationPoint* Goal; UReachSpec* Path; } Parms{Goal, Path};
            ProcessEvent(FindFunctionChecked(FName(NAME_PrepareForMove)), &Parms);
        }
    }
    // 0x0003ed42. CT's name. does nothing.
    virtual void AdjustFromWall(const FVector& HitNormal, AActor* HitActor) {}
    // 0x0005ec28. CT's name. does nothing.
    virtual void SetAdjustLocation(const FVector& NewLoc) {}
    // 0x000fd43b. CT's name. a pawn that may fall off ledges only stops when told to; stopping ends the move.
    virtual UBOOL StopAtLedge();
    // 0x0011357e
    void eventMayFall()
    {
        if (IsProbing(FName(NAME_MayFall)))
            ProcessEvent(FindFunctionChecked(FName(NAME_MayFall)), nullptr);
    }
    // 0x00113675
    UBOOL eventNotifyHitWall(FVector HitNormal, AActor* Wall)
    {
        struct { FVector HitNormal; AActor* Wall; UBOOL ReturnValue; } Parms{HitNormal, Wall, 0};
        if (IsProbing(FName(NAME_NotifyHitWall)))
            ProcessEvent(FindFunctionChecked(FName(NAME_NotifyHitWall)), &Parms);
        return Parms.ReturnValue;
    }
    // 0x001135e8
    UBOOL eventNotifyLanded(FVector HitNormal)
    {
        struct { FVector HitNormal; UBOOL ReturnValue; } Parms{HitNormal, 0};
        if (IsProbing(FName(NAME_NotifyLanded)))
            ProcessEvent(FindFunctionChecked(FName(NAME_NotifyLanded)), &Parms);
        return Parms.ReturnValue;
    }
    // 0x00129a64
    UBOOL eventNotifyPhysicsVolumeChange(APhysicsVolume* NewVolume)
    {
        struct { APhysicsVolume* NewVolume; UBOOL ReturnValue; } Parms{NewVolume, 0};
        if (IsProbing(FName(NAME_NotifyPhysicsVolumeChange)))
            ProcessEvent(FindFunctionChecked(FName(NAME_NotifyPhysicsVolumeChange)), &Parms);
        return Parms.ReturnValue;
    }
    // 0x00129ae9
    UBOOL eventNotifyHeadVolumeChange(APhysicsVolume* NewVolume)
    {
        struct { APhysicsVolume* NewVolume; UBOOL ReturnValue; } Parms{NewVolume, 0};
        if (IsProbing(FName(NAME_NotifyHeadVolumeChange)))
            ProcessEvent(FindFunctionChecked(FName(NAME_NotifyHeadVolumeChange)), &Parms);
        return Parms.ReturnValue;
    }
    // 0x00070cad. CT's name.
    virtual UBOOL LocalPlayerController() { return 0; }
    // 0x000df614. as the actor's, on the pawn's animation.
    void StartAnimPoll() override;
    // 0x000dee6f
    UBOOL CheckAnimFinished(INT Channel) override;
    // 0x000fd413. CT's name.
    virtual UBOOL AppearsDead() const;
    // 0x00100d7f. CT's name.
    virtual UBOOL IsAvailable() const;
    // 0x00100d8a. CT's name. someone targets the pawn, or the controller has a live enemy.
    virtual UBOOL InCombat() const;
    // 0x00011074. CT's name. does nothing.
    virtual void CheckHearSound(AActor* SoundMaker, USound* Sound, INT Flags) {}
    // 0x001025f8. CT's name. when the game has deaf enemies, a pawn with relation 0 towards team 1 hears nothing.
    UBOOL CanHear(UStimulus* Stimulus);
    // 0x00100692. CT's name.
    UBOOL CanHear(const FVector& NoiseLoc, FLOAT Loudness, FLOAT Range, FLOAT MaxRange, APawn* NoiseMaker);
    // 0x00100f5d
    void eventNotifyHitMover(FVector HitNormal, AMover* Wall)
    {
        static FName NAME_NotifyHitMover(TEXT("NotifyHitMover"), FNAME_Intrinsic);
        struct { FVector HitNormal; AMover* Wall; } Parms{HitNormal, Wall};
        ProcessEvent(FindFunctionChecked(NAME_NotifyHitMover), &Parms);
    }
    // 0x0011083d
    void eventNotifyJumpApex()
    {
        static FName NAME_NotifyJumpApex(TEXT("NotifyJumpApex"), FNAME_Intrinsic);
        ProcessEvent(FindFunctionChecked(NAME_NotifyJumpApex), nullptr);
    }
    // 0x0005ec28. CT's name. does nothing.
    virtual void SetAnchor(ANavigationPoint* NewAnchor) {}
    // 0x000eba81
    void eventNotifyMissedJump()
    {
        static FName NAME_NotifyMissedJump(TEXT("NotifyMissedJump"), FNAME_Intrinsic);
        ProcessEvent(FindFunctionChecked(NAME_NotifyMissedJump), nullptr);
    }
    // 0x000fdb95, slot 0x1e4. CT's name. true when the enemy changed.
    virtual UBOOL SetEnemy(AActor* NewEnemy);
    // 0x000fdabd. drops the focus actor and turns to the point.
    void SetFocalPoint(const FVector& Point);
    // 0x000fda7e. turns to the rotation.
    void SetFocalRotation(const FRotator& NewRotation);
    // 0x001000b2. a pawn based on a turret does not aim.
    void EnableTurning(UBOOL bAim, UBOOL bTurn, UBOOL bExact);
    // 0x000fd5cf, slot 0x1f4. CT's name. the pawn, else the controller.
    virtual AActor* GetViewTarget();
    // 0x001002ee. CT's name. bUseLOSFlag is not read on the xbox.
    UBOOL LineOfSightTo(AActor* Other, INT bUseLOSFlag);
    // 0x00102396. within sight radius, inside the pawn's peripheral vision and in line of sight.
    UBOOL CanSee(AActor* Other, INT bUseLOSFlag);
    // 0x00100db3, slot 0x204. while firing at an enemy, whether the line from Start to End crosses the line of fire.
    virtual UBOOL CrossesLineOfFire(const FVector& Start, const FVector& End);
    DECLARE_FUNCTION(execPollMoveToward)
    DECLARE_FUNCTION(execPollFinishRotation)
    DECLARE_FUNCTION(execPollWaitForLanding)
    // 0x000fd666
    void eventLongFall()
    {
        static FName NAME_LongFall(TEXT("LongFall"), FNAME_Intrinsic);
        ProcessEvent(FindFunctionChecked(NAME_LongFall), nullptr);
    }
    // 0x000fd51a. CT's name. the focus, or a point 1000 units along the pawn's view.
    FVector GetFocusLocation();
    // slot 0x1f0. CT's name. a trace from Start reaches Target or hits nothing friendly.
    virtual UBOOL SafeToShoot(AActor* Target, const FVector& Start);
    // 0x000fd5dc. from the weapon's muzzle.
    UBOOL SafeToShootFromPawn(AActor* Target);
    // 0x00052bf0, slot 0x1f8. does nothing.
    virtual void WeaponFired() {}
    // 0x0010254d, slot 0x1fc. a turret's muzzle, the weapon's fire start, else the pawn.
    virtual FVector GetWeaponStart();
    // 0x00101039
    FVector eventGetMuzzleLocation();
    // 0x00129b6e. a state that doesn't probe NotifyBump skips the call.
    UBOOL eventNotifyBump(AActor* Other)
    {
        if (!IsProbing(FName(NAME_NotifyBump)))
            return 0;
        struct { AActor* Other; UBOOL ReturnValue; } Parms{Other, 0};
        ProcessEvent(FindFunctionChecked(FName(NAME_NotifyBump)), &Parms);
        return Parms.ReturnValue;
    }
    // 0x0004235b
    void eventThrowScav()
    {
        static FName NAME_ThrowScav(TEXT("ThrowScav"), FNAME_Intrinsic);
        ProcessEvent(FindFunctionChecked(NAME_ThrowScav), NULL);
    }
    // 0x00107882, slot 0x7c.
    INT* GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel) override;
    // 0x001307fa
    UBOOL Tick(FLOAT DeltaTime, ELevelTick TickType) override;
    // 0x001306c9
    void eventMonitoredPawnAlert();
