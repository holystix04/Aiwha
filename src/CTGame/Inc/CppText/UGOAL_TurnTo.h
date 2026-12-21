    UGOAL_TurnTo() = default;
    // 0x00207492
    UGOAL_TurnTo(AActor* InOther, UBOOL bInExact)
    {
        Other = InOther;
        bExact = bInExact;
    }
    // 0x002137d8. to a rotation instead of an actor.
    UGOAL_TurnTo(const FRotator& InRotation, UBOOL bInExact)
    {
        Rotation = InRotation;
        bExact = bInExact;
        bUseRotation = 1;
    }
    // 0x0021726d. stops, keeps the old focus, then faces the actor, point or rotation.
    void OnActivate() override;
    // 0x002172ca. the old focus comes back.
    void Deactivate() override;
    // 0x002172ff. done once the yaw is within 1024, or the pawn's aim yaw range when it aims freely; fails for
    // a pawn that cannot turn.
    BYTE UpdateSelf(FLOAT DeltaTime) override;
    // 0x002148c3. to a point.
    UGOAL_TurnTo(const FVector& InLocation, UBOOL bInExact)
    {
        Location = InLocation;
        bExact = bInExact;
    }
    // 0x001ffbfb, one body for several goals there; pc (ctgame 0x10034a70).
    AActor* GetSubject() const override { return Other; }
