// dev aid: AIWHA_AI_TRACE=<seconds between lines> logs "AI:" lines for every ai controller: where its pawn moves,
// faces and wants to face, its focus, move target, state and first goals.
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// UnPortClient.cpp: a key held for a dev aid, which the check for keys the keyboard has let go leaves alone
void PortAutopilotKey(UEngine* Engine, UViewport* Viewport, INT Key, UBOOL bDown);

namespace
{

template <typename T>
T* TraceField(UObject* Object, const TCHAR* Name)
{
    UProperty* Property = FindField<UProperty>(Object->GetClass(), Name);
    return Property ? reinterpret_cast<T*>(reinterpret_cast<BYTE*>(Object) + Property->Offset) : nullptr;
}

// a script bool by name: 1, 0, or -1 when the class has no such property
int TraceBool(UObject* Object, const TCHAR* Name)
{
    UBoolProperty* Property = Object ? FindField<UBoolProperty>(Object->GetClass(), Name) : nullptr;
    if (!Property)
        return -1;
    return (*reinterpret_cast<DWORD*>(reinterpret_cast<BYTE*>(Object) + Property->Offset) & Property->BitMask()) ? 1 : 0;
}

// every animation channel's sequence and rate
FString Channels(APawn* P)
{
    FString Out;
    ULodMeshInstance* Inst = Cast<ULodMeshInstance>(P->MeshInstance);
    if (!Inst)
        return Out;
    for (INT i = 0; i < Inst->Channels.Num(); i++)
        if (Inst->Channels[i].Sequence != NAME_None)
            Out += FString::Printf(TEXT("%d:%s/%.2f@%.2f "), i, *Inst->Channels[i].Sequence, Inst->Channels[i].Rate, Inst->Channels[i].Frame);
    return Out;
}

const TCHAR* NameOf(UObject* Object)
{
    return Object ? Object->GetName() : TEXT("none");
}

int Yaw(const FVector& V)
{
    return static_cast<int>(std::atan2(V.Y, V.X) * 32768.0 / 3.14159265358979) & 0xffff;
}

// a queue's goals, head first, by class name; each goal's own subgoals follow it in braces
FString QueueGoals(UObject* Queue, int Depth)
{
    FString Out;
    UObject** Head = Queue ? TraceField<UObject*>(Queue, TEXT("Head")) : nullptr;
    UObject* Goal = Head ? *Head : nullptr;
    for (int i = 0; Goal && i < 4; i++)
    {
        Out += FString(Goal->GetClass()->GetName());
        // an animation goal waits on its sequence: which, on what channel, looping, and for how long yet
        if (!appStrcmp(Goal->GetClass()->GetName(), TEXT("GOAL_PlayAnim")))
        {
            FName* Sequence = TraceField<FName>(Goal, TEXT("Sequence"));
            FLOAT* Time = TraceField<FLOAT>(Goal, TEXT("Time"));
            Out += FString::Printf(TEXT("(%s loop %d time %.1f)"), Sequence ? **Sequence : TEXT("?"), TraceBool(Goal, TEXT("bLoop")), Time ? *Time : -1.f);
        }
        if (Depth < 3)
        {
            const FString Sub = QueueGoals(Goal, Depth + 1);
            if (Sub.Len())
                Out += FString(TEXT("{")) + Sub + TEXT("}");
        }
        Out += TEXT(" ");
        UObject** Next = TraceField<UObject*>(Goal, TEXT("NextGoal"));
        Goal = Next ? *Next : nullptr;
    }
    return Out;
}

FString Goals(UObject* Bot, const TCHAR* QueueName)
{
    UObject** Queue = TraceField<UObject*>(Bot, QueueName);
    return Queue && *Queue ? QueueGoals(*Queue, 0) : FString();
}

// the sequence on the pawn's first animation channel
const TCHAR* AnimName(APawn* P)
{
    USkeletalMeshInstance* Skel = Cast<USkeletalMeshInstance>(P->MeshInstance);
    if (!Skel || !Skel->Channels.Num())
        return TEXT("none");
    static FString Name;
    Name = *Skel->Channels[0].Sequence;
    return *Name;
}

// the posed skeleton's height in mesh space; a crouch is lower than a stand
FLOAT PoseHeight(USkeletalMeshInstance* Skel)
{
    FLOAT Hi = 0.f;
    for (INT b = 0; b < Skel->SpaceBases.Num(); b++)
        Hi = Max(Hi, Skel->SpaceBases[b].M[3][2]);
    return Hi;
}

// an object's properties that differ from its class defaults; the objects in an Actions array are dumped too
// ExportText writes without a bound: a fluid surface's arrays alone are tens of thousands of characters, which a
// buffer on the stack overran
TCHAR* ExportBuffer()
{
    static std::vector<TCHAR> Buffer(1 << 20);
    Buffer[0] = 0;
    return Buffer.data();
}

void DumpProperties(UObject* O)
{
    BYTE* Defaults = O->GetClass()->Defaults.GetData();
    // AIWHA_AI_TRACE_DUMPALL: every property, defaults too, each element of a fixed array
    static const bool bAll = getenv("AIWHA_AI_TRACE_DUMPALL") != nullptr;
    for (TFieldIterator<UProperty> It(O->GetClass()); It; ++It)
    {
        UProperty* P = *It;
        if (bAll)
        {
            for (INT Index = 0; Index < P->ArrayDim; Index++)
            {
                TCHAR* Value = ExportBuffer();
                P->ExportText(Index, Value, reinterpret_cast<BYTE*>(O), nullptr, PPF_Localized);
                GLog->Logf(TEXT("AID: %s.%s[%d] = %s"), O->GetName(), P->GetName(), Index, Value);
            }
            continue;
        }
        if (P->Matches(O, reinterpret_cast<UObject*>(Defaults), 0))
            continue;
        TCHAR* Value = ExportBuffer();
        P->ExportText(0, Value, reinterpret_cast<BYTE*>(O), Defaults, PPF_Localized);
        GLog->Logf(TEXT("AID: %s.%s = %s"), O->GetName(), P->GetName(), Value);
        UArrayProperty* Array = Cast<UArrayProperty>(P);
        if (Array && Cast<UObjectProperty>(Array->Inner) && FString(P->GetName()) == TEXT("Actions"))
        {
            FArray* Items = reinterpret_cast<FArray*>(reinterpret_cast<BYTE*>(O) + P->Offset);
            for (INT i = 0; i < Items->Num(); i++)
                if (UObject* Item = reinterpret_cast<UObject**>(Items->GetData())[i])
                {
                    GLog->Logf(TEXT("AID: action %d %s (%s)"), i, Item->GetName(), Item->GetClass()->GetName());
                    DumpProperties(Item);
                }
        }
    }
}

// AIWHA_SCRIPT_TRACE=<item>[,...]: every script function called on an object of that name or class, or of that
// function name, is logged with its parameters, and so is every call made under it until it returns, with what
// each returned. An item with a leading '-' is a function left out with all it calls (a Tick, say). At most
// AIWHA_SCRIPT_TRACE_MAX lines (20000 unless set). Lines are "AIS:", indented by depth under the matched call.
struct FScriptTrace
{
    std::vector<FString> Wanted, Skipped;
    INT Depth = 0, From = -1, SkipFrom = -1, Lines = 0, MaxLines = 20000;
};

FScriptTrace& ScriptTrace()
{
    static FScriptTrace Trace;
    return Trace;
}

bool ScriptListed(const std::vector<FString>& List, const TCHAR* Name)
{
    for (const FString& One : List)
        if (!appStricmp(Name, *One))
            return true;
    return false;
}

// a value as a line wants it: an object by its name alone, the rest as the property exports it
FString ScriptValue(UProperty* P, BYTE* Base)
{
    if (Cast<UObjectProperty>(P))
    {
        UObject* Value = *reinterpret_cast<UObject**>(Base + P->Offset);
        return Value ? FString(Value->GetName()) : FString(TEXT("None"));
    }
    TCHAR* Value = ExportBuffer();
    P->ExportText(0, Value, Base, nullptr, PPF_Localized);
    FString Out(Value);
    return Out.Len() > 200 ? Out.Left(200) + TEXT("...") : Out;
}

void ScriptCall(UObject* Object, UFunction* Function, BYTE* Locals, void* Result, UBOOL bEnd)
{
    FScriptTrace& T = ScriptTrace();
    // a static function runs on its class's defaults, which are no object with a name of its own
    const bool bDefaults = Object == Object->GetClass()->GetDefaultObject();
    const FString ObjectName = bDefaults ? FString(TEXT("Default.")) + Object->GetClass()->GetName() : FString(Object->GetName());
    if (!bEnd)
    {
        T.Depth++;
        if (T.SkipFrom >= 0)
            return;
        if (ScriptListed(T.Skipped, Function->GetName()))
        {
            T.SkipFrom = T.Depth;
            return;
        }
        if (T.From < 0 && ((!bDefaults && ScriptListed(T.Wanted, Object->GetName())) || ScriptListed(T.Wanted, Object->GetClass()->GetName()) ||
                           ScriptListed(T.Wanted, Function->GetName())))
            T.From = T.Depth;
    }
    const INT Depth = T.Depth;
    if (bEnd)
    {
        T.Depth--;
        if (T.SkipFrom >= 0)
        {
            if (Depth == T.SkipFrom)
                T.SkipFrom = -1;
            return;
        }
    }
    if (T.From < 0)
        return;
    if (bEnd && Depth == T.From)
        T.From = -1;
    if (T.Lines >= T.MaxLines)
        return;
    T.Lines++;
    FString Line;
    for (INT i = T.From < 0 ? 0 : Depth - T.From; i > 0; i--)
        Line += TEXT("  ");
    const AActor* Actor = bDefaults ? nullptr : Cast<AActor>(Object);
    const FLOAT Now = Actor && Actor->Level ? Actor->Level->TimeSeconds : 0.f;
    UObject* Outer = Function->GetOuter();
    Line += FString::Printf(TEXT("%s %s %s.%s("), bEnd ? TEXT("<") : TEXT(">"), *ObjectName, Outer ? Outer->GetName() : TEXT("?"), Function->GetName());
    bool bFirst = true;
    FString Returned;
    for (TFieldIterator<UProperty> It(Function); It && (It->PropertyFlags & CPF_Parm); ++It)
    {
        UProperty* P = *It;
        if (P->PropertyFlags & CPF_ReturnParm)
        {
            // a native called by an event leaves no result where this can read it
            if (bEnd && Result)
                Returned = ScriptValue(P, reinterpret_cast<BYTE*>(Result) - P->Offset);
            continue;
        }
        // on the way out, only what the function may have changed
        if (bEnd && !(P->PropertyFlags & CPF_OutParm))
            continue;
        if (!Locals)
            break;
        Line += FString::Printf(TEXT("%s%s=%s"), bFirst ? TEXT("") : TEXT(", "), P->GetName(), *ScriptValue(P, Locals));
        bFirst = false;
    }
    Line += TEXT(")");
    if (bEnd && Returned.Len())
        Line += FString(TEXT(" = ")) + Returned;
    if (!bEnd && Actor && Actor->GetStateFrame() && Actor->GetStateFrame()->StateNode && Actor->GetStateFrame()->StateNode != Actor->GetClass())
        Line += FString(TEXT(" in ")) + Actor->GetStateFrame()->StateNode->GetName();
    GLog->Logf(TEXT("AIS: %.2f %s"), Now, *Line);
}

// AIWHA_PATH_WHY=<from>,<to>[;<from>,<to>...]: why APawn::FindPath finds no way between two path nodes for the player's
// pawn. "player" stands for the node nearest the player. Logged ("AIP2:") at 2 s and each minute after: FindPath's
// answer; the shortest chain of links between the two with no test applied, and on each link the tests SearchPath
// makes (the end node's bBlocked, then UReachSpec::CanPawnTravelLink's: the end's radius against the pawn's, the
// ledge-fall flag 8 in reachFlags, bJump, bPerch, bFly); and the links out of what the pawn can reach that refuse it
FString NodeLine(ANavigationPoint* N)
{
    return FString::Printf(TEXT("%s (%s%s%s) at %.0f,%.0f,%.0f r %.0f h %.0f%s"), N->GetName(), N->GetClass()->GetName(), N->Tag != NAME_None ? TEXT(" tag ") : TEXT(""),
                           N->Tag != NAME_None ? *N->Tag : TEXT(""), N->Location.X, N->Location.Y, N->Location.Z, N->CollisionRadius, N->CollisionHeight,
                           N->bBlocked ? TEXT(" BLOCKED") : TEXT(""));
}

// what SearchPath's tests say of one link, empty when it may be taken
FString LinkRefusal(UReachSpec* Spec, APawn* P)
{
    FString Why;
    if (Spec->End->bBlocked)
        Why += TEXT(" end bBlocked;");
    if (Spec->End->CollisionRadius < P->CollisionRadius)
        Why += FString::Printf(TEXT(" end radius %.1f < pawn %.1f;"), Spec->End->CollisionRadius, P->CollisionRadius);
    if ((Spec->reachFlags & 8) && !P->bCanLedgeFall)
        Why += TEXT(" flag 8 and the pawn cannot ledge fall;");
    if (Spec->bJump && !P->bCanJump)
        Why += TEXT(" bJump and the pawn cannot jump;");
    if (Spec->bPerch && !P->bCanPerch)
        Why += TEXT(" bPerch and the pawn cannot perch;");
    if (Spec->bFly && !P->bCanFly)
        Why += TEXT(" bFly and the pawn cannot fly;");
    return Why;
}

FString LinkLine(UReachSpec* Spec)
{
    return FString::Printf(TEXT("%s -> %s dist %d flags 0x%x forced %d pruned %d jump %d perch %d fly %d"), Spec->Start->GetName(), Spec->End->GetName(), Spec->Distance,
                           Spec->reachFlags, (INT)Spec->bForced, (INT)Spec->bPruned, (INT)Spec->bJump, (INT)Spec->bPerch, (INT)Spec->bFly);
}

ANavigationPoint* NodeNamed(ULevel* Level, APawn* P, const FString& Name)
{
    ANavigationPoint* Best = nullptr;
    FLOAT BestDist = 1e20f;
    for (ANavigationPoint* N = Level->GetLevelInfo()->NavigationPointList; N; N = N->nextNavigationPoint)
    {
        if (Name != TEXT("player"))
        {
            if (!appStricmp(N->GetName(), *Name))
                return N;
            continue;
        }
        const FLOAT Dist = (N->Location - P->Location).SizeSquared();
        if (Dist < BestDist)
            BestDist = Dist, Best = N;
    }
    return Best;
}

void PathWhy(ULevel* Level, APawn* P, const FString& FromName, const FString& ToName)
{
    ANavigationPoint* From = NodeNamed(Level, P, FromName);
    ANavigationPoint* To = NodeNamed(Level, P, ToName);
    if (!From || !To)
    {
        GLog->Logf(TEXT("AIP2: no node %s"), !From ? *FromName : *ToName);
        return;
    }
    GLog->Logf(TEXT("AIP2: pawn %s r %.1f h %.1f jump %d ledgefall %d perch %d fly %d at %.0f,%.0f,%.0f"), P->GetName(), P->CollisionRadius, P->CollisionHeight, (INT)P->bCanJump,
               (INT)P->bCanLedgeFall, (INT)P->bCanPerch, (INT)P->bCanFly, P->Location.X, P->Location.Y, P->Location.Z);
    // links out of and into the start, and how many nodes of the level have none out, by class
    INT Into = 0, Nodes = 0;
    std::map<std::string, std::pair<INT, INT>> Bare;
    for (ANavigationPoint* N = Level->GetLevelInfo()->NavigationPointList; N; N = N->nextNavigationPoint)
    {
        Nodes++;
        auto& Count = Bare[std::string(N->GetClass()->GetName())];
        Count.second++;
        if (!N->PathList.Num())
            Count.first++;
        for (INT j = 0; j < N->PathList.Num(); j++)
            if (N->PathList[j] && N->PathList[j]->End == From)
                Into++;
    }
    FString Classes;
    for (auto& Count : Bare)
        if (Count.second.first)
            Classes += FString::Printf(TEXT(" %s %d of %d;"), Count.first.c_str(), Count.second.first, Count.second.second);
    GLog->Logf(TEXT("AIP2: from %s, %d links out, %d in; of %d nodes, with no link out:%s"), *NodeLine(From), From->PathList.Num(), Into, Nodes, *Classes);
    GLog->Logf(TEXT("AIP2: to %s"), *NodeLine(To));
    TArray<UReachSpec*> Path;
    const FLOAT Length = P->FindPath(From, To, Path, 0);
    GLog->Logf(TEXT("AIP2: FindPath = %.0f over %d links"), Length, Path.Num());
    // breadth first over every link, then over the links the tests let through
    auto Flood = [&](bool bTested, std::map<ANavigationPoint*, UReachSpec*>& Via)
    {
        std::vector<ANavigationPoint*> Open{From};
        Via[From] = nullptr;
        for (size_t i = 0; i < Open.size(); i++)
            for (INT j = 0; j < Open[i]->PathList.Num(); j++)
            {
                UReachSpec* Spec = Open[i]->PathList[j];
                if (!Spec || !Spec->End || Via.count(Spec->End) || (bTested && LinkRefusal(Spec, P).Len()))
                    continue;
                Via[Spec->End] = Spec;
                Open.push_back(Spec->End);
            }
    };
    std::map<ANavigationPoint*, UReachSpec*> Any, Tested;
    Flood(false, Any);
    Flood(true, Tested);
    GLog->Logf(TEXT("AIP2: %d nodes reached over any link, %d over the links the pawn may take"), (INT)Any.size(), (INT)Tested.size());
    if (!Any.count(To))
    {
        INT Into = 0;
        for (ANavigationPoint* N = Level->GetLevelInfo()->NavigationPointList; N; N = N->nextNavigationPoint)
            for (INT j = 0; j < N->PathList.Num(); j++)
                if (N->PathList[j] && N->PathList[j]->End == To)
                {
                    Into++;
                    GLog->Logf(TEXT("AIP2: into the end: %s, its start %s"), *LinkLine(N->PathList[j]), Any.count(N) ? TEXT("reached") : TEXT("not reached"));
                }
        GLog->Logf(TEXT("AIP2: no chain of links at all leads there; %d links lead into the end"), Into);
    }
    else
    {
        std::vector<UReachSpec*> Chain;
        for (UReachSpec* Spec = Any[To]; Spec; Spec = Any[Spec->Start])
            Chain.insert(Chain.begin(), Spec);
        for (UReachSpec* Spec : Chain)
        {
            const FString Why = LinkRefusal(Spec, P);
            GLog->Logf(TEXT("AIP2: chain %s end %s%s%s"), *LinkLine(Spec), *NodeLine(Spec->End), Why.Len() ? TEXT(" REFUSED:") : TEXT(""), *Why);
        }
    }
    INT Shown = 0;
    for (auto& Reached : Tested)
        for (INT j = 0; j < Reached.first->PathList.Num() && Shown < 60; j++)
        {
            UReachSpec* Spec = Reached.first->PathList[j];
            if (!Spec || !Spec->End || Tested.count(Spec->End))
                continue;
            Shown++;
            GLog->Logf(TEXT("AIP2: refused out of the reach: %s end %s:%s"), *LinkLine(Spec), *NodeLine(Spec->End), *LinkRefusal(Spec, P));
        }
}

// AIWHA_FALL_TRACE=<units>: a fall of the player's pawn deeper than that (400 unless given) is logged ("AIF:") with
// where it last walked and on what (its Base, the actor and class, and the floor's normal), how it left the ground
// (speed, physics), and each step of the fall that the engine's own sweep with the pawn's cylinder (flags 0xdf, as a
// pawn's move uses) finds blocked: a pawn that passes something solid went through it rather than off an edge
struct FFallWatch
{
    FVector Ground = FVector(0, 0, 0), Prev = FVector(0, 0, 0), LeftAt = FVector(0, 0, 0), LeftVelocity = FVector(0, 0, 0);
    FString Base, Floor;
    FLOAT LeftTime = 0.f;
    bool bFalling = false;
    INT Through = 0;
};

FString BaseLine(AActor* A)
{
    return A ? FString::Printf(TEXT("%s (%s) at %.0f,%.0f,%.0f"), A->GetName(), A->GetClass()->GetName(), A->Location.X, A->Location.Y, A->Location.Z) : FString(TEXT("none"));
}

void WatchFall(APawn* P, FLOAT Depth, FLOAT Now)
{
    static FFallWatch W;
    if (!P || !P->XLevel)
        return;
    // physics 1 walking, 2 falling, 9 spider, 11 ladder
    const bool bWalking = P->Physics == 1 || P->Physics == 9 || P->Physics == 11;
    if (bWalking)
    {
        if (W.bFalling && W.LeftAt.Z - P->Location.Z > Depth)
            GLog->Logf(TEXT("AIF: %.1f landed at %.0f,%.0f,%.0f on %s after %.1f s and %.0f units down, %d steps through something"), Now, P->Location.X, P->Location.Y,
                       P->Location.Z, *BaseLine(P->Base), Now - W.LeftTime, W.LeftAt.Z - P->Location.Z, W.Through);
        W.bFalling = false;
        W.Ground = P->Location;
        W.Base = BaseLine(P->Base);
        W.Floor = FString::Printf(TEXT("%.2f,%.2f,%.2f"), P->Floor.X, P->Floor.Y, P->Floor.Z);
        W.Prev = P->Location;
        return;
    }
    if (P->Physics != 2)
    {
        W.Prev = P->Location;
        return;
    }
    if (!W.bFalling)
    {
        W.bFalling = true;
        W.LeftAt = P->Location;
        W.LeftVelocity = P->Velocity;
        W.LeftTime = Now;
        W.Through = 0;
    }
    const FLOAT Down = W.LeftAt.Z - P->Location.Z;
    // logged once the fall is deep enough to matter, then each step until it ends
    static bool bTold = false;
    if (Down <= Depth)
        bTold = false;
    else if (!bTold)
    {
        bTold = true;
        GLog->Logf(TEXT("AIF: %.1f falling: last walked at %.0f,%.0f,%.0f on %s, floor normal %s; left the ground at %.0f,%.0f,%.0f with velocity %.0f,%.0f,%.0f"), Now,
                   W.Ground.X, W.Ground.Y, W.Ground.Z, *W.Base, *W.Floor, W.LeftAt.X, W.LeftAt.Y, W.LeftAt.Z, W.LeftVelocity.X, W.LeftVelocity.Y, W.LeftVelocity.Z);
        // what is under the spot it last walked on, and under where it left the ground
        for (const FVector& From : {W.Ground, W.LeftAt})
        {
            FCheckResult Hit(1.f);
            P->XLevel->SingleLineCheck(Hit, P, From - FVector(0, 0, 4000.f), From, 0xdf, FVector(0, 0, 0));
            GLog->Logf(TEXT("AIF:   below %.0f,%.0f,%.0f: %s at z %.0f"), From.X, From.Y, From.Z, Hit.Actor ? *BaseLine(Hit.Actor) : TEXT("nothing within 4000"), Hit.Location.Z);
        }
        // whatever blocks a pawn and comes within 200 units of where it left the ground, and whether it holds the
        // pawn's cylinder a step further on: what should have stopped it at the edge, if anything
        const FVector Ahead = W.LeftAt + FVector(W.LeftVelocity.X, W.LeftVelocity.Y, 0.f).SafeNormal() * 40.f;
        for (INT i = 0; i < P->XLevel->Actors.Num(); i++)
        {
            AActor* A = P->XLevel->Actors[i];
            if (!A || A == P || A->bDeleteMe || !A->bCollideActors || !(A->bBlockActors || A->bBlockPlayers) || !A->GetPrimitive())
                continue;
            const FBox Box = A->GetPrimitive()->GetCollisionBoundingBox(A);
            const FBox Near = Box.ExpandBy(200.f);
            if (!Box.IsValid || W.LeftAt.X < Near.Min.X || W.LeftAt.X > Near.Max.X || W.LeftAt.Y < Near.Min.Y || W.LeftAt.Y > Near.Max.Y || W.LeftAt.Z < Near.Min.Z ||
                W.LeftAt.Z > Near.Max.Z)
                continue;
            FCheckResult Hit(1.f);
            const UBOOL bFree = A->GetPrimitive()->PointCheck(Hit, A, Ahead, FVector(P->CollisionRadius, P->CollisionRadius, P->CollisionHeight), 0);
            GLog->Logf(TEXT("AIF:   near the edge: %s, blocks actors %d players %d, a step on is %s"), *BaseLine(A), (INT)A->bBlockActors, (INT)A->bBlockPlayers,
                       bFree ? TEXT("free of it") : TEXT("inside it"));
        }
    }
    if ((P->Location - W.Prev).SizeSquared() > 1.f)
    {
        FCheckResult Hit(1.f);
        P->XLevel->SingleLineCheck(Hit, P, P->Location, W.Prev, 0xdf, FVector(P->CollisionRadius, P->CollisionRadius, P->CollisionHeight));
        if (Hit.Actor && Hit.Time < 1.f)
        {
            W.Through++;
            if (W.Through <= 20)
                GLog->Logf(TEXT("AIF: %.1f step %.0f,%.0f,%.0f -> %.0f,%.0f,%.0f passes %s at %.0f,%.0f,%.0f normal %.2f,%.2f,%.2f (time %.2f)"), Now, W.Prev.X, W.Prev.Y, W.Prev.Z,
                           P->Location.X, P->Location.Y, P->Location.Z, *BaseLine(Hit.Actor), Hit.Location.X, Hit.Location.Y, Hit.Location.Z, Hit.Normal.X, Hit.Normal.Y,
                           Hit.Normal.Z, Hit.Time);
        }
    }
    W.Prev = P->Location;
}

// briefing advisor stands up on hardware: logs each change of its first two channels (always on, advisors only)
void WatchAdvisors(ALevelInfo* Info)
{
    static APawn* Last[4];
    static FName LastSeq[4][2];
    for (AController* C = Info->ControllerList; C; C = C->nextController)
    {
        APawn* P = C->Pawn;
        if (!P || !appStrstr(P->GetName(), TEXT("Advisor")))
            continue;
        USkeletalMeshInstance* Skel = Cast<USkeletalMeshInstance>(P->MeshInstance);
        if (!Skel)
            continue;
        INT Slot = 0;
        while (Slot < 3 && Last[Slot] && Last[Slot] != P)
            Slot++;
        Last[Slot] = P;
        for (INT i = 0; i < 2; i++)
        {
            const FName Seq = i < Skel->Channels.Num() ? Skel->Channels[i].Sequence : FName(NAME_None);
            if (Seq == LastSeq[Slot][i])
                continue;
            LastSeq[Slot][i] = Seq;
            const FAnimChannel* A = i < Skel->Channels.Num() ? &Skel->Channels[i] : nullptr;
            GLog->Logf(TEXT("advisor: t %.2f %s channel %d -> %s frame %.2f tween %.2f loop %d; pose height %.0f valid %d; yaw %d want %d max aim %.1f turn %d phys %d"),
                Info->TimeSeconds, P->GetName(), i, *Seq, A ? A->Frame : 0.f, A ? A->TweenAlpha : 0.f, A ? A->bLoop : 0,
                PoseHeight(Skel), Skel->Unknown61, P->Rotation.Yaw & 0xffff, P->DesiredRotation.Yaw & 0xffff, P->MaxAimYaw,
                P->bEnableTurn, P->Physics);
        }
    }
}

// port: every 5 s, where each squad member's shadow projector is against its pawn, for shadows left behind
void WatchShadows(ALevelInfo* Info, ULevel* Level)
{
    static FLOAT Next = 0.f;
    if (Info->TimeSeconds < Next && Info->TimeSeconds + 10.f > Next)
        return;
    Next = Info->TimeSeconds + 5.f;
    for (INT i = 0; i < Level->Actors.Num(); i++)
    {
        AShadowProjector* S = Cast<AShadowProjector>(Level->Actors[i]);
        if (!S || !S->ShadowActor || !appStrstr(S->ShadowActor->GetName(), TEXT("Commando")))
            continue;
        const FVector Off = S->Location - S->ShadowActor->Location;
        GLog->Logf(TEXT("shadow: t %.1f %s at %.0f %.0f %.0f, %.0f from its pawn; active %d hidden %d dynamic %d render info %d texture %d invalid %d"),
            Info->TimeSeconds, S->ShadowActor->GetName(), S->Location.X, S->Location.Y, S->Location.Z, Off.Size(), S->bShadowActive,
            S->ShadowActor->bHidden, S->bDynamicAttach, S->RenderInfo != nullptr, S->ShadowTexture != nullptr,
            S->ShadowTexture ? S->ShadowTexture->Invalid : -1);
        // the squad mate's ai at the same moment, to see what a stuck one is trying to do
        APawn* P = Cast<APawn>(S->ShadowActor);
        AController* C = P ? P->Controller : nullptr;
        if (C)
        {
            UObject** State = TraceField<UObject*>(C, TEXT("CurrentState"));
            // the stored anchor: GetAnchor searches paths and changes the pawn's anchor
            ANavigationPoint* Anchor = P->Anchor;
            GLog->Logf(TEXT("squad: t %.1f %s state %s main [%s] squad [%s] speed %.0f phys %d anchor %s (%.0f away) movetarget %s"), Info->TimeSeconds,
                P->GetName(), State && *State ? (*State)->GetClass()->GetName() : TEXT("none"), *Goals(C, TEXT("MainGoals")), *Goals(C, TEXT("SquadGoals")),
                P->Velocity.Size(), P->Physics, Anchor ? Anchor->GetName() : TEXT("none"), Anchor ? (Anchor->Location - P->Location).Size() : -1.f,
                C->MoveTarget ? C->MoveTarget->GetName() : TEXT("none"));
        }
    }
}


// port: a squad mate with a living non-squad pawn within 15 m that has not fired for 5 s, every 5 s while it lasts.
// walks the controller list four times a second; one sight check per line.
// where a squadmate is, for a mate seen going into a wall or the floor: a jump in place, a cylinder inside world
// geometry, a long fall, or a mate hidden or not drawn while near the player. one line per mate per 2 s at most.
void WatchMatePlace(ALevelInfo* Info, INT Slot, AController* C, APawn* P, FLOAT Now)
{
    struct FPlace { AController* C; FVector Location; FLOAT FallStart; FLOAT NextLine; };
    static FPlace Places[4] = {};
    FPlace& M = Places[Slot];
    if (M.C != C)
    {
        M = {C, P->Location, -1.f, 0.f};
        return;
    }
    const FLOAT Moved = (P->Location - M.Location).Size();
    const FVector Last = M.Location;
    M.Location = P->Location;
    if (P->Physics == 2 /* falling */)
    {
        if (M.FallStart < 0.f)
            M.FallStart = Now;
    }
    else
        M.FallStart = -1.f;
    if (Now < M.NextLine)
        return;
    FString Why;
    // checks run a quarter second apart; a run is about 450 a second
    if (Moved > 250.f)
        Why += FString::Printf(TEXT("moved %.0f in a check; "), Moved);
    FCheckResult Hit(1.f);
    const FVector Extent(P->CollisionRadius * 0.8f, P->CollisionRadius * 0.8f, P->CollisionHeight * 0.8f);
    if (P->bCollideWorld && P->XLevel->EncroachingWorldGeometry(Hit, P->Location, Extent, 0, Info))
        Why += FString::Printf(TEXT("inside %s; "), Hit.Actor ? Hit.Actor->GetName() : TEXT("world"));
    if (M.FallStart >= 0.f && Now - M.FallStart > 2.f)
        Why += FString::Printf(TEXT("falling %.1f s; "), Now - M.FallStart);
    APawn* Player = nullptr;
    for (AController* O = Info->ControllerList; O; O = O->nextController)
        if (O->IsA(APlayerController::StaticClass()))
            Player = O->Pawn;
    const FLOAT ToPlayer = Player ? (Player->Location - P->Location).Size() : -1.f;
    if (P->bHidden)
        Why += TEXT("hidden; ");
    else if (Player && ToPlayer < 1500.f && Now - P->LastRenderTime > 3.f && P->LastRenderTime > 0.f
             && Player->Controller && Player->Controller->LineOfSightTo(P, 0))
        Why += FString::Printf(TEXT("in sight but not drawn for %.1f s; "), Now - P->LastRenderTime);
    if (!Why.Len())
        return;
    M.NextLine = Now + 2.f;
    UObject** State = TraceField<UObject*>(C, TEXT("CurrentState"));
    GLog->Logf(TEXT("mate place: t %.1f %s %sat (%.0f %.0f %.0f) from (%.0f %.0f %.0f), %.0f from the player; phys %d base %s; state %s main [%s] squad [%s]; ")
               TEXT("movetarget %s; collide world %d actors %d; draw type %d; channels %s"),
        Now, P->GetName(), *Why, P->Location.X, P->Location.Y, P->Location.Z, Last.X, Last.Y, Last.Z, ToPlayer, P->Physics,
        P->Base ? P->Base->GetName() : TEXT("none"), State && *State ? (*State)->GetClass()->GetName() : TEXT("none"),
        *Goals(C, TEXT("MainGoals")), *Goals(C, TEXT("SquadGoals")), C->MoveTarget ? C->MoveTarget->GetName() : TEXT("none"),
        P->bCollideWorld, P->bCollideActors, P->DrawType, *Channels(P));
}

// AIWHA_HANG_TRACE=1: "HANG:" lines for the squad's members. Each keeps its last looks (one a tick: place, speed, physics,
// size, whether it stands inside world geometry); they are logged when it comes to stand inside some, and when it has
// been in PHYS_Falling for a second without moving, with what the engine's own sweeps meet from there
struct FHangLook
{
    FLOAT At = 0.f, Speed = 0.f, SpeedZ = 0.f, Radius = 0.f, Height = 0.f;
    FVector Place = FVector(0.f, 0.f, 0.f);
    INT Physics = 0;
    UBOOL bInside = 0, bBlocks = 0;
    AActor* Base = nullptr;
};

struct FHangWatch
{
    std::vector<FHangLook> Looks;
    FLOAT StillSince = 0.f, InsideSince = 0.f, NextInside = 0.f;
    bool bSaid = false;
    // the last link it followed
    FVector LinkStart = FVector(0.f, 0.f, 0.f), LinkEnd = FVector(0.f, 0.f, 0.f);
    FString LinkNames;
};

UBOOL InsideWorld(APawn* P, FCheckResult& Hit)
{
    // a unit less, since a pawn stands against what it touches
    const FVector Extent(P->CollisionRadius - 1.f, P->CollisionRadius - 1.f, P->CollisionHeight - 1.f);
    return P->bCollideWorld && P->XLevel->EncroachingWorldGeometry(Hit, P->Location, Extent, 0, P->Level);
}

void SayLooks(const FHangWatch& W)
{
    for (const FHangLook& L : W.Looks)
        GLog->Logf(TEXT("HANG:   t %.2f at %.1f,%.1f,%.1f speed %.0f z %.0f phys %d size %.0fx%.0f blocks %d base %s%s"), L.At, L.Place.X, L.Place.Y, L.Place.Z, L.Speed, L.SpeedZ, L.Physics, L.Radius, L.Height,
                   (INT)L.bBlocks, L.Base ? L.Base->GetName() : TEXT("none"), L.bInside ? TEXT(" inside") : TEXT(""));
}

void WatchHangs(ALevelInfo* Info)
{
    static std::map<APawn*, FHangWatch> Watches;
    static ALevelInfo* Of = nullptr;
    const FLOAT Now = Info->TimeSeconds;
    if (Of != Info)
        Watches.clear();
    Of = Info;
    for (AController* C = Info->ControllerList; C; C = C->nextController)
    {
        APawn* P = C->Pawn;
        if (!P || !P->Squad || !appStrstr(P->GetName(), TEXT("Commando")) || C->IsA(APlayerController::StaticClass()))
            continue;
        FHangWatch& W = Watches[P];
        // AIWHA_HANG_TEST=<pawn>,<seconds>,<x>,<y>,<z>: once, that far into the level, that mate is put there as it is, inside
        // whatever is there, and falls
        static const char* Test = getenv("AIWHA_HANG_TEST");
        static bool bPut = false;
        char Who[64];
        float From = 0.f, X = 0.f, Y = 0.f, Z = 0.f;
        if (Test && !bPut && sscanf(Test, "%63[^,],%f,%f,%f,%f", Who, &From, &X, &Y, &Z) == 5 && Now > From && !appStricmp(P->GetName(), Who))
        {
            bPut = true;
            P->XLevel->FarMoveActor(P, FVector(X, Y, Z), 0, 1);
            P->setPhysics(2 /* falling */, nullptr, FVector(0.f, 0.f, 1.f));
            GLog->Logf(TEXT("HANG: test: %s put at %.0f,%.0f,%.0f"), P->GetName(), P->Location.X, P->Location.Y, P->Location.Z);
        }
        FCheckResult In(1.f);
        FHangLook L;
        L.At = Now;
        L.Place = P->Location;
        L.Speed = P->Velocity.Size();
        L.SpeedZ = P->Velocity.Z;
        L.Physics = P->Physics;
        L.Radius = P->CollisionRadius;
        L.Height = P->CollisionHeight;
        L.bBlocks = P->bBlockActors;
        L.Base = P->Base;
        L.bInside = InsideWorld(P, In);
        // UGOAL_FollowLink halves the size of a pawn that is late on its link and gives it back when the goal ends
        if (!W.Looks.empty() && W.Looks.back().Radius < L.Radius)
        {
            const FVector Dir = (W.LinkEnd - W.LinkStart).SafeNormal(), Off = L.Place - W.LinkStart;
            FCheckResult Small(1.f);
            const FVector Half(W.Looks.back().Radius - 1.f, W.Looks.back().Radius - 1.f, L.Height - 1.f);
            const UBOOL bSmallInside = P->XLevel->EncroachingWorldGeometry(Small, L.Place, Half, 0, P->Level);
            GLog->Logf(TEXT("HANG: %s grows %.0f to %.0f at %.1f,%.1f,%.1f phys %d: %.0f from the end of %s (%.0f long), %.0f beside it; inside before %d, now %d %s %.2f,%.2f,%.2f"), P->GetName(),
                       W.Looks.back().Radius, L.Radius, L.Place.X, L.Place.Y, L.Place.Z, L.Physics, (W.LinkEnd - L.Place).Size(), *W.LinkNames, (W.LinkEnd - W.LinkStart).Size(),
                       (Off - Dir * (Off | Dir)).Size(), (INT)bSmallInside, (INT)L.bInside, NameOf(In.Actor), In.Normal.X, In.Normal.Y, In.Normal.Z);
        }
        if (P->CurrentLink && P->CurrentLink->Start && P->CurrentLink->End)
        {
            W.LinkStart = P->CurrentLink->Start->Location;
            W.LinkEnd = P->CurrentLink->End->Location;
            W.LinkNames = FString::Printf(TEXT("%s to %s"), P->CurrentLink->Start->GetName(), P->CurrentLink->End->GetName());
        }
        const bool bMoved = W.Looks.empty() || (W.Looks.back().Place - L.Place).Size() > 0.5f;
        const bool bWasInside = !W.Looks.empty() && W.Looks.back().bInside;
        // a pawn that hangs would push out how it got there
        if (bMoved || L.Physics != 2 /* falling */ || !W.bSaid)
            W.Looks.push_back(L);
        if (W.Looks.size() > 40)
            W.Looks.erase(W.Looks.begin());
        if (bMoved || L.Physics != 2)
        {
            if (W.bSaid)
                GLog->Logf(TEXT("HANG: %s is free again at %.1f,%.1f,%.1f phys %d after %.1f s"), P->GetName(), L.Place.X, L.Place.Y, L.Place.Z, L.Physics, Now - W.StillSince);
            W.StillSince = Now;
            W.bSaid = false;
        }
        if (L.bInside && !bWasInside)
        {
            W.InsideSince = Now;
            if (Now >= W.NextInside)
            {
                W.NextInside = Now + 5.f;
                GLog->Logf(TEXT("HANG: %s is inside %s, normal %.2f,%.2f,%.2f, at %.1f,%.1f,%.1f phys %d size %.0fx%.0f"), P->GetName(), NameOf(In.Actor), In.Normal.X, In.Normal.Y, In.Normal.Z, L.Place.X,
                           L.Place.Y, L.Place.Z, L.Physics, L.Radius, L.Height);
                for (size_t i = W.Looks.size() > 4 ? W.Looks.size() - 4 : 0; i < W.Looks.size(); i++)
                {
                    FHangWatch One;
                    One.Looks.push_back(W.Looks[i]);
                    SayLooks(One);
                }
            }
        }
        else if (!L.bInside && bWasInside)
            GLog->Logf(TEXT("HANG: %s is out after %.2f s at %.1f,%.1f,%.1f phys %d"), P->GetName(), Now - W.InsideSince, L.Place.X, L.Place.Y, L.Place.Z, L.Physics);
        if (!W.bSaid && L.Physics == 2 && Now - W.StillSince > 1.f)
        {
            W.bSaid = true;
            GLog->Logf(TEXT("HANG: %s hangs at %.1f,%.1f,%.1f inside %s (%.2f,%.2f,%.2f), acceleration %.0f,%.0f,%.0f, move target %s, link %s; before that:"), P->GetName(), L.Place.X, L.Place.Y, L.Place.Z,
                       L.bInside ? NameOf(In.Actor) : TEXT("nothing"), In.Normal.X, In.Normal.Y, In.Normal.Z, P->Acceleration.X, P->Acceleration.Y, P->Acceleration.Z, NameOf(C->MoveTarget), NameOf(P->CurrentLink));
            SayLooks(W);
            // what a move of 2, 20 and 200 units meets, down and to the four sides
            const FVector Box(P->CollisionRadius, P->CollisionRadius, P->CollisionHeight);
            const FVector Ways[] = {FVector(0, 0, -1), FVector(0, 0, 1), FVector(1, 0, 0), FVector(-1, 0, 0), FVector(0, 1, 0), FVector(0, -1, 0)};
            for (const FVector& Way : Ways)
                for (const FLOAT Far : {2.f, 20.f, 200.f})
                {
                    FCheckResult Hit(1.f);
                    P->XLevel->SingleLineCheck(Hit, P, P->Location + Way * Far, P->Location, 0x9f, Box);
                    GLog->Logf(TEXT("HANG:   %.0f units %.0f,%.0f,%.0f: %s time %.2f normal %.2f,%.2f,%.2f"), Far, Way.X, Way.Y, Way.Z, NameOf(Hit.Actor), Hit.Time, Hit.Normal.X, Hit.Normal.Y, Hit.Normal.Z);
                }
        }
    }
}

// AIWHA_BLAST_TRACE=1: "BLAST:" lines for each projectile with a blast that the player or a bot on its side fires: at the shot
// the shooter's goals and enemy, what its own test of the line said (ACTBot::SafeToShoot), and how far the player stands
// from the line and from the enemy, in blast radii; and where it went off, with the player's distance and health
struct FBlast
{
    FVector Place;
    FLOAT Radius, Health;
    FString Line;
};

void WatchBlasts(UViewport* Viewport, ALevelInfo* Info)
{
    static std::map<AActor*, FBlast> Blasts;
    static ALevelInfo* Of = nullptr;
    if (Of != Info)
        Blasts.clear();
    Of = Info;
    APawn* Player = Viewport->Actor->Pawn;
    if (!Player)
        return;
    std::map<AActor*, bool> Alive;
    for (INT i = 0; i < Info->XLevel->Actors.Num(); i++)
    {
        AProjectile* Shot = Cast<AProjectile>(Info->XLevel->Actors[i]);
        APawn* From = Shot && !Shot->bDeleteMe ? Shot->Instigator : nullptr;
        if (!From || Shot->DamageRadius <= 0.f || (From != Player && From->GetRelationTowards(Player) != 2 /* friendly */))
            continue;
        Alive[Shot] = true;
        auto Known = Blasts.find(Shot);
        if (Known != Blasts.end())
        {
            Known->second.Place = Shot->Location;
            Known->second.Health = Player->Health + Player->Shields;
            continue;
        }
        AController* C = From->Controller;
        const FVector Way = Shot->Velocity.SafeNormal(), Off = Player->Location - Shot->Location;
        const FLOAT Along = Off | Way;
        const FLOAT Beside = (Off - Way * Along).Size();
        const FString Line = FString::Printf(TEXT("%s of %s"), Shot->GetClass()->GetName(), From == Player ? TEXT("the player") : From->GetName());
        GLog->Logf(TEXT("BLAST: t %.2f %s radius %.0f damage %.0f (class %.0f, %.0f) from %.0f,%.0f,%.0f; player %.0f along the line and %.0f beside it; enemy %s %.0f away, player %.0f from it; state %s safe %d now %d ignores friends %d; goals [%s|%s|%s]"),
                   Info->TimeSeconds, *Line, Shot->DamageRadius, Shot->Damage, static_cast<AProjectile*>(Shot->GetClass()->GetDefaultObject())->DamageRadius,
                   static_cast<AProjectile*>(Shot->GetClass()->GetDefaultObject())->Damage, Shot->Location.X, Shot->Location.Y, Shot->Location.Z, Along, Beside, C ? NameOf(C->Enemy) : TEXT("none"),
                   C && C->Enemy ? (C->Enemy->Location - Shot->Location).Size() : -1.f, C && C->Enemy ? (C->Enemy->Location - Player->Location).Size() : -1.f,
                   C && C->GetStateFrame() && C->GetStateFrame()->StateNode ? C->GetStateFrame()->StateNode->GetName() : TEXT("none"), C ? TraceBool(C, TEXT("bLastSafeToShoot")) : -1,
                   C && C->Enemy ? (INT)C->SafeToShootFromPawn(C->Enemy) : -1, C ? TraceBool(C, TEXT("bIgnoreFF")) : -1, C ? *Goals(C, TEXT("MainGoals")) : TEXT(""), C ? *Goals(C, TEXT("SquadGoals")) : TEXT(""),
                   C ? *Goals(C, TEXT("ScriptedGoals")) : TEXT(""));
        Blasts[Shot] = {Shot->Location, Shot->DamageRadius, Player->Health + Player->Shields, Line};
    }
    for (auto It = Blasts.begin(); It != Blasts.end();)
    {
        if (Alive.count(It->first))
        {
            ++It;
            continue;
        }
        const FBlast& B = It->second;
        GLog->Logf(TEXT("BLAST: t %.2f %s is gone, last at %.0f,%.0f,%.0f; player %.0f from there (radius %.0f), health and shield %.0f to %.0f, last hit %.2f s ago, %s by %s"), Info->TimeSeconds,
                   *B.Line, B.Place.X, B.Place.Y, B.Place.Z, (Player->Location - B.Place).Size(), B.Radius, B.Health, Player->Health + Player->Shields, Info->TimeSeconds - Player->LastHitLocalTime,
                   NameOf(Player->LastHitDamageType), NameOf(Player->LastHitBy));
        It = Blasts.erase(It);
    }
}

void WatchIdleMates(ALevelInfo* Info)
{
    static FLOAT NextCheck = 0.f;
    const FLOAT Now = Info->TimeSeconds;
    if (Now < NextCheck && Now + 1.f > NextCheck)
        return;
    NextCheck = Now + 0.25f;
    struct FMate { AController* C; FLOAT LastFire; FLOAT NextLine; };
    static FMate Mates[4] = {};
    for (AController* C = Info->ControllerList; C; C = C->nextController)
    {
        APawn* P = C->Pawn;
        if (!P || C->IsA(APlayerController::StaticClass()) || !appStrstr(P->GetName(), TEXT("Commando")) || P->Health <= 0.f)
            continue;
        INT Slot = 0;
        while (Slot < 4 && Mates[Slot].C && Mates[Slot].C != C)
            Slot++;
        if (Slot == 4)
        {
            // a new level: start over
            memset(Mates, 0, sizeof(Mates));
            Slot = 0;
        }
        FMate& M = Mates[Slot];
        if (M.C != C || M.LastFire > Now)
            M = {C, Now, 0.f};
        WatchMatePlace(Info, Slot, C, P, Now);
        const TCHAR* WeaponState = TEXT("none");
        if (P->Weapon && P->Weapon->GetStateFrame() && P->Weapon->GetStateFrame()->StateNode)
            WeaponState = P->Weapon->GetStateFrame()->StateNode->GetName();
        if (C->bFire || C->bAltFire || appStrstr(WeaponState, TEXT("Fire")))
        {
            M.LastFire = Now;
            continue;
        }
        if (Now - M.LastFire < 5.f || Now < M.NextLine)
            continue;
        APawn* Near = nullptr;
        FLOAT NearDist = 1500.f;
        for (AController* O = Info->ControllerList; O; O = O->nextController)
        {
            APawn* Q = O->Pawn;
            if (!Q || Q == P || Q->Health <= 0.f || O->IsA(APlayerController::StaticClass()) || appStrstr(Q->GetName(), TEXT("Commando"))
                || appStrstr(Q->GetName(), TEXT("Clone")))
                continue;
            const FLOAT D = (Q->Location - P->Location).Size();
            if (D < NearDist)
            {
                Near = Q;
                NearDist = D;
            }
        }
        if (!Near)
            continue;
        M.NextLine = Now + 5.f;
        UObject** State = TraceField<UObject*>(C, TEXT("CurrentState"));
        INT* Reload = P->Weapon ? TraceField<INT>(P->Weapon, TEXT("ReloadCount")) : nullptr;
        GLog->Logf(TEXT("idle mate: t %.1f %s no shot for %.1f s; nearest %s %.0f away seen %d; enemy %s (%.0f away, last seen %.1f s ago) seen %d; ")
                   TEXT("weapon %s state %s reload count %d; focus %s; state %s main [%s] squad [%s] speed %.0f phys %d; movetarget %s (%.0f away), ")
                   TEXT("destination %.0f away, move timer %.1f, anim %s"),
            Now, P->GetName(), Now - M.LastFire, Near->GetName(), NearDist, C->LineOfSightTo(Near, 0),
            C->Enemy ? C->Enemy->GetName() : TEXT("none"), C->Enemy ? (C->Enemy->Location - P->Location).Size() : -1.f, Now - C->LastSeenTime,
            C->Enemy && C->Enemy != Near ? C->LineOfSightTo(C->Enemy, 0) : -1,
            P->Weapon ? P->Weapon->GetClass()->GetName() : TEXT("none"), WeaponState,
            Reload ? *Reload : -1,
            C->Focus ? C->Focus->GetName() : TEXT("none"), State && *State ? (*State)->GetClass()->GetName() : TEXT("none"),
            *Goals(C, TEXT("MainGoals")), *Goals(C, TEXT("SquadGoals")), P->Velocity.Size(), P->Physics,
            C->MoveTarget ? C->MoveTarget->GetName() : TEXT("none"), C->MoveTarget ? (C->MoveTarget->Location - P->Location).Size() : -1.f,
            (C->Destination - P->Location).Size(), C->MoveTimer, AnimName(P));
        // what decides a shot: facing the enemy (0.4 in UpdateCombat), turning, the state's offensive mode and move
        // mode, the shot counter and gun safety; and every animation channel, for a goal waiting on an animation
        UObject* StateObject = State ? *State : nullptr;
        INT* ShotCounter = TraceField<INT>(C, TEXT("ShotCounter"));
        INT* MoveMode = StateObject ? TraceField<INT>(StateObject, TEXT("CurMoveMode")) : nullptr;
        FLOAT Facing = -2.f;
        if (C->Enemy)
        {
            const FVector Dir = (C->Enemy->Location - P->Location).SafeNormal();
            Facing = Dir | P->Rotation.Vector();
        }
        GLog->Logf(TEXT("idle mate detail: t %.1f %s facing %.2f (yaw %d, enemy yaw %d) aim %d turn %d exact %d; offensive %d critical %d safe %d fire %d shots %d; ")
                   TEXT("move mode %08x (a singleton per mode); channels %s"),
            Now, P->GetName(), Facing, P->Rotation.Yaw & 0xffff, C->Enemy ? Yaw(C->Enemy->Location - P->Location) : -1, P->bEnableAim, P->bEnableTurn,
            P->bRotateToDesired, StateObject ? TraceBool(StateObject, TEXT("InOffensiveMode")) : -1, TraceBool(C, TEXT("ExecutingCriticalGoal")),
            TraceBool(C, TEXT("bLastSafeToShoot")), C->bFire, ShotCounter ? *ShotCounter : -1,
            MoveMode ? static_cast<unsigned>(*MoveMode) : 0u, *Channels(P));
    }
}

// AIWHA_DOWN_TEST=<marker>,<seconds>[,<keys>]: once, that long after the squad is first ordered onto that marker, or after
// the level starts if no marker is named, the player is downed (the game's own Suicide command) with god mode off. From 2
// seconds later the keys are pressed on the downed screen, one a second: u (up), d (down) and e (enter), so "de" recalls
// the squad to revive and "deue" then has it wait where it is after all.
void RunDownTest(UViewport* Viewport, ALevelInfo* Info)
{
    static const char* Test = getenv("AIWHA_DOWN_TEST");
    static FString Marker, Rest, Seconds, Keys;
    static bool bParsed = false, bDown = false;
    static FLOAT At = 0.f;
    static INT NextKey = 0, Held = 0;
    if (!Test || !Viewport->Actor->Pawn)
        return;
    if (!bParsed)
    {
        bParsed = true;
        FString(Test).Split(TEXT(","), &Marker, &Rest);
        if (!Rest.Split(TEXT(","), &Seconds, &Keys))
            Seconds = Rest;
    }
    const FLOAT Now = Info->TimeSeconds;
    if (!bDown && At == 0.f)
    {
        ULevel* Level = Viewport->Actor->XLevel;
        if (!Marker.Len())
            At = static_cast<FLOAT>(appAtof(*Seconds));
        for (INT i = 0; i < Level->Actors.Num() && At == 0.f; i++)
        {
            ASquadMarker* M = Cast<ASquadMarker>(Level->Actors[i]);
            if (M && M->bMarkerActive && FString(M->GetName()) == Marker)
                At = Now + static_cast<FLOAT>(appAtof(*Seconds));
        }
        return;
    }
    if (Now < At)
        return;
    if (!bDown)
    {
        bDown = true;
        Viewport->Actor->bGodMode = 0;
        GLog->Logf(TEXT("DOWNTEST: t %.1f the player goes down"), Now);
        Viewport->Exec(TEXT("SUICIDE"), *GLog);
        At = Now + 2.f;
        return;
    }
    if (Held)
    {
        PortAutopilotKey(GEngine, Viewport, Held, 0);
        Held = 0;
        At = Now + 0.7f;
    }
    else if (NextKey < Keys.Len())
    {
        const TCHAR Key = (*Keys)[NextKey++];
        Held = Key == 'u' ? 0x26 : Key == 'd' ? 0x28 : 0x0d;
        GLog->Logf(TEXT("DOWNTEST: t %.1f key %c"), Now, Key);
        PortAutopilotKey(GEngine, Viewport, Held, 1);
        At = Now + 0.3f;
    }
}

}

