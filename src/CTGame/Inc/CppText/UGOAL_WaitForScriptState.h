    UGOAL_WaitForScriptState() = default;
    // 0x002174e3
    UGOAL_WaitForScriptState(AActor* InOther, FName InState)
    {
        Other = InOther;
        State = InState;
    }
    // 0x00217505. 'Auto' waits for the actor's auto state.
    BYTE UpdateSelf(FLOAT DeltaTime) override;
    // 0x001ffbfb, one body for several goals there; pc (ctgame 0x1001eb00).
    AActor* GetSubject() const override { return Other; }
