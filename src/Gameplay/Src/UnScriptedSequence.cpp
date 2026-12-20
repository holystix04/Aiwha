#include "EngineClasses.h"
#include "UnRender.h"
#include "UnRenderUtil.h"
#include "UnEngineGlobals.h"
#include "GameplayClasses.h"

// 0x00223d7a
void AScriptedSequence::RenderEditorSelected(FLevelSceneNode* SceneNode, FRenderInterface* RI, FActorRenderData* Data)
{
    Super::RenderEditorSelected(SceneNode, RI, Data);
    if (!bDrawLinks)
        return;
    FLineBatcher Lines(RI, 0);
    for (INT i = 0; i < Actions.Num(); i++)
    {
        UScriptedAction* Action = Actions[i];
        if (!Action)
            continue;
        FName Tag = NAME_None;
        if (Action->IsA(UACTION_TeleportToPoint::StaticClass()))
            Tag = ((UACTION_TeleportToPoint*)Action)->DestinationTag;
        else if (Action->IsA(UACTION_SetViewTarget::StaticClass()))
            Tag = ((UACTION_SetViewTarget*)Action)->ViewTargetTag;
        else
            continue;
        if (Tag == NAME_None)
            continue;
        for (INT j = 0; j < XLevel->Actors.Num(); j++)
        {
            AActor* Other = XLevel->Actors[j];
            if (Other && Other->Tag == Tag)
            {
                Lines.DrawLine(Location, Other->Location, Action->ActionColor);
                break;
            }
        }
    }
}

// 0x00223f0c, the pc's 0x10002bd0.
FString UScriptedAction::GetDescription() const
{
    FString Result;
    if (bDisabled)
        Result = TEXT("// ");
    const TCHAR* ClassName = GetClass()->GetName();
    Result += appStrnicmp(ClassName, TEXT("ACTION_"), 7) == 0 ? ClassName + 7 : ClassName;

    // pc: the action's property values follow its name, two spaces before the first and a comma before
    // each of the rest. the xbox stops at the name.
    static FName NAME_bDisabled(TEXT("bDisabled"), FNAME_Intrinsic);
    TCHAR Value[0x100] = TEXT("  ");
    for (TFieldIterator<UProperty> It(GetClass()); It; ++It)
    {
        if (It->Category == NAME_None || It->GetFName() == NAME_bDisabled)
            continue;
        INT Hidden = INDEX_NONE;
        if (GetClass()->HideCategories.FindItem(It->Category, Hidden))
            continue;
        // the same pointer for the value and what to compare it with exports it whatever it holds
        BYTE* Data = reinterpret_cast<BYTE*>(const_cast<UScriptedAction*>(this));
        It->ExportText(0, Value + 2, Data, Data, PPF_Localized | PPF_Delimited | PPF_Description);
        Result += Value;
        Value[0] = ',';
    }
    return Result;
}

// the pc's 0x100014a0. nothing in the pc's binaries calls it.
UBOOL UScriptedAction::InitActionFor(AScriptedController* C)
{
    static FName NAME_InitActionFor(TEXT("InitActionFor"), FNAME_Intrinsic);
    struct { AScriptedController* C; UBOOL ReturnValue; } Parms{C, 0};
    ProcessEvent(FindFunctionChecked(NAME_InitActionFor), &Parms);
    return Parms.ReturnValue;
}

// the pc's 0x10001530. nothing in the pc's binaries calls it.
AActor* UScriptedAction::GetActionActor()
{
    static FName NAME_GetActionActor(TEXT("GetActionActor"), FNAME_Intrinsic);
    struct { AActor* ReturnValue; } Parms{nullptr};
    ProcessEvent(FindFunctionChecked(NAME_GetActionActor), &Parms);
    return Parms.ReturnValue;
}

// 0x00223d17. the xbox leaves the bool result unset.
void UACTION_EnableAIVoice::execInitActionFor(FFrame& Stack, RESULT_DECL)
{
    P_GET_OBJECT(AScriptedController, C);
    P_FINISH;
    if (GEngine->Audio)
        GEngine->Audio->DisableVoiceCuesManually(!bEnable);
}