// AIWHA_NEAR_TRACE=<actor or x,y,z>:<radius>[;...]: at 2 s and every 10 s after, each actor whose collision box (or,
// without one, whose place) is within the radius of the point, with its collision and how it is drawn; after the first
// list only what changed, and what went. To see what stands in a way the map means to be shut, and when it goes
void NearTrace(ULevel* Level, const char* Spec, FLOAT Now)
{
    static std::map<std::string, std::map<AActor*, std::string>> Seen;
    for (const char* Item = Spec; *Item;)
    {
        const char* End = strchr(Item, ';');
        const std::string One(Item, End ? End - Item : strlen(Item));
        Item = End ? End + 1 : Item + One.size();
        const size_t Colon = One.rfind(':');
        if (Colon == std::string::npos)
            continue;
        const std::string Where = One.substr(0, Colon);
        const FLOAT Radius = static_cast<FLOAT>(atof(One.c_str() + Colon + 1));
        FVector Point(0, 0, 0);
        if (sscanf(Where.c_str(), "%f,%f,%f", &Point.X, &Point.Y, &Point.Z) != 3)
        {
            AActor* Named = nullptr;
            for (INT i = 0; i < Level->Actors.Num() && !Named; i++)
                if (Level->Actors[i] && !strcmp(Level->Actors[i]->GetName(), Where.c_str()))
                    Named = Level->Actors[i];
            if (!Named)
                continue;
            Point = Named->Location;
        }
        std::map<AActor*, std::string>& Was = Seen[One];
        const bool bFirst = Was.empty();
        std::map<AActor*, std::string> Now_;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* A = Level->Actors[i];
            if (!A || A->bDeleteMe || A->IsA(ANavigationPoint::StaticClass()))
                continue;
            FLOAT Dist = (A->Location - Point).Size();
            FString BoxText(TEXT("-"));
            if (A->bCollideActors && A->GetPrimitive())
            {
                const FBox Box = A->GetPrimitive()->GetCollisionBoundingBox(A);
                if (Box.IsValid)
                    BoxText = FString::Printf(TEXT("%.0f,%.0f,%.0f to %.0f,%.0f,%.0f"), Box.Min.X, Box.Min.Y, Box.Min.Z, Box.Max.X, Box.Max.Y, Box.Max.Z);
                if (Box.IsValid)
                {
                    const FVector Near(Clamp(Point.X, Box.Min.X, Box.Max.X), Clamp(Point.Y, Box.Min.Y, Box.Max.Y), Clamp(Point.Z, Box.Min.Z, Box.Max.Z));
                    Dist = Min(Dist, (Near - Point).Size());
                }
            }
            if (Dist > Radius)
                continue;
            const FStateFrame* Frame = A->GetStateFrame();
            const FString Line = FString::Printf(TEXT("%s (%s) at %.0f,%.0f,%.0f, %.0f from it: collides %d blocks actors %d players %d, hidden %d, draw %d %s, state %s, physics %d, tag %s event %s, box %s"),
                A->GetName(), A->GetClass()->GetName(), A->Location.X, A->Location.Y, A->Location.Z, Dist, (INT)A->bCollideActors, (INT)A->bBlockActors,
                (INT)A->bBlockPlayers, (INT)A->bHidden, (INT)A->DrawType, A->StaticMesh ? A->StaticMesh->GetName() : TEXT("-"),
                Frame && Frame->StateNode ? Frame->StateNode->GetName() : TEXT("none"), (INT)A->Physics, *A->Tag, *A->Event, *BoxText);
            Now_[A] = std::string(*Line);
        }
        for (const auto& [A, Line] : Now_)
            if (bFirst || !Was.count(A) || Was[A] != Line)
                GLog->Logf(TEXT("AIN2: %.1f near %s: %s"), Now, Where.c_str(), Line.c_str());
        for (const auto& [A, Line] : Was)
            if (A && !Now_.count(A))
                GLog->Logf(TEXT("AIN2: %.1f near %s: gone: %s"), Now, Where.c_str(), Line.c_str());
        Was = Now_;
        if (Was.empty())
            Was[nullptr] = "";
    }
}

