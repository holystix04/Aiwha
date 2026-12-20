    // 0x0009db22
    void PostEditChange() override;
    // 0x0009db0c
    UBOOL RequiresSorting() override { return FrameBufferBlending != 0 && (FrameBufferBlending < 7 || FrameBufferBlending == 8); }
    // 0x0009d7a2
    UBOOL IsTransparent() override { return RequiresSorting(); }
    // 0x0009da77
    UBOOL GetValidated() override { return Material ? Material->GetValidated() : 1; }
    // 0x0009db3a
    void SetValidated(UBOOL InValidated) override
    {
        if (Material)
            Material->SetValidated(InValidated);
    }
