    // 0x0007d6ec
    void CheckForErrors() override;
    UBOOL Tick(FLOAT DeltaTime, ELevelTick TickType) override;
    // 0x00070cad
    McdModel* getKModel() const override { return nullptr; }
    // 0x00086d0f
    void physKarma(FLOAT DeltaTime) override;
    // 0x0005ec28, an empty function the xbox shares
    void preKarmaStep(FLOAT DeltaTime) override {}
    // 0x00052bf0, shared with KUpdateConstraintParams
    void postKarmaStep() override {}
    // 0x0007f3d9
    void PostEditMove() override;
    // 0x0007d6e4, pc 0x10574da0. the joint takes its changed settings; the pc's editor also moves it first.
    // AActor's is not called.
    void PostEditChange() override { KUpdateConstraintParams(); }
    // 0x0007d6dd
    virtual MdtConstraint* getKConstraint() const { return KConstraintData; }
    // 0x0007f218
    void eventKForceExceed(FLOAT ForceMag)
    {
        static FName NAME_KForceExceed(TEXT("KForceExceed"), FNAME_Intrinsic);
        struct { FLOAT ForceMag; } Parms{ForceMag};
        ProcessEvent(FindFunctionChecked(NAME_KForceExceed), &Parms);
    }
    // 0x00052bf0. CT's name. pushes the joint's settings to its MdtConstraint.
    virtual void KUpdateConstraintParams() {}
    // 0x0012e5e9. CT's name.
    void RenderEditorSelected(class FLevelSceneNode* SceneNode, class FRenderInterface* RI, struct FActorRenderData* Data) override;
