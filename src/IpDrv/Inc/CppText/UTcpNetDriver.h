    // the pc's members; 0xb8 bytes there. the xbox's driver also held its system link session key.
    UBOOL       AllowPlayerPortUnreach; // 0x94
    UBOOL       LogPortUnreach;         // 0x98
    INT         MaxConnPerIPPerMinute;  // 0x9c
    UBOOL       LogMaxConnPerIPPerMin;  // 0xa0
    sockaddr_in LocalAddr;              // 0xa4
    SOCKET      Socket;                 // 0xb4

    // 0x0022bc96
    UTcpNetDriver() = default;
    // the pc's 0x10711040
    void StaticConstructor();

    // the pc's 0x10710e80
    UBOOL Exec(const TCHAR* Cmd, FOutputDevice& Ar) override;

    // the pc's 0x10710f60
    void LowLevelDestroy() override;
    // 0x0022ba5a
    FString LowLevelGetNetworkNumber() override;
    // the pc's 0x10712150
    UBOOL InitConnect(FNetworkNotify* InNotify, FURL& ConnectURL, FString& Error) override;
    // the pc's 0x107122d0
    UBOOL InitListen(FNetworkNotify* InNotify, FURL& ListenURL, FString& Error) override;
    // 0x0022c9a0
    void TickDispatch(FLOAT DeltaTime) override;
    // the pc's 0x10710ec0: nothing. the xbox's kept its host key for the next map.
    void PreServerTravel() override {}

    // the pc's 0x10711be0. opens and binds the socket.
    UBOOL InitBase(UBOOL Connect, FNetworkNotify* InNotify, FURL& URL, FString& Error);
    // the pc's 0x10711030
    class UTcpipConnection* GetServerConnection() { return reinterpret_cast<UTcpipConnection*>(ServerConnection); }
    // the pc's 0x10711f10
    struct FSocketData GetSocketData();
