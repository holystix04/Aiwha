#include <map>
#include "XInterfaceClasses.h"
#include "UnEngineGlobals.h"
#include <cctype>
#include <cstring>

// 0x00243170
static void ConsoleManageMenuBackgroundMusic(UConsole* Console, AMenu* M)
{
    static FName NAME_ManageMenuBackgroundMusic(TEXT("ManageMenuBackgroundMusic"), FNAME_Intrinsic);
    struct { AMenu* M; } Parms{M};
    Console->ProcessEvent(Console->FindFunctionChecked(NAME_ManageMenuBackgroundMusic), &Parms);
}

// the console of the owning player, when the owner is a player controller that has one
static UConsole* OwnerConsole(AActor* Owner)
{
    APlayerController* PC = Cast<APlayerController>(Owner);
    if (PC && PC->Player && PC->Player->Console)
        return PC->Player->Console;
    return NULL;
}

// carries the input state of the old menu over to a menu that is taking over
static void HandOverInput(AMenuBase* Old, AMenuBase* New)
{
    if (Old->LastInputSource == 1)
    {
        New->bDeferAutoFocus = 0;
        New->MouseX = Old->MouseX;
        New->MouseY = Old->MouseY;
    }
    else
    {
        New->bDeferAutoFocus = 1;
        New->bDeferAutoFocusMouseMove = 1;
        New->MouseX = 0.f;
        New->MouseY = 0.f;
    }
    New->CrossFadeDir = 2;
    New->CrossFadeLevel = 0.f;
}

void AMenuBase::CloseMenu()
{
    GLog->Logf(TEXT("CloseMenu()"));
    TravelMenu = NULL;
    CrossFadeDir = 1;
    AMenuBase* Next = NULL;
    AMenuBase* Underlay = Cast<AMenuBase>(UnderlayMenu);
    if (Underlay)
    {
        Next = Underlay;
        Next->ModulateDir = 2;
        if (LastInputSource == 1)
        {
            Next->bDeferAutoFocus = 0;
            Next->MouseX = MouseX;
            Next->MouseY = MouseY;
        }
        else
        {
            Next->bDeferAutoFocus = 1;
            Next->bDeferAutoFocusMouseMove = 0;
        }
        Next->eventTransferTransientElements(this);
    }
    else if (AMenuBase* Previous = Cast<AMenuBase>(PreviousMenu))
    {
        Next = Previous;
        Next->CrossFadeDir = 2;
        if (LastInputSource == 1)
        {
            Next->bDeferAutoFocus = 0;
            Next->MouseX = MouseX;
            Next->MouseY = MouseY;
        }
        else
        {
            Next->bDeferAutoFocus = 1;
            Next->bDeferAutoFocusMouseMove = 1;
        }
        Next->eventTransferTransientElements(this);
    }
    if (UConsole* Console = OwnerConsole(Owner))
        ConsoleManageMenuBackgroundMusic(Console, Next);
    if (!bPersistent)
        eventStopBackgroundMovie();
    MouseRepeatDelayCurrent = 0.f;
    PlaySound(SoundTweenOut, 1.f, 1.f);
}

void AMenuBase::OverlayMenu(AMenu* NewMenu, const FString& InArgs)
{
    if (!NewMenu)
        return;
    GLog->Logf(TEXT("OverlayMenu(%s)"), NewMenu->GetName());
    NewMenu->UnderlayMenu = this;
    TravelMenu = NewMenu;
    ModulateDir = 1;
    if (AMenuBase* New = Cast<AMenuBase>(NewMenu))
    {
        HandOverInput(this, New);
        New->eventTransferTransientElements(this);
        New->eventInit(InArgs);
    }
    if (!bPersistent)
        eventStopBackgroundMovie();
    MouseRepeatDelayCurrent = 0.f;
    PlaySound(SoundTweenIn, 1.f, 1.f);
    if (UConsole* Console = OwnerConsole(Owner))
        ConsoleManageMenuBackgroundMusic(Console, TravelMenu);
}

void AMenuBase::GotoMenu(AMenu* NewMenu, const FString& InArgs)
{
    if (!NewMenu)
        return;
    // the live passcode menu does not give way to the sign-in menu while an auto update is pending
    if (TravelMenu && !appStricmp(GetName(), TEXT("MenuLivePasscode"))
        && !appStricmp(TravelMenu->GetName(), TEXT("MenuLiveAutoUpdate"))
        && !appStricmp(NewMenu->GetName(), TEXT("MenuLiveSignIn")))
        return;
    GLog->Logf(TEXT("GotoMenu(%s)"), NewMenu->GetName());
    TravelMenu = NewMenu;
    NewMenu->PreviousMenu = PreviousMenu;
    if (AMenuBase* New = Cast<AMenuBase>(TravelMenu))
    {
        HandOverInput(this, New);
        New->eventTransferTransientElements(this);
        New->eventInit(InArgs);
    }
    if (!bPersistent)
        eventStopBackgroundMovie();
    CrossFadeDir = 1;
    MouseRepeatDelayCurrent = 0.f;
    PlaySound(SoundTweenIn, 1.f, 1.f);
    if (UConsole* Console = OwnerConsole(Owner))
        ConsoleManageMenuBackgroundMusic(Console, TravelMenu);
}

void AMenuBase::CallMenu(AMenu* NewMenu, const FString& InArgs)
{
    if (!NewMenu)
        return;
    GLog->Logf(TEXT("CallMenu(%s)"), NewMenu->GetName());
    TravelMenu = NewMenu;
    NewMenu->PreviousMenu = this;
    if (AMenuBase* New = Cast<AMenuBase>(TravelMenu))
    {
        HandOverInput(this, New);
        New->eventTransferTransientElements(this);
        New->eventInit(InArgs);
    }
    if (!bPersistent)
        eventStopBackgroundMovie();
    CrossFadeDir = 1;
    MouseRepeatDelayCurrent = 0.f;
    PlaySound(SoundTweenIn, 1.f, 1.f);
    if (UConsole* Console = OwnerConsole(Owner))
        ConsoleManageMenuBackgroundMusic(Console, TravelMenu);
}

void AMenuBase::PlaySound(USound* Sound, FLOAT Volume, FLOAT Pitch)
{
    if (!Sound)
        return;
    UClient* Client = XLevel->Engine->Client;
    // the xbox reads the duration and drops it
    if (Sound->GetDuration() != 0.f)
        Sound->GetDuration();
    if (!Client)
        return;
    for (INT i = 0; i < Client->Viewports.Num(); i++)
    {
        APlayerController* Actor = Client->Viewports[i]->Actor;
        if (Owner == Actor && Actor && Actor->ViewTarget && Actor->XLevel == XLevel)
            Actor->CheckHearSound(Actor->ViewTarget, Sound, 0);
    }
}

// 0x00239d73
void AMenuBase::execCloseMenu(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    CloseMenu();
}

// 0x00239da0
void AMenuBase::execOverlayMenu(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AMenu, InOverlayMenu);
    P_GET_STR(InArgs);
    P_FINISH;
    OverlayMenu(InOverlayMenu, InArgs);
}

// 0x00239e39
void AMenuBase::execGotoMenu(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AMenu, InTravelMenu);
    P_GET_STR(InArgs);
    P_FINISH;
    GotoMenu(InTravelMenu, InArgs);
}

// 0x00239ed2
void AMenuBase::execCallMenu(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AMenu, InTravelMenu);
    P_GET_STR(InArgs);
    P_FINISH;
    CallMenu(InTravelMenu, InArgs);
}

// 0x0023e276
void AMenuBase::execGetAppTime(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    *(FLOAT*)Result = appSeconds();
}

// 0x0023ffb2
void AMenuBase::execHandleInputBack(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (bAcceptInput)
        CloseMenu();
}


UBOOL AMenuBase::IsMenuClass(const UStructProperty* Prop, FName StructName)
{
    for (UStruct* Struct = Prop->Struct; Struct; Struct = Struct->SuperField)
        if (Struct->GetFName() == StructName)
            return 1;
    return 0;
}

UBOOL AMenuBase::IsMenuClass(const FMenuWidgetBase* Widget, FName StructName) const
{
    UStructProperty* Prop = FindStructProperty(Widget);
    return Prop ? IsMenuClass(Prop, StructName) : 0;
}

UStructProperty* AMenuBase::FindStructProperty(UStructProperty* Prop, void* Data, const FMenuWidgetBase* Widget)
{
    if (Data == Widget)
        return Prop;
    for (TFieldIterator<UProperty> It(Prop->Struct); It; ++It)
    {
        if (It->IsA(UStructProperty::StaticClass()))
        {
            UStructProperty* Sub = CastChecked<UStructProperty>(*It);
            for (INT i = 0; i < Sub->ArrayDim; i++)
            {
                UStructProperty* Found = FindStructProperty(Sub, (BYTE*)Data + Sub->Offset + i * Sub->GetElementSize(), Widget);
                if (Found)
                    return Found;
            }
        }
        else if (It->IsA(UArrayProperty::StaticClass()))
        {
            UArrayProperty* Array = CastChecked<UArrayProperty>(*It);
            if (!Array->Inner->IsA(UStructProperty::StaticClass()))
                continue;
            UStructProperty* Inner = CastChecked<UStructProperty>(Array->Inner);
            for (INT i = 0; i < Array->ArrayDim; i++)
            {
                FArray* Items = (FArray*)((BYTE*)Data + Array->Offset + i * Array->GetElementSize());
                for (INT j = 0; j < Items->Num(); j++)
                {
                    UStructProperty* Found = FindStructProperty(Inner, (BYTE*)Items->GetData() + j * Inner->GetElementSize(), Widget);
                    if (Found)
                        return Found;
                }
            }
        }
    }
    return NULL;
}

UStructProperty* AMenuBase::FindStructProperty(const FMenuWidgetBase* Widget) const
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop)
            continue;
        for (INT i = 0; i < Prop->ArrayDim; i++)
        {
            UStructProperty* Found = FindStructProperty(Prop, (BYTE*)this + Prop->Offset + i * Prop->GetElementSize(), Widget);
            if (Found)
                return Found;
        }
    }
    GLog->Logf(NAME_Error, TEXT("Can't find foreign widgets!"));
    return NULL;
}

UBOOL AMenuBase::ContainsWidget(UStructProperty* Prop, void* Data, const FMenuWidgetBase* Widget)
{
    if (Data == Widget)
        return 1;
    for (TFieldIterator<UProperty> It(Prop->Struct); It; ++It)
    {
        if (It->IsA(UStructProperty::StaticClass()))
        {
            UStructProperty* Sub = CastChecked<UStructProperty>(*It);
            for (INT i = 0; i < Sub->ArrayDim; i++)
                if (ContainsWidget(Sub, (BYTE*)Data + Sub->Offset + i * Sub->GetElementSize(), Widget))
                    return 1;
        }
        else if (It->IsA(UArrayProperty::StaticClass()))
        {
            UArrayProperty* Array = CastChecked<UArrayProperty>(*It);
            if (!Array->Inner->IsA(UStructProperty::StaticClass()))
                continue;
            UStructProperty* Inner = CastChecked<UStructProperty>(Array->Inner);
            for (INT i = 0; i < Array->ArrayDim; i++)
            {
                FArray* Items = (FArray*)((BYTE*)Data + Array->Offset + i * Array->GetElementSize());
                for (INT j = 0; j < Items->Num(); j++)
                    if (ContainsWidget(Inner, (BYTE*)Items->GetData() + j * Inner->GetElementSize(), Widget))
                        return 1;
            }
        }
    }
    return 0;
}

FMenuWidgetBase* AMenuBase::FindContainingWidget(const FMenuWidgetBase* Widget) const
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        if (It->Category == FName(NAME_MenuDefault))
            continue;
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop)
            continue;
        for (INT i = 0; i < Prop->ArrayDim; i++)
        {
            BYTE* Data = (BYTE*)this + Prop->Offset + i * Prop->GetElementSize();
            if (ContainsWidget(Prop, Data, Widget))
                return (FMenuWidgetBase*)Data;
        }
    }
    GLog->Logf(NAME_Error, TEXT("Can't find foreign widgets!"));
    return NULL;
}

FMenuWidgetBase* AMenuBase::FindWidget(FName WidgetName) const
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        if (It->GetFName() != WidgetName)
            continue;
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (Prop && IsMenuClass(Prop, FName(NAME_MenuWidgetBase)))
            return (FMenuWidgetBase*)((BYTE*)this + Prop->Offset);
        GLog->Logf(NAME_Error, TEXT("FindStructProperty() -- %s is not a MenuWidgetBase!"), *WidgetName);
        return NULL;
    }
    GLog->Logf(NAME_Error, TEXT("FindStructProperty() find widget %s!"), *WidgetName);
    return NULL;
}

UProperty* AMenuBase::FindSubProp(UStructProperty* Prop, FName PropName)
{
    for (TFieldIterator<UProperty> It(Prop->Struct); It; ++It)
        if (It->GetFName() == PropName)
            return *It;
    return NULL;
}

UFunction* AMenuBase::FindCallback(FName Callback, FName EventName, FName PropName)
{
    if (Callback != NAME_None)
    {
        if (UFunction* Function = FindFunctionGlobal(Callback))
            return Function;
        GLog->Logf(NAME_Error, TEXT("Couldn't find menu callback event %s"), *Callback);
    }
    if (EventName != NAME_None && PropName != NAME_None)
    {
        FString Name = FString::Printf(TEXT("%s%s"), *PropName, *EventName);
        if (UFunction* Function = FindFunctionGlobal(FName(*Name, FNAME_Add)))
            return Function;
    }
    return NULL;
}

UBOOL AMenuBase::DispatchCallback(FName Callback, FName EventName, FName PropName, INT ContextID)
{
    UFunction* Function = FindCallback(Callback, EventName, PropName);
    if (Function)
        ProcessEvent(Function, &ContextID);
    return Function != NULL;
}

void AMenuBase::DeSelectCheckbox(FMenuCheckBox* CheckBox, FName PropName, const FMenuCheckBox* Selected)
{
    if (CheckBox != Selected && CheckBox->Group == Selected->Group && CheckBox->bSelected)
    {
        CheckBox->bSelected = 0;
        DispatchCallback(CheckBox->OnToggle, FName(TEXT("OnToggle"), FNAME_Add), PropName, CheckBox->ContextID);
    }
}

void AMenuBase::DeSelectCheckboxes(UStruct* Struct, BYTE* Data, FMenuCheckBox* Selected)
{
    for (TFieldIterator<UProperty> It(Struct); It; ++It)
    {
        if (It->Category == FName(NAME_MenuDefault))
            continue;
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop)
            continue;
        if (IsMenuClass(Prop, FName(NAME_MenuCheckBox)))
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
                DeSelectCheckbox((FMenuCheckBox*)(Data + Prop->Offset + i * Prop->GetElementSize()), Prop->GetFName(), Selected);
        }
        else
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
                DeSelectCheckboxes(Prop->Struct, Data + Prop->Offset + i * Prop->GetElementSize(), Selected);
        }
    }
}

UBOOL AMenuBase::DispatchCallback(FName Callback, FName EventName, FName PropName, FName Parm)
{
    UFunction* Function = FindCallback(Callback, EventName, PropName);
    if (Function)
        ProcessEvent(Function, &Parm);
    return Function != NULL;
}

FString AMenuBase::RetrieveLocalizedKeyName(INT Key)
{
    return Cast<UGameEngine>(GEngine)->GetLocalizedKeyName((BYTE)Key);
}

// 0x00239f6b
void AMenuBase::execRetrieveLocalizedKeyName(FFrame& Stack, RESULT_DECL)
{
    P_GET_INT(Key);
    P_FINISH;
    *(FString*)Result = RetrieveLocalizedKeyName(Key);
}

void AMenuBase::SetMousePos(INT X, INT Y)
{
    APlayerController* PC = Cast<APlayerController>(Owner);
    if (!PC || !PC->Player)
        return;
    FStringOutputDevice Out;
    PC->Player->Exec(*FString::Printf(TEXT("SETMOUSE %d %d"), X, Y), Out);
    if (Out.Len())
        GLog->Logf(NAME_Error, TEXT("Couldn't set mouse: %s"), *Out);
    MouseX = (FLOAT)X;
    MouseY = (FLOAT)Y;
    // pc 0x1070eb70: the widget under the moved mouse takes the focus
    if (GIsPCRelease)
        HandleMouseMove(1);
}

// 0x0023faa9. whether the two areas share any horizontal span.
static UBOOL OverlapsX(const FMenuActiveWidget* A, const FMenuActiveWidget* B)
{
    const FFloatBox& a = A->ActiveArea;
    const FFloatBox& b = B->ActiveArea;
    return (a.X1 >= b.X1 && b.X2 >= a.X1) || (a.X2 >= b.X1 && b.X2 >= a.X2)
        || (b.X1 >= a.X1 && a.X2 >= b.X1) || (b.X2 >= a.X1 && a.X2 >= b.X2);
}

// 0x0023fb07. whether the two areas share any vertical span.
static UBOOL OverlapsY(const FMenuActiveWidget* A, const FMenuActiveWidget* B)
{
    const FFloatBox& a = A->ActiveArea;
    const FFloatBox& b = B->ActiveArea;
    return (a.Y1 >= b.Y1 && b.Y2 >= a.Y1) || (a.Y2 >= b.Y1 && b.Y2 >= a.Y2)
        || (b.Y1 >= a.Y1 && a.Y2 >= b.Y1) || (b.Y2 >= a.Y1 && a.Y2 >= b.Y2);
}

// picks between Best and Candidate once both lie in the wanted direction: the one lined up with Current, else the nearer
static FMenuActiveWidget* PickCloser(FMenuActiveWidget* Current, FMenuActiveWidget* Best, FMenuActiveWidget* Candidate,
    UBOOL (*Overlaps)(const FMenuActiveWidget*, const FMenuActiveWidget*))
{
    UBOOL CandidateLined = Overlaps(Current, Candidate);
    UBOOL BestLined = Overlaps(Current, Best);
    if (CandidateLined && !BestLined)
        return Candidate;
    if (!CandidateLined && BestLined)
        return Best;
    const FRenderBounds& C = Current->ActiveArea;
    FLOAT CandidateY = C.PosY - Candidate->ActiveArea.PosY, CandidateX = C.PosX - Candidate->ActiveArea.PosX;
    FLOAT BestX = C.PosX - Best->ActiveArea.PosX, BestY = C.PosY - Best->ActiveArea.PosY;
    if (BestY * BestY + BestX * BestX > CandidateY * CandidateY + CandidateX * CandidateX)
        return Candidate;
    return Best;
}

// 0x0023fc0d
static FMenuActiveWidget* NextLeft(FMenuActiveWidget* Current, FMenuActiveWidget* Best, FMenuActiveWidget* Candidate)
{
    if (!(Candidate->ActiveArea.X1 < Current->ActiveArea.X1))
        return Best;
    if (0.01f > Abs(Candidate->ActiveArea.PosX - Current->ActiveArea.PosX))
        return Best;
    if (!(Best->ActiveArea.X1 < Current->ActiveArea.X1))
        return Candidate;
    return PickCloser(Current, Best, Candidate, OverlapsY);
}

// 0x0023fcd3
static FMenuActiveWidget* NextRight(FMenuActiveWidget* Current, FMenuActiveWidget* Best, FMenuActiveWidget* Candidate)
{
    if (!(Current->ActiveArea.X2 < Candidate->ActiveArea.X2))
        return Best;
    if (0.01f > Abs(Candidate->ActiveArea.PosX - Current->ActiveArea.PosX))
        return Best;
    if (!(Current->ActiveArea.X2 < Best->ActiveArea.X2))
        return Candidate;
    return PickCloser(Current, Best, Candidate, OverlapsY);
}

// 0x0023fd99
static FMenuActiveWidget* NextUp(FMenuActiveWidget* Current, FMenuActiveWidget* Best, FMenuActiveWidget* Candidate)
{
    if (!(Candidate->ActiveArea.Y1 < Current->ActiveArea.Y1))
        return Best;
    if (0.01f > Abs(Candidate->ActiveArea.PosY - Current->ActiveArea.PosY))
        return Best;
    if (!(Best->ActiveArea.Y1 < Current->ActiveArea.Y1))
        return Candidate;
    return PickCloser(Current, Best, Candidate, OverlapsX);
}

// 0x0023fe5f
static FMenuActiveWidget* NextDown(FMenuActiveWidget* Current, FMenuActiveWidget* Best, FMenuActiveWidget* Candidate)
{
    if (!(Current->ActiveArea.Y2 < Candidate->ActiveArea.Y2))
        return Best;
    if (0.01f > Abs(Candidate->ActiveArea.PosY - Current->ActiveArea.PosY))
        return Best;
    if (!(Current->ActiveArea.Y2 < Best->ActiveArea.Y2))
        return Candidate;
    return PickCloser(Current, Best, Candidate, OverlapsX);
}

// whether the controller can move focus onto the widget
static UBOOL CanFocus(const FMenuActiveWidget* W)
{
    return !W->bHidden && !W->bDisabled && !W->bIgnoreController;
}

