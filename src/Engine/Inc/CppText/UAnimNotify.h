    // 0x0003ed42 (empty)
    virtual void Notify(UMeshInstance* Instance, AActor* Owner) {}
    // 0x00042240, pc 0x104fe240. UObject's is not called.
    void PostEditChange() override { Revision++; }
