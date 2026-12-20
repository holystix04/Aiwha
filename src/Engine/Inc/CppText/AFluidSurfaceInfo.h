    // 0x000a2409
    UPrimitive* GetPrimitive() override;
    // 0x000a3914
    UBOOL Tick(FLOAT DeltaTime, ELevelTick TickType) override;
    // 0x000a28dc. sizes the vertex buffers and the bounding box from the grid.
    void RebuildBuffers();
    // 0x000a2bdf, slot 0xbc
    void Spawned() override { RebuildBuffers(); }
    // 0x000a33af
    void UpdateOscillatorList();
    // 0x000a2be4
    void UpdateSimulation(FLOAT DeltaTime);
    // 0x000a2bbf
    void PostEditChange() override;
    // 0x000a2baf
    void PostLoad() override;
    // 0x000a2bcf
    void PostEditMove() override;
