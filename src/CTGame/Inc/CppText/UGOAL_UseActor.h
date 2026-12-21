    // 0x00217438
    bool ModifySquadActionInfo(INT& IconX, INT& IconY, FString& Info) override;
    // 0x002173b1. goes to the actor's anchor.
    void OnActivate() override;
    // 0x0021738b, which the xbox linker shares with UGOAL_GoThroughDoor's; the pc's is 0x10034b90.
    BYTE PreUpdate(FLOAT DeltaTime) override { return Other ? GS_InProgress : GS_PlanFailure; }
    // 0x0021739a
    BYTE UpdateSelf(FLOAT DeltaTime) override;
    // 0x001ffbfb, one body for several goals there; pc (ctgame 0x1001e680).
    AActor* GetSubject() const override { return Other; }
