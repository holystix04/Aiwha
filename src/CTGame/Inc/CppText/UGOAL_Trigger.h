    UGOAL_Trigger() = default;
    // 0x00213e37
    explicit UGOAL_Trigger(AActor* InOther) { Other = InOther; }
    // 0x00217254
    void OnActivate() override;
    // 0x001ffbfb, one body for several goals there; pc (ctgame 0x1001e1d0).
    AActor* GetSubject() const override { return Other; }
