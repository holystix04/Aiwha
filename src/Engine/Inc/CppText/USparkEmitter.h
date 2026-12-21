    void Initialize(INT InMaxParticles) override;
    void CleanUp() override;
    void SpawnParticle(INT Index, FLOAT SpawnTime, INT Flags, INT SpawnFlags, const FVector& LocalLocationOffset, const FMatrix& Rotation) override;
    INT UpdateParticles(FLOAT DeltaTime) override;
    // slot 0x9c.
    virtual INT RenderParticles(struct FActorRenderData* Data, class FLevelSceneNode* SceneNode, TMemLink<class FDynamicLight*>* Lights, class FRenderInterface* RI) override;
    // 0x0014664d, shared with UBeamEmitter's; pc 0x1051afe0. the particles are made again.
    void PostEditChange() override
    {
        UParticleEmitter::PostEditChange();
        CleanUp();
        Initialize(MaxParticles);
    }
