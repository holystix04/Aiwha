    TArray<FFontCharacter> Characters;
    TArray<UTexture*>      Textures;
    TMap<_WORD, _WORD>     CharRemap;
    UBOOL                  IsRemapped;
    INT                    Kerning; // read from version 119 on. extra pixels between characters

    // 0x000cdb20. the character index a character draws with; unmapped characters draw as a space.
    _WORD RemapChar(_WORD Ch)
    {
        if (!IsRemapped)
            return Ch;
        _WORD* Found = CharRemap.Find(Ch);
        return Found ? *Found : 32;
    }
    // 0x000cdb49
    // both builds widen the character unsigned (the pc's is engine 0x10375670, also inlined in its
    // UCanvas::WrappedPrint), so accented characters (0x80 and up) keep their code. widening our signed char
    // made them 0xff80 and up, which measured as nothing.
    void GetCharSize(TCHAR Ch, INT& Width, INT& Height)
    {
        Width = 0;
        Height = 0;
        const INT Index = RemapChar(static_cast<BYTE>(Ch));
        if (Index < Characters.Num())
        {
            Width = Characters[Index].USize;
            Height = Characters[Index].VSize;
        }
    }

    void Serialize(FArchive& Ar) override;
