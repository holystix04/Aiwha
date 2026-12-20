    // 0x0003221e. two can share a combat point.
    UBOOL IsNodeFree() override { return referenceCount < 2; }
