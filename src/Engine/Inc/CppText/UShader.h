    // 0x0009d81c, slot 0xa4
    UMaterial* CheckFallback() override;
    // 0x0009d7f4
    void PostEditChange() override;
    // 0x0009d7aa. the diffuse material's, else the self illumination's.
    INT MaterialUSize() override;
    // 0x0009d7cf
    INT MaterialVSize() override;
    // 0x0009d6df
    UBOOL RequiresSorting() override { return (OutputBlending == 0 && Opacity) || OutputBlending == 2 || OutputBlending == 3 || OutputBlending == 5 || OutputBlending == 6; }
    // 0x0009d64f
    BYTE RequiredUVStreams() override;
    // 0x0009d706
    UBOOL RequiresNormal() override;
    // 0x0009d84d
    void PreSetMaterial(FLOAT TimeSeconds) override;
    // 0x0009fc2f
    UBOOL CheckCircularReferences(TArray<UMaterial*>& History) override;
    // 0x0009d7a2
    UBOOL IsTransparent() override { return RequiresSorting(); }
    // 0x0009d80c. CheckFallback falls back to the diffuse when there is no fallback material.
    UBOOL HasFallback() override { return FallbackMaterial || Diffuse; }
