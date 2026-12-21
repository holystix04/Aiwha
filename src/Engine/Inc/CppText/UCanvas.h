    // UObject interface
    void Destroy() override;
    void Serialize(FArchive& Ar) override;

    void Flush();
    // 0x000dae65 and 0x000dafde. names invented: the xbox registers both at index -1 and no script calls them.
    void execDrawScreenActor(FFrame& Stack, RESULT_DECL);
    void execSetScreenLight(FFrame& Stack, RESULT_DECL);
    // 0x000daf30. sets one of the four lights DrawScreenActor uses; the rest are ignored.
    static void SetScreenLight(INT Index, const FVector& Position, FColor Color, FLOAT Radius);
    // 0x000dab2b. draws the actor over the canvas in its own scene.
    void DrawScreenActor(AActor* Actor, UBOOL Wireframe, UBOOL ClearZ, FLOAT DisplayFOV);

    // 0x000cba1d
    void eventReset() { ProcessEvent(FindFunctionChecked(FName(TEXT("Reset"), FNAME_Add)), nullptr); }

    // xbox vtable 0x003b8628, own virtuals from slot 0x78 in the same order as the pc
    virtual void Init(UViewport* InViewport);
    virtual void Update();
    virtual void DrawTile(UMaterial* Material, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U, FLOAT V, FLOAT UL, FLOAT VL, FLOAT Z,
        const FPlane& Color, const FPlane& Fog);
    virtual void DrawRotatedTile(FLOAT Yaw, FLOAT Pitch, FLOAT Roll, UMaterial* Material, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U,
        FLOAT V, FLOAT UL, FLOAT VL, FLOAT Z, const FPlane& Color, const FPlane& Fog);
    virtual void DrawRotatedTile(FLOAT Angle, UMaterial* Material, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT U, FLOAT V, FLOAT UL,
        FLOAT VL, FLOAT Z, const FPlane& Color, const FPlane& Fog);
    virtual void DrawCubemap(UMaterial* Material, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL);
    virtual void DrawIcon(UMaterial* Material, FLOAT ScreenX, FLOAT ScreenY, FLOAT XSize, FLOAT YSize, FLOAT Z, const FPlane& Color,
        const FPlane& Fog);
    virtual void DrawPattern(UMaterial* Material, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL, FLOAT Scale, FLOAT OrgX, FLOAT OrgY, FLOAT Z,
        const FPlane& Color, const FPlane& Fog);
    virtual void WrappedStrLenf(UFont* Font, FLOAT ScaleX, FLOAT ScaleY, INT& XL, INT& YL, const TCHAR* Fmt, ...);
    virtual void WrappedStrLenf(UFont* Font, INT& XL, INT& YL, const TCHAR* Fmt, ...);
    virtual void WrappedPrintf(UFont* Font, FLOAT ScaleX, FLOAT ScaleY, INT Center, const TCHAR* Fmt, ...);
    virtual void WrappedPrintf(UFont* Font, INT Center, const TCHAR* Fmt, ...);
    virtual void WrappedIconPrintf(UFont* Font, FLOAT ScaleX, FLOAT ScaleY, INT Center, const TArray<UTexture*>& Icons, TCHAR IconChar,
        const TCHAR* Fmt, ...);
    virtual void WrapStringToArray(const TCHAR* Text, TArray<FString>* OutArray, FLOAT Width, UFont* InFont = NULL, TCHAR EOL = '\n');
    virtual void ClippedStrLen(UFont* Font, FLOAT ScaleX, FLOAT ScaleY, INT& XL, INT& YL, const TCHAR* Text);
    virtual void ClippedPrint(UFont* Font, FLOAT ScaleX, FLOAT ScaleY, UBOOL Center, const TCHAR* Text);
    virtual void DrawTileStretched(UMaterial* Material, FLOAT Left, FLOAT Top, FLOAT AWidth, FLOAT AHeight);
    virtual void DrawTileScaled(UMaterial* Material, FLOAT Left, FLOAT Top, FLOAT NewXScale, FLOAT NewYScale);
    virtual void DrawTileBound(UMaterial* Material, FLOAT Left, FLOAT Top, FLOAT Width, FLOAT Height);
    virtual void DrawTileJustified(UMaterial* Material, FLOAT Left, FLOAT Top, FLOAT Width, FLOAT Height, BYTE Justification);
    virtual void DrawTileScaleBound(UMaterial* Material, FLOAT Left, FLOAT Top, FLOAT Width, FLOAT Height);
    virtual void DrawTextJustified(BYTE Justification, FLOAT X1, FLOAT Y1, FLOAT X2, FLOAT Y2, const TCHAR* Fmt, ...);
    virtual void SetClip(INT X, INT Y, INT XL, INT YL);

    // port: runs Draw with the canvas laid out over the whole view, as the pc's Update (engine 0x103e5500) leaves it at
    // every size. the menus take this: their layout is in shares of the canvas, so on a wide screen it stretches as the
    // pc's does. the rest of the 2D keeps the 4:3 layout width that Update gives it.
    void PortWholeView(const std::function<void()>& Draw);

private:
    // Center is a justification: 0 left, 1 centred, 2 right
    void WrappedPrint(UBOOL Draw, INT& XL, INT& YL, UFont* Font, FLOAT ScaleX, FLOAT ScaleY, INT Center, const TCHAR* Text);
    void WrappedIconPrint(UBOOL Draw, INT& XL, INT& YL, UFont* Font, FLOAT ScaleX, FLOAT ScaleY, INT Center,
        const TArray<UTexture*>& Icons, TCHAR IconChar, const TCHAR* Text);
public:
