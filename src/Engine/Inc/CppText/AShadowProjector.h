    // a shadow projects the bitmap it renders, not a texture set in the level
    UMaterial* GetProjTexture() override { return reinterpret_cast<UMaterial*>(ShadowTexture); }
