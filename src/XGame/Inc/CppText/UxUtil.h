    // 0x0015dd68. name invented. Name is Package.Key for the known deco packages, otherwise the literal text.
    static UDecoText* LoadDecoText(const TCHAR* Name, INT ColumnCount);
    // the pc's 0x107040e0 to 0x10704110. the list writers behind the dump commandlets, compiled out: empty on the pc too.
    static void GenerateGameList(const TCHAR* Filename) {}
    static void GenerateMapList(const TCHAR* Filename, const TCHAR* Prefix) {}
    static void GenerateWeaponList(const TCHAR* Filename) {}
    static void GenerateMutatorList(const TCHAR* Filename) {}
    // the pc's 0x10704150, 0x10704160, 0x10704550 and 0x10704560. empty there, and nothing calls them.
    void GetPlayerList() {}
    void SortPlayerList() {}
    void LoadWeaponList() {}
    void LoadMutatorList() {}
    // 0x00052bf0 (empty); the pc's is xgame 0x107040d0. nothing to load again.
    void LanguageChange() override {}
