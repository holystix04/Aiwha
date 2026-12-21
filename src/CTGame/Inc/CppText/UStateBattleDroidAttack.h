    // 0x00218736. a group 5 stimulus whose subject moves under 256 units a second, within 512 of the bot, gets cue 0x15.
    UBOOL ProcessStimulus(UStimulus* Stimulus) override;
    // 0x00217f9c
    UBOOL OnActivate() override;
    // 0x00218054
    void UpdateSelf(FLOAT DeltaTime) override;
    // 0x0021a5e3; the pc's is 0x100365c0. as UStateAttack's.
    UBOOL OnShutdown() override { return UStateAbstractAttack::OnShutdown(); }
