    // 0x00032971
    void Destroy() override;
    // 0x000328d8, pc 0x10321ed0. projects again with the changed settings.
    void PostEditChange() override;
    // 0x00032911
    void PostEditMove() override;
    // 0x00032986, slot 0x118. a rotating projector rebuilds its frustum every tick.
    void TickSpecial(FLOAT DeltaSeconds) override
    {
        if (Physics == 5)
            CalcMatrix();
    }
    // 0x0012e783
    void RenderEditorSelected(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data) override;
    // 0x000779f8
    UPrimitive* GetPrimitive() override;
    // 0x000764ad
    UBOOL ShouldTrace(AActor* SourceActor, DWORD TraceFlags) override;
    // 0x0007b7be. projects onto the actors and terrain in range; dedicated servers skip it.
    virtual void Attach();
    // 0x00079fa8. CT's name. lets go of the render info, which keeps projecting until it expires; Force also clears
    // Unknown8.
    virtual void Detach(UBOOL Force);
    // 0x0007a023. CT's name. lets go of the render info without touching its times.
    virtual void Abandon();
    // 0x0007645f. CT's name. takes the first empty ExclusionList slot; fails when all four are used.
    UBOOL ExcludeActor(AActor* Actor);
    // 0x0007bc4e. name invented. a dynamic attach projector only refreshes; any other reattaches.
    void UpdateAttachment();
    // 0x0007648a. CT's name.
    UBOOL IsActorExcluded(AActor* Actor);
    // 0x00077a92, slot 0x1ec. builds the frustum, its box and the world to texture matrix from the rotation.
    virtual void CalcMatrix();
    // 0x00077a1b, slot 0x1f0. fills a slot of a particle material with this projection.
    virtual void FillParticleProjector(UParticleMaterial* Material, INT Index);
    // 0x00076458
    virtual UMaterial* GetProjTexture() { return ProjTexture; }
