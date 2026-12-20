    // the transform this modifier applies to its material's coordinates
    virtual FMatrix* GetMatrix(FLOAT TimeSeconds) { return nullptr; }
    // 0x0009da2e
    BYTE RequiredUVStreams() override;
    // 0x0009da77
    UBOOL GetValidated() override { return Material ? Material->GetValidated() : 1; }
    // 0x0009db3a
    void SetValidated(UBOOL InValidated) override
    {
        if (Material)
            Material->SetValidated(InValidated);
    }
