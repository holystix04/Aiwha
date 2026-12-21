    // 0x0002ff87
    UBOOL IsPendingKill() override { return bDeleteMe; }
    void Serialize(FArchive& Ar) override;
    // 0x001052f3. events only run once the level has begun play, and never while garbage is collected.
    void ProcessEvent(UFunction* Function, void* Parms, void* Result = nullptr) override;
    // 0x0007e27c. the collision model karma made for the actor.
    virtual McdModel* getKModel() const;
    // 0x000def68. slot 0x1c0 on the xbox.
    virtual AActor* GetProjectorBase();
    // 0x001328d2. ticks the actor's owner and base first, then its animation, script, timers and physics.
    virtual UBOOL Tick(FLOAT DeltaTime, ELevelTick TickType);
    // 0x000e46af. runs the latent action and the state code.
    void ProcessState(FLOAT DeltaSeconds) override;
    // 0x000e96c1
    UBOOL ProcessRemoteFunction(UFunction* Function, void* Parms, FFrame* Stack) override;
    // 0x00105279
    virtual void UpdateAnimation(FLOAT DeltaSeconds);
    // 0x0013283c. the Tick event, state code, timers, life span and physics.
    virtual void TickAuthoritative(FLOAT DeltaSeconds);
    // 0x00130661
    virtual void TickSimulated(FLOAT DeltaSeconds) { TickAuthoritative(DeltaSeconds); }
    // 0x0005ec28. does nothing.
    virtual void TickSpecial(FLOAT DeltaSeconds) {}
    // 0x000afd8f
    virtual UBOOL PlayerControlled() { return 0; }
    // 0x00116acc
    virtual void performPhysics(FLOAT DeltaSeconds);
    // 0x001104a9. CT's name. keeps the velocity no faster than the acceleration.
    virtual void BoundProjectileVelocity();
    // 0x00070cb0, which the xbox shares with UModel::UseCylinderCollision. CT's name.
    virtual UBOOL ShrinkCollision(AActor* HitActor) { return 0; }
    // 0x00111f6e. CT's name. in water both scale with how much of the actor is under the surface; a volume with
    // other gravity gives half of each, and normal gravity leaves them alone.
    void GetNetBuoyancy(FLOAT& NetBuoyancy, FLOAT& NetFluidFriction);
    // 0x00109301. CT's name.
    void SetCollisionSize(FLOAT NewRadius, FLOAT NewHeight);
    // 0x001132aa
    void eventHitWall(FVector HitNormal, AActor* Wall, BYTE MaterialHit)
    {
        if (IsProbing(FName(NAME_HitWall)))
        {
            struct { FVector HitNormal; AActor* Wall; BYTE MaterialHit; } Parms{HitNormal, Wall, MaterialHit};
            ProcessEvent(FindFunctionChecked(FName(NAME_HitWall)), &Parms);
        }
    }
    // 0x001147f4. CT's name.
    virtual void processHitWall(const FVector& HitNormal, AActor* HitActor, BYTE Unknown);
    // 0x00114cf8. CT's name.
    virtual void processLanded(const FVector& HitNormal, AActor* HitActor, FLOAT RemainingTime, INT Iterations);
    // 0x00114ea1
    virtual void physFalling(FLOAT DeltaTime, INT Iterations);
    // 0x001138ae. CT's name. karma is set up or torn down around the change, and the actor finds a new base.
    virtual void setPhysics(BYTE NewPhysics, AActor* NewFloor = nullptr, const FVector& NewFloorV = FVector(0.f, 0.f, 1.f));
    // 0x00112d7d. CT's name. the rotation that lies the actor flat on the floor, keeping its yaw.
    virtual FRotator FindSlopeRotation(const FVector& FloorNormal, const FRotator& NewRotation);
    // 0x0010b263. CT's name.
    virtual void PostEditMove();
    // 0x00011074. CT's name. does nothing.
    virtual void PlayFootstepSound(BYTE SurfaceType, BYTE FootstepType, USound* DefaultSound) {}
    // 0x00011074. CT's name. does nothing.
    virtual void PlayOwnedFootstepSound(BYTE SurfaceType, BYTE FootstepType, USound* DefaultSound) {}
    // 0x001118cf. CT's name. moves up a step, or along the wall, after Delta was blocked.
    virtual void stepUp(const FVector& GravDir, const FVector& DesiredDir, const FVector& Delta, FCheckResult& Hit);
    // 0x00113794. CT's name.
    virtual void SmoothHitWall(FVector HitNormal, AActor* HitActor, BYTE MaterialHit) { eventHitWall(HitNormal, HitActor, MaterialHit); }
    // 0x00113338
    void eventFalling()
    {
        if (IsProbing(FName(NAME_Falling)))
            ProcessEvent(FindFunctionChecked(FName(NAME_Falling)), nullptr);
    }
    // 0x001133a2
    void eventLanded(FVector HitNormal)
    {
        if (IsProbing(FName(NAME_Landed)))
        {
            struct { FVector HitNormal; } Parms{HitNormal};
            ProcessEvent(FindFunctionChecked(FName(NAME_Landed)), &Parms);
        }
    }
    // 0x001107f7
    void eventFellOutOfWorld(BYTE KillType)
    {
        static FName NAME_FellOutOfWorld(TEXT("FellOutOfWorld"), FNAME_Intrinsic);
        struct { BYTE KillType; } Parms{KillType};
        ProcessEvent(FindFunctionChecked(NAME_FellOutOfWorld), &Parms);
    }
    // 0x001793a9. whether a volume touches this actor.
    UBOOL eventIsInVolume(AVolume* aVolume)
    {
        static FName NAME_IsInVolume(TEXT("IsInVolume"), FNAME_Intrinsic);
        struct { AVolume* aVolume; UBOOL ReturnValue; } Parms{aVolume, 0};
        ProcessEvent(FindFunctionChecked(NAME_IsInVolume), &Parms);
        return Parms.ReturnValue;
    }
    // 0x00112c63. follows the mesh's root bone; 0 when there is no root motion.
    virtual UBOOL physRootMotion(FLOAT DeltaTime);
    // 0x000871bc
    virtual void physKarma(FLOAT DeltaTime);
    // 0x00084e26. called on each karma actor before its contacts are found.
    virtual void preContactUpdate();
    // 0x00086f93. before each step of the actor's partition.
    virtual void preKarmaStep(FLOAT DeltaTime);
    // 0x00084b92. after each step of the actor's partition.
    virtual void postKarmaStep();
    // 0x00085830
    void preKarmaStep_skeletal(FLOAT DeltaTime);
    // 0x000834a7
    void postKarmaStep_skeletal();
    // 0x0008ade7. destroys the ragdoll joint and part of the bone and of every bone below it.
    void KDestroyJointChain(INT Bone);
    // 0x00084357. the script adds Force and Torque to the body.
    void KApplyForce(FVector& Force, FVector& Torque)
    {
        static FName NAME_KApplyForce(TEXT("KApplyForce"), FNAME_Intrinsic);
        // port: Actor's own KApplyForce is empty, so an actor whose class keeps it skips the script call (called for
        // every karma body every step)
        static UFunction* const Empty = AActor::StaticClass()->GetDefaultObject()->FindFunction(NAME_KApplyForce);
        UFunction* const Function = FindFunctionChecked(NAME_KApplyForce);
        if (Function == Empty)
            return;
        struct { FVector Force; FVector Torque; } Parms{Force, Torque};
        ProcessEvent(Function, &Parms);
        Force = Parms.Force;
        Torque = Parms.Torque;
    }
    // 0x000861d1
    UBOOL eventKUpdateState(FKRigidBodyState& NewState)
    {
        static FName NAME_KUpdateState(TEXT("KUpdateState"), FNAME_Intrinsic);
        // port: Actor's own KUpdateState is empty and returns false, so an actor whose class keeps it skips the script
        // call (called for every karma body every tick)
        static UFunction* const Empty = AActor::StaticClass()->GetDefaultObject()->FindFunction(NAME_KUpdateState);
        UFunction* const Function = FindFunctionChecked(NAME_KUpdateState);
        if (Function == Empty)
            return 0;
        struct { FKRigidBodyState NewState; UBOOL ReturnValue; } Parms{NewState, 0};
        ProcessEvent(Function, &Parms);
        NewState = Parms.NewState;
        return Parms.ReturnValue;
    }
    // 0x00044c17
    FLOAT eventTakeDamage(FLOAT Damage, APawn* EventInstigator, FVector HitLocation, FVector Momentum, UClass* DamageType, FName BoneName)
    {
        static FName NAME_TakeDamage(TEXT("TakeDamage"), FNAME_Intrinsic);
        struct { FLOAT Damage; APawn* EventInstigator; FVector HitLocation; FVector Momentum; UClass* DamageType; FName BoneName; FLOAT ReturnValue; }
            Parms{Damage, EventInstigator, HitLocation, Momentum, DamageType, BoneName, 0.f};
        ProcessEvent(FindFunctionChecked(NAME_TakeDamage), &Parms);
        return Parms.ReturnValue;
    }
    // 0x00116259
    void physProjectile(FLOAT DeltaTime, INT Iterations);
    // 0x001129d0
    void physTrailer(FLOAT DeltaTime);
    // 0x0008d209
    void physKarmaRagDoll(FLOAT DeltaTime);
    // 0x00113a69
    void physicsRotation(FLOAT DeltaTime);
    // 0x00110f65. turns one angle towards Desired by at most DeltaRate.
    INT fixedTurn(INT Current, INT Desired, INT DeltaRate);
    // 0x0011349c
    void eventEndedRotation()
    {
        if (IsProbing(FName(NAME_EndedRotation)))
            ProcessEvent(FindFunctionChecked(FName(NAME_EndedRotation)), nullptr);
    }
    // 0x00113424
    void eventPostTouch(AActor* Other)
    {
        if (IsProbing(FName(NAME_PostTouch)))
        {
            struct { AActor* Other; } Parms{Other};
            ProcessEvent(FindFunctionChecked(FName(NAME_PostTouch)), &Parms);
        }
    }
    // 0x0002ff90. the player controller at the top of the owner chain.
    virtual APlayerController* GetTopPlayerController();
    // 0x000df6f2. the latent half of Sleep: counts LatentFloat down.
    DECLARE_FUNCTION(execPollSleep)
    // 0x000df75d. waits for bInterpolating to clear.
    DECLARE_FUNCTION(execPollFinishInterpolation)
    // 0x001327bf. counts TimerCounter up to TimerRate and sends Timer.
    void UpdateTimers(FLOAT DeltaSeconds);
    // 0x001321c8
    void eventTick(FLOAT DeltaTime)
    {
        if (IsProbing(FName(NAME_Tick)))
        {
            struct { FLOAT DeltaTime; } Parms{DeltaTime};
            ProcessEvent(FindFunctionChecked(FName(NAME_Tick)), &Parms);
        }
    }
    // 0x00132244
    void eventTimer()
    {
        if (IsProbing(FName(NAME_Timer)))
            ProcessEvent(FindFunctionChecked(FName(NAME_Timer)), nullptr);
    }
    // 0x0010bcc5
    void Destroy() override;
    // 0x00052bf0. CT's name; called by DestroyActor after the Destroyed event.
    virtual void PostScriptDestroyed() {}
    // 0x0010542e. CT's name. nothing is posted by a client or when the game makes the AI deaf; a stimulus nobody kept
    // is deleted.
    UStimulus* PostStimulusToWorld(BYTE Type, const FVector& InLocation);
    // 0x00105480. CT's name. as PostStimulusToWorld, given to one actor only.
    UStimulus* PostStimulusToIndividual(BYTE Type, AActor* Actor);
    // 0x001054e4. CT's name. pushes this actor on the level's SquadInterestList.
    void AddToSquadInterest();
    // 0x00105501. CT's name.
    void RemoveFromSquadInterest();
    // 0x00105541. CT's name. pushes this actor on the level's AdditionalTargetsList.
    void AddToTargetList();
    // 0x0010555e. CT's name.
    void RemoveFromTargetList();
    // 0x0010a738. CT's name. the instigator makes it, with its team.
    virtual UStimulus* GenerateStimulus(BYTE Type, const FVector& InLocation);
    // 0x001054ce. CT's name. at the actor's location.
    virtual UStimulus* GenerateStimulus(BYTE Type) { return GenerateStimulus(Type, Location); }
    // 0x0005ec28. CT's name. does nothing.
    virtual void ReceiveStimulus(UStimulus* Stimulus) {}
    // 0x0012962d
    void eventDestroyed()
    {
        if (IsProbing(FName(NAME_Destroyed)))
            ProcessEvent(FindFunctionChecked(FName(NAME_Destroyed)), nullptr);
    }
    // 0x000bd7d6
    void eventEndState() { ProcessEvent(FindFunctionChecked(FName(NAME_EndState)), nullptr); }
    // 0x00052bf0. CT's name; called on every actor while destroyed actors are deleted.
    virtual void FixupSubObjectPointers() {}
    // 0x00070cad. the pawn when a player controls it.
    virtual APawn* GetPlayerPawn() const { return nullptr; }
    // 0x001279f2, slot 0x1b4. the editor map check.
    virtual void CheckForErrors();
    // 0x0010520d, slot 0x6c. a changed replicated property flags the actor.
    void NetDirty(UProperty* Property) override;
    // 0x00105222, slot 0x70
    UBOOL IsRuntimeStatic() override;
    // xbox slot 0x1cc. name invented. volumes say yes.
    virtual UBOOL IsVolumeBrush() const { return 0; }
    // 0x00109ea9. whether a trace with these flags from SourceActor can hit this actor.
    virtual UBOOL ShouldTrace(AActor* SourceActor, DWORD TraceFlags);
    // 0x0010c3d5. brings the render data's transform, lit leaves and ambient up to date.
    void UpdateRenderData();
    // 0x00109bbb. the mesh, static mesh or anti portal, else the engine's cylinder.
    virtual UPrimitive* GetPrimitive();
    // 0x000f6597. CT's name. world geometry is its own level geometry.
    virtual AActor* AssociatedLevelGeometry() { return bWorldGeometry ? this : nullptr; }
    // 0x000f65ad. CT's name.
    virtual UBOOL HasAssociatedLevelGeometry(AActor* Other) { return bWorldGeometry && Other == this; }
    // 0x00070cad, the class overrides return 1
    virtual UBOOL IsABrush() { return 0; }
    // 0x0012fea5, slot 0x128. CT's name. labels and icons the editor's show flags ask for.
    virtual void RenderEditorInfo(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data);
    // 0x0012e48e, slot 0x12c. CT's name. the debug lines drawn over this actor.
    virtual void RenderEditorSelected(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data);
    virtual UBOOL IsAMover() { return 0; }
    virtual UBOOL IsAVolume() { return 0; }
    virtual UBOOL IsAPlayerController() { return 0; }
    virtual UBOOL IsAPawn() { return 0; }
    virtual UBOOL IsAProjectile() { return 0; }
    // a mover or a karma body, which other actors may let pass
    UBOOL IsEncroacher();
    // 0x0002f064. scales by DrawScale and DrawScale3D about PrePivot, rotates and moves to Location.
    virtual FMatrix LocalToWorld() const;
    // 0x000eed67. the launch velocity that lands on Dest from Start.
    FVector SuggestFallVelocity(const FVector& Dest, const FVector& Start, FLOAT XYSpeed, FLOAT BaseZ, FLOAT JumpZ, FLOAT MaxXYSpeed);
    // 0x0002df5e. slot 0xdc. coordinates that move a world point into local space.
    virtual FCoords ToLocal() const;
    // 0x0002e7e1. coordinates that move a local point into the world: UnitCoords * Location * Rotation.
    virtual FCoords ToWorld() const;
    // 0x0002f358. the inverse of LocalToWorld.
    virtual FMatrix WorldToLocal() const;
    // 0x00105313. whether Other is this actor, one of its bases, or shares a joined tag with one.
    UBOOL IsJoinedTo(const AActor* Other) const;
    // 0x00109c08. whether Other stops this actor's movement.
    UBOOL IsBlockedBy(const AActor* Other) const;
    // 0x0010983e. whether the two actors' collision overlaps; Hit gets the primitive check's result.
    UBOOL IsOverlapping(AActor* Other, FCheckResult* Hit = nullptr);
    // 0x0010c3b7. each actor touches the other, unless the first touch event ends it.
    void BeginTouch(AActor* Other);
    // 0x0010bed2
    void EndTouch(AActor* Other, UBOOL bNoNotifySelf);
    // 0x001109e0. moves by Delta, sliding along what it hits.
    UBOOL moveSmooth(const FVector& Delta);
    // 0x000f0526
    void eventTouch(AActor* Other)
    {
        if (IsProbing(FName(NAME_Touch)))
        {
            struct { AActor* Other; } Parms{Other};
            ProcessEvent(FindFunctionChecked(FName(NAME_Touch)), &Parms);
        }
    }
    // 0x0010b43d
    void eventUnTouch(AActor* Other)
    {
        if (IsProbing(FName(NAME_UnTouch)))
        {
            struct { AActor* Other; } Parms{Other};
            ProcessEvent(FindFunctionChecked(FName(NAME_UnTouch)), &Parms);
        }
    }
    // 0x000842ea. the caller checks IsProbing.
    void eventKImpact(AActor* Other, FVector Pos, FVector ImpactVel, FVector ImpactNorm, BYTE MaterialHit)
    {
        static FName NAME_KImpact(TEXT("KImpact"), FNAME_Intrinsic);
        struct { AActor* Other; FVector Pos; FVector ImpactVel; FVector ImpactNorm; BYTE MaterialHit; } Parms{Other, Pos,
            ImpactVel, ImpactNorm, MaterialHit};
        ProcessEvent(FindFunctionChecked(NAME_KImpact), &Parms);
    }
    // 0x0010b52d
    void eventBaseChange()
    {
        if (IsProbing(FName(NAME_BaseChange)))
            ProcessEvent(FindFunctionChecked(FName(NAME_BaseChange)), nullptr);
    }
    // 0x0010b597
    void eventAttach(AActor* Other)
    {
        if (IsProbing(FName(NAME_Attach)))
        {
            struct { AActor* Other; } Parms{Other};
            ProcessEvent(FindFunctionChecked(FName(NAME_Attach)), &Parms);
        }
    }
    // 0x0010b60f
    void eventDetach(AActor* Other)
    {
        if (IsProbing(FName(NAME_Detach)))
        {
            struct { AActor* Other; } Parms{Other};
            ProcessEvent(FindFunctionChecked(FName(NAME_Detach)), &Parms);
        }
    }
    // 0x001056c5. no probe check on the xbox.
    void eventPostNetworkReceive()
    {
        ProcessEvent(FindFunctionChecked(FName(TEXT("PostNetworkReceive"), FNAME_Add)), nullptr);
    }
    // 0x0010b4b5
    void eventBump(AActor* Other)
    {
        if (IsProbing(FName(NAME_Bump)))
        {
            struct { AActor* Other; } Parms{Other};
            ProcessEvent(FindFunctionChecked(FName(NAME_Bump)), &Parms);
        }
    }
    // 0x0012c054
    virtual void NotifyBumpEx(AActor* Other) { eventBump(Other); }
    // 0x00129787
    UBOOL eventEncroachingOn(AActor* Other)
    {
        struct { AActor* Other; UBOOL ReturnValue; } Parms{Other, 0};
        if (IsProbing(FName(NAME_EncroachingOn)))
            ProcessEvent(FindFunctionChecked(FName(NAME_EncroachingOn)), &Parms);
        return Parms.ReturnValue;
    }
    // 0x0012980c
    void eventEncroachedBy(AActor* Other)
    {
        if (IsProbing(FName(NAME_EncroachedBy)))
        {
            struct { AActor* Other; } Parms{Other};
            ProcessEvent(FindFunctionChecked(FName(NAME_EncroachedBy)), &Parms);
        }
    }
    // 0x0012c71b. finds the zone and volume the actor is in.
    virtual void SetZone(UBOOL bTest, UBOOL bForceRefresh);
    // 0x0012cf50. touches the volumes the actor starts inside.
    virtual void SetVolumes();
    // 0x00052bf0. native follow-up to the PostBeginPlay event; does nothing here.
    virtual void PostBeginPlay() {}
    // CT's name, slot 0x19c. called once the navigation list is built; the base is the shared empty 0x00052bf0.
    virtual void PostNavListBuild() {}
    // 0x00128721. replays the replicated animation on each SimAnim channel that has one. SpawnActor calls it
    // before PostBeginPlay.
    virtual void Unknown14C();
    // 0x0010b687. CT's name. plays SimAnim[Channel] on the mesh instance.
    void PlayReplicatedAnim(INT Channel);
    // 0x00108ef0. packs a channel into SimAnim[Index]; with bCheckChanged only channels below 3 in a net game, and
    // a change marks the actor dirty.
    void ReplicateAnim(INT Index, INT Channel, const FAnimChannel& Anim, UBOOL bCheckChanged);
    // 0x000e899e
    virtual void PlayAnim(const FPlayAnim& Anim);
    // 0x000f04ae
    virtual void NotifyAnimEnd(INT Channel) { eventAnimEnd(Channel); }
    // 0x000df58f. FinishAnim waits unless the channel is already done; a looping channel stops looping first.
    virtual void StartAnimPoll();
    // 0x000dee26
    virtual UBOOL CheckAnimFinished(INT Channel);
    // 0x0010523d. only for actors drawn as meshes.
    UBOOL IsAnimating(INT Channel);
    // 0x000deece
    void StopAnimating(UBOOL ClearAllButBase);
    // 0x001052a6
    UBOOL IsPlayingAnim(const FName& Sequence, const FName& Bone);
    void eventAnimEnd(INT Channel)
    {
        if (IsProbing(FName(NAME_AnimEnd)))
        {
            struct { INT Channel; } Parms{Channel};
            ProcessEvent(FindFunctionChecked(FName(NAME_AnimEnd)), &Parms);
        }
    }
    DECLARE_FUNCTION(execPollFinishAnim)
    // 0x00109164, slot 0xc0. saves the fields replication may change.
    virtual void PreNetReceive();
    // 0x0010e340, slot 0xc4. applies the replicated fields, slot 0xc8 moves the actor.
    virtual void PostNetReceive();
    // 0x0010929e, slot 0xc8.
    virtual void PostNetReceiveLocation();
    // 0x00105896, slot 0x7c. Retire is the channel's FPropertyRetirement array.
    virtual INT* GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel);
    // slot 0xd4, no class overrides it
    virtual void PostNetSend() {}
    // 0x00130f1b, slot 0x120. CT's name.
    virtual UBOOL IsNetRelevantFor(APlayerController* RealViewer, AActor* Viewer, const FVector& SrcLocation);
    // slot 0x124, no class overrides it
    virtual UBOOL Unknown124(FLOAT LastUpdate) { return 0; }
    virtual void SetBase(AActor* NewBase, const FVector& NewFloor, UBOOL bNotifyActor);
    // 0x00110e8e. bases the actor on what is below it.
    void FindBase();
    // 0x00042311
    void eventAnimLoopEnd(FLOAT LoopStart)
    {
        static FName NAME_AnimLoopEnd(TEXT("AnimLoopEnd"), FNAME_Intrinsic);
        struct { FLOAT LoopStart; } Parms{LoopStart};
        ProcessEvent(FindFunctionChecked(NAME_AnimLoopEnd), &Parms);
    }
    // 0x001283ed
    void eventTravelPreAccept()
    {
        static FName NAME_TravelPreAccept(TEXT("TravelPreAccept"), FNAME_Intrinsic);
        ProcessEvent(FindFunctionChecked(NAME_TravelPreAccept), NULL);
    }
    // 0x00128424
    void eventTravelPostAccept()
    {
        static FName NAME_TravelPostAccept(TEXT("TravelPostAccept"), FNAME_Intrinsic);
        ProcessEvent(FindFunctionChecked(NAME_TravelPostAccept), NULL);
    }
    // 0x0010912e, slot 0x130. name invented. the ambient sound's top volume, scaled.
    virtual FLOAT GetAmbientVolume(FLOAT Scale);
    virtual void Spawned() {}
    // 0x0010ba9d
    void SetOwner(AActor* NewOwner);
    // 0x0010df4b. CT's name. touches what it newly overlaps and leaves what it stops colliding with.
    void SetCollision(UBOOL NewCollideActors, UBOOL NewBlockActors, UBOOL NewBlockPlayers);
    // 0x0010bf4f. also takes an anti portal actor out of its zones' lists.
    void ClearRenderData();
    // 0x00109371. the rotation relative to the base, for actors attached to one that is not world geometry.
    void UpdateRelativeRotation();
    // 0x000e0d4c
    UBOOL Move(const FVector& Delta);
    // 0x0010c1bd
    void SetDrawScale(FLOAT NewScale);
    // 0x0010c27c. CT's name.
    void SetDrawType(BYTE NewDrawType);
    // 0x0010c2d2
    void SetDrawScale3D(const FVector& NewScale3D);
    // 0x001101ce. CT's name.
    static void TwoWallAdjust(const FVector& DesiredDir, FVector& Delta, const FVector& HitNormal, const FVector& OldHitNormal, FLOAT HitTime);
    // 0x0010c21a. CT's name. karma and the collision hash are set up again around the change.
    void SetStaticMesh(UStaticMesh* NewStaticMesh);
    // 0x000fd652. CT's name.
    UBOOL IsValidEnemy() const { return bValidEnemy && !bDeleteMe; }
    // 0x0002df29, slot 0x84. CT's name. the point line of sight checks aim at.
    virtual FVector LOSTestLocation() const { return FVector(Location.X, Location.Y, Location.Z + AutoAimOffset); }
    // 0x00070cad. CT's name. the navigation point the actor is at or moving from.
    virtual ANavigationPoint* GetAnchor() { return nullptr; }
    // 0x00108692. CT's name, slot 0x8c. stands on NavPt with its feet level with the point's, takes its rotation and stops.
    virtual void SnapToNavPt(ANavigationPoint* NavPt);
    // 0x000e5154. CT's name. the world position of nav point locator Index, turned with the actor's yaw.
    FVector GetMarkerSpotLocation(INT Index) const;
    // 0x000f4458. CT's name, slot 0x198. places or spawns a nav point at each locator, with Scout finding the floor;
    // the number of nav points.
    virtual INT AddMyMarker(AActor* Scout);
    // slots 0x1b8 and 0x1bc. CT's names; called around the path builder's traces, empty except on doors and lifts.
    virtual void PrePath() {}
    virtual void PostPath() {}
    // pc (engine 0x10317fd0): slot 0x80. a pasted actor forgets the nav points of the one it was copied from.
    virtual void PostEditPaste() { ClearPathReferences(); }
    // 0x000f4266, slot 0x1a4. CT's name.
    virtual void ClearPathReferences();
    // 0x000f4276. CT's name, slot 0x1a0. marks the nav points for removal on the next rebuild and forgets them.
    virtual void ClearMarker();
    // 0x0010b128. CT's name. a sound that every player but the one owning the actor hears.
    virtual void PlayOwnedSound(USound* Sound, INT Flags);
    // 0x000f869c
    void eventTriggerEvent(FName EventName, AActor* Other, APawn* EventInstigator)
    {
        static FName NAME_TriggerEvent(TEXT("TriggerEvent"), FNAME_Intrinsic);
        struct { FName EventName; AActor* Other; APawn* EventInstigator; } Parms{EventName, Other, EventInstigator};
        ProcessEvent(FindFunctionChecked(NAME_TriggerEvent), &Parms);
    }
    // 0x0010cafb
    UBOOL AttachToBone(AActor* Attachment, FName BoneName);
    // 0x0010906f. CT's name. zero without a mesh.
    FVector GetAnimRootTranslation(FName Sequence);
    // 0x00109e43
    UBOOL DetachFromBone(AActor* Attachment);
    // 0x001090be. null past the end of Skins.
    virtual UMaterial* GetSkin(INT Index);
    // 0x000e0dbf
    UBOOL SetLocation(const FVector& NewLocation, UBOOL bNoCheck = 0);
    // 0x000e0e56
    UBOOL SetRotation(const FRotator& NewRotation);

    // 0x00129697
    void eventZoneChange(AZoneInfo* NewZone)
    {
        if (IsProbing(FName(NAME_ZoneChange)))
        {
            struct { AZoneInfo* NewZone; } Parms{NewZone};
            ProcessEvent(FindFunctionChecked(FName(NAME_ZoneChange)), &Parms);
        }
    }
    // 0x0012970f
    void eventPhysicsVolumeChange(APhysicsVolume* NewVolume)
    {
        if (IsProbing(FName(NAME_PhysicsVolumeChange)))
        {
            struct { APhysicsVolume* NewVolume; } Parms{NewVolume};
            ProcessEvent(FindFunctionChecked(FName(NAME_PhysicsVolumeChange)), &Parms);
        }
    }
    // 0x0010b34d
    void eventGainedChild(AActor* Other)
    {
        if (IsProbing(FName(NAME_GainedChild)))
        {
            struct { AActor* Other; } Parms{Other};
            ProcessEvent(FindFunctionChecked(FName(NAME_GainedChild)), &Parms);
        }
    }
    // 0x0010b3c5
    void eventLostChild(AActor* Other)
    {
        if (IsProbing(FName(NAME_LostChild)))
        {
            struct { AActor* Other; } Parms{Other};
            ProcessEvent(FindFunctionChecked(FName(NAME_LostChild)), &Parms);
        }
    }

    // 0x0011ecd5
    void eventPreBeginPlay()
    {
        if (IsProbing(FName(NAME_PreBeginPlay)))
            ProcessEvent(FindFunctionChecked(FName(NAME_PreBeginPlay)), nullptr);
    }
    // 0x0011ec6b
    void eventBeginPlay()
    {
        if (IsProbing(FName(NAME_BeginPlay)))
            ProcessEvent(FindFunctionChecked(FName(NAME_BeginPlay)), nullptr);
    }
    // 0x0011ed3f
    void eventPostBeginPlay()
    {
        if (IsProbing(FName(NAME_PostBeginPlay)))
            ProcessEvent(FindFunctionChecked(FName(NAME_PostBeginPlay)), nullptr);
    }
    // 0x0011eda9
    void eventPostLoadBeginPlay()
    {
        if (IsProbing(FName(NAME_PostLoadBeginPlay)))
            ProcessEvent(FindFunctionChecked(FName(NAME_PostLoadBeginPlay)), nullptr);
    }
    // 0x00052f20
    void eventPostNetBeginPlay()
    {
        static FName NAME_PostNetBeginPlay(TEXT("PostNetBeginPlay"), FNAME_Intrinsic);
        ProcessEvent(FindFunctionChecked(NAME_PostNetBeginPlay), nullptr);
    }
    // 0x0011dafb
    void eventSetInitialState()
    {
        static FName NAME_SetInitialState(TEXT("SetInitialState"), FNAME_Intrinsic);
        ProcessEvent(FindFunctionChecked(NAME_SetInitialState), nullptr);
    }
    // 0x000e5c1d. CT's name. the size in the class defaults.
    void ResetCollisionSize();
    // 0x000ebe5b. CT's name. with no player, whether it was drawn in the last half second.
    UBOOL TestCanSeeMe(APlayerController* Player);
    // 0x0010a788. CT's name. raises the speed in steps of 1.5 until the shot is in an arc, up to four times.
    FVector CalcTrajectoryVelocity(const FVector& Start, const FVector& Target, FLOAT Speed, UBOOL bAllowFlat);
    // 0x0010b7f5
    void PostLoad() override;
    // 0x0010c127
    void PostEditChange() override;
    // 0x0010ddf8
    FString GetDescription() const override;
    // 0x00105668
    void DebugOutputSelf(FOutputDevice& Ar) override;
    // 0x00105644
    void DebugOutput(FOutputDevice& Ar) override;
    // 0x001092dc
    void PreEditUndo() override;
    // 0x0010bea4
    void PostEditUndo() override;
    // slots 0xb4 and 0xb8. CT's names. do nothing on actors.
    virtual void PreRaytrace() {}
    virtual void PostRaytrace() {}
    // 0x001055b0, slot 0xa0. CT's name.
    virtual void DebugAnim(FOutputDevice& Out);
    // 0x001090e2, slot 0xa4. CT's name.
    virtual FLOAT GetNetPriority(FVector& ViewPos, FVector& ViewDir, AActor* Sent, FLOAT Time, FLOAT Lag);
    // 0x001055e5 (name invented). a skeletal mesh bone's position, else zero.
    FVector GetBoneLocation(FName Bone, INT Space);