void AMenuBase::FocusOnWidget(FMenuActiveWidget* Widget, UStructProperty* Prop, UBOOL bMoveMouse)
{
    FMenuActiveWidget* Old = WidgetInFocus;
    UStructProperty* OldProp = StructInFocus;
    MouseRepeatDelayCurrent = 0.f;
    if (Old == Widget)
        return;
    if (Old)
    {
        if (Old->bStickyDrawFocus)
            Old->bDrawFocused = 1;
        Old->bHasFocus = 0;
        DispatchCallback(Old->OnBlur, FName(TEXT("OnBlur"), FNAME_Add), OldProp->GetFName(), Old->ContextID);
        if (IsMenuClass(OldProp, FName(NAME_MenuEditBox)))
            OnBlur((FMenuEditBox*)Old, OldProp->GetFName());
        else if (IsMenuClass(OldProp, FName(NAME_MenuBindingBox)))
            OnBlur((FMenuBindingBox*)Old, OldProp->GetFName());
    }
    if (!Widget)
    {
        WidgetInFocus = NULL;
        StructInFocus = NULL;
    }
    else
    {
        AMenuBase* Default = (AMenuBase*)GetClass()->GetDefaultObject();
        HelpTextStateDelays[HelpTextState] = Default->HelpTextStateDelays[HelpTextState];
        HelpTextState = 0;
        if (!Prop)
            Prop = FindStructProperty(Widget);
        Widget->bHasFocus = 1;
        WidgetInFocus = Widget;
        StructInFocus = Prop;
        if (bMoveMouse && !bDeferAutoFocus)
        {
            const FRenderBounds& Area = Widget->ActiveArea;
            if (Area.X1 == 0.f && Area.X2 == 0.f && Area.Y1 == 0.f && Area.Y2 == 0.f)
            {
                bDeferAutoFocus = 1;
                bDeferAutoFocusMouseMove = 1;
            }
            else
            {
                MouseX = (Area.X2 + Area.X1) * CanvasSizeX * 0.5f;
                MouseY = (Area.Y2 + Area.Y1) * CanvasSizeY * 0.5f;
                // edit boxes put the cursor near their right end
                if (IsMenuClass(Widget, FName(NAME_MenuEditBox)))
                    MouseX += (Area.X2 - Area.X1) * CanvasSizeX * 0.45f;
                SetMousePos((INT)MouseX, (INT)MouseY);
            }
        }
        DispatchCallback(Widget->OnFocus, FName(TEXT("OnFocus"), FNAME_Add), Prop->GetFName(), Widget->ContextID);
        if (IsMenuClass(Prop, FName(NAME_MenuEditBox)))
            OnFocus((FMenuEditBox*)Widget, Prop->GetFName());
        else if (IsMenuClass(Prop, FName(NAME_MenuBindingBox)))
            OnFocus((FMenuBindingBox*)Widget, Prop->GetFName());
    }
    eventOnFocusChange();
}

void AMenuBase::FocusOnSomething()
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        if (It->Category == FName(NAME_MenuDefault))
            continue;
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop)
            continue;
        if (IsMenuClass(Prop, FName(NAME_MenuActiveWidget)))
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
            {
                FMenuActiveWidget* W = (FMenuActiveWidget*)((BYTE*)this + Prop->Offset + i * Prop->GetElementSize());
                if (CanFocus(W))
                {
                    FocusOnWidget(W, Prop, 1);
                    return;
                }
            }
        }
        else if (IsMenuClass(Prop, FName(NAME_MenuStringList)))
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
            {
                FMenuStringList* List = (FMenuStringList*)((BYTE*)this + Prop->Offset + i * Prop->GetElementSize());
                for (INT j = 0; j < List->Items.Num(); j++)
                {
                    if (CanFocus(&List->Items[j]))
                    {
                        FocusOnWidget(&List->Items[j], NULL, 1);
                        return;
                    }
                }
            }
        }
    }
    FocusOnWidget(NULL, NULL, 1);
}

void AMenuBase::FocusOnNextWidget(UStruct* Struct, BYTE* Data,
    FMenuActiveWidget* (*Compare)(FMenuActiveWidget*, FMenuActiveWidget*, FMenuActiveWidget*),
    FMenuActiveWidget* Current, FMenuActiveWidget*& Best, UStructProperty*& BestProp, FMenuCheckBox*& BestCheck)
{
    for (TFieldIterator<UProperty> It(Struct); It; ++It)
    {
        if (It->Category == FName(NAME_MenuDefault))
            continue;
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop)
            continue;
        if (IsMenuClass(Prop, FName(NAME_MenuActiveWidget)))
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
            {
                FMenuActiveWidget* W = (FMenuActiveWidget*)(Data + Prop->Offset + i * Prop->GetElementSize());
                if (!CanFocus(W) || W == Current)
                    continue;
                Best = Compare(Current, Best, W);
                if (Best == W)
                {
                    BestProp = Prop;
                    if (IsMenuClass(Best, FName(NAME_MenuCheckBox)))
                        BestCheck = (FMenuCheckBox*)W;
                }
            }
        }
        else if (IsMenuClass(Prop, FName(NAME_MenuStringList)))
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
            {
                FMenuStringList* List = (FMenuStringList*)(Data + Prop->Offset + i * Prop->GetElementSize());
                for (INT j = 0; j < List->Items.Num(); j++)
                {
                    FMenuActiveWidget* W = &List->Items[j];
                    if (!CanFocus(W) || W == Current)
                        continue;
                    Best = Compare(Current, Best, W);
                    if (Best == W)
                        BestProp = NULL;
                }
            }
        }
        else
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
                FocusOnNextWidget(Prop->Struct, Data + Prop->Offset + i * Prop->GetElementSize(), Compare, Current, Best, BestProp, BestCheck);
        }
    }
}

void AMenuBase::FocusOnNextWidget(FMenuActiveWidget* (*Compare)(FMenuActiveWidget*, FMenuActiveWidget*, FMenuActiveWidget*),
    FMenuActiveWidget* (*Fallback)(FMenuActiveWidget*, FMenuActiveWidget*, FMenuActiveWidget*))
{
    UStructProperty* BestProp = NULL;
    FMenuCheckBox* BestCheck = NULL;
    FMenuActiveWidget* Current = WidgetInFocus;
    FMenuActiveWidget* Best = Current;
    if (!Current)
    {
        FocusOnSomething();
        return;
    }
    FocusOnNextWidget(GetClass(), (BYTE*)this, Compare, Current, Best, BestProp, BestCheck);
    FMenuCheckBox* CurrentCheck = IsMenuClass(StructInFocus, FName(NAME_MenuCheckBox)) ? (FMenuCheckBox*)WidgetInFocus : NULL;
    // moving into a radio group lands on its selected box
    if (BestCheck && BestCheck->Group != NAME_None && (!CurrentCheck || CurrentCheck->Group != BestCheck->Group))
    {
        for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
        {
            if (It->Category == FName(NAME_MenuDefault))
                continue;
            UStructProperty* Prop = Cast<UStructProperty>(*It);
            if (!Prop || !IsMenuClass(Prop, FName(NAME_MenuCheckBox)))
                continue;
            for (INT i = 0; i < Prop->ArrayDim; i++)
            {
                FMenuCheckBox* Box = (FMenuCheckBox*)((BYTE*)this + Prop->Offset + i * Prop->GetElementSize());
                if (!Box->bHidden && !Box->bDisabled && Box->Group == BestCheck->Group && Box->bSelected)
                {
                    BestProp = Prop;
                    Best = Box;
                }
            }
        }
    }
    if (Best == Current)
    {
        BestProp = NULL;
        BestCheck = NULL;
        FocusOnNextWidget(GetClass(), (BYTE*)this, Fallback, Best, Best, BestProp, BestCheck);
        if (Best == Current)
            return;
        FMenuActiveWidget* Last;
        do
        {
            Last = Best;
            BestProp = NULL;
            BestCheck = NULL;
            FocusOnNextWidget(GetClass(), (BYTE*)this, Fallback, Best, Best, BestProp, BestCheck);
        } while (Best != Last);
    }
    FocusOnWidget(Best, BestProp, 1);
}

void AMenuBase::OnBlur(FMenuEditBox* EditBox, FName PropName)
{
    bRawKeyboardInput = 0;
    if (EditBox->MinLength > 0 && EditBox->Focused.Text.Len() < EditBox->MinLength)
    {
        EditBox->Blurred.Text = EditBox->TextBackup;
        EditBox->Focused.Text = EditBox->TextBackup;
    }
}

void AMenuBase::OnBlur(FMenuBindingBox* BindingBox, FName PropName)
{
    if (BindingBox->bSelected)
    {
        bRawKeyboardInput = 0;
        BindingBox->bSelected = 0;
        FString KeyName = Cast<UGameEngine>(GEngine)->GetLocalizedKeyName((BYTE)BindingBox->CurrentKey);
        BindingBox->Blurred.Text = KeyName;
        BindingBox->Focused.Text = KeyName;
    }
}

void AMenuBase::OnFocus(FMenuEditBox* EditBox, FName PropName)
{
    bRawKeyboardInput = 1;
    EditBox->TextBackup = EditBox->Blurred.Text;
}

void AMenuBase::OnFocus(FMenuBindingBox* BindingBox, FName PropName)
{
    DispatchCallback(BindingBox->OnAnim, FName(TEXT("OnAnim"), FNAME_Add), PropName, BindingBox->AnimationName);
}

void AMenuBase::SelectWidget(FMenuBindingBox* BindingBox, FName PropName)
{
    bRawKeyboardInput = 1;
    if (!BindingBox->bSelected)
    {
        BindingBox->bSelected = 1;
        BindingBox->Blurred.Text.GetCharArray().Empty();
        BindingBox->Focused.Text.GetCharArray().Empty();
    }
    else
        BindingBox->bSelected = 0;
}

// the xbox steps a widget parameter with no local copy and takes the address of the variable it names
#define P_GET_WIDGET(Type, Var) \
    GPropAddr = NULL; \
    Stack.Step(Stack.Object, NULL); \
    if (GPropObject) \
        GPropObject->NetDirty(GProperty); \
    Type* Var = (Type*)GPropAddr;

void AMenuBase::SelectWidget(FMenuCheckBox* CheckBox, FName PropName)
{
    if (CheckBox->Group == NAME_None)
    {
        CheckBox->bSelected = !CheckBox->bSelected;
        DispatchCallback(CheckBox->OnToggle, FName(TEXT("OnToggle"), FNAME_Add), PropName, CheckBox->ContextID);
    }
    else if (!CheckBox->bSelected)
    {
        CheckBox->bSelected = 1;
        DispatchCallback(CheckBox->OnToggle, FName(TEXT("OnToggle"), FNAME_Add), PropName, CheckBox->ContextID);
        DeSelectCheckboxes(GetClass(), (BYTE*)this, CheckBox);
    }
    DispatchCallback(CheckBox->OnSelect, FName(TEXT("OnSelect"), FNAME_Add), PropName, CheckBox->ContextID);
    eventOnSelectionChange();
}

void AMenuBase::SelectWidget(FMenuScrollBar* ScrollBar, FName PropName)
{
    // grabbing the thumb remembers where on it the mouse went down
    if (!ScrollBar->bSelected)
    {
        ScrollBar->ClickX = ScrollBar->Blurred.PosX - MouseX / CanvasSizeX;
        ScrollBar->ClickY = ScrollBar->Blurred.PosY - MouseY / CanvasSizeY;
    }
    SelectWidget((FMenuCheckBox*)ScrollBar, PropName);
}

void AMenuBase::SelectWidget(FMenuButtonEnum* ButtonEnum, FName PropName)
{
    if (ButtonEnum->Items.Num() && LastInputSource != 1)
        DispatchCallback(ButtonEnum->OnSelect, FName(TEXT("OnSelect"), FNAME_Add), PropName, ButtonEnum->ContextID);
}

void AMenuBase::SelectWidget(FMenuEditBox* EditBox, FName PropName)
{
    DispatchCallback(EditBox->OnSelect, FName(TEXT("OnSelect"), FNAME_Add), PropName, EditBox->ContextID);
    // the pc (0x10710000) types into the box from the keyboard, so it opens no virtual keyboard. unless a click
    // selected the box, the focus moves on to the next widget in any direction.
    if (GIsPCRelease)
    {
        if (LastInputSource == 1)
            return;
        FMenuActiveWidget* Old = WidgetInFocus;
        FocusOnNextWidget(NextDown, NextUp);
        if (Old == WidgetInFocus)
            FocusOnNextWidget(NextRight, NextLeft);
        if (Old == WidgetInFocus)
            FocusOnNextWidget(NextLeft, NextRight);
        if (Old == WidgetInFocus)
            FocusOnNextWidget(NextUp, NextDown);
        return;
    }
    AMenuVirtualKeyboard* Keyboard = Cast<AMenuVirtualKeyboard>(XLevel->SpawnActor(VirtualKeyboardClass));
    if (!Keyboard)
    {
        GLog->Logf(NAME_Error, TEXT("Couldn't spawn keyboard <%s>"), VirtualKeyboardClass->GetName());
        return;
    }
    Keyboard->SetEditBox(EditBox);
    OverlayMenu(Keyboard, FString(TEXT("")));
}

void AMenuBase::SelectWidget(FMenuActiveWidget* Widget, UStructProperty* Prop)
{
    if (!Prop)
        Prop = FindStructProperty(Widget);
    if (IsMenuClass(Prop, FName(NAME_MenuScrollBar)))
        SelectWidget((FMenuScrollBar*)Widget, Prop->GetFName());
    else if (IsMenuClass(Prop, FName(NAME_MenuCheckBox)))
        SelectWidget((FMenuCheckBox*)Widget, Prop->GetFName());
    else if (IsMenuClass(Prop, FName(NAME_MenuButtonEnum)))
        SelectWidget((FMenuButtonEnum*)Widget, Prop->GetFName());
    else if (IsMenuClass(Prop, FName(NAME_MenuEditBox)))
        SelectWidget((FMenuEditBox*)Widget, Prop->GetFName());
    else if (IsMenuClass(Prop, FName(NAME_MenuBindingBox)))
        SelectWidget((FMenuBindingBox*)Widget, Prop->GetFName());
    else
        DispatchCallback(Widget->OnSelect, FName(TEXT("OnSelect"), FNAME_Add), Prop->GetFName(), Widget->ContextID);
    // a click can also grab a sticky scroll area
    FMenuScrollArea* Area;
    FName AreaName;
    FindActiveScrollArea(MouseX / CanvasSizeX, MouseY / CanvasSizeY, Area, AreaName, 1);
}

UBOOL AMenuBase::FindActiveScrollArea(FLOAT X, FLOAT Y, FMenuScrollArea*& Area, FName& PropName, UBOOL bClick)
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        if (It->Category == FName(NAME_MenuDefault))
            continue;
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop || !IsMenuClass(Prop, FName(NAME_MenuScrollArea)))
            continue;
        // first an area that already holds the scroll focus, then one under the point
        for (INT Pass = 0; Pass < 2; Pass++)
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
            {
                FMenuScrollArea* A = (FMenuScrollArea*)((BYTE*)this + Prop->Offset + i * Prop->GetElementSize());
                if (Pass == 0)
                {
                    if (A->bScrollFocus)
                    {
                        if (!bClick)
                        {
                            Area = A;
                            PropName = Prop->GetFName();
                            return 1;
                        }
                        A->bScrollFocus = 0;
                    }
                }
                else if ((bClick || !A->bStickyScrollFocus) && A->X1 <= X && X <= A->X2 && A->Y1 <= Y && Y <= A->Y2)
                {
                    Area = A;
                    PropName = Prop->GetFName();
                    if (A->bStickyScrollFocus)
                        A->bScrollFocus = 1;
                    return 1;
                }
            }
        }
    }
    return 0;
}

void AMenuVirtualKeyboard::SetEditBox(FMenuEditBox* EditBox)
{
    pEditBox = EditBox;
    InputText.Text = EditBox->Blurred.Text;
    MaxLength = EditBox->MaxLength;
    MinLength = EditBox->MinLength;
    bNoDigits = EditBox->FilterMode == 1;
    bNoSpaces = EditBox->bNoSpaces;
}

// 0x00242de5
void AMenuVirtualKeyboard::execUpdateEditBox(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (pEditBox)
    {
        pEditBox->Blurred.Text = InputText.Text;
        pEditBox->Focused.Text = InputText.Text;
    }
}

// 0x002422b7
void AMenuBase::execFocusOnWidget(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuActiveWidget, Widget);
    P_FINISH;
    if (Widget->bHidden)
        GLog->Logf(NAME_Error, TEXT("Can't focus on hidden widgets!"));
    else if (Widget->bDisabled)
        GLog->Logf(NAME_Error, TEXT("Can't focus on disabled widgets!"));
    else
        FocusOnWidget(Widget, NULL, 1);
}

// 0x00242c76
void AMenuBase::execFocusOnNothing(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    FocusOnWidget(NULL, NULL, 0);
}

// 0x00242ca9
void AMenuBase::execSelectWidget(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuActiveWidget, Widget);
    P_FINISH;
    if (Widget->bHidden)
        GLog->Logf(NAME_Error, TEXT("Can't select hidden widgets!"));
    else if (Widget->bDisabled)
        GLog->Logf(NAME_Error, TEXT("Can't select disabled widgets!"));
    else
        SelectWidget(Widget, (UStructProperty*)NULL);
}

// 0x00241c2d
void AMenuBase::execHandleInputLeft(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (!bAcceptInput)
        return;
    if (FMenuActiveWidget* W = WidgetInFocus)
    {
        FName PropName = StructInFocus ? StructInFocus->GetFName() : FName(NAME_None);
        if (DispatchCallback(W->OnLeft, FName(TEXT("OnLeft"), FNAME_Add), PropName, W->ContextID))
            return;
        if (IsMenuClass(W, FName(NAME_MenuButtonEnum)))
        {
            FMenuButtonEnum* E = (FMenuButtonEnum*)W;
            if (!E->Items.Num())
                return;
            PlaySound(SoundOnFocus, 1.f, 1.f);
            if (!E->bNoWrap)
            {
                if (--E->Current < 0)
                    E->Current = E->Items.Num() - 1;
            }
            else if (E->Current > 0)
                E->Current--;
            return;
        }
    }
    FocusOnNextWidget(NextLeft, NextRight);
}

// 0x00241d26
void AMenuBase::execHandleInputRight(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (!bAcceptInput)
        return;
    if (FMenuActiveWidget* W = WidgetInFocus)
    {
        FName PropName = StructInFocus ? StructInFocus->GetFName() : FName(NAME_None);
        if (DispatchCallback(W->OnRight, FName(TEXT("OnRight"), FNAME_Add), PropName, W->ContextID))
            return;
        if (IsMenuClass(W, FName(NAME_MenuButtonEnum)))
        {
            FMenuButtonEnum* E = (FMenuButtonEnum*)W;
            if (!E->Items.Num())
                return;
            PlaySound(SoundOnFocus, 1.f, 1.f);
            if (E->bNoWrap)
            {
                if (E->Current < E->Items.Num() - 1)
                    E->Current++;
            }
            else
                E->Current = (E->Current + 1) % E->Items.Num();
            return;
        }
    }
    FocusOnNextWidget(NextRight, NextLeft);
}

void AMenuBase::FocusOnNothing()
{
    FocusOnWidget(NULL, NULL, 0);
}

UBOOL AMenuBase::DispatchCallback(FName Callback, FName EventName, FName PropName, const FString& Parm)
{
    UFunction* Function = FindCallback(Callback, EventName, PropName);
    if (Function)
    {
        FString Parms = Parm;
        ProcessEvent(Function, &Parms);
    }
    return Function != NULL;
}

FString AMenuBase::GetKeyName(BYTE Key)
{
    FStringOutputDevice Out;
    XLevel->Engine->Client->Viewports[0]->Exec(*FString::Printf(TEXT("KEYNAME %d"), Key), Out);
    return FString(*Out);
}

FString AMenuBase::GetKeyAlias(const TCHAR* KeyName)
{
    FStringOutputDevice Out;
    XLevel->Engine->Client->Viewports[0]->Exec(*FString::Printf(TEXT("KEYBINDING %s"), KeyName), Out);
    return FString(*Out);
}

void AMenuBase::BindKey(const TCHAR* KeyName, const TCHAR* Alias)
{
    FStringOutputDevice Out;
    // unbind every key that already runs this alias
    for (INT Key = 0; Key < 255; Key++)
    {
        FString Name = GetKeyName((BYTE)Key);
        if (!Name.Len())
            continue;
        FString Current = GetKeyAlias(*Name);
        if (Current.Len() && !(Current != Alias))
            XLevel->Engine->Client->Viewports[0]->Exec(*FString::Printf(TEXT("SET INPUT %s"), *Name), Out);
    }
    XLevel->Engine->Client->Viewports[0]->Exec(*FString::Printf(TEXT("SET INPUT %s %s"), KeyName, Alias), Out);
}

