    // 0x0009ff45
    UHardwareShader();
    // 0x0009db4e
    void Destroy() override;
    // 0x0009dbbb (the slot's 0x0009dbea jumps to it), pc 0x104528e0. both shaders are compiled again and their
    // constant counts are unknown; UMaterial's is not called.
    void PostEditChange() override;
    // 0x0009db87. the first texture's.
    INT MaterialUSize() override { return Textures[0] ? Textures[0]->MaterialUSize() : 0; }
    // 0x0009dba1
    INT MaterialVSize() override { return Textures[0] ? Textures[0]->MaterialVSize() : 0; }
    // 0x0009ffe6
    UBOOL RequiresSorting() override { return AlphaBlending; }
    // 0x000a0056
    void Serialize(FArchive& Ar) override;
