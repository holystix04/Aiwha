    // an input command name and what it runs. 0xc bytes on the xbox.
    struct FAlias
    {
        FName         Alias;
        FStringNoInit Command;
    };

    // names invented. how long a key has been down, for holds and taps. 8 bytes on the xbox.
    struct FKeyTimer
    {
        FLOAT Hold; // counts down from the hold delay while down; below zero once held past it
        FLOAT Tap;  // counts down from the double tap time after a tap

        // 0x000a47c3
        FKeyTimer() : Hold(0.f), Tap(0.f) {}
        // 0x000a47d2. the state to run the key's binding with, or 0 for none.
        INT Update(INT State, FLOAT Delta, FLOAT HoldDelay, FLOAT DoubleTapTime);
        // 0x0007bfd1. 0 up, 1 held past the delay, 3 down.
        INT GetState() const;
    };

    // names invented. recorded input played back through the engine. 0x24 bytes on the xbox.
    struct FInputReplay
    {
        FString   Filename;   // 0x00
        FArchive* Ar;         // 0x08
        FString   MapName;    // 0x0c, the level the input was recorded in
        BYTE      bRecording; // 0x14
        BYTE      bHasEvent;  // 0x15
        BYTE      bPaused;    // 0x16
        INT       Unknown18;  // 0x18
        INT       Frame;      // 0x1c
        INT       NextType;   // 0x20, the next event's state

        // 0x0019a3a5
        FInputReplay() : Ar(NULL), bRecording(0), bHasEvent(0), bPaused(0) {}
        // 0x0019a3c1
        ~FInputReplay();
        // 0x0019a54a. opens Name.rep in the output directory to record to, or to play back from.
        BYTE Start(const TCHAR* Name, BYTE bRecord, const TCHAR* InMapName, FOutputDevice& Ar);
        // 0x0011d730
        BYTE Play(const TCHAR* Name, FOutputDevice& Ar) { return Start(Name, 0, TEXT(""), Ar); }
        // 0x0019a284
        UBOOL Stop();
        // 0x0019a3e5. records or checks a frame's delta time and random state.
        UBOOL Sync(FLOAT& DeltaSeconds);
        // 0x0019a2a8. the next event as its state, key and delta.
        UBOOL ReadEvent(INT* Event, UBOOL bAll);
    };

    // a list of an actor class's input properties, kept in GCache
    struct FInputProperties
    {
        INT        Num;
        UProperty* Properties[1];
    };

    FAlias       Aliases[40];     // 0x2c
    // no-init strings, as 0x000a4f8e constructs both arrays: the defaults copied in before the constructor stay
    FStringNoInit Bindings[255];  // 0x20c, by EInputKey
    UViewport*   Viewport;        // 0xa04
    FInputReplay Replay;          // 0xa08
    UEnum*       InputKeys;       // 0xa2c
    // the state the binding runs with: 1 press, 2 hold, 3 held past the delay, 5 release, 6 tap, 7 double tap, 8 axis
    INT          Action;          // 0xa30
    FLOAT        Delta;           // 0xa34
    DOUBLE       Unknown38;       // 0xa38
    FKeyTimer    KeyTimers[255];  // 0xa40

    // 0x000a4f8e
    UInput();

    // UObject interface
    // 0x000a491d
    void Serialize(FArchive& Ar) override;

    // FExec interface
    // 0x000a5634. the binding commands, then aliases.
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;

    // 0x000a4da5. adds the alias and binding config properties to the class.
    static void StaticInitInput();
    // 0x000a4c71. locked in GCache until the item is unlocked.
    static FInputProperties* GetInputProperties(UClass* Class, FMemCache::FCacheItem*& Item);

    // own virtuals from xbox slot 0x88
    // 0x000a52a8
    virtual void Init(UViewport* InViewport);
    // 0x000a49d8. runs the key's binding when bExec and the timer gives a state.
    virtual UBOOL Process(FOutputDevice& Ar, INT iKey, INT State, FLOAT InDelta, BYTE bExec);
    // 0x000a4887
    virtual void DirectAxis(INT iKey, FLOAT Length, FLOAT InDelta);
    // 0x000a52ef. ticks every key's timer, or zeroes the axes when DeltaSeconds is not positive.
    virtual void ReadInput(FLOAT DeltaSeconds, FOutputDevice& Ar);
    // 0x000a53f9
    virtual void ResetInput();
    // 0x000a5553
    virtual const TCHAR* GetKeyName(INT Key) const;
    // 0x000a48a8. the viewport's name for the key, or its enum name.
    virtual const TCHAR* GetLocalizedKeyName(INT Key);
    // 0x000a4b0b
    virtual UBOOL FindKeyName(const TCHAR* KeyName, INT& iKey) const;
    // 0x000a500f
    virtual BYTE* FindButtonName(UObject* Object, const TCHAR* ButtonName) const;
    // 0x000a5094
    virtual FLOAT* FindAxisName(UObject* Object, const TCHAR* ButtonName) const;
    // 0x000a5119
    virtual void ExecInputCommands(const TCHAR* Cmd, FOutputDevice& Ar);

    // 0x0007c09e
    BYTE KeyDown(INT i);
    // 0x000a4b66. names invented. the first key bound to the command, or 0.
    INT FindKeyForBinding(const TCHAR* Command);
    // 0x000a5b52. every key bound to the command.
    UBOOL FindKeysForBinding(const TCHAR* Command, TArray<INT>& Keys);
