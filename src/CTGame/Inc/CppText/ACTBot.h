    // 0x0020ffd1. CT's name. makes the bot's situation and goal queues and its required states.
    void Spawned() override;
    // 0x0020f649
    UStateObject* AddStateObject(UClass* Class);
    // 0x0020f6ad
    UStateScriptWrapper* AddWrapperStateObject(FName WrappedState);
    // 0x0020f6cb
    UStateObject* GetStateObject(UClass* Class, INT bCreate);
    // 0x0020f817
    UStateScriptWrapper* GetWrapperStateObject(FName WrappedState, INT bCreate);
    // 0x0020f873
    void SetScriptingPriority(FLOAT Priority);
    // 0x0020d2e2. waits to land, then plays the animation, ignoring impact animations meanwhile.
    void AddReflexAnimGoal(FName AnimName, FName BoneName, UBOOL bLoop, FLOAT MaxTime, INT Channel) override;
    // 0x0020d374
    void AddReflexSleepGoal(FLOAT MaxTime) override;
    // 0x0020f72c. CT's name.
    void SetMarkerStatePriority(FLOAT Priority, UBOOL bCreate);
    // 0x002069f2. CT's name. the bot decides again on its next tick, unless its state was forced.
    void ForceDecision()
    {
        if (!StateWasForced)
            NextDecisionTime = 0.f;
    }
    // 0x00207c18. CT's name. releases the node it held first; a pawn in idle state 9 is set to 2 on any change.
    void ReserveNode(ANavigationPoint* Node);
    // 0x00207042. CT's name.
    void SetPawnIdle(BYTE IdleState);
    // 0x00200fcb. CT's name. also busy while it has a use for its time.
    UBOOL IsAvailable() const override { return AController::IsAvailable() && BestUtility < 1.f; }
    // 0x00206cde. CT's name. whether a path joins the bot's anchor to the pawn's.
    UBOOL CanPathTo(AActor* Other);
    // 0x0020f76d. CT's name. the bot switches to the state, made when bCreateIfNotFound, and keeps it for TimeLength
    // seconds.
    void ForceState(UClass* StateClass, UBOOL bCreateIfNotFound, FLOAT TimeLength);
    // 0x0020697e. CT's name. the bot decides freely again on its next tick.
    void UnForceState()
    {
        StateWasForced = 0;
        NextDecisionTime = 0.f;
    }
    // 0x0020fa56. CT's name. kept for later unless it is handled at once.
    void ReceiveStimulus(UStimulus* Stimulus) override;
    // 0x002076e4. CT's name. the instigator's stimuli other than its death become ST_Invalid.
    void ClearStimuliFromInstigator(APawn* StimInstigator);
    // 0x0020ecb9. CT's name. true when the stimulus was handled.
    UBOOL ProcessStimulus(UStimulus* Stimulus);
    // 0x0020780a. CT's name. the response set for the stimulus's group, from the hostile or benign table.
    BYTE GetStimulusResponse(UStimulus* Stimulus);
    // 0x00207085. CT's name.
    UBOOL CanDodge();
    // 0x00207d27. CT's name.
    void StopShooting();
    // 0x00206a9d. CT's name. drops the move target and the pawn's acceleration, and a flyer's velocity.
    void Stop();
    // 0x0020778d. CT's name. the pawn faces Dir at once and stands still.
    void SnapRotationTo(const FVector& Dir);
    // 0x00207e51. CT's name. a trace from the pawn to Dest hits nothing, or only Ignore.
    UBOOL IsClearTo(const FVector& Dest, UBOOL bActors, UBOOL bLevel, const FVector& Extent, AActor* Ignore);
    // 0x00207eba. CT's name. clear to Dest and, unless flying, with floor under it.
    UBOOL CanMoveTo(const FVector& Dest, AActor* Ignore);
    // 0x0020881d. CT's name. a direction away from From in which the pawn can move Distance: straight away, along a
    // path link, or turned by 45 or 90 degrees either way.
    UBOOL FindLegalMoveDirectionAway(const FVector& From, FVector& OutDir, FLOAT Distance);
    // 0x0020bfee. CT's name.
    void DoMeleeAttack(APawn* Target, UGoalQueue* Queue);
    // 0x00208e53. CT's name. turns away from the stimulus and shields.
    UBOOL DoShieldReaction(UStimulus* Stimulus, UGoalQueue* Queue);
    // 0x0020c242. CT's name. steps away from whoever bumped it, to the side when it was moving.
    UBOOL DoBumpResponse(UStimulus* Stimulus, UGoalQueue* Queue);
    // 0x0020d70a. CT's name. throws a grenade at its feet back, or dives away from it, or shields.
    UBOOL DoGrenadeReaction(UStimulus* Stimulus, UGoalQueue* Queue);
    // 0x0020e732. CT's name.
    void DoReload(UGoalQueue* Queue);
    // 0x00207c89. CT's name. the largest aim error in radians, 30 degrees for a pawn with no accuracy.
    FLOAT MaxAimError();
    // 0x0020f74c. CT's name. a state object it has, or makes when bCreate, is turned on or off.
    void EnableState(UClass* StateClass, UBOOL bEnable, UBOOL bCreate);
    // 0x00207d57. CT's name. holds or resumes fire through the weapon, or the turret it mans.
    void PauseShooting(UBOOL bPause);
    // 0x00206cbb. CT's name.
    void SuggestEnemy(AActor* NewEnemy) { SuggestedEnemy = NewEnemy; }
    // 0x00206c6f. CT's name. the controller's slot 0x1e4; the bot also targets and faces the new enemy.
    UBOOL SetEnemy(AActor* NewEnemy) override;
    // 0x0020a80f. CT's name. turning combat off stops any shooting; turning it on allows reloads.
    void EnableBotCombat(UBOOL bEnable);
    // 0x00206a61. CT's name.
    void Crouch(UBOOL bCrouch)
    {
        bShouldCrouch = bCrouch;
        Pawn->bWantsToCrouch = bCrouch;
    }
    // 0x00207ca4. CT's name. the pawn walks unless it can run and bRun; analog and scaled speeds are dropped.
    void Run(UBOOL bRun);
    // 0x00206a07. CT's name. a new suite other than 1 waits 4 to 8 seconds for its first idle gesture.
    void SetGestureSuite(BYTE Suite);
    // 0x0020b107. name invented. the cue and throw animation; the missiles come from the goal.
    void StartLaunchMissiles();
    // 0x00206c0a. CT's name. the pawn moves at an analog speed from now on.
    void SetDesiredSpeed(FLOAT Speed)
    {
        Pawn->bUseAnalogSpeed = 1;
        Pawn->bUseSpeedScaler = 0;
        Pawn->AnalogSpeed = Speed;
    }
    // 0x00207afd. CT's name. the speed that closes Offset down to Distance while keeping up with Velocity; the speed set.
    FLOAT ComputeDesiredSpeed(const FVector& Offset, FLOAT Distance, const FVector& Velocity, UBOOL bAllowNegative);
    // 0x00206ada. CT's name. Stop, and the pawn's velocity too.
    void FullStop();
    // 0x0020967f. CT's name. queues FollowLink goals for the path from Start to End; the path length, -1 for none.
    FLOAT GeneratePathingGoals(ANavigationPoint* Start, ANavigationPoint* End, UGoalQueue* Queue, UBOOL bIgnoreBlocked);
    // 0x002095e3. CT's name. the links within MaxDist of the path's end, each to the front of the queue.
    static void GenerateGoalsFromPath(TArray<UReachSpec*>& Path, UGoalQueue* Queue, FLOAT Length, FLOAT MaxDist);
    // 0x00206cc8. the reserved node, if it is cover.
    ACoverPoint* GetReservedCover() const
    {
        return ReservedNode && ReservedNode->bCoverPoint ? static_cast<ACoverPoint*>(ReservedNode) : nullptr;
    }
    // 0x0020706f. the reserved node, if it is a combat node.
    ANavigationPoint* GetReservedCombatNode() const
    {
        return ReservedNode && ReservedNode->bCombatNode ? ReservedNode : nullptr;
    }
    // 0x00206afe. moves toward Dest. the result is -1 nearer than MinDist, 1 beyond MaxDist, else 0.
    INT MoveWithinRange(const FVector& Dest, const FVector& Unused, FLOAT MinDist, FLOAT MaxDist, UBOOL bUnused);
    // 0x00207ab7. the same around an actor, the ranges from its collision edge.
    INT MoveWithinRangeOf(AActor* Target, FLOAT MinDist, FLOAT MaxDist, UBOOL bUnused);
    // 0x00225920
    INT MoveWithinRangeOfPoint(const FVector& Dest, FLOAT MinDist, FLOAT MaxDist);
    // 0x0020970b. CT's name. the best free cover point; see FindSquadCoverOrCombat.
    ANavigationPoint* FindBestCoverpoint(const FVector& Focus, const FVector& Location, FLOAT Radius, UBOOL bDistFromPawn, UBOOL bCheckCoverFit,
        UBOOL bFarSide, UBOOL bPreferTether, UBOOL bSameZone);
    // 0x00207730. CT's name. nothing unless the stimulus gets some response.
    FLOAT GetStimulusPriority(UStimulus* Stimulus);
    // 0x0020aa07. CT's name (controller slot 0x1f0).
    UBOOL SafeToShoot(AActor* Target, const FVector& Start) override;
    // 0x0020a6f8. the squad's commanded enemy when it is valid and the situation's target is not a near pawn.
    AActor* GetBestEnemy();
    // 0x0020d6f3
    void SetBestEnemy();
    // 0x00206c35
    UBOOL IsSquadInCombat() const;
    // 0x0020a420. the bot's role around a combat node, set in the squad. 2 at the front, 3 behind.
    BYTE PickCombatRole();
    // 0x00206991. sees Other now, or Other is the enemy seen within the memory time.
    UBOOL CanSeeOrRemember(AActor* Other);
    // 0x00209038
    UBOOL CanPerceive(APawn* Other);
    // 0x00206d24
    UBOOL HasPathTo(APawn* Other);
    // 0x0020b81f. dodge to a side, shooting, then back. Dir 3 is left, 4 right.
    void DoDodge(INT Dir, UGoalQueue* Queue);
    // 0x0020beca. lean out from cover, then back.
    void DoLean(INT Dir, UGoalQueue* Queue);
    // 0x0020bcbd. step out and shoot.
    void DoStep(INT Dir, UBOOL bAimOnly, UGoalQueue* Queue);
    // 0x0020b9c7. around the reserved cover's corner. Dir 7 picks one. the result is the side, or Dir if none.
    INT DoCornerStep(INT Dir, UGoalQueue* Queue);
    // 0x0020bb84. back to the wall from a corner.
    void DoCornerReturn(INT Dir, UGoalQueue* Queue);
    // 0x0020bc4e. a corner step with a shot and the return.
    UBOOL DoCornerShot(INT Dir, UGoalQueue* Queue);
    // 0x0020bfee. the melee animation at the target.
    void DoMeleeAnim(AActor* Target, UGoalQueue* Queue);
    // 0x0020c0f4. a thrown grenade between crouched phases.
    void DoThrowGrenade(UGoalQueue* Queue);
    // 0x00207cf9; the PC's is 0x1000cb20. a burst of Shots begins.
    void StartShooting(INT Shots)
    {
        bWantsToFire = 1;
        NextGunSafetyCheck = 0.f;
        if (Pawn->Weapon)
            ShotCounter = Shots;
    }
    // the PC's 0x1000aac0, which nothing in ctgame.dll calls; the Xbox has no copy.
    void SetShotCounter(INT Shots) { ShotCounter = Shots; }
    // 0x00202674. CT's name.
    // 0x00209ad3. CT's name. the best combat or cover node within Radius of Location that covers Focus and that the pawn
    // can reach; bFarSide makes nodes past the bot's side of Focus cost more.
    ANavigationPoint* FindSquadCoverOrCombat(const FVector& Focus, const FVector& Location, const TArray<ANavigationPoint*>& BadNodes,
        FLOAT Radius, UBOOL bDistFromPawn, UBOOL bCheckCoverFit, UBOOL bFarSide, UBOOL bPreferTether, UBOOL bSameZone);
    // 0x00209151. CT's name. distance squared from Other to the prevent tether, at least half the anchor separation
    // squared.
    FLOAT PreventTetherDistSqr(AActor* Other) const;
    // 0x0020924f. CT's name.
    UBOOL OutsidePreventTether(AActor* Other, FLOAT Range) const;
    // 0x002026a7. against the bot's own prevent range.
    UBOOL OutsidePreventTether(AActor* Other) const { return OutsidePreventTether(Other, PreventRange); }
    // 0x0020927f. name invented. true with no prevent tether, or inside it; one way, also when closer than the pawn.
    UBOOL InsidePreventTether(AActor* Other) const;
    // 0x0020b195. CT's name. Dir is 3 for left, 4 for right. with Cover, the step must clear its side and see the enemy.
    UBOOL CanStep(INT Dir, ACoverPoint* Cover);
    // 0x0020a2ce. CT's name. the usable dispenser nearest Location whose first nav point is free and reachable.
    ABactaDispenser* FindClosestBactaDispenser(const FVector& Location, FLOAT Range);
    // 0x00209f97. CT's name.
    ANavigationPoint* FindBestIdleCover(const FVector& Focus, FLOAT Radius, UBOOL bDistFromPawn, UBOOL bCheckCoverFit);
    // 0x0020d5d3 with the cost 0x0020a204.
    ANavigationPoint* FindClosestIdleCombatPoint(const FVector& Location, FLOAT Radius);
    // 0x0020e494. CT's name. Radius is capped at the prevent range.
    ANavigationPoint* FindSquadIdleCombatPoint(const FVector& Location, FLOAT Radius)
    {
        return FindClosestIdleCombatPoint(Location, Radius < PreventRange ? Radius : PreventRange);
    }
    // 0x0020e475 and 0x0020d3ba, with the cost 0x0020a1ac. CT's name. a combat node on the bot's side of Focus;
    // bCloser turns down nodes further from Focus than the pawn is, unless within 200 of it.
    ANavigationPoint* FindClosestCombatPoint(const FVector& Focus, const FVector& Location, FLOAT Radius, UBOOL bCloser);
    // 0x0020fe1c. CT's name. a random free nav point of the class within Radius.
    // 0x0020a495. CT's name.
    ANavigationPoint* FindNearestNavNode(const FVector& Location, UClass* Class, FLOAT Radius, UBOOL bCheckClear, UBOOL bReachable, UBOOL bSameZone);
    // 0x0020b463. CT's name. traces the jump's two legs through its apex.
    UBOOL CanJumpTo(const FVector& Dest);
    ANavigationPoint* FindRandomNavNode(const FVector& Location, UClass* Class, FLOAT Radius, UBOOL bCheckClear, UBOOL bReachable, UBOOL bSameZone);
    // 0x00207848. CT's name. a tether state replans.
    void ResetTether();
    // 0x00207874. CT's name. TetherPawn follows the target when it is a pawn.
    void SetTetherTarget(AActor* Target);
    void SetPreventTether(AActor* Prevent, FLOAT Range, UBOOL bOneWay)
    {
        PreventTether = Prevent;
        PreventRange = Range;
        bPreventTetherOneWay = bOneWay;
    }
    // 0x0020caa4. name invented. the airborne DoStandingDodge: a sideways dodge animation without falling.
    void DoFlyingDodge(AActor* Attacker, UGoalQueue* Queue);
    // 0x0020c625. CT's name. dodges sideways out of Attacker's aim when it points near the bot.
    void DoStandingDodge(AActor* Attacker, UGoalQueue* Queue);
    // 0x00206c4e. CT's name.
    void ClearEnemyInfo();
    // 0x0020ec20. CT's name. takes the strongest received stimulus, then drops the received ones.
    void CacheStrongestStimulus();
    // 0x0020ebe4. CT's name.
    void ClearUnprocessedStimuli();
    // 0x00207a33. name invented. Target's spot moved along the pawn's movement offset, at most 60 units.
    FVector GetOffsetLocation(const AActor* Target) const;
    // 0x0020f536, slot 0x1c. CT's name.
    void Destroy() override;
    // 0x0020e959, slot 0x60. CT's name.
    void DebugOutputSelf(FOutputDevice& Ar) override;
    // 0x00207533, slot 0x9c. CT's name.
    void FixupSubObjectPointers() override;
    // 0x00207de3, slot 0x1f8. CT's name. marks the cover's sniper or anti armor use, and counts down the burst.
    void WeaponFired() override;
    // 0x00207ff8, slot 0x220. CT's name.
    virtual void DebugDraw(class FLineBatcher& Batcher);
    // 0x0020768f, slot 0x224. CT's name.
    virtual UBOOL ScriptedGoalsFinished() override;
    // 0x002100ea, slot 0x110. CT's name.
    void TickAuthoritative(FLOAT DeltaSeconds) override;
    // 0x0020fb6b. CT's name. reflexes, the state machine, combat and gestures, once per tick.
    void Update(FLOAT DeltaSeconds);
    // 0x0020f294. name invented. scores the enabled states and picks NextState.
    void DecideNextState();
    // 0x0020f3ba. CT's name.
    void PostDiedOrIncapacitatedCleanup();
    // 0x0020db08. CT's name. resets what the old state left behind, before a new one runs.
    void StateChanged();
    // 0x0020a624. name invented.
    void DefaultStance();
    // 0x0020e4c9. CT's name. faces and shoots the enemy, or starts a melee.
    void UpdateCombat(FLOAT DeltaSeconds);
    // 0x0020a84f. name invented. periodic check that the shot at the enemy is clear; holds fire if not.
    void UpdateGunSafety(FLOAT DeltaSeconds);
    // 0x0020e164. CT's name. runs the gesture goals and picks the next idle gesture.
    void UpdateGestures(FLOAT DeltaSeconds);
    // 0x00209317. CT's name. true when it queued a look at a nearby interesting actor.
    UBOOL GetLookDirectorGestures();
    // 0x002078b3. CT's name. the squad interest actor in front of the pawn, preferring unexamined ones.
    AActor* FindLocalActorOfInterest();
    // 0x0020dbb2. CT's name. a look or breathe animation by idle state and squad role.
    void AddNextAutoIdleSequence();
    // 0x00206d6e. CT's name.
    UBOOL CanThrowGrenadeTo(const FVector& Dest);
