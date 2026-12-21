    // 0x000691dd, slot 0xa8. a layer shader decides.
    UBOOL HasFallback() override;
    // 0x0005f111, pc 0x10531fe0. a terrain material is never swapped for its fallback.
    UMaterial* CheckFallback() override { return this; }
