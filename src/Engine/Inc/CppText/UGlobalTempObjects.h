    // 0x000a413d
    void Destroy() override;
    // 0x000a41f5. a garbage collection clears the registered pointers.
    void Serialize(FArchive& Ar) override;
    // 0x000a414d
    void ClearGlobalObjects();
    // 0x000a3f0b
    UGlobalTempObjects() { AddToRoot(); }

    // the static object pointers AddGlobalObject registers
    TArray<UObject**> GlobalObjects;

    // 0x00034bd9
    void AddGlobalObject(UObject** Object) { GlobalObjects.AddItem(Object); }
