    // members are added as their code is decompiled; the xbox offsets are noted
    UViewport* Viewport;                            // 0x2c
    DOUBLE StartTime;                               // 0x34
    TArray<class FAbstractSource*> QueuedSources;   // 0x3c
    TArray<struct FListener*> Listeners;            // 0x44, one per viewport
    AActor* LastViewTarget;                         // 0x4c
    UI3DL2Listener* CurrentEffect;                  // 0x50
    FVector ListenerLocation;                       // 0x54
    DWORD DebugFlags;                               // 0x60, toggled by the SHOW commands
    // pc: the ALAudio config ImpactNumChannelThreshold. at or under this many free voices Update drops queued impact
    // sounds. no shipped ini sets it.
    INT ImpactNumChannelThreshold;                  // 0x64
    FLOAT MusicVolume;                              // 0x68
    FLOAT SoundVolume;                              // 0x6c
    FLOAT VoiceVolume;                              // 0x70
    // ducking: other sounds dip while a ducking voice plays
    FLOAT DuckAttackTime;                           // 0x80
    FLOAT DuckReleaseTime;                          // 0x84
    FLOAT DuckLevels[3];                            // 0x88, the dipped level of each duck
    struct FDuck { FLOAT Current, Start, Target; } Ducks[3]; // 0x9c: sfx, voice, other
    BYTE bDucking;                                  // 0xc0
    FLOAT DuckDirection;                            // 0xc4, 1 dipping, -1 recovering, 0 still
    FLOAT DuckTimeLeft;                             // 0xc8
    FLOAT MaxRadius[3];                             // 0xd8: sources of type 0, 3 and 5
    UBOOL bDisablePlaySound;                        // 0xec
    UBOOL bWasRealtime;                             // 0xf4
    UBOOL bWasPaused;                               // 0xf8
    UBOOL bVoiceCuesDisabled;                       // 0x100, by hand or by a playing sound
    UBOOL bVoiceCuesDisabledManually;               // 0x104
    UAudioEnvironment* PawnEnvironment;             // 0x118, from the viewer's pawn
    UAudioEnvironment* Environment;                 // 0x11c
    INT PreAmbientSourceId;                              // 0x120, the environment's pre-ambient, never ducked
    FLOAT NextRandomOneShotTime;                    // 0x124
    TArray<AActor*> AmbientActors;                  // 0x128, the level's static actors with ambient sounds
    UBOOL bStarted;                                 // 0x130
    // seconds the parts of Update took, timed when DebugFlags has 0x100
    DOUBLE UpdateTime;                              // 0x138
    DOUBLE SourceBaseUpdateTime;                    // 0x140
    DOUBLE SourceUpdateTime;                        // 0x148
    DOUBLE AmbientTime;                             // 0x150
    DOUBLE PlayTime;                                // 0x158
    struct FAudioStats
    {
        FStatRecord Audio, PlaySound, Occlusion, Update, Streaming, Regular, StoppedSounds;
        // 0x00070bae
        FAudioStats();
    } Stats;                                        // 0x160

    // 0x00075833
    UAudioSubsystem();

    // ducking voices playing
    // 0x0046194c
    static INT NumDuckingVoicesPlaying;
    // the last id given to a sound that plays in no slot of its own
    // 0x00461d14
    static INT LastFreeSlot;

    // port only: a sound's length in seconds
    virtual FLOAT GetSoundDuration(USound* Sound) { return 0.f; }
    // slot 0xb0. loads a sound into the platform's audio.
    virtual void RegisterSound(USound* Sound) = 0;
    // 0x0007221a. CT's name. queues a source for the sound and returns its id, or 0 when it is not played.
    INT PlayUSound(AActor* Actor, USound* Sound, const FVector& Location, DWORD Flags, FLOAT FadeTime, INT InViewportIndex, FLOAT Priority);
    // slot 0xb4. a sound being destroyed.
    virtual void UnregisterSound(USound* Sound) = 0;
    // slot 0xb8. name invented. how many voices there are.
    virtual INT GetSourceCount() = 0;
    // slot 0xbc. name invented.
    virtual class FAbstractSource* GetSourceByIndex(INT Index) = 0;
    // slot 0xc0. CT's name. the source waiting for a voice.
    virtual class FAbstractSource* GetTransientSource() { return NULL; }
    // 0x000716eb, slot 0xc8. CT's name. none for both pauses everything.
    virtual void PauseSound(AActor* Actor, USound* Sound, UBOOL bPause);
    // 0x00070752, slot 0xcc. CT's name. frees the least important voice for the transient source.
    virtual UBOOL FindSource();
    // slot 0xd0. CT's name.
    virtual void SetTransientSource(class FAbstractSource* Source) {}
    // 0x00070b0f, slot 0xd4. CT's name. the fade time is not used.
    virtual void StopAllMusic(FLOAT FadeTime);
    // 0x0007178b. CT's name. a sound without an actor counts as the player's when it has no position.
    INT GetSourceIndex(AActor* Actor, USound* Sound);
    // 0x00071818. CT's name. sources with any of ExceptFlags keep playing; streamed sounds fade back in.
    void PauseAllSounds(UBOOL bPause, DWORD ExceptFlags);
    // 0x00070b17. CT's name.
    void PauseMusic();
    // 0x00070b1c. CT's name.
    void ResumeMusic();
    // 0x000708cd. CT's name.
    UBOOL TryForceBattleZone();
    // 0x00070b21. CT's name.
    void TryForceBattleVictory();
    // 0x0007169d. CT's name. Start when it has the hidden tag, else the first dynamic actor of its level that does.
    static AActor* FindActorByTag(FName Tag, AActor* Start);
    // 0x00072813. CT's name. stops every source without any of ExceptFlags, the music too unless 0x10 is among them;
    // 0x80 also spares the pre-ambient.
    void StopAllSounds(DWORD ExceptFlags);
    // 0x00072943, slot 0x16c. CT's name. as FAbstractSource::UpdatePriority, for a sound not playing yet.
    virtual FLOAT SoundPriority(const FVector& SourceLocation, const FVector& ListenerLocation, FLOAT Volume, FLOAT Radius, DWORD Flags, DWORD SlotFlags);
    // 0x00072a93. CT's name. the player's own sounds and sounds without a position play at once; others go
    // through the player's hearing.
    void CheckHearSound(AActor* Actor, USound* Sound);
    // 0x00072b37. CT's name. stops the pre-ambient and the music room and overlay.
    void ClearAudioEnvironment();
    // 0x00072be0. CT's name.
    UBOOL IsSoundActive(AActor* Actor, USound* Sound);
    // 0x00072c8b. CT's name.
    UBOOL IsSoundPaused(AActor* Actor, USound* Sound);
    // 0x00072d32. CT's name. none for both stops everything and the music; a fade time of -1 takes the sound's.
    UBOOL StopSound(AActor* Actor, USound* Sound, FLOAT FadeOutTime);
    // 0x000732ed. CT's name. the environment's random one-shot, somewhere around the listener.
    void PlayEnvironmentalAudio(FListener& Listener);
    // 0x00073428. CT's name. the zone's environment starts its pre-ambient; the pawn's sets the music.
    void UpdateAudioEnvData(FListener& Listener);
    // 0x00073891. the voice cue state and each playing sound; streamed ones are marked with $.
    void DebugOutputSelf(FOutputDevice& Ar) override;
    // 0x00075a85
    void DebugWindowSizeGet(INT& Width, INT& Height) const override { Width = 0x21c; Height = 0x1e0; }
    // 0x00070ab5. CT's name. stops the actor's voice sounds.
    void StopVoices(AActor* Actor);
    // 0x000707f9. CT's name.
    void UpdateVoiceCueStatus();
    // 0x00070861. CT's name.
    void DisableVoiceCuesManually(UBOOL bDisable);
    // 0x00071934, slot 0x88. CT's name.
    virtual UBOOL Init();
    // 0x00070b64, slot 0x8c. CT's name.
    virtual void Start(UViewport* InViewport);
    // 0x00076168, slot 0x90. CT's name.
    virtual UBOOL Stop();
    // slot 0xf0. CT's name. empty in the base.
    virtual void EnterVoiceChat() {}
    // slot 0xf4. name invented. empty in the base.
    virtual void LeaveVoiceChat() {}
    // slot 0x10c. name invented. the voice chat's share of the connection.
    virtual void SetVoiceNetRate(INT Rate) = 0;
    // slot 0x110. name invented.
    virtual INT GetVoiceNetRate() = 0;
    // 0x0007564d, slot 0x100. CT's name. a new viewport starts from silence, gathers the level's ambient actors
    // and starts the level's music.
    virtual void SetViewport(UViewport* InViewport);
    // slot 0x104. name invented. the reverb, the xbox one when given.
    virtual void SetEnvironmentEffect(UI3DL2Listener* Effect, UI3DL2Listener* EffectXBox) = 0;
    // 0x00073609. CT's name. adds the actor's ambient sound when it is not playing and is in reach; the viewer's own
    // always is.
    void UpdateAmbientList(TArray<struct FAmbient>& Ambients, AActor* Actor, ULevel* Level, const FVector& InListenerLocation, INT ViewportIndex);
    // 0x00074ed7. CT's name. an actor going away stops its ambient and looping sounds and lets go of the rest;
    // its inventory goes first, and a pawn leaves the music's battle list.
    void NoteDestroy(AActor* Actor);
    // 0x000749c4. sound pausing and the debug displays.
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;
    // 0x00074fb2. CT's name. starts the most important ambient sounds in reach, then stops those gone out of reach.
    void UpdateAmbients(UBOOL bFindNew);
    // slot 0xc4. the listener of a viewport.
    virtual struct FListener* GetListener(INT ViewportIndex) = 0;
    // 0x000708fd. moves the duck levels toward dipped or recovered.
    void UpdateDuckVolume(FLOAT DeltaTime);

    // the platform's settings; the base has none. CT's names.
    // slot 0xd8
    virtual INT GetMaxSupportedEAXVersion() { return 0; }
    // slot 0xdc
    virtual INT GetCapsMaxEAXVersion() { return 0; }
    // slot 0xe0
    virtual UBOOL GetCapsHasDirectSound3D() { return 0; }
    // slot 0xe4
    virtual INT SetUseEAXVersion(INT Version) { return 0; }
    // slot 0xe8
    virtual INT GetUseEAXVersion() { return 0; }
    // slot 0x12c
    virtual UBOOL GetUseLowQualitySound() { return 0; }
    // slot 0x130
    virtual void SetUseLowQualitySound(UBOOL bLowQuality) {}
    // slot 0x13c
    virtual UBOOL GetUse3DSound() { return 0; }
    // slot 0x140
    virtual void SetUse3DSound(UBOOL bUse) {}
    // slot 0x144
    virtual UBOOL GetUseEAX() { return 0; }
    // slot 0x148
    virtual void SetUseEAX(UBOOL bUse) {}
    // slot 0x14c
    virtual INT GetNumChannels() { return 0; }
    // slot 0x150
    virtual void SetNumChannels(INT Channels) {}
    // 0x00075a53, slot 0x124
    virtual FLOAT GetMusicVolume() { return MusicVolume; }
    // 0x00075a57, slot 0x128
    virtual void SetMusicVolume(FLOAT Volume) { MusicVolume = Volume; }
    // 0x00075a41, slot 0x11c
    virtual FLOAT GetSoundVolume() { return SoundVolume; }
    // 0x00075a45, slot 0x120
    virtual void SetSoundVolume(FLOAT Volume) { SoundVolume = Volume; }
    // 0x00075a2f, slot 0x114
    virtual FLOAT GetVoiceVolume() { return VoiceVolume; }
    // 0x00075a33, slot 0x118
    virtual void SetVoiceVolume(FLOAT Volume) { VoiceVolume = Volume; }
    // 0x00075a65, slot 0x134
    virtual UBOOL GetDisablePlaySound() { return bDisablePlaySound != 0; }
    // 0x00075a71, slot 0x138
    virtual void SetDisablePlaySound(UBOOL bDisable) { bDisablePlaySound = (BYTE)bDisable; }
    // 0x00075a7f, slot 0x154
    virtual const TCHAR* OptionsString() const { return TEXT("Audio"); }
    // 0x00074e71, slot 0x158. a new source kept in the queue until EmptyQueuedSources.
    virtual class FAbstractSource* GetNewQueuedSource();
    // 0x000732b0, slot 0x15c
    virtual void EmptyQueuedSources();
    // 0x00070b48, slot 0x170. 0 music, 1 voice, anything else sound.
    virtual FLOAT GetMasterVolumeMultiplier(INT Type);
    // slot 0xec. pc name; empty in the base.
    virtual void ChangeVoiceChatter(const struct FXboxAddr& Addr, INT Handle, INT VoiceChannels, UBOOL bAdd) {}
    // slot 0xa0. name invented. empty in the base; called when a level finishes loading.
    virtual void StartCaching() {}
    // slot 0xa4. name invented. empty in the base; loading a level calls it to stop file caching.
    virtual void StopCaching() {}
    // slot 0xa8. empty in the base; the xbox pauses its file caching.
    virtual void PauseCaching(UBOOL bPause) {}
    // 0x00075b00, slot 0xac
    virtual void Update(class FSceneNode* SceneNode);
    // 0x000739b8, slot 0xfc. the debug displays DebugFlags turns on. the argument is not used.
    virtual void Render(INT Unused);
    // slot 0x108. name invented. empty on the xbox.
    virtual void UpdateListener(struct FListener* Listener) = 0;
    // slot 0x160. name invented. gives the source a voice.
    virtual void PlaySource(class FAbstractSource* Source) = 0;
    // slot 0x164. name invented. the platform's own work at the end of the frame.
    virtual void PlatformUpdate(class FSceneNode* SceneNode, FLOAT DeltaTime) = 0;
    // slot 0x168. name invented.
    virtual void PlatformTick(FLOAT DeltaTime) = 0;
