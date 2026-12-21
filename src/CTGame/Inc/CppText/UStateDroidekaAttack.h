    // 0x00218d54
    UBOOL OnActivate() override;
    // 0x00218d94
    void UpdateSelf(FLOAT DeltaTime) override;
    // 0x0021a5e3; the pc's is 0x100376a0. as UStateAttack's.
    UBOOL OnShutdown() override { return UStateAbstractAttack::OnShutdown(); }
