    UGOAL_Crouch() = default;
    // 0x002071ba
    explicit UGOAL_Crouch(UBOOL bInCrouch) { Crouch = bInCrouch; }
    // 0x00210d3d
    void OnActivate() override;
    // pc (ctgame 0x1000acc0): not latent, so the goals behind it start in the same update.
    UBOOL IsLatent() const override { return 0; }
