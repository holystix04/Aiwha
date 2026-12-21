    UGOAL_JumpTo() = default;
    // 0x0021178c
    explicit UGOAL_JumpTo(AActor* InGoal) { Goal = InGoal; }
    // 0x002150ee. the takeoff or detach animation, then falling at the velocity that lands on the goal.
    void OnActivate() override;
    // 0x002156fb. turns in flight, then plays the landing or perch attach once near the goal.
    BYTE PreUpdate(FLOAT DeltaTime) override;
    // 0x002150dd
    BYTE UpdateSelf(FLOAT DeltaTime) override { return CompletedJump ? GS_Success : GS_InProgress; }
    // 0x001ffbfb, one body for several goals there; pc (ctgame 0x1001ce30).
    AActor* GetSubject() const override { return Goal; }
