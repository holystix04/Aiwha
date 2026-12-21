    UEngine*            Engine;
    TArray<UViewport*>  Viewports;

    // 0x0007d13c. name invented.
    UBOOL IsLostLinkMenuOpen();

    // config, from System.ini's [Engine.Client]
    UBOOL CaptureMouse;
    UBOOL ScreenFlashes;
    UBOOL NoLighting;
    UBOOL Decals;
    UBOOL NoDynamicLights;
    UBOOL NoFractalAnim;
    UBOOL Coronas;
    UBOOL DecoLayers;
    UBOOL Projectors;
    UBOOL ReportDynamicUploads;
    UBOOL Shadows;
    UBOOL FrameFXDisabled;
    UBOOL NoHUD;
    UBOOL NoDistort;
    UBOOL BlurEnabled;
    BYTE  BloomQuality;
    BYTE  BumpmappingQuality;
    INT   Bloom;
    INT   BloomFilter;
    INT   FilmGrain;
    INT   LightOpt;
    INT   LightEnvFlag;
    INT   HWCull;
    INT   ShadowsPerFrame;
    INT   ShadowLength;
    INT   X;
    INT   Y;
    INT   Z;
    INT   WindowedViewportX;
    INT   WindowedViewportY;
    INT   FullscreenViewportX;
    INT   FullscreenViewportY;
    INT   UnknownB0;
    FLOAT Gamma;
    // an ETextureDetail per texture LOD set; LODSET_None (0) has no config key. 4 bytes each, as on the xbox,
    // whose byte properties write the low byte.
    INT   TextureLODSet[8];
    FLOAT MinDesiredFrameRate;
    INT   UnknownDC;
    INT   DropLODBy;
    INT   FSAA;
    FLOAT TacticalModeIntensity;   // 0xe8, passed on by the player controller
    UEnum* TextureDetailEnum;
    UInteractionMaster* InteractionMaster; // 0xf0

    // 0x0007c2c1
    UClient();

    // 0x0007c3c1
    void StaticConstructor();
    // 0x0007d246. the viewports, so garbage collection keeps every one of them.
    void Serialize(FArchive& Ar) override;
    // pc 0x103e24d0: the textures stop asking this client for their detail
    void Destroy() override;
    // 0x0007d1cf, pc 0x103e4320. a setting changed by SET or a config reload: the gamma is clamped and applied,
    // every texture is uploaded again and the settings are saved.
    void PostEditChange() override;
    // 0x0007c29b. the detail setting for LODSet, with the middle of ETextureDetail as zero.
    INT GetTextureLODBias(BYTE LODSet);

    // the viewport manager. own virtuals from xbox slot 0x78, in the pc order.
    virtual void Init(UEngine* InEngine) = 0;
    // 0x0007c0ca
    virtual void Flush(UBOOL AllowPrecache);
    // 0x0007c10b
    virtual void UpdateGamma();
    // 0x0007c14a
    virtual void RestoreGamma();
    virtual void ShowViewportWindows(DWORD ShowFlags, INT DoShow) = 0;
    virtual void EnableViewportWindows(DWORD ShowFlags, INT DoEnable) = 0;
    virtual void Tick() = 0;
    // 0x0007d262. GAMMA, and the PROFILE commands.
    virtual UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar);
    virtual UViewport* NewViewport(const FName Name) = 0;
    virtual void MakeCurrent(UViewport* NewViewport) = 0;
    virtual UViewport* GetLastCurrent() = 0;
    virtual class BaseMovie* CreateMoviePlayer() = 0;
    virtual UBOOL StartMovie(FString Filename, UBOOL bLoop) { return 0; }
    virtual void StopMovie() {}
    virtual UBOOL IsMoviePlaying() { return 0; }
    virtual UBOOL UpdateMovie() { return 0; }
    virtual UBOOL CreateSaveContainer(FString Name, FString& Container) = 0;
    virtual UBOOL GetSaveContainer(FString Name, FString& Container) = 0;
    virtual UBOOL GetSavesAndContainers(FString Path, TArray<FString>& Saves, TArray<FString>& Containers) = 0;
    virtual UBOOL DeleteSaveAndContainer(FString Name) = 0;
    virtual UBOOL VerifySave(FString Name) { return 1; }
    virtual UBOOL VerifyFile(FString Name) { return 1; }
    virtual QWORD GetFreeDiscSpace(FString Path) { return 0; }
    virtual QWORD GetSaveGameDiscSpaceRequired() { return 0; }
    virtual QWORD GetProfileDiscSpaceRequired() { return 0; }
    virtual QWORD GetXboxLiveDiscSpaceRequired() { return 0; }
    virtual DWORD GetSaveGamePadSize() const { return 0; }
    virtual void SetRumbleFX(BYTE Pad, FLOAT A, FLOAT B, FLOAT C, FLOAT D) {}
    virtual UBOOL CheckPad(BYTE Pad) { return 1; }
    virtual void GetPadState(BYTE Pad, TArray<BYTE>& Buttons, FVector& LeftStick, FVector& RightStick) {}
    virtual void DisassociateViewportPads() {}
    virtual void DialogMenu(FString Title, FString Message, UViewport* Viewport, UBOOL bUnknown) {}
    // 0x0007c180
    virtual void ReleaseAllPadButtons();
    virtual void PendingToBeDestroyed(UPendingLevel* Pending) {}
