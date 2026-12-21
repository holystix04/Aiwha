    // members are added as their code is decompiled
    UPackageMap* PackageMap;    // 0x98
    FString CDKeyResponse;      // 0xc8, the client's answer to the cd key challenge

    // the other side's address as text; xbox slot 0x80
    virtual FString LowLevelGetRemoteAddress() = 0;
    // slot 0x88
    virtual FString LowLevelDescribe() = 0;

    enum EConnectionState { USOCK_Invalid = 0, USOCK_Closed = 1, USOCK_Pending = 2, USOCK_Open = 3 };

    // one way of fetching a missing package
    struct FDownloadInfo
    {
        UClass* Class;
        FString ClassName;
        FString Params;
        UBOOL   Compression;
    };

    UNetDriver* Driver;           // 0x60
    INT         State;            // 0x64
    FURL        URL;              // 0x68
    INT         ProtocolVersion;  // 0x9c
    INT         MaxPacket;        // 0xa0
    INT         PacketOverhead;   // 0xa4
    INT         InternalAck;      // 0xa8
    INT         Challenge;        // 0xac
    INT         NegotiatedVer;    // 0xb0
    INT         UserFlags;        // 0xb4
    FString     RequestURL;       // 0xb8, the login request
    INT         UnknownF8;        // 0xf8, set by the first LOGIN
    INT         Unknown3E74;      // 0x3e74, set by JOIN
    DOUBLE      LastReceiveTime;  // 0xd0
    DOUBLE      LastSendTime;     // 0xd8
    DOUBLE      LastTickTime;     // 0xe0
    DOUBLE      UnknownE8;        // 0xe8, time of the last replication
    INT         QueuedBytes;      // 0xf0
    INT         TickCount;        // 0xf4
    INT         Unknown_F8;
    FBitWriterMark LastStart;     // 0xfc
    FBitWriterMark LastEnd;       // 0x104
    INT         AllowMerge;       // 0x10c
    INT         TimeSensitive;    // 0x110
    class FOutBunch* LastOutBunch; // 0x114
    // on the xbox a member at 0x118; a pointer until FOutBunch can be seen from this header
    class FOutBunch* LastOut;
    DOUBLE      StatUpdateTime;   // 0x170
    FLOAT       StatPeriod;       // 0x178
    FLOAT       InRate;           // 0x17c
    FLOAT       OutRate;          // 0x180
    FLOAT       InPacketsPerSec;  // 0x184
    FLOAT       OutPacketsPerSec; // 0x188
    FLOAT       InBunchesPerSec;  // 0x18c
    FLOAT       OutBunchesPerSec; // 0x190
    FLOAT       InLossPct;        // 0x194
    FLOAT       OutLossPct;       // 0x198
    FLOAT       InOrderPerSec;    // 0x19c
    FLOAT       OutOrderPerSec;   // 0x1a0
    FLOAT       BestLag;          // 0x1a4
    FLOAT       AvgLag;           // 0x1a8
    FLOAT       LagAcc;           // 0x1ac
    FLOAT       BestLagAcc;       // 0x1b0
    INT         InPacketsLost;    // 0x1b4
    INT         OutPacketsLost;   // 0x1b8
    INT         InPackets;        // 0x1bc
    INT         OutPackets;       // 0x1c0
    INT         InBunches;        // 0x1c4
    INT         OutBunches;       // 0x1c8
    INT         InBytes;          // 0x1cc
    INT         OutBytes;         // 0x1d0
    INT         InOrder;          // 0x1d4
    INT         OutOrder;         // 0x1d8
    INT         LagCount;         // 0x1dc
    INT         BadLossPeriods;   // 0x1e0
    DOUBLE      LastTime;         // 0x1e4
    DOUBLE      FrameTime;        // 0x1ec
    DOUBLE      CumulativeTime;   // 0x1f4
    DOUBLE      AverageFrameTime; // 0x1fc
    INT         CountedFrames;    // 0x204
    FBitWriter  Out;              // 0x208
    DOUBLE      OutLagTime[256];  // 0x238
    INT         OutLagPacketId[256]; // 0xa38
    INT         InPacketId;       // 0xe38
    INT         OutPacketId;      // 0xe3c
    INT         OutAckPacketId;   // 0xe40
    UChannel*   Channels[1023];   // 0xe44
    INT         OutReliable[1023]; // 0x1e40
    INT         InReliable[1023];  // 0x2e3c
    TArray<INT> QueuedAcks;       // 0x3e38
    TArray<INT> ResendAcks;       // 0x3e40
    TArray<UChannel*> OpenChannels; // 0x3e48
    TArray<AActor*> SentTemporaries; // 0x3e50
    TMap<AActor*, UActorChannel*> ActorChannels; // 0x3e58
    UDownload*  Download;         // 0x3e68
    TArray<FDownloadInfo> DownloadInfo; // 0x3e6c
    AActor*     Viewer;           // 0x3e80, null when nothing goes to this client this tick
    AActor**    OwnedConsiderList; // 0x3e84, in the scene stack during ServerTickClients
    INT         OwnedConsiderListSize; // 0x3e88
    INT         PktLoss;          // 0x3e8c
    INT         PktOrder;         // 0x3e90
    INT         PktDup;           // 0x3e94
    INT         PktLag;           // 0x3e98

    // a packet held back by the lag and reorder options
    struct FDelayedPacket
    {
        TArray<BYTE> Data;
        DOUBLE       SendTime;
    };
    TArray<FDelayedPacket> Delayed; // 0x3e9c
    // pc: the xbox's flag for RETRY_CONNECTION (0x3ea4) is gone, so the pc's connection is 4 bytes smaller
    INT         CDKeyLocalID;     // 0x3ea8, pc 0x3ea4: the GameSpy local id of this client's cd key check, -1 until the uplink gives one (pc engine 0x10572ff0)

    // 0x0005754f
    UNetConnection();
    // 0x0005b47f
    UNetConnection(UNetDriver* InDriver, const FURL& InURL);
    // 0x00057602
    void Serialize(FArchive& Ar) override;
    // 0x00052ae2. text goes to the other side through the control channel.
    void Serialize(const TCHAR* Text, EName Event) override;
    // 0x00055628
    void SendPackageMap();
    // 0x000531e8
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;
    // 0x00052b00, slot 0xa4. no more can go out until the send queue drains.
    virtual UBOOL IsNetReady(UBOOL Saturate);
    // 0x00054962. sends the queued resend acks.
    void PurgeAcks();

    // slot 0x8c
    virtual void LowLevelSend(void* Data, INT Count) = 0;
    // slot 0x90
    virtual void InitOut();
    // slot 0x94
    virtual void AssertValid() {}
    // slot 0x98
    virtual void SendAck(INT AckPacketId, UBOOL FirstTime);
    // 0x00057ae7, slot 0xa0
    virtual void Tick();

    // 0x00053be3
    INT SendRawBunch(class FOutBunch& Bunch, UBOOL InAllowMerge);
    // 0x00052b3b
    void PreSend(INT SizeBits);
    // 0x00052bc4
    void PostSend();
    // 0x0005a22a
    void ReceivedPacket(FBitReader& Reader);
    // 0x0005b6b1
    void ReceivedRawPacket(void* Data, INT Count);
    // 0x000549ad, slot 0xa8
    virtual void HandleClientPlayer(APlayerController* PC);
    // 0x00055045
    void Destroy() override;
    // 0x0005326a
    void ReceivedNak(INT NakPacketId);
    // 0x001319f7. CT's name.
    void SetActorDirty(AActor* DirtyActor);
    // 0x00055aa5
    UChannel* CreateChannel(INT Type, UBOOL bOpenedLocally, INT ChannelIndex = INDEX_NONE);

    // 0x000576b3, slot 0x9c
    virtual void FlushNet();
    // 0x0005530f. asks for the next package still needed, or drops the download when none is.
    void ReceiveFile();
    // 0x000551d0. starts downloading a package through the first download manager.
    void ReceiveFile(INT PackageIndex);