void AMenuBase::UpdateBindingBoxes(FMenuBindingBox* Changed)
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop || !IsMenuClass(Prop, FName(NAME_MenuBindingBox)))
            continue;
        for (INT i = 0; i < Prop->ArrayDim; i++)
        {
            FMenuBindingBox* Box = (FMenuBindingBox*)((BYTE*)this + Prop->Offset + i * Prop->GetElementSize());
            if (Box == Changed || Box->CurrentKey != Changed->CurrentKey)
                continue;
            // the xbox takes the name before clearing the key
            FString KeyName = Cast<UGameEngine>(GEngine)->GetLocalizedKeyName((BYTE)Box->CurrentKey);
            Box->CurrentKey = 0;
            Box->Blurred.Text = KeyName;
            Box->Focused.Text = KeyName;
        }
    }
}

// whether the character is a letter, counting the accented latin-1 letters the xbox font has
static UBOOL IsMenuLetter(BYTE Key)
{
    SBYTE c = (SBYTE)Key;
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
        || (c >= -0x20 && c <= -0x11) || (c >= -0xf && c <= -10) || (c >= -8 && c <= -3)
        || (c >= -0x40 && c <= -0x31) || (c >= -0x2f && c <= -0x2a) || (c >= -0x28 && c <= -0x23)
        || Key == 0x9a || Key == 0x9e || Key == 0xde || Key == 0x8a || Key == 0x8e || Key == 0xfe;
}

UBOOL AMenuBase::HandleInputKey(FMenuEditBox* EditBox, FName PropName, BYTE Key)
{
    if (Key < 0x20 && Key != 8)
        return 0;
    INT Len = EditBox->Blurred.Text.Len();
    if (Key == 8)
    {
        if (Len > 0)
        {
            EditBox->Blurred.Text = EditBox->Blurred.Text.Left(Len - 1);
            EditBox->Focused.Text = EditBox->Blurred.Text;
        }
    }
    else if (EditBox->MaxLength == 0 || Len < EditBox->MaxLength)
    {
        SBYTE c = (SBYTE)Key;
        UBOOL IsDigit = c >= '0' && c <= '9';
        // filter modes: 1 no digits, 2 no letters, 3 only letters, digits and spaces
        if ((!EditBox->bNoSpaces || !isspace(Key))
            && (EditBox->FilterMode != 1 || !IsDigit)
            && (EditBox->FilterMode != 2 || !IsMenuLetter(Key))
            && (EditBox->FilterMode != 3 || IsMenuLetter(Key) || IsDigit || isspace(Key)))
        {
            TCHAR Ch[2] = { (TCHAR)Key, 0 };
            EditBox->Blurred.Text += Ch;
            EditBox->Focused.Text = EditBox->Blurred.Text;
        }
    }
    return 1;
}

UBOOL AMenuBase::HandleInputKeyRaw(FMenuScrollArea* Area, FName PropName, BYTE Key)
{
    switch (Key)
    {
    case 0x21: // page up
    case 0x22: // page down
        if (!DispatchCallback(Key == 0x21 ? Area->OnScrollPageUp : Area->OnScrollPageDown,
                FName(Key == 0x21 ? TEXT("OnScrollPageUp") : TEXT("OnScrollPageDown"), FNAME_Add), PropName, -1))
            return 0;
        FocusOnWidget(NULL, NULL, 0);
        bDeferAutoFocus = 1;
        bDeferAutoFocusMouseMove = 0;
        return 1;
    case 0x23: // end
        return DispatchCallback(Area->OnScrollBottom, FName(TEXT("OnScrollBottom"), FNAME_Add), PropName, -1);
    case 0x24: // home
        return DispatchCallback(Area->OnScrollTop, FName(TEXT("OnScrollTop"), FNAME_Add), PropName, -1);
    }
    if (Key < 'A' || Key > 'Z')
        return 0;
    // letters build a queue the script can jump to
    KeyQueueTimeout = ((AMenuBase*)GetClass()->GetDefaultObject())->KeyQueueTimeout;
    KeyQueue += FString::Printf(TEXT("%c"), Key);
    return DispatchCallback(Area->OnScrollKey, FName(TEXT("OnScrollKey"), FNAME_Add), PropName, KeyQueue);
}

UBOOL AMenuBase::HandleInputKeyRaw(FMenuEditBox* EditBox, FName PropName, BYTE Key)
{
    if (Key == 0x1b) // escape
    {
        DispatchCallback(FName(TEXT("HandleInputBack"), FNAME_Add), FName(NAME_None), FName(NAME_None), -1);
        return 1;
    }
    if (Key != 0x0d) // enter
        return 0;
    if (!DispatchCallback(EditBox->OnSelect, FName(TEXT("OnSelect"), FNAME_Add), PropName, EditBox->ContextID))
    {
        // move on to the next widget in any direction
        FMenuActiveWidget* Old = WidgetInFocus;
        FocusOnNextWidget(NextDown, NextUp);
        if (Old == WidgetInFocus)
            FocusOnNextWidget(NextRight, NextLeft);
        if (Old == WidgetInFocus)
            FocusOnNextWidget(NextLeft, NextRight);
        if (Old == WidgetInFocus)
            FocusOnNextWidget(NextUp, NextDown);
    }
    return 1;
}

UBOOL AMenuBase::HandleInputKeyRaw(FMenuBindingBox* BindingBox, FName PropName, BYTE Key)
{
    FString Name;
    if (!BindingBox->bSelected)
        return 0;
    Name = GetKeyName(Key);
    if (!Name.Len())
        GLog->Logf(NAME_Error, TEXT("Can't decipher key 0x%02X for binding"), Key);
    else if (Key == 0xff)
        GLog->Logf(NAME_Error, TEXT("Can't localize key 0x%02X for binding"), Key);
    else
    {
        BindingBox->CurrentKey = Key;
        BindKey(*Name, *BindingBox->Alias);
        UpdateBindingBoxes(BindingBox);
    }
    FString KeyName = Cast<UGameEngine>(GEngine)->GetLocalizedKeyName((BYTE)BindingBox->CurrentKey);
    BindingBox->Blurred.Text = KeyName;
    BindingBox->Focused.Text = KeyName;
    BindingBox->bSelected = 0;
    bRawKeyboardInput = 0;
    DispatchCallback(BindingBox->OnSelect, FName(TEXT("OnSelect"), FNAME_Add), PropName, BindingBox->ContextID);
    return 1;
}

// 0x002414c3
void AMenuBase::execHandleInputKey(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(Key);
    P_FINISH;
    if (bAcceptInput)
    {
        if (WidgetInFocus && IsMenuClass(StructInFocus, FName(NAME_MenuEditBox))
            && HandleInputKey((FMenuEditBox*)WidgetInFocus, StructInFocus ? StructInFocus->GetFName() : FName(NAME_None), Key))
        {
            *(DWORD*)Result = 1;
            return;
        }
        if (DefaultFocusWidget && IsMenuClass(DefaultFocusStruct, FName(NAME_MenuEditBox))
            && HandleInputKey((FMenuEditBox*)DefaultFocusWidget, DefaultFocusStruct ? DefaultFocusStruct->GetFName() : FName(NAME_None), Key))
        {
            *(DWORD*)Result = 1;
            return;
        }
    }
    *(DWORD*)Result = 0;
}

// 0x0024279e
void AMenuBase::execHandleInputKeyRaw(FFrame& Stack, RESULT_DECL)
{
    P_GET_BYTE(Key);
    P_FINISH;
    if (bAcceptInput)
    {
        FMenuScrollArea* Area = NULL;
        FName AreaName;
        if (FindActiveScrollArea(MouseX / CanvasSizeX, MouseY / CanvasSizeY, Area, AreaName, 0)
            && HandleInputKeyRaw(Area, AreaName, Key))
        {
            *(DWORD*)Result = 1;
            return;
        }
        // the focused widget, then the default one
        for (INT Pass = 0; Pass < 2; Pass++)
        {
            FMenuActiveWidget* W = Pass == 0 ? WidgetInFocus : DefaultFocusWidget;
            UStructProperty* Prop = Pass == 0 ? StructInFocus : DefaultFocusStruct;
            if (!W)
                continue;
            FName PropName = Prop ? Prop->GetFName() : FName(NAME_None);
            if (IsMenuClass(Prop, FName(NAME_MenuBindingBox)) && HandleInputKeyRaw((FMenuBindingBox*)W, PropName, Key))
            {
                *(DWORD*)Result = 1;
                return;
            }
            if (IsMenuClass(Prop, FName(NAME_MenuEditBox)) && HandleInputKeyRaw((FMenuEditBox*)W, PropName, Key))
            {
                *(DWORD*)Result = 1;
                return;
            }
        }
    }
    *(DWORD*)Result = 0;
}

// 0x002425d3, shared with execHandleInputStart
void AMenuBase::execHandleInputSelect(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (bAcceptInput && WidgetInFocus)
        SelectWidget(WidgetInFocus, StructInFocus);
}

// 0x002425d3
void AMenuBase::execHandleInputStart(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (bAcceptInput && WidgetInFocus)
        SelectWidget(WidgetInFocus, StructInFocus);
}

// 0x00241e36
void AMenuBase::execHandleInputUp(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (!bAcceptInput)
        return;
    FMenuActiveWidget* W = WidgetInFocus;
    UStructProperty* Prop = StructInFocus;
    if (W)
    {
        // string list items carry MenuStringList in OnUp and scroll their list
        if (W->OnUp != FName(NAME_MenuStringList))
        {
            if (DispatchCallback(W->OnUp, FName(TEXT("OnUp"), FNAME_Add), Prop ? Prop->GetFName() : FName(NAME_None), W->ContextID))
                return;
        }
        else
        {
            FMenuStringList* List = (FMenuStringList*)FindContainingWidget(W);
            INT i = 0;
            while (i < List->Items.Num() && !List->Items[i].bHasFocus)
                i++;
            for (i--; i >= 0; i--)
                if (!List->Items[i].bIgnoreController && List->Items[i].Blurred.Text.Len())
                    break;
            FName PropName = Prop ? Prop->GetFName() : FName(NAME_None);
            if (i < 0)
            {
                DispatchCallback(FName(TEXT("ScrollHitTop"), FNAME_Add), FName(TEXT("ScrollHitTop"), FNAME_Add), PropName,
                    ((FMenuButtonText*)List->Items.GetData())->ContextID);
                return;
            }
            if (i < List->Position)
            {
                List->Position = i;
                LayoutMenuStringList(List);
            }
            FocusOnWidget(&List->Items[i], NULL, 1);
            DispatchCallback(List->OnScroll, FName(TEXT("OnScroll"), FNAME_Add), PropName, List->Items[i].ContextID);
            return;
        }
    }
    FocusOnNextWidget(NextUp, NextDown);
}

// 0x00241ff5
void AMenuBase::execHandleInputDown(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (!bAcceptInput)
        return;
    FMenuActiveWidget* W = WidgetInFocus;
    UStructProperty* Prop = StructInFocus;
    if (W)
    {
        if (W->OnDown != FName(NAME_MenuStringList))
        {
            if (DispatchCallback(W->OnDown, FName(TEXT("OnDown"), FNAME_Add), Prop ? Prop->GetFName() : FName(NAME_None), W->ContextID))
                return;
        }
        else
        {
            FMenuStringList* List = (FMenuStringList*)FindContainingWidget(W);
            INT Num = List->Items.Num();
            INT i = 0;
            while (i < Num && !List->Items[i].bHasFocus)
                i++;
            for (i++; i < Num; i++)
                if (!List->Items[i].bIgnoreController && List->Items[i].Blurred.Text.Len())
                    break;
            FName PropName = Prop ? Prop->GetFName() : FName(NAME_None);
            if (i >= Num)
            {
                DispatchCallback(FName(TEXT("ScrollHitBottom"), FNAME_Add), FName(TEXT("ScrollHitBottom"), FNAME_Add), PropName,
                    ((FMenuButtonText*)List->Items.GetData())[Num - 1].ContextID);
                return;
            }
            if (List->Position + List->DisplayCount - 1 < i)
            {
                List->Position = i - List->DisplayCount + 1;
                LayoutMenuStringList(List);
            }
            FocusOnWidget(&List->Items[i], NULL, 1);
            DispatchCallback(List->OnScroll, FName(TEXT("OnScroll"), FNAME_Add), PropName, List->Items[i].ContextID);
            return;
        }
    }
    FocusOnNextWidget(NextDown, NextUp);
}

void AMenuBase::LayoutMenuStringList(FMenuStringList* List)
{
    INT Focused = -1;
    if (!List->Items.Num())
        return;
    for (INT i = 0; i < List->Items.Num(); i++)
    {
        if (List->Items[i].bHasFocus)
        {
            Focused = i;
            FocusOnNothing();
            break;
        }
    }
    INT Num = List->Items.Num();
    if (Num < List->Position + List->DisplayCount)
        List->Position = Num - List->DisplayCount;
    if (List->Position < 0)
        List->Position = 0;
    INT First = List->Position;
    INT Last = List->DisplayCount - 1 + First;
    if (Num - 1 < Last)
        Last = Num - 1;
    if (Last < First)
        Last = First;
    for (INT i = 0; i < First; i++)
        List->Items[i].bHidden = 1;
    FLOAT Steps = (FLOAT)(List->DisplayCount - 1);
    FLOAT StepX = (List->PosX2 - List->PosX1) / Steps;
    FLOAT StepY = (List->PosY2 - List->PosY1) / Steps;
    INT i = First;
    for (; i <= Last; i++)
    {
        FLOAT X = (FLOAT)(i - First) * StepX + List->PosX1;
        FLOAT Y = (FLOAT)(i - First) * StepY + List->PosY1;
        FMenuButtonText& Item = List->Items[i];
        // the item keeps its text, state and context; the rest comes from the template
        FString BlurredText = Item.Blurred.Text;
        FString FocusedText = Item.Focused.Text;
        INT bIgnoreController = Item.bIgnoreController;
        INT bDisabled = Item.bDisabled;
        INT ContextID = Item.ContextID;
        Item = List->Template;
        Item.Blurred.Text = BlurredText;
        Item.Focused.Text = FocusedText;
        Item.bIgnoreController = bIgnoreController;
        Item.ContextID = ContextID;
        Item.bDisabled = bDisabled;
        Item.Blurred.PosX = X;
        Item.Blurred.PosY = Y;
        Item.Focused.PosX = X;
        Item.Focused.PosY = Y;
        if (!Item.bRelativeBackgroundCoords)
        {
            Item.BackgroundBlurred.PosX = List->Template.BackgroundBlurred.PosX;
            Item.BackgroundBlurred.PosY = List->Template.BackgroundBlurred.PosY;
            Item.BackgroundFocused.PosX = List->Template.BackgroundFocused.PosX;
            Item.BackgroundFocused.PosY = List->Template.BackgroundFocused.PosY;
        }
        memset(&Item.ActiveArea, 0, sizeof(FRenderBounds));
    }
    for (; i < List->Items.Num(); i++)
        List->Items[i].bHidden = 1;
    // the visible items scroll the list instead of moving focus
    for (INT j = First; j <= Last; j++)
    {
        List->Items[j].OnUp = FName(NAME_MenuStringList);
        List->Items[j].OnDown = FName(NAME_MenuStringList);
    }
    if (First <= Focused && Focused <= Last)
        FocusOnWidget(&List->Items[Focused], NULL, 1);
}

// 0x0023da05
void AMenuBase::execLayoutMenuStringList(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuStringList, StringList);
    P_FINISH;
    LayoutMenuStringList(StringList);
}

// 0x00242962
void AMenuBase::execHandleInputMouseDown(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (!bAcceptInput)
        return;
    UBOOL bDoubleClick;
    if (DoubleClickTime <= ClickTime || ClickWidget != WidgetInFocus)
    {
        bDoubleClick = 0;
        ClickTime = 0.f;
    }
    else
        bDoubleClick = 1;
    if (!WidgetInFocus)
        return;
    // port: with hover focus, a click away from the focused widget would press whatever was hovered last
    const FRenderBounds& Area = WidgetInFocus->ActiveArea;
    const FLOAT X = MouseX / CanvasSizeX, Y = MouseY / CanvasSizeY;
    if ((Area.X1 != 0.f || Area.X2 != 0.f || Area.Y1 != 0.f || Area.Y2 != 0.f) && !(Area.X1 <= X && X <= Area.X2 && Area.Y1 <= Y && Y <= Area.Y2))
        return;
    MouseRepeatDelayCurrent = MouseRepeatDelayInitial;
    ClickWidget = WidgetInFocus;
    SelectWidget(WidgetInFocus, StructInFocus);
    if (WidgetInFocus && bDoubleClick)
        DispatchCallback(WidgetInFocus->OnDoubleClick, FName(TEXT("OnDoubleClick"), FNAME_Add),
            StructInFocus ? StructInFocus->GetFName() : FName(NAME_None), WidgetInFocus->ContextID);
    // only scroll bars and binding boxes repeat while the button is held
    if (StructInFocus)
    {
        if (!IsMenuClass(StructInFocus, FName(NAME_MenuScrollBar)) && !IsMenuClass(StructInFocus, FName(NAME_MenuBindingBox)))
            return;
        MouseRepeatDelayCurrent = 0.f;
    }
}

// 0x00242a8b
void AMenuBase::execHandleInputMouseUp(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    if (!bAcceptInput)
        return;
    // letting go of a held scroll bar thumb releases it
    if (WidgetInFocus && StructInFocus && IsMenuClass(StructInFocus, FName(NAME_MenuScrollBar))
        && ((FMenuScrollBar*)WidgetInFocus)->bSelected)
        SelectWidget(WidgetInFocus, StructInFocus);
    MouseRepeatDelayCurrent = 0.f;
}

// port: the widget under a point in canvas fractions, walked the way FocusOnNextWidget walks
static void FindWidgetAt(AMenuBase* Menu, UStruct* Struct, BYTE* Data, FLOAT X, FLOAT Y, FMenuActiveWidget*& Hit, UStructProperty*& HitProp)
{
    auto Test = [&](FMenuActiveWidget* W, UStructProperty* Prop) {
        const FRenderBounds& A = W->ActiveArea;
        if (!Hit && !W->bHidden && !W->bDisabled && !W->bNoMouseOverFocus && A.X1 <= X && X <= A.X2 && A.Y1 <= Y && Y <= A.Y2)
        {
            Hit = W;
            HitProp = Prop;
        }
    };
    for (TFieldIterator<UProperty> It(Struct); It && !Hit; ++It)
    {
        if (It->Category == FName(NAME_MenuDefault))
            continue;
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop)
            continue;
        for (INT i = 0; i < Prop->ArrayDim; i++)
        {
            BYTE* Element = Data + Prop->Offset + i * Prop->GetElementSize();
            if (Menu->IsMenuClass(Prop, FName(NAME_MenuActiveWidget)))
                Test((FMenuActiveWidget*)Element, Prop);
            else if (Menu->IsMenuClass(Prop, FName(NAME_MenuStringList)))
            {
                FMenuStringList* List = (FMenuStringList*)Element;
                for (INT j = 0; j < List->Items.Num(); j++)
                    Test(&List->Items[j], NULL);
            }
            else
                FindWidgetAt(Menu, Prop->Struct, Element, X, Y, Hit, HitProp);
        }
    }
}

// the properties of a struct and its parents, the root's first (0x0023bd78)
class FBaseFirstPropertyIterator
{
public:
    explicit FBaseFirstPropertyIterator(UStruct* InStruct)
        : Leaf(InStruct), Struct(ChildOf(NULL)), Field(Struct ? Struct->Children : NULL)
    {
        Skip();
    }
    explicit operator bool() const { return Field != NULL; }
    void operator++()
    {
        Field = Field->Next;
        Skip();
    }
    UProperty* operator*() const { return static_cast<UProperty*>(Field); }

private:
    // the struct between the leaf and Parent whose parent is Parent
    UStruct* ChildOf(UStruct* Parent) const
    {
        if (!Leaf || Parent == Leaf)
            return NULL;
        UStruct* S = Leaf;
        while (S->GetInheritanceSuper() != Parent)
            S = S->GetInheritanceSuper();
        return S;
    }
    void Skip()
    {
        while (Struct)
        {
            for (; Field; Field = Field->Next)
            {
                if (Field->IsA(UProperty::StaticClass()))
                    return;
            }
            Struct = ChildOf(Struct);
            if (Struct)
                Field = Struct->Children;
        }
    }

    UStruct* Leaf;
    UStruct* Struct;
    UField* Field;
};

