    // 0x000f398f. CT's name. puts the scout at Start and drops it until it stands on walkable floor; false when
    // it cannot be placed there or no floor turns up in 10 steps.
    UBOOL findStart(const FVector& Start);
    // 0x0019d573
    void InitForPathing();
    // 0x00070cb0, pc 0x10480bf0. the scout that builds paths is never hurt by a volume.
    UBOOL HurtByVolume(AActor* P) override { return 0; }
