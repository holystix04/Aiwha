    void addReachSpecs(APawn* Scout, UBOOL bOnlyChanged) override;
    // 0x000f6b30, pc 0x1046dc60 (shared with ADoor's on the xbox). its own name, or its warp zone's.
    UBOOL IsIdentifiedAs(FName InName) override
    {
        return InName == GetFName() || (markedWarpZone && InName == markedWarpZone->GetFName());
    }