UBOOL AMenuBase::HandleMouseMove(UStruct* Struct, BYTE* Data, FLOAT X, FLOAT Y, UBOOL bMouseOver)
{
    auto Under = [&](const FMenuActiveWidget* W) {
        const FRenderBounds& A = W->ActiveArea;
        return !W->bHidden && !W->bDisabled && (!bMouseOver || !W->bNoMouseOverFocus) && A.X1 <= X && X <= A.X2 && A.Y1 <= Y && Y <= A.Y2;
    };
    for (FBaseFirstPropertyIterator It(Struct); It; ++It)
    {
        if ((*It)->Category == FName(NAME_MenuDefault))
            continue;
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop)
            continue;
        for (INT i = 0; i < Prop->ArrayDim; i++)
        {
            BYTE* Element = Data + Prop->Offset + i * Prop->GetElementSize();
            if (IsMenuClass(Prop, FName(NAME_MenuActiveWidget)))
            {
                FMenuActiveWidget* W = (FMenuActiveWidget*)Element;
                if (!Under(W))
                    continue;
                if (W != WidgetInFocus)
                    FocusOnWidget(W, Prop, 0);
                return 1;
            }
            if (IsMenuClass(Prop, FName(NAME_MenuStringList)))
            {
                FMenuStringList* List = (FMenuStringList*)Element;
                for (INT j = 0; j < List->Items.Num(); j++)
                {
                    FMenuButtonText* Item = &List->Items[j];
                    if (!Under(Item))
                        continue;
                    if (Item == WidgetInFocus)
                        return 1;
                    FocusOnWidget(Item, NULL, 0);
                    // the other items drop any focus they were still drawn with
                    for (INT k = 0; k < List->Items.Num(); k++)
                    {
                        FMenuButtonText& Other = List->Items[k];
                        if (!Other.bHidden && !Other.bDisabled && Other.bDrawFocused && &Other != WidgetInFocus)
                            Other.bDrawFocused = 0;
                    }
                    return 1;
                }
                continue;
            }
            if (HandleMouseMove(Prop->Struct, Element, X, Y, bMouseOver))
                return 1;
        }
    }
    return 0;
}

void AMenuBase::HandleMouseMove(UBOOL bMouseOver)
{
    if (WidgetInFocus && StructInFocus && IsMenuClass(StructInFocus, FName(NAME_MenuScrollBar)) && ((FMenuScrollBar*)WidgetInFocus)->bSelected)
    {
        UpdateThumbPosition((FMenuScrollBar*)WidgetInFocus, StructInFocus->GetFName());
        return;
    }
    const FLOAT X = MouseX / CanvasSizeX, Y = MouseY / CanvasSizeY;
    if (0.f <= X && X <= 1.f && 0.f <= Y && Y <= 1.f && !HandleMouseMove(GetClass(), (BYTE*)this, X, Y, bMouseOver))
        FocusOnWidget(NULL, NULL, 1);
}

void AMenuBase::UpdateThumbPosition(FMenuScrollBar* ScrollBar, FName PropName)
{
    if (ScrollBar->Length <= ScrollBar->DisplayCount)
        return;
    FLOAT X = ScrollBar->ClickX + MouseX / CanvasSizeX;
    FLOAT Y = ScrollBar->ClickY + MouseY / CanvasSizeY;
    const FLOAT Ratio = (FLOAT)ScrollBar->DisplayCount / (FLOAT)ScrollBar->Length;
    FLOAT W = (ScrollBar->PosX2 - ScrollBar->PosX1) * Ratio;
    FLOAT H = (ScrollBar->PosY2 - ScrollBar->PosY1) * Ratio;
    FLOAT Offset, Range;
    if (W <= 0.f)
    {
        // vertical: the thumb's middle stays inside the track
        if (H < ScrollBar->MinScaleY)
            H = ScrollBar->MinScaleY;
        X = ScrollBar->Blurred.PosX;
        const FLOAT Half = H * 0.5f;
        if (Y < ScrollBar->PosY1 + Half)
            Y = ScrollBar->PosY1 + Half;
        else if (ScrollBar->PosY2 - Half <= Y)
            Y = ScrollBar->PosY2 - Half;
        Offset = Y - Half - ScrollBar->PosY1;
        Range = ScrollBar->PosY2 - ScrollBar->PosY1 - H;
    }
    else
    {
        if (W < ScrollBar->MinScaleX)
            W = ScrollBar->MinScaleX;
        Y = ScrollBar->Blurred.PosY;
        const FLOAT Half = W * 0.5f;
        if (X < ScrollBar->PosX1 + Half)
            X = ScrollBar->PosX1 + Half;
        else if (ScrollBar->PosX2 - Half <= X)
            X = ScrollBar->PosX2 - Half;
        Offset = X - Half - ScrollBar->PosX1;
        Range = ScrollBar->PosX2 - ScrollBar->PosX1 - W;
    }
    FMenuSprite* Sprites[4] = { &ScrollBar->Blurred, &ScrollBar->Focused, &ScrollBar->SelectedBlurred, &ScrollBar->SelectedFocused };
    for (INT i = 0; i < 4; i++)
    {
        Sprites[i]->PosX = X;
        Sprites[i]->PosY = Y;
    }
    ScrollBar->Position = appRound((FLOAT)(ScrollBar->Length - ScrollBar->DisplayCount) * (Offset / Range));
    UpdatePageUpDownAreas(ScrollBar);
    DispatchCallback(ScrollBar->OnScroll, FName(TEXT("OnScroll"), FNAME_Add), PropName, ScrollBar->ContextID);
}

// 0x00240c94. port: the xbox stubbed this out; as on pc, the widget under the pointer takes the focus.
void AMenuBase::execHandleInputMouseMove(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    // pc 0x1070eac0
    if (GIsPCRelease)
    {
        if (bAcceptInput)
            HandleMouseMove(1);
        return;
    }
    if (!bAcceptInput || CanvasSizeX <= 0.f || CanvasSizeY <= 0.f)
        return;
    FMenuActiveWidget* Hit = NULL;
    UStructProperty* HitProp = NULL;
    FindWidgetAt(this, GetClass(), (BYTE*)this, MouseX / CanvasSizeX, MouseY / CanvasSizeY, Hit, HitProp);
    if (Hit && Hit != WidgetInFocus)
        FocusOnWidget(Hit, HitProp, 0);
}

// 0x00242b16
void AMenuBase::execHandleInputWheelUp(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    FMenuScrollArea* Area = NULL;
    FName AreaName;
    if (!FindActiveScrollArea(MouseX / CanvasSizeX, MouseY / CanvasSizeY, Area, AreaName, 0))
    {
        *(DWORD*)Result = 0;
        return;
    }
    DispatchCallback(Area->OnScrollLineUp, FName(TEXT("OnScrollLineUp"), FNAME_Add), AreaName, -1);
    FocusOnWidget(NULL, NULL, 0);
    bDeferAutoFocus = 1;
    bDeferAutoFocusMouseMove = 0;
    *(DWORD*)Result = 1;
}

// 0x00242bc6
void AMenuBase::execHandleInputWheelDown(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    FMenuScrollArea* Area = NULL;
    FName AreaName;
    if (!FindActiveScrollArea(MouseX / CanvasSizeX, MouseY / CanvasSizeY, Area, AreaName, 0))
    {
        *(DWORD*)Result = 0;
        return;
    }
    DispatchCallback(Area->OnScrollLineDown, FName(TEXT("OnScrollLineDown"), FNAME_Add), AreaName, -1);
    FocusOnWidget(NULL, NULL, 0);
    bDeferAutoFocus = 1;
    bDeferAutoFocusMouseMove = 0;
    *(DWORD*)Result = 1;
}

// 0x00242d3d
void AMenuBase::execSetDefaultFocusWidget(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuActiveWidget, Widget);
    P_FINISH;
    if (Widget->bHidden)
        GLog->Logf(NAME_Error, TEXT("Can't auto-focus on hidden widgets!"));
    else if (Widget->bDisabled)
        GLog->Logf(NAME_Error, TEXT("Can't auto-focus on disabled widgets!"));
    else
        SelectWidget(Widget, (UStructProperty*)NULL);
    DefaultFocusWidget = Widget;
    DefaultFocusStruct = FindStructProperty(Widget);
}

// 0x00240cb6
void AMenuBase::execDeSelectCheckbox(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuCheckBox, CheckBox);
    P_FINISH;
    if (CheckBox->bSelected)
    {
        CheckBox->bSelected = 0;
        DispatchCallback(CheckBox->OnToggle, FName(TEXT("OnToggle"), FNAME_Add), FName(NAME_None), CheckBox->ContextID);
    }
}

// 0x0023ff25
void AMenuBase::execClearListStickyFocus(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuStringList, List);
    P_FINISH;
    for (INT i = 0; i < List->Items.Num(); i++)
        List->Items[i].bDrawFocused = 0;
}

void AMenuBase::Spawned()
{
    WidgetInFocus = NULL;
    StructInFocus = NULL;
    WidgetInAutoFocus = NULL;
    StructInAutoFocus = NULL;
    CheckLocked();
    CheckPlatform();
    CheckForAutoFocus();
    InterpolateDefaultProperties();
    FillDownDefaultProperties();
    FillAcrossDefaultProperties();
    CopyMenuDefaultProperties();
    FillInDefaultProperties();
    if (!WidgetInFocus && !WidgetInAutoFocus)
        FocusOnSomething();
}

void AMenuBase::CheckLocked()
{
    // the xbox reads +0x11c of the level's engine, GEntry of a game engine
    if (!static_cast<UGameEngine*>(XLevel->Engine)->GEntry)
        return;
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop || !IsMenuClass(Prop, FName(NAME_MenuWidgetBase)))
            continue;
        for (INT i = 0; i < Prop->ArrayDim; i++)
        {
            FMenuWidgetBase* W = (FMenuWidgetBase*)((BYTE*)this + Prop->Offset + i * Prop->GetElementSize());
            if (W->bLocked)
                W->bHidden = 1;
        }
    }
}

void AMenuBase::CheckPlatform()
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop || !IsMenuClass(Prop, FName(NAME_MenuWidgetBase)))
            continue;
        for (INT i = 0; i < Prop->ArrayDim; i++)
        {
            FMenuWidgetBase* W = (FMenuWidgetBase*)((BYTE*)this + Prop->Offset + i * Prop->GetElementSize());
            // port: the xbox hides the pc's widgets (MWP_PC); the pc (0x107046b0) hides the console's (MWP_Console)
            if (W->Platform == (GIsPCRelease ? 2 : 1))
                W->bHidden = 1;
        }
    }
}

void AMenuBase::CheckForAutoFocus()
{
    UBOOL bFound = 0;
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        if (It->Category == FName(NAME_MenuDefault))
            continue;
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop)
            continue;
        if (IsMenuClass(Prop, FName(NAME_MenuActiveWidget)))
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
            {
                FMenuActiveWidget* W = (FMenuActiveWidget*)((BYTE*)this + Prop->Offset + i * Prop->GetElementSize());
                if (CanFocus(W) && W->bHasFocus)
                {
                    W->bHasFocus = 0;
                    if (!bFound)
                    {
                        WidgetInAutoFocus = W;
                        StructInAutoFocus = Prop;
                        bFound = 1;
                    }
                }
            }
        }
        else if (IsMenuClass(Prop, FName(NAME_MenuStringList)))
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
            {
                FMenuStringList* List = (FMenuStringList*)((BYTE*)this + Prop->Offset + i * Prop->GetElementSize());
                for (INT j = 0; j < List->Items.Num(); j++)
                {
                    FMenuActiveWidget* W = &List->Items[j];
                    if (CanFocus(W) && W->bHasFocus)
                    {
                        W->bHasFocus = 0;
                        if (!bFound)
                        {
                            WidgetInAutoFocus = W;
                            StructInAutoFocus = NULL;
                            bFound = 1;
                        }
                    }
                }
            }
        }
    }
}

// 0x00242fb7
static UBOOL MemoryIsZero(const void* Data, INT Size)
{
    const BYTE* p = (const BYTE*)Data;
    while (Size-- > 0)
        if (*p++)
            return 0;
    return 1;
}

UBOOL AMenuBase::ContainsMenuClass(UStructProperty* Prop)
{
    if (IsMenuClass(Prop, FName(NAME_MenuWidgetBase)))
        return 1;
    for (TFieldIterator<UProperty> It(Prop->Struct); It; ++It)
    {
        UStructProperty* Sub = Cast<UStructProperty>(*It);
        if (Sub && ContainsMenuClass(Sub))
            return 1;
    }
    return 0;
}

void AMenuBase::CopyDefaultProperties(UProperty* Prop, BYTE* Dest, BYTE* Src)
{
    UStructProperty* StructProp = Cast<UStructProperty>(Prop);
    UArrayProperty* ArrayProp = Cast<UArrayProperty>(Prop);
    const TCHAR* Name = Prop->GetName();
    if (!appStricmp(Name, TEXT("Platform")) || !appStricmp(Name, TEXT("bLocked"))
        || !appStricmp(Name, TEXT("bHidden")) || !appStricmp(Name, TEXT("AnimationName")) || ArrayProp)
        return;
    UBOOL bZero = MemoryIsZero(Dest, Prop->GetElementSize());
    if (!StructProp)
    {
        if (bZero)
            Prop->CopySingleValue(Dest, Src, NULL);
        return;
    }
    // a set plain struct is a value of its own; anything else is filled field by field
    if (!bZero)
    {
        FName StructName = StructProp->Struct->GetFName();
        if (StructName == FName(NAME_Vector) || StructName == FName(NAME_Color)
            || StructName == FName(NAME_Rotator) || StructName == FName(NAME_Plane))
            return;
    }
    for (TFieldIterator<UProperty> It(StructProp->Struct); It; ++It)
        for (INT i = 0; i < It->ArrayDim; i++)
            CopyDefaultProperties(*It, Dest + It->Offset + i * It->GetElementSize(), Src + It->Offset + i * It->GetElementSize());
}

void AMenuBase::FillDownDefaultProperties(UStruct* Struct, BYTE* Data)
{
    for (TFieldIterator<UProperty> It(Struct); It; ++It)
    {
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop)
            continue;
        if (ContainsMenuClass(Prop))
        {
            if (Prop->ArrayDim < 2)
                continue;
            for (INT i = 1; i < Prop->ArrayDim; i++)
                CopyDefaultProperties(Prop, Data + Prop->Offset + i * Prop->GetElementSize(), Data + Prop->Offset);
        }
        if (!IsMenuClass(Prop, FName(NAME_MenuWidgetBase)))
            for (INT i = 0; i < Prop->ArrayDim; i++)
                FillDownDefaultProperties(Prop->Struct, Data + Prop->Offset + i * Prop->GetElementSize());
    }
}

void AMenuBase::FillDownDefaultProperties()
{
    FillDownDefaultProperties(GetClass(), (BYTE*)this);
}

// 0x00243828. a zero Value placed Index steps from First, a step being Second - First or the even split up to Last.
static void InterpolateFloat(INT Index, INT Count, FLOAT* Value, FLOAT First, FLOAT Second, FLOAT Last)
{
    if (*Value != 0.f || First == 0.f)
        return;
    FLOAT Step;
    if (Second != 0.f)
        Step = Second - First;
    else if (Last != 0.f)
        Step = (Last - First) / (FLOAT)(Count - 1);
    else
        return;
    *Value = Step * (FLOAT)Index + First;
}

void AMenuBase::InterpolateDefaultProperties(UProperty* Prop, INT Index, INT Count, BYTE* Value, BYTE* First, BYTE* Second, BYTE* Last)
{
    if (Prop->IsA(UFloatProperty::StaticClass()))
    {
        if (Prop->GetFName() == FName(TEXT("PosX"), FNAME_Add) || Prop->GetFName() == FName(TEXT("PosY"), FNAME_Add))
        {
            InterpolateFloat(Index, Count, (FLOAT*)Value, *(FLOAT*)First, *(FLOAT*)Second, *(FLOAT*)Last);
            return;
        }
    }
    UStructProperty* StructProp = Cast<UStructProperty>(Prop);
    if (!StructProp)
        return;
    for (TFieldIterator<UProperty> It(StructProp->Struct); It; ++It)
    {
        for (INT i = 0; i < It->ArrayDim; i++)
        {
            INT Off = It->Offset + i * It->GetElementSize();
            InterpolateDefaultProperties(*It, Index, Count, Value + Off, First + Off, Second + Off, Last + Off);
        }
    }
}

void AMenuBase::InterpolateDefaultProperties(UStruct* Struct, BYTE* Data)
{
    for (TFieldIterator<UProperty> It(Struct); It; ++It)
    {
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop)
            continue;
        if (ContainsMenuClass(Prop))
        {
            if (Prop->ArrayDim < 2)
                continue;
            INT Size = Prop->GetElementSize();
            BYTE* First = Data + Prop->Offset;
            BYTE* Second = First + Size;
            BYTE* Last = Data + Prop->Offset + Size * (Prop->ArrayDim - 1);
            INT Visible = 0;
            for (INT i = 0; i < Prop->ArrayDim; i++)
            {
                BYTE* Element = Data + Prop->Offset + i * Size;
                if (!((FMenuWidgetBase*)Element)->bHidden)
                    InterpolateDefaultProperties(Prop, Visible++, Prop->ArrayDim, Element, First, Second, Last);
            }
        }
        if (!IsMenuClass(Prop, FName(NAME_MenuWidgetBase)))
            for (INT i = 0; i < Prop->ArrayDim; i++)
                InterpolateDefaultProperties(Prop->Struct, Data + Prop->Offset + i * Prop->GetElementSize());
    }
}

void AMenuBase::InterpolateDefaultProperties()
{
    InterpolateDefaultProperties(GetClass(), (BYTE*)this);
}

void AMenuBase::FillAcrossDefaultProperties(UProperty* Prop, BYTE* Data)
{
    UStructProperty* StructProp = Cast<UStructProperty>(Prop);
    if (!StructProp)
        return;
    UProperty* Blurred = FindSubProp(StructProp, FName(TEXT("Blurred"), FNAME_Add));
    UProperty* Focused = FindSubProp(StructProp, FName(TEXT("Focused"), FNAME_Add));
    UProperty* SelectedFocused = FindSubProp(StructProp, FName(TEXT("SelectedFocused"), FNAME_Add));
    UProperty* SelectedBlurred = FindSubProp(StructProp, FName(TEXT("SelectedBlurred"), FNAME_Add));
    UProperty* BackgroundBlurred = FindSubProp(StructProp, FName(TEXT("BackgroundBlurred"), FNAME_Add));
    UProperty* BackgroundFocused = FindSubProp(StructProp, FName(TEXT("BackgroundFocused"), FNAME_Add));
    UProperty* BackgroundSelected = FindSubProp(StructProp, FName(TEXT("BackgroundSelected"), FNAME_Add));
    // copies From into To element by element; the element count is To's except where noted
    auto Fill = [&](UProperty* From, UProperty* To, INT Count)
    {
        for (INT i = 0; i < Count; i++)
            CopyDefaultProperties(From, Data + To->Offset + i * From->GetElementSize(), Data + From->Offset + i * From->GetElementSize());
    };
    if (Blurred)
    {
        if (Focused)
            Fill(Blurred, Focused, Focused->ArrayDim);
        // the xbox counts Blurred's elements and steps SelectedBlurred with Blurred's size
        if (SelectedBlurred)
            for (INT i = 0; i < Blurred->ArrayDim; i++)
                CopyDefaultProperties(SelectedBlurred, Data + SelectedBlurred->Offset + i * Blurred->GetElementSize(),
                    Data + Blurred->Offset + i * Blurred->GetElementSize());
    }
    if (SelectedFocused && SelectedBlurred)
        Fill(SelectedBlurred, SelectedFocused, SelectedFocused->ArrayDim);
    if (BackgroundBlurred)
    {
        if (!BackgroundFocused)
            goto Recurse;
        Fill(BackgroundBlurred, BackgroundFocused, BackgroundFocused->ArrayDim);
    }
    if (BackgroundFocused && BackgroundSelected)
        Fill(BackgroundFocused, BackgroundSelected, BackgroundSelected->ArrayDim);
Recurse:
    for (TFieldIterator<UProperty> It(StructProp->Struct); It; ++It)
        for (INT i = 0; i < It->ArrayDim; i++)
            FillAcrossDefaultProperties(*It, Data + It->Offset + i * It->GetElementSize());
}

void AMenuBase::FillAcrossDefaultProperties()
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
        for (INT i = 0; i < It->ArrayDim; i++)
            FillAcrossDefaultProperties(*It, (BYTE*)this + It->Offset + i * It->GetElementSize());
}

