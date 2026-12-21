    // 0x0021c96e
    UBOOL OnActivate() override;
    // 0x0021c9a0
    void UpdateSelf(FLOAT DeltaTime) override;
    // 0x0021a5e3; the pc's is 0x1003fb80. as UStateAttack's.
    UBOOL OnShutdown() override { return UStateAbstractAttack::OnShutdown(); }
