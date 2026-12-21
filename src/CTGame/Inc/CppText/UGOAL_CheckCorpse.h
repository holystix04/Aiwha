    UGOAL_CheckCorpse() = default;
    // 0x00221229. the corpse's flag is saved and set, so only one bot checks it.
    explicit UGOAL_CheckCorpse(APawn* InCorpse)
    {
        Corpse = InCorpse;
        OriginalSaveMyCorpse = InCorpse->bSaveMyCorpse;
        InCorpse->bSaveMyCorpse = 1;
    }
    // 0x00210af4. the corpse gets its own save flag back.
    void Destroy() override;
    // 0x00210b65
    void Deactivate() override;
    // 0x00210b8d. walks up to the corpse, shoots or kicks it, and says so.
    void OnActivate() override;
    // 0x00210d22. a corpse that was only incapacitated bleeds out.
    BYTE UpdateSelf(FLOAT DeltaTime) override;
    // 0x001ffbfb, one body for several goals there; pc (ctgame 0x1002b400).
    AActor* GetSubject() const override { return Corpse; }