void AMenuBase::CopyMenuDefaultProperties(UProperty* Prop, BYTE* Data)
{
    if (Prop->Category == FName(NAME_MenuDefault))
        return;
    UStructProperty* StructProp = Cast<UStructProperty>(Prop);
    if (!StructProp)
        return;
    FMenuWidgetBase* Widget = (FMenuWidgetBase*)Data;
    if (IsMenuClass(StructProp, FName(NAME_MenuWidgetBase)) && Widget->Style != NAME_None)
    {
        FMenuWidgetBase* Template = FindWidget(Widget->Style);
        UStructProperty* TemplateProp = Template ? FindStructProperty(Template) : NULL;
        if (!Template || !TemplateProp)
            GLog->Logf(NAME_Error, TEXT("Can't find style template %s"), *Widget->Style);
        else if (StructProp->Struct->GetFName() == TemplateProp->Struct->GetFName())
            CopyDefaultProperties(StructProp, Data, (BYTE*)Template);
        else
            GLog->Logf(NAME_Error, TEXT("Can't use %s as a template for %s (%s is incompatible with %s)"),
                TemplateProp->GetName(), StructProp->GetName(), TemplateProp->Struct->GetName(), StructProp->Struct->GetName());
    }
    // checked in this order, so button enums take the button text defaults
    void* Default;
    if (IsMenuClass(StructProp, FName(NAME_MenuText)))
        Default = &DefaultMenuText;
    else if (IsMenuClass(StructProp, FName(NAME_MenuScrollBar)))
        Default = &DefaultMenuScrollBar;
    else if (IsMenuClass(StructProp, FName(NAME_MenuDecoText)))
        Default = &DefaultMenuDecoText;
    else if (IsMenuClass(StructProp, FName(NAME_MenuBindingBox)))
        Default = &DefaultMenuBindingBox;
    else if (IsMenuClass(StructProp, FName(NAME_MenuButtonSprite)))
        Default = &DefaultMenuButtonSprite;
    else if (IsMenuClass(StructProp, FName(NAME_MenuEditBox)))
        Default = &DefaultMenuEditBox;
    else if (IsMenuClass(StructProp, FName(NAME_MenuButtonText)))
        Default = &DefaultMenuButtonText;
    else if (IsMenuClass(StructProp, FName(NAME_MenuButtonEnum)))
        Default = &DefaultMenuButtonEnum;
    else if (IsMenuClass(StructProp, FName(NAME_MenuCheckBoxSprite)))
        Default = &DefaultMenuCheckBoxSprite;
    else if (IsMenuClass(StructProp, FName(NAME_MenuCheckBoxText)))
        Default = &DefaultMenuCheckBoxText;
    else if (IsMenuClass(StructProp, FName(NAME_MenuStringList)))
        Default = &DefaultMenuStringList;
    else
    {
        for (TFieldIterator<UProperty> It(StructProp->Struct); It; ++It)
            for (INT i = 0; i < It->ArrayDim; i++)
                CopyMenuDefaultProperties(*It, Data + It->Offset + i * It->GetElementSize());
        return;
    }
    CopyDefaultProperties(StructProp, Data, (BYTE*)Default);
}

void AMenuBase::CopyMenuDefaultProperties()
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
        for (INT i = 0; i < It->ArrayDim; i++)
            CopyMenuDefaultProperties(*It, (BYTE*)this + It->Offset + i * It->GetElementSize());
}

void AMenuBase::FillInDefaultProperties(FMenuSprite* Sprite)
{
    if (!Sprite->WidgetTexture)
        Sprite->WidgetTexture = (UMaterial*)StaticFindObject(UTexture::StaticClass(), ANY_PACKAGE, TEXT("DefaultTexture"));
    if (Sprite->ScaleX == 0.f)
        Sprite->ScaleX = 1.f;
    if (Sprite->ScaleY == 0.f)
        Sprite->ScaleY = 1.f;
    if (!Sprite->RenderStyle)
        Sprite->RenderStyle = 5; // STY_Alpha
    if (!Sprite->DrawColor.R && !Sprite->DrawColor.G && !Sprite->DrawColor.B && !Sprite->DrawColor.A)
        Sprite->DrawColor.R = Sprite->DrawColor.G = Sprite->DrawColor.B = Sprite->DrawColor.A = 255;
}

void AMenuBase::FillInDefaultProperties(FMenuText* Text)
{
    if (Text->ScaleX == 0.f)
        Text->ScaleX = 1.f;
    if (Text->ScaleY == 0.f)
        Text->ScaleY = 1.f;
    if (!Text->RenderStyle)
        Text->RenderStyle = 5; // STY_Alpha
    if (!Text->DrawColor.R && !Text->DrawColor.G && !Text->DrawColor.B && !Text->DrawColor.A)
        Text->DrawColor.R = Text->DrawColor.G = Text->DrawColor.B = Text->DrawColor.A = 255;
}

void AMenuBase::FillInDefaultProperties(FMenuDecoText* DecoText)
{
    if (DecoText->ScaleX == 0.f)
        DecoText->ScaleX = 1.f;
    if (DecoText->ScaleY == 0.f)
        DecoText->ScaleY = 1.f;
    if (!DecoText->RenderStyle)
        DecoText->RenderStyle = 5; // STY_Alpha
    if (!DecoText->DrawColor.R && !DecoText->DrawColor.G && !DecoText->DrawColor.B && !DecoText->DrawColor.A)
        DecoText->DrawColor.R = DecoText->DrawColor.G = DecoText->DrawColor.B = DecoText->DrawColor.A = 255;
}

void AMenuBase::FillInDefaultProperties(FMenuButton* Button)
{
    if (MemoryIsZero(&Button->BackgroundBlurred, sizeof(FMenuSprite)))
        Button->BackgroundBlurred.bHidden = 1;
    if (MemoryIsZero(&Button->BackgroundFocused, sizeof(FMenuSprite)))
        Button->BackgroundFocused.bHidden = 1;
}

UBOOL AMenuBase::FillInBinding(FMenuBindingBox* BindingBox, BYTE Key)
{
    FString Name = GetKeyName(Key);
    if (!Name.Len())
        return 0;
    FString Alias = GetKeyAlias(*Name);
    if (!Alias.Len() || Alias != BindingBox->Alias)
        return 0;
    FString KeyName = Cast<UGameEngine>(GEngine)->GetLocalizedKeyName(Key);
    UBOOL bFound = KeyName.Len() != 0;
    if (bFound)
    {
        BindingBox->CurrentKey = Key;
        BindingBox->Blurred.Text = KeyName;
        BindingBox->Focused.Text = KeyName;
    }
    return bFound;
}

void AMenuBase::FillInDefaultProperties(FMenuBindingBox* BindingBox)
{
    if (!BindingBox->Alias.Len())
        return;
    INT Key;
    for (Key = 'A'; Key <= 'Z'; Key++)
        if (FillInBinding(BindingBox, Key))
            return;
    // space, tab, backspace, caps lock, escape and two xbox keys
    static const BYTE Singles[] = { 0x20, 0x09, 0x08, 0x14, 0x1b, 0xec, 0xed };
    for (INT i = 0; i < ARRAY_COUNT(Singles); i++)
        if (FillInBinding(BindingBox, Singles[i]))
            return;
    // arrows, digits, keypad digits, four xbox keys, function keys, then everything
    static const BYTE Ranges[][2] = { { 0x25, 0x28 }, { 0x30, 0x39 }, { 0x60, 0x69 }, { 0xe4, 0xe7 }, { 0x70, 0x87 }, { 0x00, 0xfe } };
    for (INT r = 0; r < ARRAY_COUNT(Ranges); r++)
        for (Key = Ranges[r][0]; Key <= Ranges[r][1]; Key++)
            if (FillInBinding(BindingBox, Key))
                return;
}

void AMenuBase::FillInDefaultProperties(UProperty* Prop, BYTE* Data)
{
    UStructProperty* StructProp = Cast<UStructProperty>(Prop);
    if (!StructProp)
        return;
    if (IsMenuClass(StructProp, FName(NAME_MenuSprite)))
        FillInDefaultProperties((FMenuSprite*)Data);
    else if (IsMenuClass(StructProp, FName(NAME_MenuText)))
        FillInDefaultProperties((FMenuText*)Data);
    else if (IsMenuClass(StructProp, FName(NAME_MenuDecoText)))
        FillInDefaultProperties((FMenuDecoText*)Data);
    else
    {
        if (IsMenuClass(StructProp, FName(NAME_MenuButton)))
            FillInDefaultProperties((FMenuButton*)Data);
        if (IsMenuClass(StructProp, FName(NAME_MenuBindingBox)))
            FillInDefaultProperties((FMenuBindingBox*)Data);
        for (TFieldIterator<UProperty> It(StructProp->Struct); It; ++It)
            for (INT i = 0; i < It->ArrayDim; i++)
                FillInDefaultProperties(*It, Data + It->Offset + i * It->GetElementSize());
    }
}

void AMenuBase::FillInDefaultProperties()
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
        for (INT i = 0; i < It->ArrayDim; i++)
            FillInDefaultProperties(*It, (BYTE*)this + It->Offset + i * It->GetElementSize());
}

// spaces the visible widgets of an array Spacing apart, centred on Center; SetPos writes one widget's position
template<typename T, typename F>
static void CenterArrayOf(T* First, INT Count, FLOAT Spacing, FLOAT Center, F SetPos)
{
    FLOAT Visible = 0.f;
    for (INT i = 0; i < Count; i++)
        if (!First[i].bHidden)
            Visible += 1.f;
    FLOAT Index = 0.f;
    for (INT i = 0; i < Count; i++)
    {
        if (First[i].bHidden)
            continue;
        SetPos(First[i], (Index - (Visible - 1.f) * 0.5f) * Spacing + Center);
        Index += 1.f;
    }
}

// fits a border box's PosY and ScaleY around the visible widgets of an array, or hides it when none are
template<typename T, typename F>
static void FitBorderBoxOf(FMenuSprite* BorderBox, T* First, INT Count, FLOAT ExtraSpacing, F GetPos)
{
    T* Last = NULL;
    for (INT i = 0; i < Count; i++)
        if (!First[i].bHidden)
            Last = &First[i];
    if (!Last)
    {
        BorderBox->bHidden = 1;
        return;
    }
    BorderBox->bHidden = 0;
    T* Top = NULL;
    for (INT i = Count - 1; i >= 0; i--)
        if (!First[i].bHidden)
            Top = &First[i];
    BorderBox->PosY = (GetPos(*Last) + GetPos(*Top)) * 0.5f;
    BorderBox->ScaleY = ExtraSpacing * 2.f + Abs(GetPos(*Last) - GetPos(*Top));
}

// 0x0023eee9
void AMenuBase::execCenterArray(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuWidgetBase, First);
    P_GET_FLOAT(Spacing);
    P_GET_FLOAT_OPTX(Center, 0.5f);
    P_FINISH;
    UStructProperty* Prop = FindStructProperty(First);
    if (!Prop)
    {
        GLog->Logf(NAME_Error, TEXT("Couldn't find struct for CenterArray"));
        return;
    }
    FName Kind = Prop->Struct->GetFName();
    INT Count = Prop->ArrayDim;
    if (Kind == FName(NAME_MenuButtonEnum)) // 0x0023dfac
        CenterArrayOf((FMenuButtonEnum*)First, Count, Spacing, Center, [](FMenuButtonEnum& W, FLOAT Y) { W.Blurred.PosY = Y; W.Focused.PosY = Y; });
    else if (Kind == FName(NAME_MenuButtonSprite)) // 0x0023e024
        CenterArrayOf((FMenuButtonSprite*)First, Count, Spacing, Center, [](FMenuButtonSprite& W, FLOAT Y) { W.Blurred.PosY = Y; W.Focused.PosY = Y; });
    else if (Kind == FName(NAME_MenuButtonText)) // 0x0023e09c
        CenterArrayOf((FMenuButtonText*)First, Count, Spacing, Center, [](FMenuButtonText& W, FLOAT Y) { W.Blurred.PosY = Y; W.Focused.PosY = Y; });
    else if (Kind == FName(NAME_MenuSprite)) // 0x0023e114
        CenterArrayOf((FMenuSprite*)First, Count, Spacing, Center, [](FMenuSprite& W, FLOAT Y) { W.PosY = Y; });
    else if (Kind == FName(NAME_MenuText)) // 0x0023e17c
        CenterArrayOf((FMenuText*)First, Count, Spacing, Center, [](FMenuText& W, FLOAT Y) { W.PosY = Y; });
    else
        GLog->Logf(NAME_Error, TEXT("CenterArray can't handle a %s"), Prop->Struct->GetName());
}

// 0x0023f0ac
void AMenuBase::execFitBorderBox(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuSprite, BorderBox);
    P_GET_WIDGET(FMenuWidgetBase, First);
    P_GET_FLOAT_OPTX(ExtraSpacing, -1.f);
    P_FINISH;
    UStructProperty* Prop = FindStructProperty(First);
    if (!Prop)
    {
        GLog->Logf(NAME_Error, TEXT("Couldn't find struct for BorderBox"));
        return;
    }
    FName Kind = Prop->Struct->GetFName();
    INT Count = Prop->ArrayDim;
    if (Kind == FName(NAME_MenuButtonEnum)) // 0x0023e2a3
        FitBorderBoxOf(BorderBox, (FMenuButtonEnum*)First, Count, ExtraSpacing, [](FMenuButtonEnum& W) { return W.Blurred.PosY; });
    else if (Kind == FName(NAME_MenuButtonSprite)) // 0x0023e358
        FitBorderBoxOf(BorderBox, (FMenuButtonSprite*)First, Count, ExtraSpacing, [](FMenuButtonSprite& W) { return W.Blurred.PosY; });
    else if (Kind == FName(NAME_MenuButtonText)) // 0x0023e40d
        FitBorderBoxOf(BorderBox, (FMenuButtonText*)First, Count, ExtraSpacing, [](FMenuButtonText& W) { return W.Blurred.PosY; });
    else if (Kind == FName(NAME_MenuSprite)) // 0x0023e4c2
        FitBorderBoxOf(BorderBox, (FMenuSprite*)First, Count, ExtraSpacing, [](FMenuSprite& W) { return W.PosY; });
    else if (Kind == FName(NAME_MenuText)) // 0x0023e569
        FitBorderBoxOf(BorderBox, (FMenuText*)First, Count, ExtraSpacing, [](FMenuText& W) { return W.PosY; });
    else
        GLog->Logf(NAME_Error, TEXT("BorderBox can't handle a %s"), Prop->Struct->GetName());
}

UBOOL AMenuBase::Tick(FLOAT DeltaTime, ELevelTick TickType)
{
    ClickTime += DeltaTime;
    switch (CrossFadeDir)
    {
    case 0:
        break;
    case 1:
        CrossFadeLevel -= CrossFadeRate * DeltaTime;
        if (CrossFadeLevel < 0.f)
        {
            CrossFadeLevel = 0.f;
            CrossFadeDir = 0;
        }
        break;
    case 2:
        CrossFadeLevel += CrossFadeRate * DeltaTime;
        if (CrossFadeLevel > 1.f)
        {
            CrossFadeLevel = 1.f;
            CrossFadeDir = 0;
        }
        break;
    default:
        GLog->Logf(NAME_Error, TEXT("Unknown TransitionDir"));
    }
    switch (ModulateDir)
    {
    case 0:
        break;
    case 1:
        ModulateLevel -= ModulateRate * DeltaTime;
        if (ModulateLevel < ModulateMin)
        {
            ModulateLevel = ModulateMin;
            ModulateDir = 0;
        }
        break;
    case 2:
        ModulateLevel += ModulateRate * DeltaTime;
        if (ModulateLevel > 1.f)
        {
            ModulateLevel = 1.f;
            ModulateDir = 0;
        }
        break;
    default:
        GLog->Logf(NAME_Error, TEXT("Unknown ModulateDir"));
    }
    // a held button selects the focused widget again each repeat
    if (MouseRepeatDelayCurrent > 0.f)
    {
        MouseRepeatDelayCurrent -= DeltaTime;
        if (!bAcceptInput || !bHasFocus)
            MouseRepeatDelayCurrent = 0.f;
        else if (MouseRepeatDelayCurrent < 0.f)
        {
            MouseRepeatDelayCurrent = MouseRepeatDelaySubsequent;
            // the xbox also calls an empty function here (0x5ec28)
            if (WidgetInFocus)
                SelectWidget(WidgetInFocus, StructInFocus);
        }
    }
    TickHelpText(DeltaTime);
    if (KeyQueueTimeout > 0.f)
    {
        KeyQueueTimeout -= DeltaTime;
        if (KeyQueueTimeout < 0.f)
        {
            KeyQueueTimeout = 0.f;
            KeyQueue.GetCharArray().Empty();
        }
    }
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop || Prop->Category == FName(NAME_MenuDefault))
            continue;
        for (INT i = 0; i < Prop->ArrayDim; i++)
        {
            BYTE* Data = (BYTE*)this + Prop->Offset + i * Prop->GetElementSize();
            if (IsMenuClass(Prop, FName(NAME_MenuDecoText)))
                Tick((FMenuDecoText*)Data, DeltaTime);
            else if (IsMenuClass(Prop, FName(NAME_MenuEditBox)))
                Tick((FMenuEditBox*)Data, DeltaTime);
            else if (IsMenuClass(Prop, FName(NAME_MenuMovie)))
                Tick((FMenuMovie*)Data, DeltaTime);
        }
    }
    return Super::Tick(DeltaTime, TickType);
}

void AMenuBase::TickHelpText(FLOAT DeltaTime)
{
    AMenuBase* Default = (AMenuBase*)GetClass()->GetDefaultObject();
    FMenuActiveWidget* W = WidgetInFocus;
    // state 0 waits, 1 fades in, 2 shows while the focus has help text, 3 fades out, 4 waits
    if (HelpTextState == 0 && W)
    {
        if (!*(*W->HelpText))
            HelpText.Text.GetCharArray().Empty();
        else
            HelpText.Text = W->HelpText;
    }
    if (HelpTextState == 2 && (!W || !*(*W->HelpText)))
    {
        HelpTextStateDelays[3] = Default->HelpTextStateDelays[3];
        HelpTextState = 3;
    }
    HelpTextStateDelays[HelpTextState] -= DeltaTime;
    FLOAT Opacity = 0.f;
    if (HelpTextStateDelays[HelpTextState] <= 0.f)
    {
        HelpTextStateDelays[HelpTextState] = Default->HelpTextStateDelays[HelpTextState];
        HelpTextState = (HelpTextState + 1) % 5;
    }
    UBOOL bShow = 0;
    switch (HelpTextState)
    {
    case 0:
    case 4:
        break;
    case 1:
        Opacity = 1.f - HelpTextStateDelays[1] / Default->HelpTextStateDelays[1];
        bShow = !(1e-8f > Opacity);
        break;
    case 2:
        Opacity = 1.f;
        bShow = 1;
        break;
    case 3:
        Opacity = HelpTextStateDelays[3] / Default->HelpTextStateDelays[3];
        bShow = !(1e-8f > Opacity);
        break;
    default:
        Opacity = 0.f;
    }
    if (bShow)
    {
        HelpText.DrawColor.A = (BYTE)(INT)((FLOAT)Default->HelpText.DrawColor.A * Opacity);
        HelpText.bHidden = 0;
    }
    else
        HelpText.bHidden = 1;
    HelpTextOpacity = HelpText.Text.Len() > 0 ? Opacity : 0.f;
}

void AMenuBase::Tick(FMenuEditBox* EditBox, FLOAT DeltaTime)
{
    if (EditBox->TimePerCursorBlink != 0.f)
    {
        EditBox->BlinkAccumulator += DeltaTime;
        if (EditBox->TimePerCursorBlink <= EditBox->BlinkAccumulator)
        {
            EditBox->BlinkAccumulator = 0.f;
            EditBox->bShowCursor = !EditBox->bShowCursor;
        }
    }
}

void AMenuBase::LayoutMenuDecoText(FMenuDecoText* DecoText)
{
    delete DecoText->Text;
    DecoText->Text = UxUtil::LoadDecoText(*DecoText->TextName, DecoText->ColumnCount);
    if (!DecoText->Text)
        DecoText->TextName = TEXT("");
    DecoText->CurrentRow = 0;
    DecoText->CurrentColumn = 0;
    DecoText->TickAccumulator = 0.f;
}

// 0x0023b348
void AMenuBase::execLayoutMenuDecoText(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuDecoText, DecoText);
    P_FINISH;
    LayoutMenuDecoText(DecoText);
}

void AMenuBase::Tick(FMenuDecoText* DecoText, FLOAT DeltaTime)
{
    if (DecoText->bPaused || !DecoText->TextName.Len())
        return;
    if (!DecoText->Text || DecoText->TextName != DecoText->Text->TextName)
        LayoutMenuDecoText(DecoText);
    UDecoText* Text = DecoText->Text;
    if (!Text || !Text->Rows.Num())
        return;

    DecoText->TickAccumulator += DeltaTime;
    const FLOAT Elapsed = DecoText->TickAccumulator;
    const INT Row = DecoText->CurrentRow;
    const INT RowLen = Text->Rows[Row].Len();
    const UBOOL bRowDone = RowLen <= DecoText->CurrentColumn;
    UBOOL bAdvanced = 0;
    if (bRowDone && Row < Text->Rows.Num() - 1)
    {
        if (Elapsed > DecoText->TimePerLineFeed)
        {
            DecoText->CurrentColumn = 0;
            DecoText->CurrentRow = Row + 1;
            bAdvanced = 1;
        }
    }
    else if (bRowDone)
    {
        if (Row >= DecoText->RowCount && Elapsed > DecoText->TimePerLoopEnd)
        {
            DecoText->CurrentRow = 0;
            DecoText->CurrentColumn = 0;
            bAdvanced = 1;
        }
    }
    else if (DecoText->TimePerCharacter == 0.f)
    {
        DecoText->CurrentColumn = RowLen;
    }
    else if (Elapsed > DecoText->TimePerCharacter)
    {
        DecoText->CurrentColumn++;
        bAdvanced = 1;
    }
    if (bAdvanced)
        DecoText->TickAccumulator = 0.f;

    DecoText->BlinkAccumulator += DeltaTime;
    if (!bRowDone)
    {
        DecoText->bShowCursor = 1;
    }
    else if (DecoText->TimePerCursorBlink > 0.f && DecoText->TimePerCursorBlink < DecoText->BlinkAccumulator)
    {
        DecoText->BlinkAccumulator = 0.f;
        DecoText->bShowCursor = !DecoText->bShowCursor;
    }
}

