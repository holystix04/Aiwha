    UGOAL_Goto() = default;
    // 0x00213811
    UGOAL_Goto(ANavigationPoint* InGoal, FLOAT Tolerance)
    {
        bMatchOrientation = 0;
        Goal = InGoal;
        ToleranceSquared = Tolerance * Tolerance;
        if (InGoal)
        {
            ToleranceCheckLocation = InGoal->Location;
            Destination = InGoal->Location;
        }
    }
    // 0x002138b6
    UGOAL_Goto(const FVector& InDestination, FLOAT Tolerance)
    {
        Destination = InDestination;
        ToleranceCheckLocation = InDestination;
        Goal = nullptr;
        ToleranceSquared = Tolerance * Tolerance;
    }
    // 0x0021385c. only a directional point can set the orientation to match.
    UGOAL_Goto(ANavigationPoint* InGoal, UBOOL bInMatchOrientation)
    {
        Goal = InGoal;
        bMatchOrientation = bInMatchOrientation;
        if (InGoal)
        {
            if (!InGoal->bDirectional)
                bMatchOrientation = 0;
            ToleranceCheckLocation = InGoal->Location;
            Destination = InGoal->Location;
        }
    }
    // 0x002136ed. paths to the goal, or the nav point nearest the destination; a flyer without one goes straight.
    UBOOL Replan() override;
    // 0x00224064
    void Deactivate() override;
    // 0x002137d0
    void OnActivate() override { Replan(); }
    // 0x002138f5. done within the tolerance of the check location.
    BYTE PreUpdate(FLOAT DeltaTime) override;
    // 0x00213980. jumps to jump spots and perches, waits for a leader standing on the goal, then turns to match it.
    BYTE UpdateSelf(FLOAT DeltaTime) override;
    // 0x00070552, one body for several goals there; pc (ctgame 0x1001c690).
    AActor* GetSubject() const override { return Goal; }
