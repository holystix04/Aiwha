    // 0x00032743
    UBOOL IsAVolume() override { return 1; }
    // 0x0010a1e9. volumes are hit by volume traces.
    UBOOL ShouldTrace(AActor* SourceActor, DWORD TraceFlags) override;
    // 0x0011213e
    UBOOL Encompasses(FVector Point);
    // 0x00136721. scatters the decoration list inside the brush.
    void PostBeginPlay() override;
    // xbox slot 0x1cc
    UBOOL IsVolumeBrush() const override { return 1; }
    // 0x00052bf0, pc 0x1043de50. a volume touches no other volumes.
    void SetVolumes() override {}
