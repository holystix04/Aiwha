    // 0x00223224
    UBOOL OnActivate() override;
    // 0x00221f2f, which the xbox linker shares with UStateMarker's; the pc's is 0x10041460.
    UBOOL OnShutdown() override;
    // 0x00221f49, shared the same way; the pc's is 0x10041480. the squad hears about finished goals.
    void GoalDeletionCallback(UGoalObject* Goal) override;
    // 0x00223255. the bot's squad goal queue, made on first use.
    void OnSetup() override;
    // 0x00223240. the front goal's utility, else PriorityNoGoals.
    FLOAT EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation) override;
