    UCanvas* Canvas;            // 0x60
    UInput* Input;              // 0x64
    URenderDevice* RenDev;      // 0x68
    INT SizeX;                  // 0x80
    INT SizeY;                  // 0x84
    INT ColorBytes;             // 0x98
    FLOAT UnknownD0 = 0.f;      // 0xd0, set by the xbox split screen layout
    FLOAT UnknownD4 = 0.f;      // 0xd4
    INT UnknownD8 = 0;          // 0xd8, nonzero views are left out of the split
    BYTE UnknownDC = 0;         // 0xdc, which part of the screen a split view covers
    BYTE UnknownDD = 0;         // 0xdd, 1 for the first view drawn, bit 4 for the last
    FViewportRenderTarget RenderTarget{this}; // 0xe0
    // editor show options
    UBOOL bShowBlockingVolumes; // 0x140
    UBOOL bShowPhysicsVolumes;  // 0x144
    FRenderInterface* RI;       // 0x180, only valid while the viewport is locked
    TArray<INT> HitSizes;       // 0x1a4, the size of each pushed hit proxy
    UBOOL bDragging = 0;        // pc 0xa8, a mouse button held in the window; the xbox has no mouse

    // 0x000afb19. appends itself to the client's viewports and makes the canvas and input.
    UViewport();

    // 0x000afa58
    void PushHit(const void* Data, INT Count);
    // 0x000afa32
    void PopHit(UBOOL bForce);

    // the controller's view settings, kept while the level is swapped out (RememberActors)
    FLOAT SavedOrthoZoom;
    FLOAT SavedFovAngle;
    INT   SavedShowFlags;
    INT   SavedRendMap;
    INT   SavedMisc1;
    INT   SavedMisc2;

    // names invented
    DOUBLE LastUpdateTime;      // 0x74
    INT Unknown7C;              // 0x7c
    INT Unknown88;              // 0x88
    INT Unknown8C;              // 0x8c
    FLOAT ScaleX = 1.f;         // 0x90, view space x per world unit
    FLOAT ScaleY = 1.f;         // 0x94
    INT FrameCount;             // 0x9c
    INT Unknown118;             // 0x118, REND DESC
    INT Unknown11C;             // 0x11c, draws brush vertices as icons
    INT Unknown124;             // 0x124, draws emitter bounds
    INT Unknown128;             // 0x128, draws skeletal karma shapes
    INT Unknown12C;             // 0x12c, draws skeletons
    INT Unknown130;             // 0x130, hides skinned meshes
    INT Unknown134;             // 0x134, draws vertex normals
    INT Unknown138;             // 0x138, REND ANIM
    INT Unknown13C;             // 0x13c, prints the lights on a skinned mesh
    INT Unknown14C;             // 0x14c, cleared by REND DEFAULT
    INT Unknown150;             // 0x150, set by REND DEFAULT
    INT CinematicsMode;         // 0x158
    FLOAT CinematicsRatio;      // 0x15c
    UBOOL bRefRast;             // 0xcc
    DOUBLE LockTime;            // 0x170
    PTRINT Unknown184;             // 0x184
    BYTE Unknown188;            // 0x188
    INT Unknown18C;             // 0x18c, leaves the camera's zone at 0
    UBOOL bHitTesting;          // 0x190

    // 0x000afdf7. the debug console commands.
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;
    // 0x000af510. the objects the viewport owns, so garbage collection keeps them.
    void Serialize(FArchive& Ar) override;
    // 0x000af873. text written to the viewport goes to the player's interactions, then the log.
    void Serialize(const TCHAR* Text, EName Event) override;
    // 0x000af779. runs each line of a text buffer as a command.
    void ExecMacro(const TCHAR* Filename, FOutputDevice& Ar);

    // 0x000af5bf, slot 0x80
    virtual UBOOL Lock(BYTE* HitData = nullptr, INT* HitSize = nullptr);
    // 0x000af1a8, slot 0x84
    virtual void Unlock();
    // 0x000af1bc, slot 0x88
    virtual void Present();
    // 0x000af1da. ticks the input timers, then the UInput.
    virtual void ReadInput(FLOAT DeltaSeconds);
    // slot 0x7c. whether the viewport's pad is plugged in.
    virtual bool CheckPad() = 0;
    // pc 0x103de950, slot 0x8c. a mouse button held or let go in the window; the engine hears of the
    // first press and the last release, which capture and free the mouse. returns the old state.
    virtual UBOOL SetDrag(UBOOL NewDrag);
    // slot 0x90
    virtual UBOOL IsFullscreen() = 0;
    // slot 0x94. pc name.
    virtual void ResizeViewport(DWORD BlitFlags, INT NewX, INT NewY, INT NewFullscreen) {}
    // slot 0xa0, pure on the base viewport
    virtual void OpenWindow(DWORD ParentWindow, UBOOL Temporary, INT NewX, INT NewY, INT OpenX, INT OpenY) = 0;
    // slot 0xa8, pure on the base viewport
    virtual void UpdateInput(UBOOL Reset, FLOAT DeltaSeconds) = 0;
    // slot 0xb4. pc name; the xbox viewport has no mouse.
    virtual void SetMouseCapture(UBOOL Capture, UBOOL Clip, UBOOL FocusOnly) {}
    // slots 0xd8 and 0xdc. names invented. named markers around render passes; empty in the base.
    virtual void BeginRenderEvent(const TCHAR* Name, BYTE R, BYTE G, BYTE B, BYTE A) {}
    virtual void EndRenderEvent() {}
    // slot 0xac. the window handle; none on the xbox.
    virtual void* GetWindow() { return NULL; }
    // slots 0xcc and 0xd0
    virtual void IgnoreInput(bool Ignore) = 0;
    virtual bool IgnoringInput() = 0;
    // slot 0xc0, pure on the base viewport; the platform viewport supplies it
    virtual const TCHAR* GetLocalizedKeyName(BYTE Key) = 0;

    INT NoHUDArms;              // 0x154
    INT Unknown120;             // 0x120, set when the working target exists
    INT Unknown158;             // 0x158, cleared on level change
    // a client travel waiting for the next tick
    BYTE TravelType;            // 0x160
    FString TravelURL;          // 0x164
    UBOOL bTravelItems;         // 0x16c

    // 0x00070c24. SHOW_PlayerCtrl or SHOW_RealTime.
    UBOOL IsRealtime() { return Actor && (Actor->ShowFlags & 0x4800); }