void RunAiTrace(UViewport* Viewport)
{
    if (!Viewport || !Viewport->Actor || !Viewport->Actor->XLevel)
        return;
    ALevelInfo* Info = Viewport->Actor->Level;
    if (!Info)
        return;
    if (GPortProfileOn)
        WatchIdleMates(Info);
    RunDownTest(Viewport, Info);
    static const bool bHangs = getenv("AIWHA_HANG_TRACE") != nullptr;
    if (bHangs)
        WatchHangs(Info);
    static const bool bBlasts = getenv("AIWHA_BLAST_TRACE") != nullptr;
    if (bBlasts)
        WatchBlasts(Viewport, Info);
    static const char* Text = getenv("AIWHA_AI_TRACE");
    if (!Text)
        return;
    static const char* FallDepth = getenv("AIWHA_FALL_TRACE");
    if (FallDepth)
        WatchFall(Viewport->Actor->Pawn, atof(FallDepth) > 0.0 ? static_cast<FLOAT>(atof(FallDepth)) : 400.f, Info->TimeSeconds);
    static const char* NearSpec = getenv("AIWHA_NEAR_TRACE");
    static FLOAT NextNear = 2.f;
    if (NearSpec && Info->TimeSeconds >= NextNear)
    {
        NextNear = Info->TimeSeconds + 10.f;
        NearTrace(Viewport->Actor->XLevel, NearSpec, Info->TimeSeconds);
    }
    static const char* PathPairs = getenv("AIWHA_PATH_WHY");
    static FLOAT NextPathWhy = 2.f;
    if (PathPairs && Info->TimeSeconds >= NextPathWhy && Viewport->Actor->Pawn)
    {
        NextPathWhy = Info->TimeSeconds + 60.f;
        for (const char* Item = PathPairs; *Item;)
        {
            const char* End = strchr(Item, ';');
            const std::string One(Item, End ? End - Item : strlen(Item));
            const size_t Comma = One.find(',');
            if (Comma != std::string::npos)
                PathWhy(Viewport->Actor->XLevel, Viewport->Actor->Pawn, FString(One.substr(0, Comma).c_str()), FString(One.substr(Comma + 1).c_str()));
            Item = End ? End + 1 : Item + One.size();
        }
    }
    static const char* ScriptNames = getenv("AIWHA_SCRIPT_TRACE");
    if (ScriptNames && !GPortScriptCall)
    {
        FScriptTrace& T = ScriptTrace();
        for (const char* Item = ScriptNames; *Item;)
        {
            const char* End = strchr(Item, ',');
            const std::string One(Item, End ? End - Item : strlen(Item));
            if (One.size() > 1 && One[0] == '-')
                T.Skipped.push_back(FString(One.c_str() + 1));
            else if (!One.empty())
                T.Wanted.push_back(FString(One.c_str()));
            Item = End ? End + 1 : Item + One.size();
        }
        if (const char* Max = getenv("AIWHA_SCRIPT_TRACE_MAX"))
            T.MaxLines = atoi(Max);
        GPortScriptCall = ScriptCall;
    }
    // walks every actor and writes lines to the card, so only with the trace on
    WatchShadows(Info, Viewport->Actor->XLevel);
    // walks every controller by name each frame, so only with the trace on
    WatchAdvisors(Info);
    static FLOAT Next = 0.f;
    const FLOAT Now = Info->TimeSeconds;
    if (Now < Next && Now + 1.f > Next)
        return;
    Next = Now + static_cast<FLOAT>(atof(Text));
    // AIWHA_SCRIPT_BYTES=<class>.<function>: once, the function's script code in hex, to tell which native a decompiled
    // operator calls (the decompiler prints a byte's pre-decrement, native 138, as a post-decrement, 140)
    static const char* BytesOf = getenv("AIWHA_SCRIPT_BYTES");
    static bool bBytesDone = false;
    if (BytesOf && !bBytesDone)
    {
        FString ClassName, FuncName;
        FString(BytesOf).Split(TEXT("."), &ClassName, &FuncName);
        UClass* Cls = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, *ClassName, 0));
        UFunction* Fn = Cls ? FindField<UFunction>(Cls, *FuncName) : nullptr;
        // the class may only load with the first map
        bBytesDone = Fn != nullptr;
        FString Hex;
        for (INT i = 0; Fn && i < Fn->Script.Num(); i++)
            Hex += FString::Printf(TEXT("%02x "), Fn->Script[i]);
        if (Fn)
            GLog->Logf(TEXT("SCRIPTBYTES: %s size=%d: %s"), BytesOf, Fn->Script.Num(), *Hex);
    }
    // AIWHA_AI_TRACE_DUMPAT=<seconds>: when the one-off dumps below are made (2 s into the level by default)
    static const char* DumpAtText = getenv("AIWHA_AI_TRACE_DUMPAT");
    static const FLOAT DumpAt = DumpAtText ? static_cast<FLOAT>(atof(DumpAtText)) : 2.f;
    // AIWHA_AI_TRACE_DUMP=<actor name>: once, its class's script fields and the actor's and controller's properties
    static const char* DumpName = getenv("AIWHA_AI_TRACE_DUMP");
    static bool bDumped = false;
    if (DumpName && !bDumped && Now > DumpAt)
    {
        ULevel* Level = Viewport->Actor->XLevel;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* A = Level->Actors[i];
            if (!A || FString(A->GetName()) != FString(DumpName))
                continue;
            bDumped = true;
            APawn* AP = Cast<APawn>(A);
            UObject* Objects[2] = { A, AP ? static_cast<UObject*>(AP->Controller) : nullptr };
            for (UObject* O : Objects)
            {
                if (!O)
                    continue;
                for (UClass* Cls = O->GetClass(); Cls; Cls = Cls->GetSuperClass())
                {
                    FString Fields;
                    for (UField* F = Cls->Children; F; F = F->Next)
                        if (!Cast<UProperty>(F))
                            Fields += FString::Printf(TEXT("%s:%s "), F->GetClass()->GetName(), F->GetName());
                    GLog->Logf(TEXT("AID: class %s fields %s"), Cls->GetName(), *Fields);
                    if (Cls->GetFName() == FName(TEXT("Actor")) || Cls->GetFName() == FName(TEXT("Controller")))
                        break;
                }
                DumpProperties(O);
            }
        }
    }
    // AIWHA_AI_TRACE_STATE=<actor name>: every ten seconds, the state that actor is in
    static const char* StateName = getenv("AIWHA_AI_TRACE_STATE");
    static FLOAT NextStateAt = 0.f;
    if (StateName && Now >= NextStateAt)
    {
        NextStateAt = Now + 10.f;
        ULevel* Level = Viewport->Actor->XLevel;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* A = Level->Actors[i];
            if (!A || FString(A->GetName()) != FString(StateName))
                continue;
            const FStateFrame* Frame = A->GetStateFrame();
            GLog->Logf(TEXT("AIST: %.0f %s state %s"), Now, A->GetName(), Frame && Frame->StateNode ? Frame->StateNode->GetName() : TEXT("none"));
        }
    }
    // AIWHA_AI_TRACE_DUMPCLASS=<text>: once, the properties (and actions) of every actor whose class name holds it
    static const char* DumpClass = getenv("AIWHA_AI_TRACE_DUMPCLASS");
    static bool bClassDumped = false;
    if (DumpClass && !bClassDumped && Now > DumpAt)
    {
        bClassDumped = true;
        ULevel* Level = Viewport->Actor->XLevel;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* A = Level->Actors[i];
            if (!A || !appStrstr(A->GetClass()->GetName(), DumpClass))
                continue;
            GLog->Logf(TEXT("AID: actor %s (%s) at %.0f %.0f %.0f"), A->GetName(), A->GetClass()->GetName(), A->Location.X, A->Location.Y, A->Location.Z);
            DumpProperties(A);
        }
    }
    // AIWHA_AI_TRACE_EVENT=<name>: once, every actor whose Tag or Event is that name, with its properties
    static const char* EventName = getenv("AIWHA_AI_TRACE_EVENT");
    static bool bEventDumped = false;
    if (EventName && !bEventDumped && Now > DumpAt)
    {
        bEventDumped = true;
        const FName Name(*FString(EventName));
        ULevel* Level = Viewport->Actor->XLevel;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* A = Level->Actors[i];
            if (!A || (A->Tag != Name && A->Event != Name))
                continue;
            GLog->Logf(TEXT("AID: actor %s (%s) at %.0f %.0f %.0f tag %s event %s"), A->GetName(), A->GetClass()->GetName(), A->Location.X,
                A->Location.Y, A->Location.Z, *A->Tag, *A->Event);
            DumpProperties(A);
        }
    }
    // AIWHA_AI_TRACE_NAMEREF=<name>[,<name>...]: once, every object of the map (actors, the actions of its scripts, volumes,
    // markers) with a name or string property that holds that name, ignoring case: who sends or waits for an event that
    // no actor's Event names, such as one a script's action triggers or a console command causes
    // a list of names separated by commas, in capitals
    auto Split = [](const char* Text)
    {
        std::vector<FString> Out;
        for (const char* Item = Text; *Item;)
        {
            const char* End = strchr(Item, ',');
            const std::string One(Item, End ? End - Item : strlen(Item));
            if (!One.empty())
                Out.push_back(FString(One.c_str()).Caps());
            Item = End ? End + 1 : Item + One.size();
        }
        return Out;
    };
    static const char* RefName = getenv("AIWHA_AI_TRACE_NAMEREF");
    static bool bRefDumped = false;
    if (RefName && !bRefDumped && Now > 2.f)
    {
        bRefDumped = true;
        const std::vector<FString> Names = Split(RefName);
        UObject* Map = Viewport->Actor->XLevel->GetOuter();
        INT Found = 0;
        for (INT i = 0; i < GObjObjects.Num(); i++)
        {
            UObject* O = GObjObjects[i];
            if (!O || !O->IsIn(Map))
                continue;
            for (TFieldIterator<UProperty> It(O->GetClass()); It; ++It)
            {
                UProperty* P = *It;
                UArrayProperty* Array = Cast<UArrayProperty>(P);
                UProperty* Kind = Array ? Array->Inner : P;
                // a struct, or an array of them (a patrol route's steps, a terminal's stages), is searched as its text
                if (Cast<UStructProperty>(Kind))
                {
                    for (INT Index = 0; Index < (Array ? 1 : P->ArrayDim); Index++)
                    {
                        TCHAR* Text = ExportBuffer();
                        P->ExportText(Index, Text, reinterpret_cast<BYTE*>(O), nullptr, PPF_Localized);
                        const FString Value(Text);
                        bool bHit = false;
                        for (const FString& Wanted : Names)
                            bHit = bHit || Value.Caps().InStr(*Wanted) >= 0;
                        if (!bHit)
                            continue;
                        Found++;
                        GLog->Logf(TEXT("AIN: %s (%s): %s[%d] = %s"), O->GetName(), O->GetClass()->GetName(), P->GetName(), Index, *Value.Left(400));
                    }
                    continue;
                }
                if (!Cast<UNameProperty>(Kind) && !Cast<UStrProperty>(Kind))
                    continue;
                const INT Count = Array ? reinterpret_cast<FArray*>(reinterpret_cast<BYTE*>(O) + P->Offset)->Num() : P->ArrayDim;
                for (INT Index = 0; Index < Count; Index++)
                {
                    BYTE* Data = Array ? static_cast<BYTE*>(reinterpret_cast<FArray*>(reinterpret_cast<BYTE*>(O) + P->Offset)->GetData()) + Index * Kind->GetElementSize()
                                       : reinterpret_cast<BYTE*>(O) + P->Offset + Index * P->GetElementSize();
                    const FString Value = Cast<UNameProperty>(Kind) ? FString(**reinterpret_cast<FName*>(Data)) : *reinterpret_cast<FString*>(Data);
                    bool bHit = false;
                    for (const FString& Wanted : Names)
                        bHit = bHit || Value.Caps().InStr(*Wanted) >= 0;
                    if (!bHit)
                        continue;
                    Found++;
                    // an action is named with the sequence that holds it and its place there
                    FString Where = O->GetOuter() ? O->GetOuter()->GetName() : TEXT("none");
                    ULevel* Level = Viewport->Actor->XLevel;
                    for (INT a = 0; a < Level->Actors.Num(); a++)
                    {
                        TArray<UObject*>* Actions = Level->Actors[a] ? TraceField<TArray<UObject*>>(Level->Actors[a], TEXT("Actions")) : nullptr;
                        INT At = INDEX_NONE;
                        if (Actions && Actions->FindItem(O, At))
                            Where = FString::Printf(TEXT("%s action %d"), Level->Actors[a]->GetName(), At);
                    }
                    GLog->Logf(TEXT("AIN: %s (%s) in %s: %s[%d] = %s"), O->GetName(), O->GetClass()->GetName(), *Where, P->GetName(), Index, *Value);
                }
            }
        }
        GLog->Logf(TEXT("AIN: %d references to %s"), Found, RefName);
    }
    // AIWHA_AI_TRACE_WATCH=<actor>[,<actor>...]: each second, the state of each named actor and every property that
    // changed since the last look (the first look gives those that differ from the class defaults): when a factory
    // starts and how many it has left, when a trigger or a way out is turned on, a counter's count
    static const char* WatchNames = getenv("AIWHA_AI_TRACE_WATCH");
    static FLOAT NextWatchAt = 0.f;
    if (WatchNames && Now > 2.f && Now >= NextWatchAt)
    {
        NextWatchAt = Now + 1.f;
        static const std::vector<FString> Watched = Split(WatchNames);
        static std::map<std::pair<AActor*, UProperty*>, FString> Seen;
        static std::map<AActor*, FString> States;
        ULevel* Level = Viewport->Actor->XLevel;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* A = Level->Actors[i];
            if (!A || std::find(Watched.begin(), Watched.end(), FString(A->GetName()).Caps()) == Watched.end())
                continue;
            const FStateFrame* Frame = A->GetStateFrame();
            const FString State = Frame && Frame->StateNode ? Frame->StateNode->GetName() : TEXT("none");
            if (!States.count(A) || States[A] != State)
                GLog->Logf(TEXT("AIW: %.1f %s state %s"), Now, A->GetName(), *State);
            States[A] = State;
            BYTE* Defaults = A->GetClass()->Defaults.GetData();
            for (TFieldIterator<UProperty> It(A->GetClass()); It; ++It)
            {
                UProperty* P = *It;
                // what moves every frame says nothing here
                if (!appStricmp(P->GetName(), TEXT("Location")) || !appStricmp(P->GetName(), TEXT("Rotation")) || !appStricmp(P->GetName(), TEXT("Velocity")) ||
                    !appStricmp(P->GetName(), TEXT("LastRenderTime")) || !appStricmp(P->GetName(), TEXT("TimerCounter")))
                    continue;
                TCHAR* Value = ExportBuffer();
                P->ExportText(0, Value, reinterpret_cast<BYTE*>(A), nullptr, PPF_Localized);
                const auto Key = std::make_pair(A, P);
                auto Old = Seen.find(Key);
                const bool bFirst = Old == Seen.end();
                if ((bFirst && !P->Matches(A, reinterpret_cast<UObject*>(Defaults), 0)) || (!bFirst && Old->second != FString(Value)))
                    GLog->Logf(TEXT("AIW: %.1f %s.%s = %s"), Now, A->GetName(), P->GetName(), Value);
                Seen[Key] = Value;
            }
        }
    }
    // AIWHA_AI_TRACE_SCRIPT=<scripted sequence or action class>[,...]: once, the actions of those sequences, or of every
    // sequence with such an action, in order with their properties; then, every ten
    // seconds, which action each controller running it is at and in what state
    static const char* ScriptName = getenv("AIWHA_AI_TRACE_SCRIPT");
    static bool bScriptDumped = false;
    static FLOAT NextScriptAt = 0.f;
    static TArray<AActor*> ScriptsMatched; // the sequences found by name or by an action's class
    if (ScriptName && Now > 2.f)
    {
        static const std::vector<FString> Wanted = Split(ScriptName);
        auto Listed = [](const TCHAR* Name)
        {
            for (const FString& One : Wanted)
                if (!appStricmp(Name, *One))
                    return true;
            return false;
        };
        ULevel* Level = Viewport->Actor->XLevel;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* A = Level->Actors[i];
            if (!A)
                continue;
            // the sequence of that name, or every sequence with an action of that class
            TArray<UObject*>* Actions = TraceField<TArray<UObject*>>(A, TEXT("Actions"));
            bool bMatch = Listed(A->GetName());
            for (INT j = 0; !bMatch && Actions && j < Actions->Num(); j++)
                bMatch = (*Actions)[j] && Listed((*Actions)[j]->GetClass()->GetName());
            if (bMatch)
                ScriptsMatched.AddUniqueItem(A);
            if (!bScriptDumped && bMatch)
            {
                for (INT j = 0; Actions && j < Actions->Num(); j++)
                {
                    UObject* Action = (*Actions)[j];
                    GLog->Logf(TEXT("AIS: %s action %d %s"), A->GetName(), j, Action ? Action->GetClass()->GetName() : TEXT("NULL"));
                    if (Action)
                        DumpProperties(Action);
                }
            }
            AActor** Script = TraceField<AActor*>(A, TEXT("SequenceScript"));
            INT Found = 0;
            if (Now >= NextScriptAt && Script && *Script && ScriptsMatched.FindItem(*Script, Found))
            {
                INT* At = TraceField<INT>(A, TEXT("ActionNum"));
                const FStateFrame* Frame = A->GetStateFrame();
                GLog->Logf(TEXT("AIS: %.0f %s runs %s at action %d state %s"), Now, A->GetName(), (*Script)->GetName(), At ? *At : -1,
                    Frame && Frame->StateNode ? Frame->StateNode->GetName() : TEXT("none"));
            }
        }
        if (Now >= NextScriptAt)
            NextScriptAt = Now + 10.f;
        bScriptDumped = true;
    }
    // AIWHA_AI_TRACE_WHY=<pawn name>: why each other pawn is or isn't an enemy candidate for it
    static const char* WhyName = getenv("AIWHA_AI_TRACE_WHY");
    if (WhyName)
    {
        APawn* Me = nullptr;
        for (AController* C = Info->ControllerList; C; C = C->nextController)
            if (C->Pawn && FString(C->Pawn->GetName()) == FString(WhyName))
                Me = C->Pawn;
        if (Me)
            for (AController* C = Info->ControllerList; C; C = C->nextController)
            {
                APawn* O = C->Pawn;
                if (!O || O == Me || O->TeamIndex == Me->TeamIndex)
                    continue;
                const FLOAT Dist = (O->Location - Me->Location).Size();
                if (Dist > 3000.f)
                    continue;
                GLog->Logf(TEXT("AIW: t %.1f %s -> %s (%s team %d): dist %.0f sight %.0f valid %d hidden %d relation %d threat %d visibility %d blindai %d blindenemies %d"),
                    Now, Me->GetName(), O->GetName(), O->GetClass()->GetName(), O->TeamIndex, Dist, Me->SightRadius, O->IsValidEnemy(), O->bHidden,
                    Me->GetRelationTowards(O), O->bPerceivedAsThreat, O->Visibility, Info->Game ? Info->Game->bBlindAI : -1,
                    Info->Game ? Info->Game->bBlindEnemies : -1);
            }
    }
    // AIWHA_MARKER_TEST=<marker>,<seconds>: once, the player orders the squad onto that marker (ExecuteMarker)
    static const char* MarkerTest = getenv("AIWHA_MARKER_TEST");
    static bool bMarkerDone = false;
    if (MarkerTest && !bMarkerDone && Viewport->Actor->Pawn)
    {
        FString Name, When;
        FString(MarkerTest).Split(TEXT(","), &Name, &When);
        if (Now >= appAtof(*When))
        {
            bMarkerDone = true;
            ULevel* Level = Viewport->Actor->XLevel;
            for (INT i = 0; i < Level->Actors.Num(); i++)
            {
                AActor* A = Level->Actors[i];
                UFunction* Fn = A ? A->FindFunction(FName(TEXT("ExecuteMarker"))) : nullptr;
                if (!Fn || FString(A->GetName()) != Name)
                    continue;
                struct { APawn* Instigator; UBOOL Result; } Parms = { Viewport->Actor->Pawn, 0 };
                A->ProcessEvent(Fn, &Parms);
                GLog->Logf(TEXT("MARKER: t %.1f %s executed by the player: %d"), Now, A->GetName(), Parms.Result);
            }
        }
    }
    // AIWHA_ANIM_CHECK=<anim,anim,...>: once, whether each pawn with a skeletal mesh finds those sequences
    static const char* AnimCheck = getenv("AIWHA_ANIM_CHECK");
    static bool bAnimChecked = false;
    if (AnimCheck && !bAnimChecked && Now > 2.f)
    {
        bAnimChecked = true;
        TArray<FString> Names;
        FString(AnimCheck).ParseIntoArray(TEXT(","), &Names);
        for (AController* C = Info->ControllerList; C; C = C->nextController)
        {
            APawn* P = C->Pawn;
            if (!P || !P->Mesh)
                continue;
            FString Found;
            for (INT i = 0; i < Names.Num(); i++)
                Found += FString::Printf(TEXT("%s=%d "), *Names[i], P->Mesh->GetAnimNamed(FName(*Names[i], FNAME_Find), 1) != nullptr);
            GLog->Logf(TEXT("ANIM: %s (%s) mesh %s: %s"), P->GetName(), P->GetClass()->GetName(), P->Mesh->GetName(), *Found);
        }
    }
    // actors whose class names match AIWHA_AI_TRACE_CLASS, every line
    static const char* Match = getenv("AIWHA_AI_TRACE_CLASS");
    if (Match)
    {
        const FString Want(Match);
        ULevel* Level = Viewport->Actor->XLevel;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* A = Level->Actors[i];
            if (!A || (!appStrstr(A->GetClass()->GetName(), *Want) && !appStrstr(*A->Tag, *Want)))
                continue;
            APawn* AP = Cast<APawn>(A);
            INT* ActionNum = TraceField<INT>(A, TEXT("ActionNum"));
            if (ActionNum)
                GLog->Logf(TEXT("AIC: t %.1f %s action %d"), Now, A->GetName(), *ActionNum);
            GLog->Logf(TEXT("AIC: t %.1f %s (%s tag %s) pos %.0f %.0f %.0f hidden %d phys %d state %s controller %s health %.0f team %d"), Now, A->GetName(),
                A->GetClass()->GetName(), *A->Tag, A->Location.X, A->Location.Y, A->Location.Z, A->bHidden, A->Physics,
                A->GetStateFrame() && A->GetStateFrame()->StateNode ? A->GetStateFrame()->StateNode->GetName() : TEXT("none"),
                AP ? NameOf(AP->Controller) : TEXT("-"), AP ? AP->Health : 0.f, AP ? (INT)AP->TeamIndex : -1);
        }
    }
    // AIWHA_AIM_TEST=<yaw units, default 546>: aims that far off the nearest enemy and logs where the script's AdjustAim sends the shot
    static const char* AimTest = getenv("AIWHA_AIM_TEST");
    APlayerController* TestPC = Viewport->Actor;
    if (AimTest && TestPC && TestPC->Pawn && TestPC->Pawn->Weapon)
    {
        APawn* Me = TestPC->Pawn;
        APawn* Best = nullptr;
        FLOAT BestDist = 4000.f;
        for (AController* C = Info->ControllerList; C; C = C->nextController)
            if (C->Pawn && C->Pawn != Me && C->Pawn->Health > 0.f && Me->GetRelationTowards(C->Pawn) == 0
                && (C->Pawn->Location - Me->Location).Size() < BestDist)
            {
                Best = C->Pawn;
                BestDist = (C->Pawn->Location - Me->Location).Size();
            }
        UFunction* Fn = TestPC->FindFunction(FName(TEXT("AdjustAim")));
        if (Best && Fn)
        {
            const FVector Eye = Me->Location + FVector(0.f, 0.f, Me->EyeHeight);
            const INT TrueYaw = Yaw(Best->Location - Eye);
            const INT AimOffset = atoi(AimTest) > 1 ? atoi(AimTest) : 546;
            TestPC->SetRotation(FRotator((Best->Location - Eye).Rotation().Pitch, TrueYaw + AimOffset, 0));
            struct { AAmmunition* Ammo; FVector Start; FLOAT AimError; INT ShouldFire; FRotator Result; } Parms;
            memset(&Parms, 0, sizeof(Parms));
            Parms.Ammo = Me->Weapon->AmmoType;
            Parms.Start = Eye;
            TestPC->ProcessEvent(Fn, &Parms);
            // the trace AdjustAim starts with, along the view
            FCheckResult ViewHit(1.f);
            TestPC->XLevel->SingleLineCheck(ViewHit, Me, Eye + TestPC->Rotation.Vector() * 10000.f, Eye, 0xbf | 0x1000, FVector(0.f, 0.f, 0.f));
            GLog->Logf(TEXT("AIMHIT: %s (%s) autoaimable %d dist %.0f"), NameOf(ViewHit.Actor), ViewHit.Actor ? ViewHit.Actor->GetClass()->GetName() : TEXT("-"),
                ViewHit.Actor ? ViewHit.Actor->bCanBeAutoAimed : -1, (ViewHit.Location - Eye).Size());
            // the native target pick on its own, with the cone AdjustAim asks for
            UFunction* Pick = TestPC->FindFunction(FName(TEXT("PickTarget")));
            struct { FLOAT BestAim; FLOAT BestDist; FVector FireDir; FVector Start; FLOAT MaxRange; AActor* Result; } PickParms;
            memset(&PickParms, 0, sizeof(PickParms));
            PickParms.BestAim = Parms.Ammo ? 1.f - TestPC->AimingHelp * Parms.Ammo->AimAdjustment / 65025.f : 0.f;
            PickParms.FireDir = TestPC->Rotation.Vector();
            PickParms.Start = Eye;
            PickParms.MaxRange = Parms.Ammo ? Parms.Ammo->MaxAutoAimRange : 0.f;
            const FLOAT Cone = PickParms.BestAim;
            if (Pick)
                TestPC->ProcessEvent(Pick, &PickParms);
            GLog->Logf(TEXT("AIM: t %.1f enemy %s dist %.0f true yaw %d view yaw %d shot yaw %d (bent %d of %d) ammo %s aiminghelp %d autoaimable %d projtarget %d cone %.3f range %.0f pick %s"), Now,
                Best->GetName(), BestDist, TrueYaw, (TrueYaw + AimOffset) & 0xffff, Parms.Result.Yaw & 0xffff,
                static_cast<SWORD>((TrueYaw + AimOffset) - Parms.Result.Yaw), AimOffset, NameOf(Parms.Ammo), TestPC->AimingHelp, Best->bCanBeAutoAimed,
                Best->bProjTarget, Cone, PickParms.MaxRange, NameOf(PickParms.Result));
        }
    }
    // the player's targeting and aim help
    if (APlayerController* PC = Viewport->Actor)
        GLog->Logf(TEXT("AIP: t %.1f target %s type %d aiminghelp %d slowdown %.2f %.2f yaw %d pitch %d"), Now, NameOf(PC->Target), PC->TargetType,
            PC->AimingHelp, PC->XTurnSlowdown, PC->XLookUpSlowdown, PC->Rotation.Yaw & 0xffff, PC->Rotation.Pitch & 0xffff);
    for (AController* C = Info->ControllerList; C; C = C->nextController)
    {
        APawn* P = C->Pawn;
        if (C->bIsPlayer && C->IsA(APlayerController::StaticClass()))
            continue;
        if (!P)
            continue;
        const FVector V = P->Velocity;
        const FLOAT Speed = std::sqrt(V.X * V.X + V.Y * V.Y);
        const FVector Focus = C->Focus ? C->Focus->Location : C->FocalPoint;
        UObject** State = TraceField<UObject*>(C, TEXT("CurrentState"));
        const FString Main = Goals(C, TEXT("MainGoals")), Squad = Goals(C, TEXT("SquadGoals")), Scripted = Goals(C, TEXT("ScriptedGoals"));
        GLog->Logf(TEXT("AI: t %.1f %s (%s by %s) pos %.0f %.0f %.0f speed %.0f move %d face %d want %d focus %s at %d (%.0f %.0f) target %s dest %.0f %.0f enemy %s state %s main [%s] squad [%s] script [%s]"),
            Now, NameOf(P), P->GetClass()->GetName(), C->GetClass()->GetName(), P->Location.X, P->Location.Y, P->Location.Z, Speed, Speed > 1.f ? Yaw(V) : -1,
            P->Rotation.Yaw & 0xffff, P->DesiredRotation.Yaw & 0xffff, NameOf(C->Focus), Yaw(Focus - P->Location),
            Focus.X, Focus.Y, NameOf(C->MoveTarget), C->Destination.X, C->Destination.Y, NameOf(C->Enemy),
            State && *State ? (*State)->GetClass()->GetName() : TEXT("none"), *Main, *Squad, *Scripted);
        // what gates turning in the pawn's animation tick
        FString Channels;
        if (P->MeshInstance)
        {
            ULodMeshInstance* Lod = Cast<ULodMeshInstance>(P->MeshInstance);
            for (INT i = 0; Lod && i < Lod->Channels.Num() && i < 4; i++)
                Channels += FString::Printf(TEXT("%d:%s/%.2f "), i, *Lod->Channels[i].Sequence, Lod->Channels[i].Rate);
        }
        GLog->Logf(TEXT("AI2: %s turn %d aim %d exact %d phys %d rate %d anims %s"), NameOf(P), P->bEnableTurn, P->bEnableAim,
            P->bRotateToDesired, P->Physics, P->RotationRate.Yaw, *Channels);
        // the anchors a follow goal paths between: this pawn's and the player's, and whether one reaches the other
        if (APlayerController* PC = Viewport->Actor)
            if (APawn* Lead = PC->Pawn)
            {
                ANavigationPoint* Mine = P->GetAnchor();
                ANavigationPoint* His = Lead->CurrentLink ? Lead->CurrentLink->End : Lead->GetAnchor();
                GLog->Logf(TEXT("AI3: %s anchor %s (%.0f away) lead anchor %s (%.0f away) reachable %d"), NameOf(P), NameOf(Mine),
                    Mine ? (Mine->Location - P->Location).Size() : -1.f, NameOf(His), His ? (His->Location - Lead->Location).Size() : -1.f,
                    Mine && His ? Info->Reachable(Mine, His, P, 0) : -1);
            }
        // a squad member's tether: what it is tied to, the squad's stance and leader, and its movement role
        if (ASquad* Squad = P->Squad)
        {
            AActor** Target = TraceField<AActor*>(C, TEXT("TetherTarget"));
            APawn** TPawn = TraceField<APawn*>(C, TEXT("TetherPawn"));
            INT Role = -1;
            for (INT i = 0; i < Squad->SquadMembers.Num(); i++)
                if (Squad->SquadMembers[i].Pawn == P)
                    Role = Squad->SquadMembers[i].MovementRole;
            GLog->Logf(TEXT("AI4: %s squad %s leader %s stance %d (%s) role %d tether %s pawn %s hp %.0f lp %.0f"), NameOf(P), NameOf(Squad),
                NameOf(Squad->SquadLeader), Squad->StanceType, NameOf(Squad->Stance), Role, Target ? NameOf(*Target) : TEXT("?"),
                TPawn ? NameOf(*TPawn) : TEXT("?"), std::sqrt(Squad->TetherHPActivateRadiusSqr), std::sqrt(Squad->TetherLPActivateRadiusSqr));
        }
    }
}

