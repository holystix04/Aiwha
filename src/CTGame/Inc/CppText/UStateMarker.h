    // 0x00221e66
    void Destroy() override;
    // 0x00221e82
    void FixupSubObjectPointers() override;
    // 0x00221f49. the squad hears about finished marker goals.
    void GoalDeletionCallback(UGoalObject* Goal) override;
    // 0x00221ecf
    void OnResume() override;
    // 0x00221e95. no gestures, combat on.
    UBOOL OnActivate() override;
    // 0x00221f2f
    UBOOL OnShutdown() override;
    // 0x00221f7b. the state has its own goal queue.
    void OnSetup() override;
    // 0x00221f64. full priority while it has goals.
    FLOAT EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation) override;
    // 0x00221efd. a failed marker is failed through the pawn.
    void UpdateSelf(FLOAT DeltaTime) override;
    // 0x00221fb5, which the Xbox linker shares with UStateTurretAttack's; the PC's is 0x1003e1a0. the marker's icon and text.
    bool ModifySquadActionInfo(INT& IconX, INT& IconY, FString& Info) override;
