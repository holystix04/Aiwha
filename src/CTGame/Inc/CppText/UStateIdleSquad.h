    // 0x002211d6
    void DebugOutputSelf(FOutputDevice& Ar) override;
    // 0x002209cd
    UBOOL OnShutdown() override;
    // 0x00220adb
    UBOOL ProcessStimulus(UStimulus* Stimulus) override;
    // 0x002209e9. the goal's utility while busy; else a bacta dispenser or cover found every half second is worth it.
    FLOAT EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation) override;
    // 0x00220ced
    UBOOL OnActivate() override;
    // 0x00220fd8
    void UpdateSelf(FLOAT DeltaTime) override;
    // 0x002208cb. name invented.
    ABactaDispenser* FindUsefulActor();
    // 0x00220b4b. name invented.
    UBOOL AddBactaGoal();
    // 0x00220ba8. name invented. true when the bot has a reserved node.
    UBOOL AddCoverGoal();
    // pc (ctgame 0x1003c850): what was under way before the pause is dropped.
    void OnResume() override { ClearGoals(); }
