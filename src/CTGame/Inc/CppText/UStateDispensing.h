    // 0x00222a18. a group 12 stimulus ends the forced state.
    UBOOL ProcessStimulus(UStimulus* Stimulus) override;
    // 0x00226adb, which the xbox linker shares with UStateAbstractAttack's; the pc's is 0x100225c0. red.
    FColor DebugColor() const override;
