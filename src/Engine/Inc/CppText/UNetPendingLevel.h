    UNetPendingLevel() = default;
    // 0x000587b2
    UNetPendingLevel(UEngine* InEngine, const FURL& InURL);

    // 0x00052eb0
    void Destroy() override;

    // 0x00055359
    void Tick(FLOAT DeltaTime) override;
    // 0x000ae7f1
    UNetDriver* GetDriver() override { return NetDriver; }
    // 0x00052e81
    void SendJoin() override;
    // 0x00052e2c
    UBOOL TrySkipFile() override;

    EAcceptConnection NotifyAcceptingConnection() override { return ACCEPTC_Reject; }
    void NotifyAcceptedConnection(UNetConnection* Connection) override {}
    UBOOL NotifyAcceptingChannel(UChannel* Channel) override { return 0; }
    ULevel* NotifyGetLevel() override { return nullptr; }
    // 0x0005a98f
    void NotifyReceivedText(UNetConnection* Connection, const TCHAR* Text) override;
    // 0x00052e57
    UBOOL NotifySendingFile(UNetConnection* Connection, FGuid GUID) override;
    // 0x000588da
    void NotifyReceivedFile(UNetConnection* Connection, INT PackageIndex, const TCHAR* Error, UBOOL Skipped) override;

