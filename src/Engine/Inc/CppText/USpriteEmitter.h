    void Initialize(INT InMaxParticles) override;
    INT UpdateParticles(FLOAT DeltaTime) override;
    // slot 0x9c.
    virtual INT RenderParticles(struct FActorRenderData* Data, class FLevelSceneNode* SceneNode, TMemLink<class FDynamicLight*>* Lights, class FRenderInterface* RI) override;
    // 0x001519b0, slot 0xa0. writes four vertices per active particle.
    virtual void FillVertices(void* Dest, class FLevelSceneNode* SceneNode);
    // 0x0014664d, shared with UBeamEmitter's; pc 0x1051bbb0. the particles are made again.
    void PostEditChange() override
    {
        UParticleEmitter::PostEditChange();
        CleanUp();
        Initialize(MaxParticles);
    }