// what an ai controller's pawn is about, on one line, for the autopilot's fallback lines (PortAutopilot.cpp): its
// states, its script and that script's action, its goals, whom it fights and where it goes, and whether the level's
// paths lead from it to another pawn
FString PortAiDescribe(APawn* P, APawn* To)
{
    AController* C = P->Controller;
    if (!C)
        return TEXT("no controller");
    ANavigationPoint* Mine = P->GetAnchor();
    ANavigationPoint* His = To ? (To->CurrentLink ? To->CurrentLink->End : To->GetAnchor()) : nullptr;
    UObject** State = TraceField<UObject*>(C, TEXT("CurrentState"));
    UObject** Script = TraceField<UObject*>(C, TEXT("SequenceScript"));
    UObject** Action = TraceField<UObject*>(C, TEXT("CurrentAction"));
    FName* Event = Action && *Action ? TraceField<FName>(*Action, TEXT("ExternalEvent")) : nullptr;
    FStateFrame* Frame = C->GetStateFrame();
    return FString::Printf(TEXT("%s state=%s think=%s script=%s action=%s%s%s goals=[%s|%s|%s] target=%s goto=%s speed=%.0f physics=%d hidden=%d frozen=%d weapon=%s anchor=%s/%.0f paths to player=%d"),
        C->GetClass()->GetName(), Frame && Frame->StateNode ? Frame->StateNode->GetName() : TEXT("none"), State && *State ? (*State)->GetClass()->GetName() : TEXT("none"),
        Script ? NameOf(*Script) : TEXT("none"), Action && *Action ? (*Action)->GetClass()->GetName() : TEXT("none"), Event ? TEXT(" ") : TEXT(""), Event ? **Event : TEXT(""),
        *Goals(C, TEXT("MainGoals")), *Goals(C, TEXT("SquadGoals")), *Goals(C, TEXT("ScriptedGoals")), NameOf(C->Enemy), NameOf(C->MoveTarget), P->Velocity.Size(), (INT)P->Physics,
        (INT)P->bHidden, (INT)P->bStasis, P->Weapon ? P->Weapon->GetClass()->GetName() : TEXT("none"), NameOf(Mine), Mine ? (Mine->Location - P->Location).Size() : -1.f,
        Mine && His ? P->Level->Reachable(Mine, His, P, 0) : -1);
}
