    // 0x0002cebd, shared with UHardwareShaderWrapper::MaterialUSize. the xbox uses it for the v size too.
    INT MaterialUSize() override;
    INT MaterialVSize() override;
    // 0x0002ceb7, slot 0xac. the shader this mode draws the frame with, given the last frame and its blur.
    virtual UHardwareShader* GetVisionShader(UViewport* Viewport, UBitmapMaterial* Scene, UBitmapMaterial* Blur, INT Width, INT Height, FLOAT Fade) { return VisionShader; }
    // 0x0003edcf, slot 0xb0. the shader pass this mode draws over an actor, if any.
    virtual UHardwareShader* GetActorShader(UViewport* Viewport, AActor* Actor, FLOAT Fade) { return nullptr; }
    // 0x0002cede, pc 0x10310280. as its vision shader.
    UBOOL RequiresSorting() override { return VisionShader ? VisionShader->RequiresSorting() : 0; }
