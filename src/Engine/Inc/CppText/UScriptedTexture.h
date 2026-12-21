    // 0x000c8df9
    void Destroy() override;
    // 0x000c8e13
    void PostEditChange() override;
    // 0x000c91f7
    UBitmapMaterial* Get(DOUBLE Time, UViewport* Viewport) override;
    // 0x00076255, pc 0x104fa090. the target the script draws into.
    FBaseTexture* GetRenderInterface() override { return RenderTarget; }
