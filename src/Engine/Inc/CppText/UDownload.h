    UNetConnection* Connection;  // 0x28
    INT   PackageIndex;          // 0x2c
    FPackageInfo* Info;          // 0x30
    FString DownloadParams;      // 0x34, names from the DLMGR log string
    UBOOL UseCompression;        // 0x3c
    FArchive* FileAr;            // 0x40
    TCHAR TempFilename[256];    // 0x44
    TCHAR Error[256];           // 0x144
    INT   Transfered;           // 0x244
    INT   Skipped;              // 0x248
    UBOOL Compression;          // 0x24c

    // pc (engine 0x10567240). the default object's parameters: none, and no compression.
    void StaticConstructor();
    // 0x00052ca7
    void Serialize(FArchive& Ar) override;
    // 0x00052cf3
    void Destroy() override;

    // 0x00052cc5, slot 0x78
    virtual UBOOL TrySkipFile();
    // 0x00053f9b, slot 0x7c
    virtual void ReceiveFile(UNetConnection* InConnection, INT InPackageIndex, const TCHAR* Params, UBOOL InCompression);
    // 0x00053fbb, slot 0x80
    virtual void ReceiveData(BYTE* Data, INT Count);
    // 0x00052bf0, slot 0x84. does nothing here.
    virtual void Tick() {}
    // 0x00052ce1, slot 0x88
    virtual void DownloadError(const TCHAR* Message);
    // 0x0005be93, slot 0x8c
    virtual void DownloadDone();
