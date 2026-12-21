    // 0x00210d51. a marker not yet underway, or underway with bCancelIfUnderway, is executed by the bot's pawn.
    void OnActivate() override;
    // 0x001ffbfb, one body for several goals there; pc (ctgame 0x1001b8e0).
    AActor* GetSubject() const override { return Marker; }
