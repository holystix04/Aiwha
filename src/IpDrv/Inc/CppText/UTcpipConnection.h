    // xbox offsets; the pc's are 4 lower
    sockaddr_in   RemoteAddr;     // 0x3eac
    SOCKET        Socket;         // 0x3ebc
    UBOOL         OpenedLocally;  // 0x3ec0
    FResolveInfo* ResolveInfo;    // 0x3ec4
    DOUBLE        OpenedTime;     // 0x3ec8

    UTcpipConnection() {}
    // 0x0022c342; the pc's 0x10711540
    UTcpipConnection(SOCKET InSocket, UNetDriver* InDriver, const sockaddr_in& InRemoteAddr, INT InState, UBOOL InOpenedLocally, const FURL& InURL);
    // 0x0022b6f7, slot 0x8c; the pc's 0x107116f0
    void LowLevelSend(void* Data, INT Count) override;
    // 0x0022c472, slot 0x88
    FString LowLevelDescribe() override;
    // 0x0022ba2e, slot 0x80
    FString LowLevelGetRemoteAddress() override;
    // 0x0022b125
    void Destroy() override;
    // the pc's 0x10710d40, slot 0x84 of its connections: the other side's address, in network order.
    // port: not a virtual, because the engine's connection class does not declare the slot.
    DWORD LowLevelGetRemoteAddressUInt();
    // 0x0022b145; the pc's name. closes this connection and the driver's connection to the server.
    void AjaxSocket();
