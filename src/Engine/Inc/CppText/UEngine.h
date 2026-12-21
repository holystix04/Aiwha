    // 0x000a3c98
    void Serialize(FArchive& Ar) override;

    virtual void Init();
    // 0x000a417e
    void Destroy() override;
    // 0x000a424a. the subsystems' commands, then STAT, FLUSH, CRACKURL and TVSAFEZONE.
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;
    // 0x000a3afc. empties the cache and the client's caches.
    virtual void Flush(UBOOL AllowPrecache);
    // slots 0x94 and 0x98. pass on to the client.
    virtual void UpdateGamma();
    virtual void RestoreGamma();
    // 0x000a3b48. a typed character, for the interaction master.
    virtual UBOOL Key(UViewport* Viewport, BYTE iKey, TCHAR Unicode);
    // 0x000a3b68. the interaction master first, then the viewport's input bindings.
    virtual UBOOL InputEvent(UViewport* Viewport, INT iKey, INT State, FLOAT Delta);
    // 0x0005ec28. does nothing.
    virtual void Tick(FLOAT DeltaSeconds) {}
    // slot 0xa4
    virtual void Draw(UViewport* Viewport, UBOOL Blit = 1, BYTE* HitData = nullptr, INT* HitSize = nullptr) {}
    // slot 0x8c (name invented). the attract mode timers.
    virtual void SetAttractTiming(FLOAT InTimeUntilExit, FLOAT InInitialAttractTime, UBOOL bInExitDuringMovie) {}
    // slot 0xf4. pc name: whether DisplayError has a viewport to draw on.
    virtual UBOOL CanDisplayError() { return 0; }
    // slot 0xa8. pc name.
    virtual void MouseDelta(UViewport* Viewport, DWORD Buttons, FLOAT DX, FLOAT DY) {}
    // 0x00011074, slot 0xac. does nothing here.
    virtual void MousePosition(UViewport* Viewport, DWORD Buttons, FLOAT X, FLOAT Y) {}
    // 0x00074cc8. no limit.
    virtual FLOAT GetMaxTickRate() { return 0.f; }
    virtual void SetProgress(const TCHAR* Str1, const TCHAR* Str2, FLOAT Seconds) {}
    // 0x000afd8c (empty), slot 0xbc. the game engine stores it on the viewport.
    virtual void SetClientTravel(UPlayer* Viewport, const TCHAR* NextURL, UBOOL bItems, BYTE TravelType) {}
    // slot 0xcc. pc name. the game engine draws it straight to the screen.
    virtual void DisplayError(const TCHAR* Message) {}
    // 0x000afd8c, slot 0xd0. the game engine plays it on the client.
    virtual void PlayMovie(const TCHAR* Name, UBOOL bLoop, UBOOL bInterruptable, UBOOL bPauseMusic, UBOOL bPauseSound, UBOOL bDisassociatePads) {}
    // slot 0xd4 (name invented). the game engine captures or frees the mouse on the first viewport.
    virtual void UpdateMouseCapture(UBOOL bForce) {}
    // 0x000a3d28, slot 0xd8. the audio device, unless sound is off or there is no client.
    virtual void InitAudio();
