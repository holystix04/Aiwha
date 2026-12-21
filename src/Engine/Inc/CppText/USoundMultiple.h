    // 0x00076231. pc (engine 0x103d90d0): FirstSound's turn is set here, by neither the package nor the class defaults.
    USoundMultiple()
        : RenderedSound(nullptr)
    {
        bFirstTime = 1;
    }
    void Serialize(FArchive& Ar) override;
    // 0x00070fe0. the first sound's; the rendered sound's is only refreshed.
    FLOAT GetDuration() override;
    // 0x000705dc. the rendered sound's. the xbox's call has no check for none.
    const TCHAR* GetFilename() override { return RenderedSound->GetFilename(); }
    // 0x00072f71. picks a member, in order or by likelihood among those that suit.
    USound* SelectSound(BYTE Campaign, INT Flags) override;
    // 0x00076251
    USound* GetBattleWonMusic() override { return BattleWonMusic; }
    // 0x00076255
    USound* GetBattleLostMusic() override { return BattleLostMusic; }
    // 0x00071d99. the rendered sound's params when it has its own.
    UAudioParams* GetParams() override
    {
        if (RenderedSound && RenderedSound->Params)
            return RenderedSound->Params;
        return USound::GetParams();
    }
    // the rest pass on to the rendered sound; those without a check assume one
    // 0x0007058b
    UBOOL IsValid() override { return RenderedSound && RenderedSound->IsValid(); }
    // 0x000705aa
    TLazyArray<BYTE>& GetData() override { return RenderedSound->GetData(); }
    // 0x000705b5
    FName GetFileType() override { return RenderedSound->GetFileType(); }
    // 0x000705ce
    void SetFileType(FName InFileType) override { RenderedSound->SetFileType(InFileType); }
    // 0x000705ea
    INT GetOriginalSize() override { return RenderedSound ? RenderedSound->GetOriginalSize() : 0; }
    // 0x00070604
    INT GetHandle() override { return RenderedSound ? RenderedSound->GetHandle() : 0; }
    // 0x0007061e
    void SetHandle(INT InHandle) override { if (RenderedSound) RenderedSound->SetHandle(InHandle); }
    // 0x00070638
    INT GetXBBankHandle() override { return RenderedSound ? RenderedSound->GetXBBankHandle() : 0; }
    // 0x00070652
    void SetXBBankHandle(INT InHandle) override { if (RenderedSound) RenderedSound->SetXBBankHandle(InHandle); }
    // 0x0007066c
    void SetDuration(FLOAT InDuration) override { RenderedSound->SetDuration(InDuration); }
    // 0x0007100a. loads every member.
    void Load() override
    {
        for (INT i = 0; i < Sounds.Num(); i++)
            Sounds[i]->Load();
    }
    // 0x00070f9a. members take the multisound's params.
    void PostEditChange() override;
    // 0x0007625c
    USound* GetRenderedSound() override { return RenderedSound; }
    // 0x00071d13
    void ResetTotalLikelihood(UBOOL bForce) override;
    // 0x00070685, pc 0x103d0910. UObject's: both skip USound's, whose unregister goes by GetHandle, the rendered
    // member's, and would free that member's buffer.
    void Destroy() override { UObject::Destroy(); }
