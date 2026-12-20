    // 0x001793f7
    UBOOL eventAreFactoriesExhausted()
    {
        static FName NAME_AreFactoriesExhausted(TEXT("AreFactoriesExhausted"), FNAME_Intrinsic);
        struct { UBOOL ReturnValue; } Parms{0};
        ProcessEvent(FindFunctionChecked(NAME_AreFactoriesExhausted), &Parms);
        return Parms.ReturnValue;
    }
