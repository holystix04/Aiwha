    void Serialize(FArchive& Ar) override;
    // 0x00071db0
    const TCHAR* GetFilename() override { return *Filename; }
    // 0x000762c0
    FLOAT GetFadeInTime() override { return DoOverrideFades ? OverrideFadeInTime : FadeInTime; }
    // 0x000762e6
    FLOAT GetFadeOutTime() override { return DoOverrideFades ? OverrideFadeOutTime : FadeOutTime; }
    // 0x0007633a
    void SetFadeOverrides(FLOAT InTime, BYTE InType, FLOAT OutTime, BYTE OutType) override
    {
        OverrideFadeInType = InType;
        OverrideFadeInTime = InTime;
        DoOverrideFades = 1;
        OverrideFadeOutTime = OutTime;
        OverrideFadeOutType = OutType;
    }
    // 0x00076377
    void DoneFadeOverrides() override { DoOverrideFades = 0; }
    // 0x0007630c
    BYTE GetFadeInType() override { return DoOverrideFades ? OverrideFadeInType : FadeInType; }
    // 0x00076323
    BYTE GetFadeOutType() override { return DoOverrideFades ? OverrideFadeOutType : FadeOutType; }
    // 0x0007068f, pc 0x103d0a10. a streamed sound has no data to load.
    void Load() override { Streaming = 1; }
