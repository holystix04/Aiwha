    // 0x0022d6d6
    UBOOL Poll(INT WaitTime) override;
    // 0x0022d6ef
    void Destroy() override;
    // 0x0022d7a0. the script destroyed the actor, so its link goes now.
    void PostScriptDestroyed() override;
    // 0x0022fb20
    void CreatePingLink();
    // 0x0022f8f3
    void delegateOnReceivedPingInfo(INT ListID, BYTE PingCause, const FServerResponseLine& Server);
    // 0x0022fa6f
    void delegateOnPingTimeout(INT ListID, BYTE PingCause);
