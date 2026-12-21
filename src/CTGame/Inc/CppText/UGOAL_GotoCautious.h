    UGOAL_GotoCautious() = default;
    // 0x002242aa
    UGOAL_GotoCautious(ANavigationPoint* InGoal, FLOAT Tolerance)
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
    // 0x00224789. the cover points along the path to the goal; plan failure without a path.
    UBOOL Replan() override;
    // 0x002137d0, which the xbox linker shares with UGOAL_Goto's; the pc's is 0x1002f2d0.
    void OnActivate() override { Replan(); }
    // 0x00224064, which the xbox linker shares with UGOAL_Goto's; the pc's is 0x1002f510.
    void Deactivate() override;
    // 0x00224081
    BYTE PreUpdate(FLOAT DeltaTime) override;
    // 0x0022410c. runs from cover point to cover point along the path, then finishes with a plain goto.
    BYTE UpdateSelf(FLOAT DeltaTime) override;
    // 0x00070552, one body for several goals there; pc (ctgame 0x1001c8d0).
    AActor* GetSubject() const override { return Goal; }
