    // 0x0022d9a2
    void delegateOnQueryFinished(BYTE Result, INT Info);
    // 0x0022ecd7
    void delegateOnReceivedMOTDData(BYTE Type, const FString& Data);
    // 0x0022f148
    void delegateOnReceivedServer(FServerResponseLine& Server);
    // 0x0022dbdf
    void eventGetMasterServer(FString& Host, INT& Port);
    // 0x0022d712
    UBOOL Poll(INT WaitTime) override;
    // 0x0022d738
    void Destroy() override;
    // 0x0022d814
    void PostScriptDestroyed() override;
    // 0x0022fcfc
    void CreateQueryLink();
