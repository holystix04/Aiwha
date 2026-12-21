    // the client whose detail settings pick each texture's first loaded mip
    static UClient* __Client;

    // 0x0005f4ba
    UTexture();
    // 0x0005c486
    void Destroy() override;
    // 0x0005c4a8
    void PostEditChange() override;
    // 0x0005ca8b. loads every mip the detail level uses.
    void LoadMips();
    // 0x0005f580
    FBaseTexture* GetRenderInterface() override;
    void Serialize(FArchive& Ar) override;
    INT DefaultLOD();
    // 0x0005f5aa
    UBOOL RequiresSorting() override { return bAlphaTexture; }
    // 0x0005f5b6
    UBOOL IsTransparent() override { return bMasked || bAlphaTexture; }
    // 0x0005c468. steps to the next frame of the animation.
    virtual void ConstantTimeTick();
    // 0x0005c43f. runs the prime frames not yet run.
    virtual void Prime();
    // 0x0005c991
    virtual void Tick(FLOAT DeltaSeconds);
    // 0x0005c8e1
    void Update(DOUBLE Time);
    // 0x0005f587. the frame to draw at this time.
    UTexture* Get(DOUBLE Time, UViewport* Viewport) override;
    // 0x0005cad3
    virtual void Clear(DWORD Color);
    // slot 0xb8
    virtual void ClearMips(DWORD Flags);
    // 0x0005ed3a
    BYTE ConvertDXT(INT MipIndex, UBOOL bNoReduce, UBOOL bKeepCompressed, DWORD** Out);
    // 0x0005fa2e. makes one blank mip.
    virtual void Init(INT InUSize, INT InVSize);
    // 0x0005cb07. combines Source into this rgba texture by Op.
    virtual void ArithOp(UTexture* Source, INT Op);
    // 0x0005ec4f
    void PostLoad() override;
