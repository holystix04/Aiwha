    // 0x0009d9e7
    void PostEditChange() override;
    // 0x0009da08
    INT MaterialUSize() override { return Material ? Material->MaterialUSize() : 0; }
    // 0x0009da1b
    INT MaterialVSize() override { return Material ? Material->MaterialVSize() : 0; }
    // 0x0002c88c
    UBOOL RequiresSorting() override { return Material ? Material->RequiresSorting() : 0; }
    // 0x0009fdaf
    UBOOL CheckCircularReferences(TArray<UMaterial*>& History) override;
    // 0x0002c8b2
    void PreSetMaterial(FLOAT TimeSeconds) override;
    // 0x0002c89f
    UBOOL IsTransparent() override { return Material ? Material->IsTransparent() : 0; }
    // 0x0002c873
    BYTE RequiredUVStreams() override { return Material ? Material->RequiredUVStreams() : 1; }
