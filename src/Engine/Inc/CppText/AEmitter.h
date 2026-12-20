    // 0x00141158, slot 0x128
    void RenderEditorInfo(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data) override;
    // 0x000fcfbc
    UBOOL Tick(FLOAT DeltaTime, ELevelTick TickType) override;
    // 0x000fcdb7, slot 0x1e0
    virtual void Initialize();
    // 0x000fce7c, slot 0x1e4. points the particle material at the projectors touching the emitter, at most four.
    virtual INT UpdateParticleProjectors();
    // 0x000fcbd1, slot 0x1e8. its emitters stop spawning and die out, then it destroys itself.
    virtual void Kill();
    // 0x000fcb78, slot 0xec. CT's name.
    void PostScriptDestroyed() override;
    // 0x000fcb70, slot 0xbc
    void Spawned() override { DeleteParticleEmitters = 1; }