// 0x0023f339. keeps the movie playing while the game is paused; the level tick covers it otherwise.
void AMenuBase::Tick(FMenuMovie* Movie, FLOAT DeltaTime)
{
    if (Movie->MovieTex && Level->Pauser)
        Movie->MovieTex->ConstantTimeTick();
}

void AMenuBase::LayoutMenuScrollBar(FMenuScrollBar* ScrollBar, FLOAT Fraction)
{
    FLOAT Ratio = 1.f;
    if (ScrollBar->DisplayCount < ScrollBar->Length)
        Ratio = (FLOAT)ScrollBar->DisplayCount / (FLOAT)ScrollBar->Length;
    FLOAT H = (ScrollBar->PosY2 - ScrollBar->PosY1) * Ratio;
    FLOAT W = (ScrollBar->PosX2 - ScrollBar->PosX1) * Ratio;
    FLOAT X, Y;
    if (W <= 32.f)
    {
        // vertical
        if (H < ScrollBar->MinScaleY)
            H = ScrollBar->MinScaleY;
        Y = ScrollBar->PosY1 + H * 0.5f;
        X = ScrollBar->PosX1 - W * 0.5f;
        Y = ((ScrollBar->PosY2 - H * 0.5f) - Y) * Fraction + Y;
        if (W < ScrollBar->MinScaleX)
            W = ScrollBar->MinScaleX;
    }
    else
    {
        if (W < ScrollBar->MinScaleX)
            W = ScrollBar->MinScaleX;
        X = ScrollBar->PosX1 + W * 0.5f;
        X = ((ScrollBar->PosX2 - W * 0.5f) - X) * Fraction + X;
        Y = ScrollBar->PosY1 - H * 0.5f;
        if (H < ScrollBar->MinScaleY)
            H = ScrollBar->MinScaleY;
    }
    FMenuSprite* Sprites[4] = { &ScrollBar->Blurred, &ScrollBar->Focused, &ScrollBar->SelectedBlurred, &ScrollBar->SelectedFocused };
    for (INT i = 0; i < 4; i++)
    {
        Sprites[i]->PosX = X;
        Sprites[i]->PosY = Y;
        Sprites[i]->ScaleX = W;
        Sprites[i]->ScaleY = H;
    }
    UpdatePageUpDownAreas(ScrollBar);
    DispatchCallback(ScrollBar->OnScroll, FName(TEXT("OnScroll"), FNAME_Add), FName(NAME_None), ScrollBar->ContextID);
}

void AMenuBase::LayoutMenuScrollBar(FMenuScrollBar* ScrollBar)
{
    FLOAT Fraction = 0.f;
    if (ScrollBar->DisplayCount < ScrollBar->Length)
        Fraction = (FLOAT)ScrollBar->Position / (FLOAT)(ScrollBar->Length - ScrollBar->DisplayCount);
    LayoutMenuScrollBar(ScrollBar, Fraction);
}

void AMenuBase::LayoutMenuScrollBarEx(FMenuScrollBar* ScrollBar, FMenuActiveWidget* PageUpArea, FMenuActiveWidget* PageDownArea)
{
    ScrollBar->PageUpArea = PageUpArea;
    ScrollBar->PageDownArea = PageDownArea;
    LayoutMenuScrollBar(ScrollBar);
}

void AMenuBase::UpdatePageUpDownAreas(FMenuScrollBar* ScrollBar)
{
    FMenuActiveWidget* Up = ScrollBar->PageUpArea;
    FMenuActiveWidget* Down = ScrollBar->PageDownArea;
    if (!Up && !Down)
        return;
    if (!Up || !Down)
    {
        GLog->Logf(NAME_Warning, TEXT("Only one of PageUpArea & PageDownArea defined!"));
        return;
    }
    const FMenuSprite& Thumb = ScrollBar->Blurred;
    if (ScrollBar->PosX1 == ScrollBar->PosX2)
    {
        Up->ActiveArea.X1 = Thumb.PosX - Thumb.ScaleX * 0.5f;
        Up->ActiveArea.X2 = Thumb.ScaleX * 0.5f + Thumb.PosX;
        Up->ActiveArea.Y1 = ScrollBar->PosY1;
        Up->ActiveArea.Y2 = Thumb.PosY - Thumb.ScaleY * 0.5f;
        Down->ActiveArea.X1 = Thumb.PosX - Thumb.ScaleX * 0.5f;
        Down->ActiveArea.X2 = Thumb.ScaleX * 0.5f + Thumb.PosX;
        Down->ActiveArea.Y1 = Thumb.ScaleY * 0.5f + Thumb.PosY;
        Down->ActiveArea.Y2 = ScrollBar->PosY2;
    }
    else if (ScrollBar->PosY1 == ScrollBar->PosY2)
    {
        Up->ActiveArea.Y1 = Thumb.PosY - Thumb.ScaleY * 0.5f;
        Up->ActiveArea.Y2 = Thumb.ScaleY * 0.5f + Thumb.PosY;
        Up->ActiveArea.X1 = ScrollBar->PosX1;
        Up->ActiveArea.X2 = Thumb.PosX - Thumb.ScaleX * 0.5f;
        Down->ActiveArea.Y1 = Thumb.PosY - Thumb.ScaleY * 0.5f;
        Down->ActiveArea.Y2 = Thumb.ScaleY * 0.5f + Thumb.PosY;
        Down->ActiveArea.X1 = Thumb.ScaleX * 0.5f + Thumb.PosX;
        Down->ActiveArea.X2 = ScrollBar->PosX2;
    }
    else
        GLog->Logf(NAME_Warning, TEXT("Only vertical and horizonatal PageUpArea & PageDownArea supported!"));
    // only the page up area's centre is kept up to date
    Up->ActiveArea.PosX = (Up->ActiveArea.X2 + Up->ActiveArea.X1) * 0.5f;
    Up->ActiveArea.PosY = (Up->ActiveArea.Y2 + Up->ActiveArea.Y1) * 0.5f;
}

// 0x0023bc13
void AMenuBase::execLayoutMenuScrollBar(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuScrollBar, ScrollBar);
    P_FINISH;
    LayoutMenuScrollBar(ScrollBar);
}

// 0x0023bc9b
void AMenuBase::execLayoutMenuScrollBarEx(FFrame& Stack, RESULT_DECL)
{
    P_GET_WIDGET(FMenuScrollBar, ScrollBar);
    P_GET_WIDGET(FMenuActiveWidget, PageUpArea);
    P_GET_WIDGET(FMenuActiveWidget, PageDownArea);
    P_FINISH;
    LayoutMenuScrollBarEx(ScrollBar, PageUpArea, PageDownArea);
}

struct FMenuNativeObject
{
    virtual ~FMenuNativeObject() {}
};

// port: where each menu drew its A, B, X and Y button hints in its last frame, so a click there can press the button
namespace
{
struct FPadHints
{
    FRenderBounds Bounds[4];
    bool bHave[4] = {};
};
std::map<AMenuBase*, FPadHints> GPadHints;
// where the last plain sprite or text was drawn
FRenderBounds GLastPlainBounds;

void NotePadHint(AMenuBase* Menu, UStructProperty* Prop, FMenuWidgetBase* Widget, const FRenderBounds& Bounds)
{
    const TCHAR* Name = Prop->GetName();
    const INT Letter = Name[0] == 'A' ? 0 : Name[0] == 'B' ? 1 : Name[0] == 'X' ? 2 : Name[0] == 'Y' ? 3 : -1;
    if (Letter < 0 || Widget->bHidden || Bounds.X1 > Bounds.X2 || (appStricmp(Name + 1, TEXT("ButtonIcon")) && appStricmp(Name + 1, TEXT("Label"))))
        return;
    FPadHints& Hints = GPadHints[Menu];
    FRenderBounds& B = Hints.Bounds[Letter];
    if (!Hints.bHave[Letter])
        B = Bounds;
    else
    {
        B.X1 = Min(B.X1, Bounds.X1);
        B.Y1 = Min(B.Y1, Bounds.Y1);
        B.X2 = Max(B.X2, Bounds.X2);
        B.Y2 = Max(B.Y2, Bounds.Y2);
    }
    Hints.bHave[Letter] = true;
}

UBOOL MenuPadHintAt(UViewport* Viewport, FLOAT X, FLOAT Y, INT& PadKey)
{
    AMenuBase* Menu = Viewport && Viewport->Console ? Cast<AMenuBase>(Viewport->Console->CurMenu) : nullptr;
    if (!Menu || Menu->CanvasSizeX <= 0.f || Menu->CanvasSizeY <= 0.f)
        return 0;
    auto Found = GPadHints.find(Menu);
    if (Found == GPadHints.end())
        return 0;
    const FLOAT NX = X / Menu->CanvasSizeX, NY = Y / Menu->CanvasSizeY;
    for (INT i = 0; i < 4; i++)
    {
        const FRenderBounds& B = Found->second.Bounds[i];
        if (Found->second.bHave[i] && B.X1 <= NX && NX <= B.X2 && B.Y1 <= NY && NY <= B.Y2)
        {
            PadKey = 200 + i;
            return 1;
        }
    }
    return 0;
}

struct FInstallPadHints
{
    FInstallPadHints() { GMenuPadHintAt = MenuPadHintAt; }
} GInstallPadHints;
}

// 0x0023df8a
void AMenuBase::Destroy()
{
    GPadHints.erase(this);
    delete NativeObject;
    NativeObject = nullptr;
    Super::Destroy();
}

void AMenuBase::PostScriptDestroyed()
{
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        UStructProperty* Prop = Cast<UStructProperty>(*It);
        if (!Prop || !IsMenuClass(Prop, FName(NAME_MenuActor)))
            continue;
        for (INT i = 0; i < Prop->ArrayDim; i++)
        {
            FMenuActor* MenuActor = (FMenuActor*)((BYTE*)this + Prop->Offset + i * Prop->GetElementSize());
            if (MenuActor->Actor)
            {
                XLevel->DestroyActor(MenuActor->Actor, 0);
                MenuActor->Actor = NULL;
            }
        }
    }
}

void AMenuBase::CalcPivotCoords(BYTE DrawPivot, FLOAT& X, FLOAT& Y, FLOAT W, FLOAT H)
{
    switch (DrawPivot)
    {
    case 0: // top left
        break;
    case 1: // top
        X -= W * 0.5f;
        break;
    case 2: // top right
        X -= W;
        break;
    case 3: // right
        X -= W;
        Y -= H * 0.5f;
        break;
    case 4: // bottom right
        X -= W;
        Y -= H;
        break;
    case 5: // bottom
        X -= W * 0.5f;
        Y -= H;
        break;
    case 6: // bottom left
        Y -= H;
        break;
    case 7: // left
        Y -= H * 0.5f;
        break;
    case 8: // centre
        X -= W * 0.5f;
        Y -= H * 0.5f;
        break;
    default:
        GLog->Logf(NAME_Error, TEXT("CalcPivotCoords() -- Unknown DrawPivot"));
    }
}

// 0x00242fc1. loads each listed package and keeps its objects referenced.
void APreCacheGame::execCachePackageList(FFrame& Stack, RESULT_DECL)
{
    P_FINISH;
    DOUBLE Start = appSeconds();
    for (INT i = 0; i < PackageList.Num(); i++)
    {
        UPackage* Package = Cast<UPackage>(LoadPackage(NULL, *PackageList[i], 2));
        if (!Package)
        {
            GLog->Logf(NAME_Error, TEXT("Couldn't pre-cache %s!"), *PackageList[i]);
            continue;
        }
        for (INT j = 0; j < GObjObjects.Num(); j++)
            if (GObjObjects[j] && GObjObjects[j]->IsIn(Package))
                Cache.AddItem(GObjObjects[j]);
    }
    GLog->Logf(NAME_Log, TEXT("CacheMenuClasses (%f seconds)"), appSeconds() - Start);
}

// ---------------------------------------------------------------------------------------------- drawing

// a colour as the colour plane DrawTile takes
static FPlane MenuColorPlane(FColor C)
{
    return FPlane(C.R * (1.f / 255.f), C.G * (1.f / 255.f), C.B * (1.f / 255.f), C.A * (1.f / 255.f));
}


// a faint box over a region in normalised coordinates, for the debug displays
static void DrawDebugBox(UCanvas* Canvas, FLOAT X, FLOAT Y, FLOAT XL, FLOAT YL)
{
    Canvas->CurX = X;
    Canvas->CurY = Y;
    Canvas->Style = 6; // STY_Additive
    Canvas->DrawColor = FColor(255, 255, 255, 128);
    Canvas->DrawTile((UTexture*)UObject::StaticFindObject(UTexture::StaticClass(), ANY_PACKAGE, TEXT("DefaultTexture")), Canvas->OrgX + Canvas->CurX, Canvas->OrgY + Canvas->CurY, XL,
        YL, 0.f, 0.f, 128.f, 128.f, Canvas->Z, MenuColorPlane(Canvas->DrawColor), FPlane(0.f, 0.f, 0.f, 0.f));
}

void AMenuBase::execDrawMenu(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UCanvas, C);
    P_GET_UBOOL(HasFocus);
    P_FINISH;
    DrawMenu(C, HasFocus);
}

void AMenuBase::DrawMenu(UCanvas* Canvas, UBOOL bInFocus)
{
    bHasFocus = bInFocus & 1;
    CanvasSizeX = Canvas->ClipX;
    CanvasSizeY = Canvas->ClipY;
    // the menus are laid out for 800 by 600, and no wider than 3 to 2
    ResScaleX = Canvas->ClipX * 0.00125f;
    ResScaleY = Canvas->ClipY * (1.f / 600.f);
    if (1.5f < ResScaleX / ResScaleY)
        ResScaleX = ResScaleY = ResScaleY * 1.5f;
    NormalToScreenScaleX = Canvas->ClipX * ResScaleX;
    NormalToScreenScaleY = Canvas->ClipY * ResScaleY;
    ScreenToNormalScaleX = 1.f / NormalToScreenScaleX;
    ScreenToNormalScaleY = 1.f / NormalToScreenScaleY;
    // port: the hints are found again each frame
    GPadHints.erase(this);
    // port: a menu re-anchors on a wide screen apart from the hud under it
    FCanvasUtil* Util = Canvas->pCanvasUtil;
    const INT OldLayer = Util ? Util->PortLayer : 0;
    if (Util)
        Util->PortSetLayer(1);
    for (INT Pass = 0; DrawMenu(Canvas, GetClass(), (BYTE*)this, Pass); Pass++)
    {
    }
    if (Util)
        Util->PortSetLayer(OldLayer);
    // the xbox draws no mouse cursor: where a focused menu that shows one would draw it, it calls an empty function.
    // the pc (0x1070af50) draws its own cursor there, and the widget under it takes the focus.
    const UBOOL bCursor = GIsPCRelease && bShowMouseCursor && !bHideMouseCursor && bInFocus;
    if (bCursor && !GIsLoadingLevel && MouseCursorTexture)
    {
        const FColor OldColor = Canvas->DrawColor;
        const FPlane OldModulate = Canvas->ColorModulate;
        const BYTE OldStyle = Canvas->Style;
        Canvas->DrawColor = FColor(255, 255, 255, 255);
        Canvas->ColorModulate = FPlane(1.f, 1.f, 1.f, 1.f);
        Canvas->Style = 5; // STY_Alpha
        const INT USize = MouseCursorTexture->MaterialUSize(), VSize = MouseCursorTexture->MaterialVSize();
        Canvas->DrawTile(MouseCursorTexture, MouseX + Canvas->OrgX, MouseY + Canvas->OrgY, USize * ResScaleX * MouseCursorScale,
            VSize * ResScaleY * MouseCursorScale, 0.f, 0.f, (FLOAT)(USize - 1), (FLOAT)(VSize - 1), Canvas->Z, MenuColorPlane(Canvas->DrawColor),
            FPlane(0.f, 0.f, 0.f, 0.f));
        Canvas->ColorModulate = OldModulate;
        Canvas->DrawColor = OldColor;
        Canvas->Style = OldStyle;
    }
    if (!bDeferAutoFocus)
    {
        if (bCursor && TravelMenu == this)
            HandleMouseMove(1);
        return;
    }
    if (WidgetInAutoFocus)
    {
        FocusOnWidget(WidgetInAutoFocus, StructInAutoFocus, bDeferAutoFocusMouseMove);
        WidgetInAutoFocus = NULL;
        StructInAutoFocus = NULL;
    }
    // pc: with nothing in focus, the widget under the mouse gets it first
    if (GIsPCRelease && !WidgetInFocus)
        HandleMouseMove(0);
    FMenuActiveWidget* Widget = WidgetInFocus;
    if (Widget && Widget->bIgnoreController)
    {
        FocusOnNothing();
        Widget = NULL;
    }
    if (!Widget && bDeferAutoFocusMouseMove)
    {
        FocusOnSomething();
        Widget = WidgetInFocus;
    }
    if (Widget)
    {
        // the mouse goes to the middle of the focused widget, or near the right of an edit box. port: the xbox and the
        // pc scale by NormalToScreenScale, which is the canvas size only 800 wide; the pc's mouse then lands off the
        // widget, and its hover takes the focus away. the canvas size, as FocusOnWidget uses, puts it on.
        const FLOAT ScaleX = GIsPCRelease ? CanvasSizeX : NormalToScreenScaleX, ScaleY = GIsPCRelease ? CanvasSizeY : NormalToScreenScaleY;
        MouseX = (Widget->ActiveArea.X1 + Widget->ActiveArea.X2) * ScaleX * 0.5f;
        MouseY = (Widget->ActiveArea.Y2 + Widget->ActiveArea.Y1) * ScaleY * 0.5f;
        if (IsMenuClass(Widget, FName(NAME_MenuEditBox)))
            MouseX = static_cast<FLOAT>((Widget->ActiveArea.X2 - Widget->ActiveArea.X1) * ScaleX * 0.45 + MouseX);
        APlayerController* Player = Cast<APlayerController>(Owner);
        if (Player && Player->Player)
        {
            FStringOutputDevice Out;
            Player->Player->Exec(*FString::Printf(TEXT("SETMOUSE %d %d"), static_cast<INT>(MouseX), static_cast<INT>(MouseY)), Out);
            if (Out.Len())
                GLog->Logf(NAME_Error, TEXT("Couldn't set mouse: %s"), *Out);
        }
    }
    bDeferAutoFocus = 0;
}

UBOOL AMenuBase::DrawMenu(UCanvas* Canvas, UStruct* Struct, BYTE* Data, INT Pass)
{
    UBOOL bMorePasses = 0;
    for (FBaseFirstPropertyIterator It(Struct); It; ++It)
    {
        UProperty* Property = *It;
        if (Property->Category == FName(NAME_MenuDefault))
            continue;
        UStructProperty* Prop = Cast<UStructProperty>(Property);
        if (!Prop)
            continue;
        if (IsMenuClass(Prop, FName(NAME_MenuWidgetBase)))
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
            {
                FMenuWidgetBase* Widget = (FMenuWidgetBase*)(Data + Prop->Offset + Prop->GetElementSize() * i);
                if (Widget->bHidden || Widget->Pass < Pass)
                    continue;
                if (Pass < Widget->Pass)
                    bMorePasses = 1;
                else if (!DrawMenuWidgetBase(Canvas, Widget, (EName)Prop->Struct->GetFName().GetIndex()))
                    DrawMenuWidgetBase(Canvas, Widget, Prop);
                else if (IsMenuClass(Prop, FName(NAME_MenuSprite)) || IsMenuClass(Prop, FName(NAME_MenuText)))
                    NotePadHint(this, Prop, Widget, GLastPlainBounds); // port: for clicks on button hints
            }
        }
        else if (IsMenuClass(Prop, FName(NAME_MenuScrollArea)))
        {
            // scroll areas show in pass 5 when DrawScrollAreas is set
            if (DrawScrollAreas && Pass < 6)
            {
                if (Pass < 5)
                    bMorePasses = 1;
                else
                {
                    for (INT i = 0; i < Prop->ArrayDim; i++)
                        DrawScrollArea(Canvas, (FMenuScrollArea*)(Data + Prop->Offset + Prop->GetElementSize() * i));
                }
            }
        }
        else
        {
            for (INT i = 0; i < Prop->ArrayDim; i++)
                bMorePasses |= DrawMenu(Canvas, Prop->Struct, Data + Prop->Offset + Prop->GetElementSize() * i, Pass);
        }
    }
    return bMorePasses;
}

