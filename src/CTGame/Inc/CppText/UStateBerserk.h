    // 0x00218b02. turns off the other attack states and draws the knives.
    UBOOL OnActivate() override;
    // 0x0021a5e3. the same code as UStateAttack's OnShutdown.
    UBOOL OnShutdown() override;
    // 0x00218834
    FLOAT EstimateUtility(ACTBot* InBot, const ULocalSituation* Situation) override;
    // 0x0021896a
    void UpdateSelf(FLOAT DeltaTime) override;
    // pc (ctgame 0x10037000): takes no stimulus.
    UBOOL ProcessStimulus(UStimulus* Stimulus) override { return 0; }
