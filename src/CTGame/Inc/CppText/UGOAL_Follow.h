    UGOAL_Follow() = default;
    // 0x00207238
    UGOAL_Follow(AActor* InTarget, FLOAT InMinimumDistance, UBOOL InSucceedOnApproach)
    {
        SucceedOnApproach = InSucceedOnApproach;
        MatchSpeed = 0;
        MinimumDistance = InMinimumDistance;
        FollowTarget = InTarget;
        MaximumDistance = InMinimumDistance + 100.f;
    }
    // 0x002117ca. CT's name. a pawn's current link end, else the target's anchor. the Xbox's pushed location goes unread.
    ANavigationPoint* GetFollowAnchor();
    // 0x002117fd. name invented. the target's flat facing; in formation Location moves by the follow offset.
    FVector GetFollowDirection(FVector& Location);
    // 0x002119ab. name invented. where the target will be in a quarter second, in formation.
    FVector GetFollowLocation();
    // 0x00211a37. name invented. too far from the target, or from a still target's formation spot.
    UBOOL NeedsToMove();
    // 0x0021198d. CT's name (slot 0xa8). forward and right, from the goal.
    virtual FVector GetFollowOffset() { return FVector(FollowOffsetForward, FollowOffsetRight, 0.f); }
    // 0x002117a7
    void Deactivate() override;
    // 0x0021174a
    void OnActivate() override;
    // 0x00211b67. done once within MinimumDistance when SucceedOnApproach.
    BYTE PreUpdate(FLOAT DeltaTime) override;
    // 0x00211bed
    BYTE UpdateSelf(FLOAT DeltaTime) override;
    // 0x002164da. matching speed.
    UGOAL_Follow(AActor* InTarget, FLOAT InMinimumDistance, FLOAT InMaximumDistance)
    {
        MatchSpeed = 1;
        MinimumDistance = InMinimumDistance;
        FollowTarget = InTarget;
        MaximumDistance = InMaximumDistance;
    }
    // 0x00212427. with no path, both anchors.
    void DebugOutputSelf(FOutputDevice& Ar) override;
    // 0x0007054e, one body for several goals there; pc (ctgame 0x10007c90).
    AActor* GetSubject() const override { return FollowTarget; }