// an active widget's area is where it drew; DrawRenderBounds outlines it
static void SetActiveArea(UCanvas* Canvas, FMenuWidgetBase* Widget, const FRenderBounds& Bounds, UBOOL bDrawBounds, FLOAT ScaleX,
    FLOAT ScaleY)
{
    FMenuActiveWidget* Active = (FMenuActiveWidget*)Widget;
    Active->ActiveArea = Bounds;
    Active->ActiveArea.PosX = (Active->ActiveArea.X2 + Active->ActiveArea.X1) * 0.5f;
    Active->ActiveArea.PosY = (Active->ActiveArea.Y2 + Active->ActiveArea.Y1) * 0.5f;
    if (bDrawBounds)
        DrawDebugBox(Canvas, ScaleX * Bounds.X1 * Canvas->ClipX, Canvas->ClipY * ScaleY * Bounds.Y1,
            (Bounds.X2 - Bounds.X1) * ScaleX * Canvas->ClipX, (Bounds.Y2 - Bounds.Y1) * Canvas->ClipY * ScaleY);
}

static FRenderBounds EmptyBounds()
{
    FRenderBounds Bounds;
    Bounds.X1 = Bounds.Y1 = 3.4028235e38f;
    Bounds.X2 = Bounds.Y2 = -3.4028235e38f;
    Bounds.PosX = Bounds.PosY = 0.f;
    return Bounds;
}

UBOOL AMenuBase::DrawMenuWidgetBase(UCanvas* Canvas, FMenuWidgetBase* Widget, UStructProperty* Prop)
{
    FRenderBounds Bounds = EmptyBounds();
    if (IsMenuClass(Prop, FName(NAME_MenuMovie)))
        DrawMenuMovie(Canvas, (FMenuMovie*)Widget, Bounds);
    else if (IsMenuClass(Prop, FName(NAME_MenuSprite)))
        DrawMenuSprite(Canvas, (FMenuSprite*)Widget, Bounds);
    else if (IsMenuClass(Prop, FName(NAME_MenuText)))
        DrawMenuText(Canvas, (FMenuText*)Widget, Bounds);
    else if (IsMenuClass(Prop, FName(NAME_MenuDecoText)))
        DrawMenuDecoText(Canvas, (FMenuDecoText*)Widget);
    else
    {
        // the active widgets; edit boxes and button enums are drawn as plain button text here
        if (IsMenuClass(Prop, FName(NAME_MenuBindingBox)))
            DrawMenuBindingBox(Canvas, (FMenuBindingBox*)Widget, Bounds);
        else if (IsMenuClass(Prop, FName(NAME_MenuButtonSprite)))
            DrawMenuButtonSprite(Canvas, (FMenuButtonSprite*)Widget, Bounds);
        else if (IsMenuClass(Prop, FName(NAME_MenuButtonText)) || IsMenuClass(Prop, FName(NAME_MenuEditBox)))
            DrawMenuButtonText(Canvas, (FMenuButtonText*)Widget, Bounds);
        else if (IsMenuClass(Prop, FName(NAME_MenuButtonEnum)))
            DrawMenuButtonEnum(Canvas, (FMenuButtonEnum*)Widget, Bounds);
        else if (IsMenuClass(Prop, FName(NAME_MenuCheckBoxSprite)))
            DrawMenuCheckBoxSprite(Canvas, (FMenuCheckBoxSprite*)Widget, Bounds);
        else if (IsMenuClass(Prop, FName(NAME_MenuCheckBoxText)))
            DrawMenuCheckBoxText(Canvas, (FMenuCheckBoxText*)Widget, Bounds);
        else if (IsMenuClass(Prop, FName(NAME_MenuStringList)))
        {
            DrawMenuStringList(Canvas, (FMenuStringList*)Widget);
            return 1;
        }
        else if (IsMenuClass(Prop, FName(NAME_MenuLayer)))
        {
            DrawMenuLayer(Canvas, (FMenuLayer*)Widget);
            return 1;
        }
        else if (IsMenuClass(Prop, FName(NAME_MenuActor)))
        {
            DrawMenuActor(Canvas, (FMenuActor*)Widget);
            return 1;
        }
        else
            return 0;
        SetActiveArea(Canvas, Widget, Bounds, DrawRenderBounds, 1.f, 1.f);
    }
    return 1;
}

UBOOL AMenuBase::DrawMenuWidgetBase(UCanvas* Canvas, FMenuWidgetBase* Widget, EName Type)
{
    FRenderBounds Bounds = EmptyBounds();
    switch (Type)
    {
    case NAME_MenuSprite:
        DrawMenuSprite(Canvas, (FMenuSprite*)Widget, Bounds);
        GLastPlainBounds = Bounds;
        return 1;
    case NAME_MenuText:
        DrawMenuText(Canvas, (FMenuText*)Widget, Bounds);
        GLastPlainBounds = Bounds;
        return 1;
    case NAME_MenuDecoText:
        DrawMenuDecoText(Canvas, (FMenuDecoText*)Widget);
        return 1;
    case NAME_MenuActiveWidget:
        return 1;
    case NAME_MenuButtonSprite:
        DrawMenuButtonSprite(Canvas, (FMenuButtonSprite*)Widget, Bounds);
        break;
    case NAME_MenuButtonText:
        DrawMenuButtonText(Canvas, (FMenuButtonText*)Widget, Bounds);
        break;
    case NAME_MenuButtonEnum:
        DrawMenuButtonEnum(Canvas, (FMenuButtonEnum*)Widget, Bounds);
        break;
    case NAME_MenuCheckBoxSprite:
    case NAME_MenuScrollBar:
        DrawMenuCheckBoxSprite(Canvas, (FMenuCheckBoxSprite*)Widget, Bounds);
        break;
    case NAME_MenuCheckBoxText:
        DrawMenuCheckBoxText(Canvas, (FMenuCheckBoxText*)Widget, Bounds);
        break;
    case NAME_MenuEditBox:
        DrawMenuEditBox(Canvas, (FMenuEditBox*)Widget, Bounds);
        break;
    case NAME_MenuStringList:
        DrawMenuStringList(Canvas, (FMenuStringList*)Widget);
        return 1;
    case NAME_MenuBindingBox:
        DrawMenuBindingBox(Canvas, (FMenuBindingBox*)Widget, Bounds);
        break;
    case NAME_MenuLayer:
        DrawMenuLayer(Canvas, (FMenuLayer*)Widget);
        return 1;
    case NAME_MenuActor:
        DrawMenuActor(Canvas, (FMenuActor*)Widget);
        return 1;
    case NAME_MenuProgressBar:
        DrawMenuProgressBar(Canvas, (FMenuProgressBar*)Widget, Bounds);
        return 1;
    case NAME_MenuMovie:
        DrawMenuMovie(Canvas, (FMenuMovie*)Widget, Bounds);
        return 1;
    default:
        return 0;
    }
    SetActiveArea(Canvas, Widget, Bounds, DrawRenderBounds, ResScaleX, ResScaleY);
    return 1;
}

UBOOL AMenuBase::ShouldDrawFocused(FMenuActiveWidget* Widget)
{
    // not while the menu is out of focus or still fading in
    if (!bHasFocus || (CrossFadeLevel < 1.f && CrossFadeDir != 2) || (ModulateLevel < 1.f && ModulateDir != 2))
        return 0;
    if (!Widget->bHasFocus && !Widget->bDrawFocused)
        return Widget == DefaultFocusWidget;
    return 1;
}

void AMenuBase::RemapFont(UFont*& Font, FLOAT& ScaleX, FLOAT& ScaleY)
{
    FFontMapping* Best = NULL;
    for (INT i = 0; i < FontMappings.Num(); i++)
    {
        FFontMapping& Mapping = FontMappings[i];
        if (Mapping.OrigFont != Font)
            continue;
        if (Best)
        {
            FLOAT BestDiff = static_cast<FLOAT>(Best->ResX) - CanvasSizeX;
            if (BestDiff < 0.f)
                BestDiff = 0.f - BestDiff;
            FLOAT Diff = static_cast<FLOAT>(Mapping.ResX) - CanvasSizeX;
            if (Diff < 0.f)
                Diff = 0.f - Diff;
            if (BestDiff <= Diff)
                continue;
        }
        Best = &Mapping;
    }
    if (Best)
    {
        Font = Best->DestFont;
        ScaleX = ScaleX * Best->ScaleAdjustment;
        ScaleY = ScaleY * Best->ScaleAdjustment;
    }
}

void AMenuBase::execGetWrappedTextHeight(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(UCanvas, C);
    P_GET_WIDGET(FMenuText, MenuText);
    P_FINISH;
    *(INT*)Result = GetWrappedTextHeight(C, MenuText);
}

INT AMenuBase::GetWrappedTextHeight(UCanvas* Canvas, FMenuText* MenuText)
{
    if (!MenuText->Text.Len())
        return 0;
    UFont* Font = MenuText->MenuFont;
    FLOAT ScaleX = MenuText->ScaleX;
    FLOAT ScaleY = MenuText->ScaleY;
    if (!MenuText->bNoFontRemapping)
    {
        RemapFont(Font, ScaleX, ScaleY);
        ScaleX = ResScaleX * ScaleX;
        ScaleY = ResScaleY * ScaleY;
    }
    const FLOAT X = MenuText->PosX * Canvas->ClipX;
    Canvas->CurX = X;
    Canvas->CurY = Canvas->ClipY * MenuText->PosY;
    Canvas->SpaceX = static_cast<FLOAT>(MenuText->Kerning);
    const SQWORD OldClipX = static_cast<SQWORD>(Canvas->ClipX);
    Canvas->ClipX = CanvasSizeX * MenuText->MaxSizeX + X;
    INT XL, YL;
    // the text itself is the format
    Canvas->WrappedStrLenf(Font, ScaleX, ScaleY, XL, YL, *MenuText->Text);
    Canvas->ClipX = static_cast<FLOAT>(static_cast<DWORD>(OldClipX));
    return YL;
}

// the sprite's layout on screen, and Bounds grown to take it in
static UBOOL LayoutSprite(AMenuBase* Menu, UCanvas* Canvas, FMenuSprite* Sprite, FRenderBounds& Bounds, AMenuBase::FSpriteLayoutInfo& Info)
{
    Info.U = static_cast<FLOAT>(Sprite->TextureCoords.X1);
    Info.V = static_cast<FLOAT>(Sprite->TextureCoords.Y1);
    Info.VL = static_cast<FLOAT>(Sprite->TextureCoords.Y2 - Sprite->TextureCoords.Y1) + 1.f;
    Info.UL = static_cast<FLOAT>(Sprite->TextureCoords.X2 - Sprite->TextureCoords.X1) + 1.f;
    Info.X = Sprite->PosX * Canvas->ClipX;
    Info.Y = Sprite->PosY * Canvas->ClipY;
    if (Sprite->ScaleMode == 2 || Sprite->ScaleMode == 3)
    {
        Info.XL = Sprite->ScaleX * Canvas->ClipX;
        Info.YL = Sprite->ScaleY * Canvas->ClipY;
    }
    else
    {
        Info.XL = Menu->ResScaleX * Sprite->ScaleX * Info.UL;
        Info.YL = Menu->ResScaleY * Sprite->ScaleY * Info.VL;
    }
    AMenuBase::CalcPivotCoords(Sprite->DrawPivot, Info.X, Info.Y, Info.XL, Info.YL);
    Bounds.X1 = Min(Bounds.X1, Info.X / Menu->CanvasSizeX);
    Bounds.Y1 = Min(Bounds.Y1, Info.Y / Menu->CanvasSizeY);
    Bounds.X2 = Max(Bounds.X2, (Info.XL + Info.X) / Menu->CanvasSizeX);
    Bounds.Y2 = Max(Bounds.Y2, (Info.YL + Info.Y) / Menu->CanvasSizeY);
    Bounds.PosX = Sprite->PosX;
    Bounds.PosY = Sprite->PosY;
    Canvas->Style = Sprite->RenderStyle;
    Canvas->DrawColor = Sprite->DrawColor;
    return 1;
}

// 0x0023b4d5. name invented.
static void GetDecoTextRow(FMenuDecoText* DecoText, INT Row, TCHAR* Buffer, INT Count)
{
    const FString& Text = DecoText->Text->Rows[Row];
    appStrncpy(Buffer, *Text, Count);
    if (!DecoText->bCapitalizeText)
        return;
    const INT Len = Min(Text.Len(), Count);
    for (INT i = 0; i < Len; i++)
        Buffer[i] = appToUpper(Buffer[i]);
}

void AMenuBase::DrawMenuDecoText(UCanvas* Canvas, FMenuDecoText* DecoText)
{
    if (!DecoText->Text || !DecoText->Text->Rows.Num())
        return;
    Canvas->Style = DecoText->RenderStyle;
    const FPlane Color = MenuColorPlane(DecoText->DrawColor);
    UFont* Font = DecoText->MenuFont;
    FLOAT ScaleX = DecoText->ScaleX;
    FLOAT ScaleY = DecoText->ScaleY;
    RemapFont(Font, ScaleX, ScaleY);
    ScaleX *= ResScaleX;
    ScaleY *= ResScaleY;

    INT CharXL, CharYL;
    Canvas->ClippedStrLen(Font, ScaleX, ScaleY, CharXL, CharYL, TEXT("A"));
    FLOAT X = Canvas->ClipX * DecoText->PosX;
    FLOAT Y = Canvas->ClipY * DecoText->PosY;
    INT Row = DecoText->CurrentRow - DecoText->RowCount + 1;
    if (Row < 0)
        Row = 0;
    Canvas->DrawColor = DecoText->DrawColor;

    TCHAR Buffer[0x100];
    for (; Row < DecoText->CurrentRow; Row++)
    {
        GetDecoTextRow(DecoText, Row, Buffer, ARRAY_COUNT(Buffer));
        Canvas->CurX = X;
        Canvas->CurY = Y;
        Canvas->ClippedPrint(Font, ScaleX, ScaleY, 0, Buffer);
        Y += (FLOAT)CharYL;
    }

    // the row being typed, then the cursor after it
    GetDecoTextRow(DecoText, Row, Buffer, Min(DecoText->CurrentColumn + 1, 0x100));
    Canvas->CurX = X;
    Canvas->CurY = Y;
    Canvas->ClippedPrint(Font, ScaleX, ScaleY, 0, Buffer);
    INT TextXL, TextYL;
    Canvas->ClippedStrLen(Font, ScaleX, ScaleY, TextXL, TextYL, Buffer);
    X += (FLOAT)TextXL;
    if (!DecoText->bShowCursor)
        return;
    const INT RowLen = DecoText->Text->Rows[DecoText->CurrentRow].Len();
    if (RowLen && RowLen <= DecoText->CurrentColumn)
        X += (FLOAT)CharXL * DecoText->CursorOffset;
    if (WhiteTexture)
        Canvas->DrawTile(WhiteTexture, X, Y, (FLOAT)CharXL * DecoText->CursorScale, (FLOAT)CharYL * DecoText->CursorScale, 0.f, 0.f, 1.f, 1.f,
            Canvas->Z, Color, FPlane(0.f, 0.f, 0.f, 0.f));
}

void AMenuBase::DrawMenuSprite(UCanvas* Canvas, FMenuSprite* Sprite, FRenderBounds& Bounds)
{
    if (Sprite->bHidden || !Sprite->WidgetTexture)
        return;
    // no coordinates take the whole texture
    if (!Sprite->TextureCoords.X1 && !Sprite->TextureCoords.Y1 && !Sprite->TextureCoords.X2 && !Sprite->TextureCoords.Y2)
    {
        Sprite->TextureCoords.X2 = Sprite->WidgetTexture->MaterialUSize() - 1;
        Sprite->TextureCoords.Y2 = Sprite->WidgetTexture->MaterialVSize() - 1;
    }
    FSpriteLayoutInfo Info;
    LayoutSprite(this, Canvas, Sprite, Bounds, Info);
    if (Sprite->ScaleMode == 0 || Sprite->ScaleMode == 2)
        DrawMenuSpriteScaled(Canvas, Sprite, Info);
    else
        DrawMenuSpriteStretched(Canvas, Sprite, Info);
}

void AMenuBase::DrawMenuSpriteScaled(UCanvas* Canvas, FMenuSprite* Sprite, FSpriteLayoutInfo& Info)
{
    Canvas->CurX = Info.X;
    Canvas->CurY = Info.Y;
    Canvas->DrawTile(Sprite->WidgetTexture, Canvas->OrgX + Canvas->CurX, Canvas->OrgY + Info.Y, Info.XL, Info.YL, Info.U, Info.V, Info.UL,
        Info.VL, Canvas->Z, MenuColorPlane(Canvas->DrawColor), FPlane(0.f, 0.f, 0.f, 0.f));
}

void AMenuBase::DrawMenuSpriteStretched(UCanvas* Canvas, FMenuSprite* Sprite, FSpriteLayoutInfo& Info)
{
    FLOAT CornerX = Info.UL * 0.5f;
    if (Info.XL * 0.5f < Info.UL * 0.5f)
        CornerX = Info.XL * 0.5f;
    FLOAT CornerY = Info.VL * 0.5f;
    if (Info.YL * 0.5f < Info.VL * 0.5f)
        CornerY = Info.YL * 0.5f;
    // corners
    FSpriteLayoutInfo Part;
    Part.UL = Part.XL = CornerX;
    Part.VL = Part.YL = CornerY;
    Part.X = Info.X;
    Part.Y = Info.Y;
    Part.U = Info.U;
    Part.V = Info.V;
    DrawMenuSpriteScaled(Canvas, Sprite, Part);
    Part.X = (Info.XL + Info.X) - CornerX;
    Part.Y = Info.Y;
    Part.U = (Info.U + Info.UL) - CornerX;
    Part.V = Info.V;
    DrawMenuSpriteScaled(Canvas, Sprite, Part);
    Part.X = Info.X;
    Part.Y = (Info.Y + Info.YL) - CornerY;
    Part.U = Info.U;
    Part.V = (Info.VL + Info.V) - CornerY;
    DrawMenuSpriteScaled(Canvas, Sprite, Part);
    Part.X = (Info.XL + Info.X) - CornerX;
    Part.Y = (Info.Y + Info.YL) - CornerY;
    Part.U = (Info.U + Info.UL) - CornerX;
    Part.V = (Info.VL + Info.V) - CornerY;
    DrawMenuSpriteScaled(Canvas, Sprite, Part);
    // top and bottom edges
    const FLOAT EdgeX = Info.XL - CornerX * 2.f;
    if (0.f < EdgeX)
    {
        Part.X = CornerX + Info.X;
        Part.YL = CornerY;
        Part.VL = CornerY;
        Part.U = Info.UL * 0.5f + Info.U;
        Part.Y = Info.Y;
        Part.V = Info.V;
        Part.UL = 1.f;
        Part.XL = EdgeX;
        DrawMenuSpriteScaled(Canvas, Sprite, Part);
        Part.Y = (Info.Y + Info.YL) - CornerY;
        Part.V = (Info.VL + Info.V) - CornerY;
        DrawMenuSpriteScaled(Canvas, Sprite, Part);
    }
    // left and right edges
    const FLOAT EdgeY = Info.YL - CornerY * 2.f;
    if (0.f < EdgeY)
    {
        Part.VL = 1.f;
        Part.Y = Info.Y + CornerY;
        Part.V = Info.VL * 0.5f + Info.V;
        Part.X = Info.X;
        Part.U = Info.U;
        Part.XL = CornerX;
        Part.UL = CornerX;
        Part.YL = EdgeY;
        DrawMenuSpriteScaled(Canvas, Sprite, Part);
        Part.X = (Info.XL + Info.X) - CornerX;
        Part.U = (Info.U + Info.UL) - CornerX;
        DrawMenuSpriteScaled(Canvas, Sprite, Part);
    }
    // the middle
    if (0.f < EdgeX && 0.f < EdgeY)
    {
        Part.X = CornerX + Info.X;
        Part.UL = 1.f;
        Part.VL = 1.f;
        Part.Y = Info.Y + CornerY;
        Part.U = Info.UL * 0.5f + Info.U;
        Part.V = Info.VL * 0.5f + Info.V;
        Part.XL = EdgeX;
        Part.YL = EdgeY;
        DrawMenuSpriteScaled(Canvas, Sprite, Part);
    }
}

