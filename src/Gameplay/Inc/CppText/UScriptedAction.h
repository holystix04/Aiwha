    // 0x00223f0c, the pc's 0x10002bd0. the class name without ACTION_, marked when disabled, and on the pc its property values.
    FString GetDescription() const override;
    // the pc's 0x100014a0 and 0x10001530: the script events of the same names.
    UBOOL InitActionFor(class AScriptedController* C);
    class AActor* GetActionActor();
