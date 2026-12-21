    UGOAL_GotoSpecial() = default;
    // 0x00213e72
    UGOAL_GotoSpecial(ANavigationPoint* InGoal, FLOAT InTolerance)
    {
        Goal = InGoal;
        Tolerance = InTolerance;
        bReleaseNodeOnFinish = 0;
        bEndInCrouch = 0;
        bBackToWall = 0;
        LiveCount++;
    }
    // 0x004e5e44. how many are alive; GotoCautious waits while another runs.
    static INT LiveCount;
    // 0x00213daa
    void Destroy() override;
    // 0x0021738b, which the xbox linker shares with UGOAL_GoThroughDoor's; the pc's is 0x100307d0.
    BYTE PreUpdate(FLOAT DeltaTime) override { return Goal ? GS_InProgress : GS_PlanFailure; }
    // 0x00213ecf. runs in, slowing down from far away, then settles at the node as its kind asks.
    UBOOL Replan() override;
    // 0x00213ea2
    void Deactivate() override;
    // 0x00214733. takes the node and works out how to end at it.
    void OnActivate() override;
    // 0x001ffbfb, one body for several goals there; pc (ctgame 0x1001cac0).
    AActor* GetSubject() const override { return Goal; }