void AMenuBase::DrawMenuMovie(UCanvas* Canvas, FMenuMovie* Movie, FRenderBounds& Bounds)
{
    if (Movie->bHidden || !Movie->MovieTex)
        return;
    if (!Movie->TextureCoords.X1 && !Movie->TextureCoords.Y1 && !Movie->TextureCoords.X2 && !Movie->TextureCoords.Y2)
    {
        Movie->TextureCoords.X2 = Movie->MovieTex->MaterialUSize() - 1;
        Movie->TextureCoords.Y2 = Movie->MovieTex->MaterialVSize() - 1;
        Movie->TextureCoords.X2 = Movie->MovieTex->MaterialUSize() * Movie->TextureCoords.X2;
        Movie->TextureCoords.Y2 = Movie->MovieTex->MaterialVSize() * Movie->TextureCoords.Y2;
    }
    // a movie widget has the sprite's layout, and the xbox draws it with the sprite code
    FMenuSprite* Sprite = (FMenuSprite*)Movie;
    FSpriteLayoutInfo Info;
    LayoutSprite(this, Canvas, Sprite, Bounds, Info);
    if (Movie->ScaleMode == 0 || Movie->ScaleMode == 2)
        DrawMenuSpriteScaled(Canvas, Sprite, Info);
    else
        DrawMenuSpriteStretched(Canvas, Sprite, Info);
}

void AMenuBase::DrawMenuProgressBar(UCanvas* Canvas, FMenuProgressBar* ProgressBar, FRenderBounds& Bounds)
{
    if (ProgressBar->BarBack.WidgetTexture)
    {
        Canvas->DrawColor = ProgressBar->BarBack.DrawColor;
        Canvas->DrawTileStretched(ProgressBar->BarBack.WidgetTexture, ProgressBar->BarBack.PosX * Canvas->ClipX,
            ProgressBar->BarBack.PosY * Canvas->ClipY, ProgressBar->BarWidth * Canvas->ClipX, ProgressBar->BarHeight * Canvas->ClipY);
    }
    if (ProgressBar->BarTop.WidgetTexture && ProgressBar->Value > ProgressBar->Low)
    {
        if (ProgressBar->Value > ProgressBar->High)
            ProgressBar->Value = ProgressBar->High;
        Canvas->Style = 1;
        Canvas->DrawColor = ProgressBar->BarTop.DrawColor;
        Canvas->DrawTileStretched(ProgressBar->BarTop.WidgetTexture, ProgressBar->BarTop.PosX * Canvas->ClipX,
            ProgressBar->BarTop.PosY * Canvas->ClipY, (ProgressBar->BarWidth / ProgressBar->High) * ProgressBar->Value * Canvas->ClipX,
            ProgressBar->BarHeight * Canvas->ClipY);
    }
}

void AMenuBase::DrawMenuButtonBackground(UCanvas* Canvas, FMenuButton* Button, FRenderBounds& Bounds, FLOAT OffsetX, FLOAT OffsetY)
{
    // a hidden background leaves the bounds alone
    FRenderBounds Unused = Bounds;
    FRenderBounds* DrawBounds = &Bounds;
    if (Button->BackgroundFocused.bHidden || Button->BackgroundBlurred.bHidden)
        DrawBounds = &Unused;
    FMenuSprite* Background = ShouldDrawFocused(Button) ? &Button->BackgroundFocused : &Button->BackgroundBlurred;
    const FLOAT OldPosX = Background->PosX;
    const FLOAT OldPosY = Background->PosY;
    if (Button->bRelativeBackgroundCoords)
    {
        Background->PosX = OffsetX + Background->PosX;
        Background->PosY = Background->PosY + OffsetY;
    }
    DrawMenuSprite(Canvas, Background, *DrawBounds);
    Background->PosX = OldPosX;
    Background->PosY = OldPosY;
}

void AMenuBase::DrawMenuBindingBoxBackground(UCanvas* Canvas, FMenuBindingBox* BindingBox, FRenderBounds& Bounds)
{
    FRenderBounds Unused = Bounds;
    FRenderBounds* DrawBounds = &Bounds;
    if (BindingBox->BackgroundFocused.bHidden || BindingBox->BackgroundBlurred.bHidden)
        DrawBounds = &Unused;
    FMenuSprite* Background;
    if (BindingBox->bSelected)
        Background = &BindingBox->BackgroundSelected;
    else
        Background = ShouldDrawFocused(BindingBox) ? &BindingBox->BackgroundFocused : &BindingBox->BackgroundBlurred;
    DrawMenuSprite(Canvas, Background, *DrawBounds);
}

void AMenuBase::DrawMenuButtonSprite(UCanvas* Canvas, FMenuButtonSprite* ButtonSprite, FRenderBounds& Bounds)
{
    FMenuSprite* Sprite;
    if (!ShouldDrawFocused(ButtonSprite))
    {
        DrawMenuButtonBackground(Canvas, ButtonSprite, Bounds, ButtonSprite->Blurred.PosX, ButtonSprite->Blurred.PosY);
        Sprite = &ButtonSprite->Blurred;
    }
    else
    {
        DrawMenuButtonBackground(Canvas, ButtonSprite, Bounds, ButtonSprite->Focused.PosX, ButtonSprite->Focused.PosY);
        Sprite = &ButtonSprite->Focused;
    }
    DrawMenuSprite(Canvas, Sprite, Bounds);
}

void AMenuBase::DrawMenuCheckBoxSprite(UCanvas* Canvas, FMenuCheckBoxSprite* CheckBox, FRenderBounds& Bounds)
{
    const UBOOL bFocused = ShouldDrawFocused(CheckBox);
    FMenuSprite* Sprite;
    if (!CheckBox->bSelected)
        Sprite = bFocused ? &CheckBox->Focused : &CheckBox->Blurred;
    else
        Sprite = bFocused ? &CheckBox->SelectedFocused : &CheckBox->SelectedBlurred;
    DrawMenuButtonBackground(Canvas, CheckBox, Bounds, Sprite->PosX, Sprite->PosY);
    DrawMenuSprite(Canvas, Sprite, Bounds);
}

void AMenuBase::DrawMenuActor(UCanvas* Canvas, FMenuActor* MenuActor)
{
    if (!MenuActor->Actor)
        return;
    MenuActor->Actor->AmbientGlow = MenuActor->AmbientGlow;
    INT i = 0;
    for (; i < MenuActor->Lights.Num(); i++)
    {
        FMenuActorLight& Light = MenuActor->Lights[i];
        UCanvas::SetScreenLight(i, Light.Position, Light.Color, Light.Radius);
    }
    for (; i < 8; i++)
        UCanvas::SetScreenLight(i, FVector(0.f, 0.f, 0.f), FColor(0, 0, 0, 0), 0.f);
    Canvas->DrawScreenActor(MenuActor->Actor, 0, 1, MenuActor->FOV);
}

void AMenuBase::DrawScrollArea(UCanvas* Canvas, FMenuScrollArea* ScrollArea)
{
    DrawDebugBox(Canvas, Canvas->ClipX * ScrollArea->X1 * ResScaleX, ScrollArea->Y1 * Canvas->ClipY * ResScaleY,
        (ScrollArea->X2 - ScrollArea->X1) * Canvas->ClipX * ResScaleX, (ScrollArea->Y2 - ScrollArea->Y1) * Canvas->ClipY * ResScaleY);
}

void AMenuBase::DrawMenuText(UCanvas* Canvas, FMenuText* MenuText, const TCHAR* Text, FRenderBounds& Bounds, UBOOL bDraw)
{
    if (!MenuText->Text.Len())
        return;
    // the live update menu's word wrapped text gets more room
    if (MenuText->bWordWrap == 1 && MenuText->MaxSizeX == 0.6f && !appStricmp(GetName(), TEXT("MenuLiveAutoUpdate")))
        MenuText->MaxSizeX = 0.85f;
    FLOAT ScaleX = MenuText->ScaleX;
    INT Column = 0;
    UFont* Font = MenuText->MenuFont;
    FLOAT ScaleY = MenuText->ScaleY;
    if (!MenuText->bNoFontRemapping)
    {
        RemapFont(Font, ScaleX, ScaleY);
        ScaleX = ResScaleX * ScaleX;
        ScaleY = ResScaleY * ScaleY;
    }
    do
    {
        // the text up to the next tab
        TCHAR Segment[1024];
        DWORD Len = 0;
        do
        {
            const TCHAR C = *Text;
            if (!C)
                break;
            if (C == '\\' && Text[1] == 't')
            {
                Text += 2;
                break;
            }
            Text++;
            Segment[Len++] = C;
        } while (Len < 0x3ff);
        Segment[Len] = 0;
        FLOAT PosX;
        if (Column == 0)
            PosX = MenuText->PosX;
        else
        {
            if (static_cast<DWORD>(Column - 1) > 7)
                return;
            PosX = MenuText->TabStops[Column - 1];
        }
        const FLOAT PosY = MenuText->PosY;
        FLOAT X = Canvas->ClipX * PosX;
        FLOAT Y = Canvas->ClipY * PosY;
        Canvas->CurX = X;
        Canvas->CurY = Y;
        Canvas->SpaceX = static_cast<FLOAT>(MenuText->Kerning);
        if (!MenuText->bWordWrap)
            Canvas->ClipX = CanvasSizeX;
        else
            Canvas->ClipX = MenuText->MaxSizeX * CanvasSizeX + X;
        INT XL, YL;
        // the segment itself is the format
        if (!MenuText->bWordWrap)
            Canvas->ClippedStrLen(Font, ScaleX, ScaleY, XL, YL, Segment);
        else
            Canvas->WrappedStrLenf(Font, ScaleX, ScaleY, XL, YL, Segment);
        CalcPivotCoords(MenuText->DrawPivot, X, Y, static_cast<FLOAT>(XL), static_cast<FLOAT>(YL));
        Bounds.X1 = Min(Bounds.X1, X / CanvasSizeX);
        Bounds.Y1 = Min(Bounds.Y1, Y / CanvasSizeY);
        Bounds.X2 = Max(Bounds.X2, (static_cast<FLOAT>(XL) + X) / CanvasSizeX);
        Bounds.Y2 = Max(Bounds.Y2, (static_cast<FLOAT>(YL) + Y) / CanvasSizeY);
        if (Column == 0)
        {
            Bounds.PosX = PosX;
            Bounds.PosY = PosY;
        }
        if (bDraw)
        {
            Canvas->CurX = X;
            Canvas->CurY = Y;
            Canvas->SpaceX = static_cast<FLOAT>(MenuText->Kerning);
            Canvas->Style = MenuText->RenderStyle;
            Canvas->DrawColor = MenuText->DrawColor;
            if (!MenuText->bWordWrap)
                Canvas->ClippedPrint(Font, ScaleX, ScaleY, 0, Segment);
            else
                Canvas->WrappedPrintf(Font, ScaleX, ScaleY, 1, Segment);
        }
        Column++;
    } while (*Text);
    if (MenuText->bWordWrap)
        Canvas->ClipX = CanvasSizeX;
}

void AMenuBase::DrawMenuLayer(UCanvas* Canvas, FMenuLayer* Layer)
{
    if (!Layer->MenuClassName.Len())
    {
        Layer->bHidden = 1;
        return;
    }
    if (!Layer->Layer)
    {
        UClass* MenuClass = Cast<UClass>(StaticLoadObject(UClass::StaticClass(), NULL, *Layer->MenuClassName, NULL, 0, NULL));
        if (!MenuClass)
        {
            Layer->bHidden = 1;
            return;
        }
        Layer->Layer = Cast<AMenu>(XLevel->SpawnActor(MenuClass, NAME_None, Location, Rotation, NULL, 0, 0, Owner, Instigator));
        if (!Layer->Layer)
        {
            Layer->bHidden = 1;
            return;
        }
        ((AMenuBase*)Layer->Layer)->eventInit(FString(TEXT("")));
    }
    Layer->Layer->eventDrawMenu(Canvas, 0);
}

void AMenuBase::DrawMenuText(UCanvas* Canvas, FMenuText* MenuText, FRenderBounds& Bounds)
{
    if (!MenuText->Text.Len())
        return;
    if (!MenuText->MenuFont)
    {
        GLog->Logf(NAME_Warning, TEXT("DrawMenuText called with no font!"));
        return;
    }
    FString Text(MenuText->Text);
    if (0.f < MenuText->MaxSizeX && !MenuText->bWordWrap)
    {
        // cut characters off, past any spaces and tabs, until the text with an ellipsis fits
        FString Work(Text);
        for (;;)
        {
            FRenderBounds Measure;
            Measure.X1 = MenuText->PosX;
            Measure.Y1 = MenuText->PosY;
            Measure.X2 = MenuText->PosX;
            Measure.Y2 = MenuText->PosY;
            DrawMenuText(Canvas, MenuText, *Text, Measure, 0);
            if (Measure.X2 - Measure.X1 < MenuText->MaxSizeX)
                break;
            if (!MenuText->bEllipsisOnLeft)
            {
                INT End = Work.Len() - 1;
                while (0 < End)
                {
                    const TCHAR C = (*Work)[End - 1];
                    if (!isspace(static_cast<BYTE>(C)))
                    {
                        if (C != 't' || End < 2 || (*Work)[End - 2] != '\\')
                            break;
                        End--;
                    }
                    End--;
                }
                if (End < 0)
                {
                    GLog->Logf(NAME_Warning, TEXT("Truncated MenuWidgetText from \"%s\" down to nothing! MaxSizeX = %f"), *MenuText->Text,
                        static_cast<DOUBLE>(MenuText->MaxSizeX));
                    return;
                }
                Work = Work.Left(End);
                Text = Work + TEXT("...");
            }
            else
            {
                INT Start = 1;
                for (;;)
                {
                    while (Start < Work.Len() && isspace(static_cast<BYTE>((*Work)[Start])))
                        Start++;
                    if ((*Work)[Start] != '\\' || Work.Len() - 1 <= Start || (*Work)[Start + 1] != 't')
                        break;
                    Start += 2;
                }
                if (Work.Len() <= Start)
                {
                    GLog->Logf(NAME_Warning, TEXT("Truncated MenuWidgetText from \"%s\" down to nothing! MaxSizeX = %f"), *MenuText->Text,
                        static_cast<DOUBLE>(MenuText->MaxSizeX));
                    return;
                }
                Work = Work.Right(Work.Len() - Start);
                Text = FString(TEXT("...")) + Work;
            }
        }
    }
    Bounds.X1 = Min(Bounds.X1, MenuText->PosX);
    Bounds.Y1 = Min(Bounds.Y1, MenuText->PosY);
    Bounds.X2 = Max(Bounds.X2, MenuText->PosX);
    Bounds.Y2 = Max(Bounds.Y2, MenuText->PosY);
    DrawMenuText(Canvas, MenuText, *Text, Bounds, 1);
}

void AMenuBase::DrawMenuButtonText(UCanvas* Canvas, FMenuButtonText* ButtonText, FRenderBounds& Bounds)
{
    if (appStricmp(*ButtonText->Focused.Text, *ButtonText->Blurred.Text) != 0)
        ButtonText->Focused.Text = ButtonText->Blurred.Text;
    FMenuText* Text;
    if (!ShouldDrawFocused(ButtonText))
    {
        DrawMenuButtonBackground(Canvas, ButtonText, Bounds, ButtonText->Blurred.PosX, ButtonText->Blurred.PosY);
        Text = &ButtonText->Blurred;
    }
    else
    {
        DrawMenuButtonBackground(Canvas, ButtonText, Bounds, ButtonText->Focused.PosX, ButtonText->Focused.PosY);
        Text = &ButtonText->Focused;
    }
    DrawMenuText(Canvas, Text, Bounds);
}

void AMenuBase::DrawMenuEditBox(UCanvas* Canvas, FMenuEditBox* EditBox, FRenderBounds& Bounds)
{
    if (!ShouldDrawFocused(EditBox))
    {
        DrawMenuButtonBackground(Canvas, EditBox, Bounds, EditBox->Blurred.PosX, EditBox->Blurred.PosY);
        DrawMenuText(Canvas, &EditBox->Blurred, Bounds);
        return;
    }
    DrawMenuButtonBackground(Canvas, EditBox, Bounds, EditBox->Focused.PosX, EditBox->Focused.PosY);
    FRenderBounds TextBounds;
    if (!EditBox->Focused.Text.Len())
    {
        FLOAT X = EditBox->Focused.PosX;
        FLOAT Y = EditBox->Focused.PosY;
        CalcPivotCoords(EditBox->Focused.DrawPivot, X, Y, 0.f, 0.f);
        TextBounds.X1 = TextBounds.X2 = X;
        TextBounds.Y1 = TextBounds.Y2 = Y;
    }
    else
    {
        // typed text keeps its end in view
        const INT bOldEllipsisOnLeft = EditBox->Focused.bEllipsisOnLeft;
        TextBounds = EmptyBounds();
        EditBox->Focused.bEllipsisOnLeft = 1;
        DrawMenuText(Canvas, &EditBox->Focused, TextBounds);
        EditBox->Focused.bEllipsisOnLeft = bOldEllipsisOnLeft;
    }
    if (EditBox->bShowCursor)
    {
        // a bar the size of an A after the text, centred down
        Canvas->Style = EditBox->Focused.RenderStyle;
        const FPlane Color = MenuColorPlane(EditBox->Focused.DrawColor);
        INT XL, YL;
        Canvas->ClippedStrLen(EditBox->Focused.MenuFont, ResScaleX * EditBox->Focused.ScaleX, ResScaleY * EditBox->Focused.ScaleY, XL, YL,
            TEXT("A"));
        const FLOAT CursorHeight = static_cast<FLOAT>(YL) * EditBox->CursorScale;
        if (WhiteTexture)
            Canvas->DrawTile(WhiteTexture, CanvasSizeX * TextBounds.X2, (TextBounds.Y2 + TextBounds.Y1) * 0.5f * CanvasSizeY - CursorHeight * 0.5f,
                static_cast<FLOAT>(XL) * EditBox->CursorScale, CursorHeight, 0.f, 0.f, 1.f, 1.f, Canvas->Z, Color, FPlane(0.f, 0.f, 0.f, 0.f));
    }
    if (TextBounds.X1 < Bounds.X1)
        Bounds.X1 = TextBounds.X1;
    if (TextBounds.Y1 < Bounds.Y1)
        Bounds.Y1 = TextBounds.Y1;
    if (Bounds.X2 < TextBounds.X2)
        Bounds.X2 = TextBounds.X2;
    if (Bounds.Y2 < TextBounds.Y2)
        Bounds.Y2 = TextBounds.Y2;
}

void AMenuBase::DrawMenuButtonEnum(UCanvas* Canvas, FMenuButtonEnum* ButtonEnum, FRenderBounds& Bounds)
{
    const INT Num = ButtonEnum->Items.Num();
    if (!Num)
        return;
    if (ButtonEnum->Current >= Num)
    {
        GLog->Logf(TEXT("Bad MenuButtonEnum Index (%d > %d)!"), ButtonEnum->Current, Num - 1);
        return;
    }
    ButtonEnum->Blurred.Text = ButtonEnum->Items[ButtonEnum->Current];
    ButtonEnum->Focused.Text = ButtonEnum->Items[ButtonEnum->Current];
    FMenuText* Text;
    if (!ShouldDrawFocused(ButtonEnum))
    {
        DrawMenuButtonBackground(Canvas, ButtonEnum, Bounds, ButtonEnum->Blurred.PosX, ButtonEnum->Blurred.PosY);
        Text = &ButtonEnum->Blurred;
    }
    else
    {
        DrawMenuButtonBackground(Canvas, ButtonEnum, Bounds, ButtonEnum->Focused.PosX, ButtonEnum->Focused.PosY);
        Text = &ButtonEnum->Focused;
    }
    DrawMenuText(Canvas, Text, Bounds);
}

void AMenuBase::DrawMenuCheckBoxText(UCanvas* Canvas, FMenuCheckBoxText* CheckBox, FRenderBounds& Bounds)
{
    const UBOOL bFocused = ShouldDrawFocused(CheckBox);
    FMenuText* Text;
    if (!CheckBox->bSelected)
        Text = bFocused ? &CheckBox->Focused : &CheckBox->Blurred;
    else
        Text = bFocused ? &CheckBox->SelectedFocused : &CheckBox->SelectedBlurred;
    DrawMenuButtonBackground(Canvas, CheckBox, Bounds, Text->PosX, Text->PosY);
    DrawMenuText(Canvas, Text, Bounds);
}

void AMenuBase::DrawMenuBindingBox(UCanvas* Canvas, FMenuBindingBox* BindingBox, FRenderBounds& Bounds)
{
    DrawMenuBindingBoxBackground(Canvas, BindingBox, Bounds);
    DrawMenuText(Canvas, ShouldDrawFocused(BindingBox) ? &BindingBox->Focused : &BindingBox->Blurred, Bounds);
}

void AMenuBase::DrawMenuStringList(UCanvas* Canvas, FMenuStringList* StringList)
{
    if (!StringList->Items.Num())
        return;
    const INT Last = Min(StringList->Items.Num() - 1, StringList->DisplayCount - 1 + StringList->Position);
    for (INT i = StringList->Position; i <= Last; i++)
        DrawMenuWidgetBase(Canvas, &StringList->Items[i], NAME_MenuButtonText);
}

void AMenuBase::PostEditChange()
{
    static FName NAME_PostEditChange(TEXT("PostEditChange"), FNAME_Intrinsic);
    ProcessEvent(FindFunctionChecked(NAME_PostEditChange), nullptr);
}
