    // 0x00213681. to the link's start, then along it.
    UBOOL Replan() override;
    // 0x00213672
    void OnActivate() override;
    // 0x0021738b
    BYTE PreUpdate(FLOAT DeltaTime) override { return Link ? GS_InProgress : GS_PlanFailure; }
    // 0x001ffd23, one body for several goals there; pc (ctgame 0x1001c4a0).
    AActor* GetSubject() const override { return Door; }
