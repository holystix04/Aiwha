    // 0x000f8319
    void DebugOutputSelf(FOutputDevice& Ar) override;
    // 0x000f9fa8. drops the anchor's empty nav points, then checks it has one for each locator.
    UBOOL IsSetUpProperly();
    // 0x000cbc68
    BYTE eventCurrentMarkerAction()
    {
        static FName NAME_CurrentMarkerAction(TEXT("CurrentMarkerAction"), FNAME_Intrinsic);
        // port: SquadMarker's own bodies (global, Completed, Setup, Executed) are read here without a script call
        // (about 25 calls a frame). anything else, a subclass's or Disabled's, runs as script.
        static UFunction* Own[4] = {};
        if (!Own[0])
        {
            UClass* Class = ASquadMarker::StaticClass();
            Own[0] = Class->GetDefaultObject()->FindFunction(NAME_CurrentMarkerAction);
            const TCHAR* States[3] = {TEXT("Completed"), TEXT("Setup"), TEXT("Executed")};
            for (INT i = 0; i < 3; i++)
            {
                UState* State = FindField<UState>(Class, States[i]);
                UFunction* Function = State ? FindField<UFunction>(State, TEXT("CurrentMarkerAction")) : nullptr;
                Own[i + 1] = Function && Function->GetOuter() == State ? Function : reinterpret_cast<UFunction*>(-1);
            }
        }
        UFunction* const Function = FindFunctionChecked(NAME_CurrentMarkerAction);
        const INT Index = Function == Own[0] ? 0 : Function == Own[1] ? 1 : Function == Own[2] ? 2 : Function == Own[3] ? 3 : -1;
        if (Index >= 0)
        {
            if (!GIsScriptable || IsPendingKill())
                return 0;
            if (Index == 0)
                return bDisabledByAlternate ? 0 : 1;
            if (Index == 1)
                return 0;
            if (Index == 2)
                return 2;
            return bCanCancelAfterUnderway && !bComplete ? 2 : 0;
        }
        struct { BYTE ReturnValue; } Parms{0};
        ProcessEvent(Function, &Parms);
        return Parms.ReturnValue;
    }
    // 0x00202626
    UBOOL eventExecuteMarker(APawn* Instigator)
    {
        static FName NAME_ExecuteMarker(TEXT("ExecuteMarker"), FNAME_Intrinsic);
        struct { APawn* Instigator; UBOOL ReturnValue; } Parms{Instigator, 0};
        ProcessEvent(FindFunctionChecked(NAME_ExecuteMarker), &Parms);
        return Parms.ReturnValue;
    }
    // 0x000f8266. CT's name. the member's marker is cleared and it blocks actors again.
    virtual void RemoveParticipant(INT Index);
    // 0x000f8289. CT's name. deactivates the marker and lets every participant go.
    virtual UBOOL FinishMarker();
    // 0x000f820a. CT's name. swaps the members only.
    void SwapParticipants(INT A, INT B);
    // 0x000f9c62. CT's name. the total walk from each participant to its nav point on the anchor.
    FLOAT CalculateSetupDistance() const;
    // 0x000fa019. CT's name. tries the swaps that shorten it.
    void MinimizeSetupDistance();
    // 0x000f8233. CT's name. bEnable clears bDisabledByAlternate on the alternates.
    void EnableAlternates(UBOOL bEnable);
    // 0x000f8f9b. CT's name. 0 not usable, 1 no members, 2 members dead, 3 members busy, 4 ready.
    BYTE GetMarkerUsability(APawn* Instigator, UBOOL bCheckInitiate);
    // 0x000f91a3. lower is better: distance squared, scaled by health level and the preferred class.
    FLOAT ParticipantScore(APawn* Member) const;
    // slot 0x1e0. CT's name in CTMarker.
    virtual UBOOL IsLastStage() { return 1; }
    // slot 0x1e4, true in the engine. CT's name.
    virtual UBOOL IsRelevantFor(APawn* P) { return 1; }
    // slot 0x1e8, true in the engine. CT's name.
    virtual UBOOL CanInitiateFor(APawn* P) { return 1; }
    // 0x000fa965, slot 0x1ec. CT's name.
    virtual UBOOL Initiate(APawn* Instigator);
    // 0x000f9235, slot 0x1f4. CT's name. selection sort of the first Sorted of Count participants.
    virtual UBOOL SortParticipants(INT Count, INT Sorted);
    // 0x000f82dc, slot 0x1f8. CT's name.
    virtual void CompleteMarker();
    // pc (engine 0x103200c0): slot 0x200, false in the engine.
    virtual UBOOL CancelMarker(APawn* Instigator) { return 0; }
    // slot 0x204, empty in the engine. CT's name.
    virtual void OnCancel(APawn* Instigator) {}
    // slot 0x208, empty in the engine. CT's name.
    virtual void MemberKilled(APawn* Victim, AController* Killer, UClass* DamageType) {}
    // 0x000fa2f6, slot 0x20c. CT's name. counts the squad's AI members as available, busy or dead; available ones fill the slots.
    virtual void FillParticipants(INT& Available, INT& Busy, INT& Dead, UBOOL bCheckInitiate, UBOOL bAllowCancel);
    // slot 0x210, empty in the engine. CT's name.
    virtual void UnderwayCallback() {}
