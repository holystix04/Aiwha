    // 0x00122038
    UGameEngine();

    void Init() override;
    // 0x0011efc4. saves the level's stats, ends karma, then the engine's own shutdown.
    void Destroy() override;
    // 0x001233a9. travel, server and debug commands, then the level's, the game's and the engine's.
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;
    // 0x001266cb. ticks the level and the client, and travels when the level asks to.
    void Tick(FLOAT DeltaSeconds) override;
    // 0x0011f6ab
    void Draw(UViewport* Viewport, UBOOL Blit = 1, BYTE* HitData = nullptr, INT* HitSize = nullptr) override;
    // 0x0011dfd1, slot 0x10c
    virtual void PaintProgress();
    // 0x0011eb07. the server's tick rate limit from its net driver's settings.
    FLOAT GetMaxTickRate() override;
    // 0x00121d03
    void SetProgress(const TCHAR* Str1, const TCHAR* Str2, FLOAT Seconds) override;
    // 0x00122c5b
    virtual INT Browse(const FURL& URL, const TMap<FString, FString>* TravelInfo, FString& Error);
    // 0x0011f1ac. leaves the entry level as the current one.
    virtual void UnloadCurrentMap();
    // 0x00124114
    virtual ULevel* LoadMap(const FURL& URL, UPendingLevel* Pending, const TMap<FString, FString>* TravelInfo, FString& Error, UBOOL Unknown);
    // 0x00121aa7. name invented.
    void LoadLoadingHints();
    // name invented, part of LoadMap
    void ShowLoadingMenu(const FURL& URL, UPendingLevel* Pending);
    // slot 0x114. pc name.
    virtual void NotifyLevelChange();
    // 0x0011d772, slot 0xc0
    virtual INT ChallengeResponse(INT Challenge);
    // slot 0x104. pc name; the xbox takes a string.
    virtual void SaveGame(const TCHAR* Name);
    // 0x0011e5aa. the master map holds the level's package and the server packages.
    virtual void BuildServerMasterMap(UNetDriver* NetDriver, ULevel* InLevel);
    // 0x0011d7c2. closes and drops the pending level.
    virtual void CancelPending();
    // 0x0011e2f0. redraws the loading screen.
    virtual void UpdateProgress();
    // 0x0011f55e. the travel happens on the viewport's next tick.
    void SetClientTravel(UPlayer* Viewport, const TCHAR* NextURL, UBOOL bItems, BYTE TravelType) override;
    // 0x0011e2c7. the first viewport's name for the key.
    FString GetLocalizedKeyName(BYTE Key);
    // 0x000757c0
    void eventPotentialSubtitledSoundPlayed(const FString& SoundName, FLOAT Duration, AActor* A, INT Priority)
    {
        static FName NAME_PotentialSubtitledSoundPlayed(TEXT("PotentialSubtitledSoundPlayed"), FNAME_Intrinsic);
        struct { FString SoundName; FLOAT Duration; AActor* A; INT Priority; } Parms{SoundName, Duration, A, Priority};
        ProcessEvent(FindFunctionChecked(NAME_PotentialSubtitledSoundPlayed), &Parms);
    }
    // 0x001032a3
    INT eventGetLevelProgressIdx(const FString& Level)
    {
        static FName NAME_GetLevelProgressIdx(TEXT("GetLevelProgressIdx"), FNAME_Intrinsic);
        struct { FString Level; INT ReturnValue; } Parms{Level, 0};
        ProcessEvent(FindFunctionChecked(NAME_GetLevelProgressIdx), &Parms);
        return Parms.ReturnValue;
    }
    // 0x00103309
    UBOOL eventHasReachedLevel(const FString& Level, INT Progress)
    {
        static FName NAME_HasReachedLevel(TEXT("HasReachedLevel"), FNAME_Intrinsic);
        struct { FString Level; INT Progress; UBOOL ReturnValue; } Parms{Level, Progress, 0};
        ProcessEvent(FindFunctionChecked(NAME_HasReachedLevel), &Parms);
        return Parms.ReturnValue;
    }

    // 0x0010394f
    FString eventGetNextLevel(INT Index)
    {
        static FName NAME_GetNextLevel(TEXT("GetNextLevel"), FNAME_Intrinsic);
        struct { INT Index; FString ReturnValue; } Parms{Index, FString()};
        ProcessEvent(FindFunctionChecked(NAME_GetNextLevel), &Parms);
        return Parms.ReturnValue;
    }
    // 0x001039ca
    FString eventGetLevelMissionStart(const FString& LevelName)
    {
        static FName NAME_GetLevelMissionStart(TEXT("GetLevelMissionStart"), FNAME_Intrinsic);
        struct { FString LevelName; FString ReturnValue; } Parms{LevelName, FString()};
        ProcessEvent(FindFunctionChecked(NAME_GetLevelMissionStart), &Parms);
        return Parms.ReturnValue;
    }

    // 0x0011f633. a random hint for the loading screen.
    void GetNewLoadingHint(FString& Title, FString& Text, INT& PicIndex);

    // 0x0011e4d7. pauses the level for the local player and starts the client's movie.
    void PlayMovie(const TCHAR* Name, UBOOL bLoop, UBOOL bInterruptable, UBOOL bPauseMusic, UBOOL bPauseSound, UBOOL bDisassociatePads) override;
    // 0x0011d884, slot 0x9c
    UBOOL Key(UViewport* Viewport, BYTE iKey, TCHAR Unicode) override;
    // 0x0011d93a, slot 0xa0
    UBOOL InputEvent(UViewport* Viewport, INT iKey, INT State, FLOAT Delta) override;
    // 0x0011d792, slot 0x8c
    void SetAttractTiming(FLOAT InTimeUntilExit, FLOAT InInitialAttractTime, UBOOL bInExitDuringMovie) override;
    // 0x0011de22, slot 0xf4 (pc 0x10415e00)
    UBOOL CanDisplayError() override;
    // 0x0011e19a, slot 0xa8. the first press takes the mouse and the last release frees it.
    void MouseDelta(UViewport* Viewport, DWORD Buttons, FLOAT DX, FLOAT DY) override;
    // 0x0011d8cc, slot 0xac
    void MousePosition(UViewport* Viewport, DWORD Buttons, FLOAT X, FLOAT Y) override;
    // 0x0011de3a, slot 0xcc (pc 0x10415e20)
    void DisplayError(const TCHAR* Message) override;
    // 0x0011e0f5
    void Serialize(FArchive& Ar) override;
    // 0x0011ddb8, slot 0xd4 (name invented).
    void UpdateMouseCapture(UBOOL bForce) override;
