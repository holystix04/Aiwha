    // 0x000f431d, slot 0x1a4
    void ClearPathReferences() override;
    // 0x000f42f4, slot 0x1a0. an auto door also drops its marker.
    void ClearMarker() override;
    // 0x0011ae89, slot 0xbc
    void Spawned() override;
    // 0x00032743
    UBOOL IsAMover() override { return 1; }
    void PreNetReceive() override;
    void PostNetReceive() override;
    // 0x0011b54e
    UBOOL ShouldTrace(AActor* SourceActor, DWORD TraceFlags) override;
    // 0x00107ce6
    INT* GetOptimizedRepList(BYTE* Recent, void* Retire, INT* Ptr, UPackageMap* Map, UActorChannel* Channel) override;
    // 0x000df0cc. CT's name.
    void physMovingBrush(FLOAT DeltaTime);
    // 0x001169a6, pc (engine 0x104926e0)
    void performPhysics(FLOAT DeltaSeconds) override;
    // 0x000f475d
    INT AddMyMarker(AActor* Scout) override;
    // 0x0011b0f7
    void PostEditChange() override;
    // 0x0011af50, slot 0xac
    void PostEditMove() override;
    // 0x0011b225, slot 0xb4. CT's name.
    void PreRaytrace() override;
    // 0x0011b424, slot 0xb8. CT's name.
    void PostRaytrace() override;
    // 0x0011b26e, slot 0x1e0. CT's name.
    virtual void SetWorldRaytraceKey();
    // 0x0011b34e, slot 0x1e4. CT's name.
    virtual void SetBrushRaytraceKey();
    // 0x0011aeac
    void PostLoad() override;
