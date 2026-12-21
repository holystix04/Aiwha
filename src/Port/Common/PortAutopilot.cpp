// dev aid: AIWHA_AUTOPILOT=1, with AIWHA_AUTOTEST_MODE=smoke (tools/smoke_maps.py --drive), plays the running map to
// its end in place of a person. port: none of this is the game's; it changes nothing unless the variable is set.
//
// The player gets the game's god mode and is then driven with the keys a player presses: it walks (W, A, S, D) along
// the level's path network, found with the engine's own path search, towards what the level's scripts are waiting
// for, presses Use (F) on what has to be used, and shoots (left mouse) at the enemies the game itself calls enemies.
// The squad and the enemies fight on their own. So the triggers are touched, the scripted sequences, spawns,
// cinematics and checkpoints run in their order, and the map ends by its own trigger, as it does for a player.
//
// What the scripts wait for is read from each ScriptedController's current action: ACTION_WaitForEvent waits for an
// event, and the actors whose Event (or a factory's ExhaustedEvent) is that event make it happen: a trigger to walk
// into, a use trigger, marker or console to use, an enemy to kill, or a counter, dispatcher or script that some other
// actor triggers in its turn, which is followed back. ACTION_WaitForPlayer waits for the player to come near its pawn.
// A teleporter that leaves the map is walked into once it is enabled.
//
// When that is not enough, it falls back, and logs each fallback as an "AT: drive fallback" line:
//   teleport  walking to the goal made no headway for a while: the player is put beside it
//   kill      a fight went on too long: the enemies the scripts wait on are killed
//   event     nothing in the scripts moved for a long time: the awaited event is caused with the CauseEvent cheat
//   skip      the map ran out of time: the level-skip cheat (Darman) ends it
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

void PortAutopilotKey(UEngine* Engine, UViewport* Viewport, INT Key, UBOOL bDown);

namespace
{

// a class's property by name, looked up once per class and name: FindField walks every property of the class, and the
// goal search asks of every actor many times a second. The names are string literals, so their address is the key
UProperty* PropertyOf(UClass* Class, const TCHAR* Name)
{
    static std::map<std::pair<UClass*, const TCHAR*>, UProperty*> Known;
    const auto Key = std::make_pair(Class, Name);
    auto Found = Known.find(Key);
    if (Found != Known.end())
        return Found->second;
    UProperty* Property = FindField<UProperty>(Class, Name);
    Known[Key] = Property;
    return Property;
}

template <typename T>
T* Field(UObject* Object, const TCHAR* Name)
{
    UProperty* Property = Object ? PropertyOf(Object->GetClass(), Name) : nullptr;
    return Property ? reinterpret_cast<T*>(reinterpret_cast<BYTE*>(Object) + Property->Offset) : nullptr;
}

INT BoolOf(UObject* Object, const TCHAR* Name)
{
    UBoolProperty* Property = Object ? Cast<UBoolProperty>(PropertyOf(Object->GetClass(), Name)) : nullptr;
    if (!Property)
        return -1;
    return (*reinterpret_cast<DWORD*>(reinterpret_cast<BYTE*>(Object) + Property->Offset) & Property->BitMask()) ? 1 : 0;
}

bool Is(UObject* Object, const char* ClassName)
{
    for (UClass* Class = Object ? Object->GetClass() : nullptr; Class; Class = Class->GetSuperClass())
    {
        if (!strcmp(Class->GetName(), ClassName))
            return true;
    }
    return false;
}

const char* StateOf(UObject* Object)
{
    const FStateFrame* Frame = Object ? Object->GetStateFrame() : nullptr;
    return Frame && Frame->StateNode ? Frame->StateNode->GetName() : "none";
}

FLOAT Dist2D(const FVector& A, const FVector& B)
{
    return FVector(A.X - B.X, A.Y - B.Y, 0.f).Size();
}

// virtual keys of the PC's default bindings (User.ini)
enum : INT
{
    KEY_Fire = 0x01,
    KEY_Jump = 0x20,
    KEY_Left = 'A',
    KEY_Back = 'S',
    KEY_Right = 'D',
    KEY_Use = 'F',
    KEY_Forward = 'W',
};

struct FGoal
{
    enum EKind
    {
        None,
        Touch, // walk into it
        Use,   // stand at it, face it and hold Use
        Kill,  // shoot it until it dies
        Near,  // come near it
        Exit,  // a teleporter that leaves the map
    };
    EKind Kind = None;
    AActor* Target = nullptr;
    FName Event = NAME_None; // the event the goal is for, for the event fallback
    std::string Why;
    bool bHolds = false; // the script it is for then holds the player in place (a briefing): left for last
};

const char* KindName(FGoal::EKind Kind)
{
    static const char* const Names[] = {"none", "touch", "use", "kill", "near", "exit"};
    return Names[Kind];
}

struct FAutopilot
{
    UEngine* Engine = nullptr;
    UViewport* Viewport = nullptr;
    ULevel* Level = nullptr;
    APlayerController* PC = nullptr;
    APawn* Player = nullptr;
    bool Held[256] = {};

    double Now = 0.0, LevelStart = 0.0, LastProgress = 0.0, NextThink = 0.0, NextReport = 0.0, NextGodCheck = 0.0, NextAmmoCheck = 0.0;
    bool bGod = false, bWasDown = false;
    std::string MapName;
    std::map<std::string, INT> Fallbacks;
    INT ProgressSteps = 0;

    FGoal Goal;
    std::string GoalKey;
    double GoalSince = 0.0, GoalBestTime = 0.0, UseSince = 0.0, InsideSince = 0.0, MarkerPressAt = 0.0, MarkerUnderwayAt = 0.0, MarkerFightAt = 0.0, PropShotAt = 0.0;
    INT PropHealth = 0;
    FLOAT GoalBest = 1e10f;
    INT GoalTeleports = 0;
    std::map<std::string, double> Given; // goals given up on, and when
    std::set<AActor*> Done;               // goals met: a trigger touched, a thing used. scripts that wait in a loop want them again
    std::map<std::string, double> EventsCaused;

    std::vector<FVector> Route;
    size_t RouteAt = 0;
    double NextRoute = 0.0, NodeSince = 0.0, JumpUntil = 0.0;
    FLOAT NodeBest = 1e10f;

    AActor* Enemy = nullptr;
    double FightSince = 0.0, NextKillFallback = 0.0;

    // seconds of no headway before each fallback
    double TeleportAfter = 25.0, KillAfter = 90.0, EventAfter = 150.0;

    void Key(INT Code, bool bDown)
    {
        if (Held[Code] == bDown)
            return;
        Held[Code] = bDown;
        PortAutopilotKey(Engine, Viewport, Code, bDown);
    }

    void ReleaseAll()
    {
        for (INT i = 0; i < 256; i++)
        {
            if (Held[i])
                Key(i, false);
        }
    }

    void Fallback(const char* What, const std::string& Detail)
    {
        Fallbacks[What]++;
        GLog->Logf(TEXT("AT: drive fallback %s map=%s t=%.0f %s"), What, MapName.c_str(), Now - LevelStart, Detail.c_str());
    }

    void Begin(ULevel* NewLevel)
    {
        ReleaseAll();
        Level = NewLevel;
        MapName = Level->GetOuter()->GetName();
        LevelStart = LastProgress = Now;
        NextThink = NextReport = 0.0;
        bGod = false;
        Waiting.clear();
        LastWants.clear();
        Fallbacks.clear();
        ProgressSteps = 0;
        Goal = FGoal();
        GoalKey.clear();
        Given.clear();
        Done.clear();
        EventsCaused.clear();
        Route.clear();
        Enemy = nullptr;
        GLog->Logf(TEXT("AT: drive level %s"), MapName.c_str());
    }

    bool Alive(AActor* Actor)
    {
        if (!Actor || Actor->bDeleteMe)
            return false;
        if (Is(Actor, "Pawn"))
            return static_cast<APawn*>(Actor)->Health > 0.f;
        // a prop is broken when its health is gone
        if (Is(Actor, "Prop"))
            if (INT* Health = Field<INT>(Actor, TEXT("Health")))
                return *Health > 0;
        return true;
    }

    bool Present(AActor* Actor)
    {
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            if (Level->Actors[i] == Actor)
                return !Actor->bDeleteMe;
        }
        return false;
    }

    // the game's own Pawn.IsEnemy
    bool IsEnemy(APawn* Other)
    {
        if (!Other || Other == Player || !Alive(Other) || !Other->Controller)
            return false;
        UFunction* Function = Player->FindFunction(FName(TEXT("IsEnemy"), FNAME_Intrinsic));
        if (!Function)
            return false;
        struct
        {
            APawn* Other;
            UBOOL ReturnValue;
        } Parms = {Other, 0};
        Player->ProcessEvent(Function, &Parms);
        return Parms.ReturnValue != 0;
    }

    FVector Eye() { return Player->Location + FVector(0, 0, Player->BaseEyeHeight); }

    // where a player aims to target something: a squad marker is targeted through the helmet icon of the actor that
    // carries it, drawn HUDMarkerIconZOffset above that actor (the helmet's marker icons, UnRender.cpp)
    FVector IconOf(AActor* Target)
    {
        ASquadMarker* Marker = Cast<ASquadMarker>(Target);
        if (!Marker && Target->SquadMarker && Target->bDrawHUDMarkerIcon)
            return Target->Location + FVector(0, 0, Target->HUDMarkerIconZOffset);
        for (INT i = 0; Marker && i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (Actor && !Actor->bDeleteMe && Actor->SquadMarker == Marker && Actor->bDrawHUDMarkerIcon)
                return Actor->Location + FVector(0, 0, Actor->HUDMarkerIconZOffset);
        }
        return Target->Location;
    }

    // where to shoot at an actor. a prop's mesh can stand well away from its pivot (the consoles of GEO_01C are 180
    // units off theirs), so a prop is shot in the middle of what it collides with
    FVector SpotOn(AActor* Target)
    {
        if (Is(Target, "Prop") && Target->OctreeBox.IsValid)
            return (Target->OctreeBox.Min + Target->OctreeBox.Max) * 0.5f;
        return Target->Location + FVector(0, 0, Target->CollisionHeight * 0.4f);
    }

    bool CanSee(AActor* Actor, const FVector& At)
    {
        FCheckResult Hit(1.f);
        // the world and its blocking actors, as the engine's own sight checks trace
        Level->SingleLineCheck(Hit, Player, At, Eye(), 0x86, FVector(0.f, 0.f, 0.f));
        return !Hit.Actor || Hit.Actor == Actor;
    }

    // ---- what the scripts wait for

    // the actors that make an event happen, followed back through what triggers them
    void Providers(FName Event, INT Depth, const std::string& Why, std::vector<FGoal>& Out, std::set<INT>& Seen)
    {
        if (Event == NAME_None || Depth > 5 || !Seen.insert(Event.GetIndex()).second)
            return;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || Actor == Player)
                continue;
            FName* Exhausted = Is(Actor, "Factory") ? Field<FName>(Actor, TEXT("ExhaustedEvent")) : nullptr;
            if (Exhausted && *Exhausted == Event)
            {
                // a factory is done when what it made is dead; it may only make more with the player in range
                TArray<AActor*>* Made = Field<TArray<AActor*>>(Actor, TEXT("SpawnedActors"));
                bool bAny = false;
                for (INT j = 0; Made && j < Made->Num(); j++)
                {
                    AActor* Pawn = (*Made)[j];
                    if (Pawn && Is(Pawn, "Pawn") && Alive(Pawn) && IsEnemy(static_cast<APawn*>(Pawn)))
                    {
                        Out.push_back({FGoal::Kill, Pawn, Event, Why + " <- factory " + Actor->GetName()});
                        bAny = true;
                    }
                }
                if (!bAny)
                    Out.push_back({FGoal::Near, Actor, Event, Why + " <- factory " + Actor->GetName()});
                Providers(Actor->Tag, Depth + 1, Why + " <- factory " + Actor->GetName(), Out, Seen);
                continue;
            }
            // a prop that fires the event when it is destroyed (DestroyedState.Event), such as a window to shoot out
            if (UStructProperty* State = Cast<UStructProperty>(PropertyOf(Actor->GetClass(), TEXT("DestroyedState"))))
            {
                UNameProperty* Fires = FindField<UNameProperty>(State->Struct, TEXT("Event"));
                if (Fires && *reinterpret_cast<FName*>(reinterpret_cast<BYTE*>(Actor) + State->Offset + Fires->Offset) == Event)
                {
                    if (Alive(Actor) && Actor->bCollideActors)
                        Out.push_back({FGoal::Kill, Actor, Event, Why + " <- destroyed " + Actor->GetClass()->GetName() + " " + Actor->GetName()});
                    continue;
                }
            }
            if (Actor->Event != Event)
                continue;
            const std::string Here = Why + " <- " + Actor->GetClass()->GetName() + " " + Actor->GetName();
            if (Is(Actor, "Pawn"))
            {
                if (Alive(Actor) && IsEnemy(static_cast<APawn*>(Actor)))
                    Out.push_back({FGoal::Kill, Actor, Event, Here});
            }
            else if (Is(Actor, "UseTrigger") || Is(Actor, "ActivateItem") || Is(Actor, "SquadMarker"))
            {
                if (Actor->bCollideActors || Is(Actor, "SquadMarker"))
                    Out.push_back({FGoal::Use, Actor, Event, Here});
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else if (Is(Actor, "Trigger"))
            {
                // Trigger.IsRelevant: an inactive trigger ignores touches, and its type says who may touch it
                const INT Active = BoolOf(Actor, TEXT("bInitiallyActive"));
                BYTE* Type = Field<BYTE>(Actor, TEXT("TriggerType"));
                UClass** Proximity = Field<UClass*>(Actor, TEXT("ClassProximityType"));
                const bool bForPlayer = !Type || *Type == 0 || *Type == 1 || *Type == 3 || *Type == 5 ||
                                        (*Type == 2 && Proximity && *Proximity && Player->GetClass()->IsChildOf(*Proximity));
                if (Actor->bCollideActors && Active != 0 && Type && *Type == 4)
                    Out.push_back({FGoal::Kill, Actor, Event, Here + " (shoot)"});
                else if (Actor->bCollideActors && Active != 0 && bForPlayer)
                    Out.push_back({FGoal::Touch, Actor, Event, Here});
                // a trigger that is off is turned on by its tag
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else if (Is(Actor, "Volume") || Is(Actor, "Teleporter"))
            {
                if (Actor->bCollideActors && BoolOf(Actor, TEXT("bEnabled")) != 0)
                    Out.push_back({FGoal::Touch, Actor, Event, Here});
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
        }
        // a script that triggers the event further on, and what it waits for first
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Controller = Level->Actors[i];
            if (!Controller || Controller->bDeleteMe || !Is(Controller, "ScriptedController"))
                continue;
            AActor** Script = Field<AActor*>(Controller, TEXT("SequenceScript"));
            TArray<UObject*>* Actions = Script && *Script ? Field<TArray<UObject*>>(*Script, TEXT("Actions")) : nullptr;
            INT* At = Field<INT>(Controller, TEXT("ActionNum"));
            if (!Actions || !At)
                continue;
            for (INT j = *At; j < Actions->Num(); j++)
            {
                UObject* Action = (*Actions)[j];
                FName* Fires = Action && Is(Action, "ACTION_TriggerEvent") ? Field<FName>(Action, TEXT("Event")) : nullptr;
                if (Fires && *Fires == Event)
                {
                    Waits(Controller, Depth + 1, Why + " <- script " + (*Script)->GetName(), Out, Seen);
                    break;
                }
            }
        }
    }

    // what one scripted controller waits for
    // whether a script, from where it is, goes on to put the player in the Briefing state
    bool Holds(AActor* Controller)
    {
        AActor** Script = Field<AActor*>(Controller, TEXT("SequenceScript"));
        TArray<UObject*>* Actions = Script && *Script ? Field<TArray<UObject*>>(*Script, TEXT("Actions")) : nullptr;
        INT* At = Field<INT>(Controller, TEXT("ActionNum"));
        for (INT j = At ? *At : 0; Actions && j < Actions->Num(); j++)
        {
            UObject* Action = (*Actions)[j];
            if (Action && Is(Action, "ACTION_Briefing") && BoolOf(Action, TEXT("bEndBriefing")) != 1)
                return true;
        }
        return false;
    }

    void Waits(AActor* Controller, INT Depth, const std::string& Why, std::vector<FGoal>& Out, std::set<INT>& Seen)
    {
        UObject** Current = Field<UObject*>(Controller, TEXT("CurrentAction"));
        UObject* Action = Current ? *Current : nullptr;
        if (!Action || strcmp(StateOf(Controller), "Scripting"))
            return;
        if (Is(Action, "ACTION_WaitForEvent"))
        {
            FName* Event = Field<FName>(Action, TEXT("ExternalEvent"));
            const size_t First = Out.size();
            if (Event)
                Providers(*Event, Depth, Why + " wait " + **Event, Out, Seen);
            // a script that goes on to hold the player in place (ACTION_Briefing, not one that ends a briefing) is
            // most often the level's last scene, which other scripts have to have set up first: on geo_03a the ledge
            // at the end holds the player, and the exit beside it opens only after a dialog further back
            if (Holds(Controller))
                for (size_t k = First; k < Out.size(); k++)
                    Out[k].bHolds = true;
        }
        else if (Is(Action, "ACTION_WaitForPlayer"))
        {
            APawn* Pawn = static_cast<AController*>(Controller)->Pawn;
            if (Pawn && Alive(Pawn))
                Out.push_back({FGoal::Near, Pawn, NAME_None, Why + " nearplayer " + Pawn->GetName()});
        }
    }

    std::vector<FGoal> Wanted()
    {
        std::vector<FGoal> Out;
        std::set<INT> Seen;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe)
                continue;
            if (Is(Actor, "ScriptedController"))
            {
                AActor** Script = Field<AActor*>(Actor, TEXT("SequenceScript"));
                Waits(Actor, 0, std::string("script ") + (Script && *Script ? (*Script)->GetName() : "?"), Out, Seen);
            }
            else if (Is(Actor, "Teleporter"))
            {
                FString* Url = Field<FString>(Actor, TEXT("URL"));
                if (Url && strpbrk(**Url, "/#") && BoolOf(Actor, TEXT("bEnabled")) != 0 && Actor->bCollideActors)
                    Out.push_back({FGoal::Exit, Actor, NAME_None, std::string("exit to ") + **Url});
            }
        }
        return Out;
    }

    // the scripts waiting for an event: where each is and its actions
    void DescribeWaiters(FName Event)
    {
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Controller = Level->Actors[i];
            if (!Controller || Controller->bDeleteMe || !Is(Controller, "ScriptedController") || Controller->Tag != Event)
                continue;
            AActor** Script = Field<AActor*>(Controller, TEXT("SequenceScript"));
            TArray<UObject*>* Actions = Script && *Script ? Field<TArray<UObject*>>(*Script, TEXT("Actions")) : nullptr;
            std::string Line;
            for (INT j = 0; Actions && j < Actions->Num(); j++)
            {
                UObject* Action = (*Actions)[j];
                Line += Action ? Action->GetClass()->GetName() + 7 : "NULL";
                FName* Name = Action ? Field<FName>(Action, TEXT("ExternalEvent")) : nullptr;
                if (!Name && Action)
                    Name = Field<FName>(Action, TEXT("Event"));
                if (Name)
                    Line += std::string("(") + **Name + ")";
                Line += " ";
            }
            INT* At = Field<INT>(Controller, TEXT("ActionNum"));
            GLog->Logf(TEXT("AT: drive waiter %s state=%s at=%d: %s"), Controller->GetName(), StateOf(Controller), At ? *At : -1, Line.substr(0, 600).c_str());
        }
    }

    std::string KeyOf(const FGoal& G) { return std::string(KindName(G.Kind)) + " " + (G.Target ? G.Target->GetName() : "-"); }

    // the nearest path node to a place, for path lengths between places
    ANavigationPoint* NodeNear(const FVector& Where)
    {
        ANavigationPoint* Best = nullptr;
        FLOAT BestDist = 1e20f;
        for (ANavigationPoint* Node = Level->GetLevelInfo()->NavigationPointList; Node; Node = Node->nextNavigationPoint)
        {
            const FLOAT D = (Node->Location - Where).SizeSquared();
            if (D < BestDist && !Node->bBlocked)
            {
                BestDist = D;
                Best = Node;
            }
        }
        return Best;
    }

    // the length of the path from one place to another, or three times the straight distance when the path search
    // finds none
    FLOAT PathCost(const FVector& From, ANavigationPoint* FromNode, const FVector& To)
    {
        const FLOAT Straight = (To - From).Size();
        ANavigationPoint* End = NodeNear(To);
        if (!FromNode || !End)
            return Straight * 3.f;
        TArray<UReachSpec*> Path;
        const FLOAT Length = FromNode == End ? 0.f : Player->FindPath(FromNode, End, Path, 0);
        return Length < 0.f ? Straight * 3.f : Length + (FromNode->Location - From).Size() + (End->Location - To).Size();
    }

    FLOAT PathCost(AActor* Target) { return PathCost(Player->Location, Player->GetAnchor(), Target->Location); }

    // where the player is meant to be heading: the helmet's objective tracker when it shows, else the way out
    bool Destination(FVector& Where, std::string& What)
    {
        UHelmet* Helmet = PC->Helmet;
        if (Helmet && Helmet->bShowObjectiveTracker)
        {
            if (Helmet->ObjectiveActor && !Helmet->ObjectiveActor->bDeleteMe)
            {
                Where = Helmet->ObjectiveActor->Location;
                What = std::string("tracker ") + Helmet->ObjectiveActor->GetName();
            }
            else
            {
                Where = Helmet->ObjectivePosition;
                What = "tracker position";
            }
            return true;
        }
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            FString* Url = Actor && !Actor->bDeleteMe && Is(Actor, "Teleporter") ? Field<FString>(Actor, TEXT("URL")) : nullptr;
            if (Url && strpbrk(**Url, "/#"))
            {
                Where = Actor->Location;
                What = std::string("exit ") + Actor->GetName();
                return true;
            }
        }
        return false;
    }

    // what the objective tracker points at, or the squad marker that works it: a door the squad breaches or slices is
    // opened through its marker, not by using the door
    AActor* TrackerActor()
    {
        if (!PC->Helmet || !PC->Helmet->bShowObjectiveTracker || !PC->Helmet->ObjectiveActor)
            return nullptr;
        AActor* Marked = PC->Helmet->ObjectiveActor;
        if (Is(Marked, "SquadMarker"))
            return Marked;
        AActor* Best = nullptr;
        FLOAT BestDist = 800.f;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || !Is(Actor, "SquadMarker") || Done.count(Actor) || BoolOf(Actor, TEXT("bComplete")) == 1 || BoolOf(Actor, TEXT("bFailed")) == 1)
                continue;
            UArrayProperty* Prop = FindField<UArrayProperty>(Actor->GetClass(), TEXT("Actors"));
            const FArray* List = Prop ? reinterpret_cast<const FArray*>(reinterpret_cast<BYTE*>(Actor) + Prop->Offset) : nullptr;
            bool bLists = false;
            for (INT j = 0; List && j < List->Num(); j++)
                bLists |= static_cast<AActor* const*>(List->GetData())[j] == Marked;
            // a marker beside a door works that door; beside anything else it may be for something else
            const FLOAT Dist = bLists ? 0.f : Is(Marked, "ActivateDoor") ? (Actor->Location - Marked->Location).Size() : 1e10f;
            if (Dist < BestDist)
            {
                BestDist = Dist;
                Best = Actor;
            }
        }
        return Best ? Best : Marked;
    }

    std::string LastWants;

    void ChooseGoal()
    {
        std::vector<FGoal> Goals = Wanted();
        std::string Wants;
        for (const FGoal& G : Goals)
            Wants += KeyOf(G) + ", ";
        if (Wants != LastWants)
        {
            LastWants = Wants;
            GLog->Logf(TEXT("AT: drive wants %d: %s"), (INT)Goals.size(), Wants.substr(0, 900).c_str());
        }
        // a squad marker close by is ordered as soon as it is wanted, before anything else: the squad takes its time
        // over one, and a map may run a timer meanwhile (GEO_01C's Sun Fac escapes some 55 s after the door opens)
        static FGoal CloseTracker;
        const FGoal* Close = nullptr;
        AActor* Marked = TrackerActor();
        auto IsClose = [&](AActor* Marker)
        {
            auto Gave = Given.find(std::string("use ") + Marker->GetName());
            return Is(Marker, "SquadMarker") && !Done.count(Marker) && (Gave == Given.end() || Now - Gave->second >= 60.0) &&
                   (Marker->Location - Player->Location).Size() < (Marker == Goal.Target ? 2500.f : 1500.f) &&
                   fabsf(Marker->Location.Z - Player->Location.Z) < 400.f;
        };
        for (const FGoal& G : Goals)
            if (!Close && G.Kind == FGoal::Use && IsClose(G.Target))
                Close = &G;
        if (!Close && Marked && IsClose(Marked))
        {
            CloseTracker = {FGoal::Use, Marked, NAME_None, "objective tracker"};
            Close = &CloseTracker;
        }
        if (Close && Goal.Kind == FGoal::Use && Goal.Target == Close->Target)
            return;
        // the objective tracker's thing, once close, is finished before anything else
        if (!Close && Goal.Kind != FGoal::None && Goal.Why == "objective tracker" && Goal.Target == TrackerActor() && !Done.count(Goal.Target) &&
            (Goal.Target->Location - Player->Location).Size() < 600.f)
            return;
        // the current goal is kept while it is still wanted, so the player does not swing between two
        for (const FGoal& G : Goals)
        {
            if (!Close && Goal.Kind != FGoal::None && KeyOf(G) == GoalKey && !Done.count(G.Target))
                return;
        }
        // what lies on the way to where the player is heading comes first, and of that what is nearest: a trigger
        // for a "wrong way" line or a side room costs its whole detour
        FVector Dest;
        std::string DestName;
        const bool bDest = Destination(Dest, DestName);
        ANavigationPoint* Anchor = Player->GetAnchor();
        const FLOAT Direct = bDest ? PathCost(Player->Location, Anchor, Dest) : 0.f;
        const FGoal* Best = nullptr;
        FLOAT BestCost = 1e20f;
        if (Close)
        {
            Best = Close;
            BestCost = 0.f;
        }
        for (const FGoal& G : Goals)
        {
            if (Close)
                break;
            auto Gave = Given.find(KeyOf(G));
            if ((Gave != Given.end() && Now - Gave->second < 60.0) || Done.count(G.Target))
                continue;
            FLOAT Cost = PathCost(Player->Location, Anchor, G.Target->Location);
            if (bDest && G.Kind != FGoal::Exit)
                Cost = 0.5f * Cost + (Cost + PathCost(G.Target->Location, NodeNear(G.Target->Location), Dest) - Direct);
            // the way out only when the scripts want nothing else: it is often open long before the level is done
            if (G.Kind == FGoal::Exit)
                Cost += 1e9f;
            else if (G.bHolds)
                Cost += 5e8f;
            if (Cost < BestCost)
            {
                BestCost = Cost;
                Best = &G;
            }
        }
        // the objective tracker itself, when nothing the scripts want is on the way to it
        static FGoal Tracker;
        const bool bUse = Marked && (Is(Marked, "UseTrigger") || Is(Marked, "SquadMarker") || (Is(Marked, "ActivateItem") && BoolOf(Marked, TEXT("bIsUsable"))));
        if (!Close && bDest && Marked && (Direct > 400.f || bUse) && (!Best || BestCost > Direct * 1.5f) && !Done.count(Marked) &&
            !Given.count(std::string("near ") + Marked->GetName()) && !Given.count(std::string("use ") + Marked->GetName()))
        {
            // already heading there: its timers go on, or no fallback would ever come
            if (Goal.Target == Marked && Goal.Why == "objective tracker")
                return;
            // what the player works with its hands (a charge to plant, a panel to slice) is used, the rest is gone to
            Tracker = {bUse ? FGoal::Use : FGoal::Near, Marked, NAME_None, "objective tracker"};
            Best = &Tracker;
            BestCost = Direct;
        }
        if (!Best)
        {
            if (Goal.Kind != FGoal::None)
                GLog->Logf(TEXT("AT: drive goal none (%d wanted)"), (INT)Goals.size());
            Goal = FGoal();
            GoalKey.clear();
            Route.clear();
            return;
        }
        Goal = *Best;
        GoalKey = KeyOf(Goal);
        GoalSince = GoalBestTime = Now;
        GoalBest = 1e10f;
        GoalTeleports = 0;
        UseSince = 0.0;
        MarkerPressAt = MarkerUnderwayAt = MarkerFightAt = PropShotAt = 0.0;
        Route.clear();
        NextRoute = 0.0;
        std::string Detail;
        if (Is(Goal.Target, "Trigger"))
        {
            char Text[160];
            snprintf(Text, sizeof(Text), " (type %d active %d touches %d/%d size %.0fx%.0f)", Field<BYTE>(Goal.Target, TEXT("TriggerType")) ? *Field<BYTE>(Goal.Target, TEXT("TriggerType")) : -1,
                     BoolOf(Goal.Target, TEXT("bInitiallyActive")), Field<INT>(Goal.Target, TEXT("CurrentTouchCount")) ? *Field<INT>(Goal.Target, TEXT("CurrentTouchCount")) : -1,
                     Field<INT>(Goal.Target, TEXT("TouchThreshold")) ? *Field<INT>(Goal.Target, TEXT("TouchThreshold")) : -1, Goal.Target->CollisionRadius, Goal.Target->CollisionHeight);
            Detail = Text;
        }
        GLog->Logf(TEXT("AT: drive goal %s %s %s%s at %.0f,%.0f,%.0f dist=%.0f cost=%.0f heading=%s because %s"), KindName(Goal.Kind), Goal.Target->GetClass()->GetName(),
                   Goal.Target->GetName(), Detail.c_str(), Goal.Target->Location.X, Goal.Target->Location.Y, Goal.Target->Location.Z, (Goal.Target->Location - Player->Location).Size(),
                   BestCost, bDest ? DestName.c_str() : "none", Goal.Why.c_str());
    }

    void GiveUp(const char* Reason)
    {
        GLog->Logf(TEXT("AT: drive giveup %s: %s"), GoalKey.c_str(), Reason);
        Given[GoalKey] = Now;
        Goal = FGoal();
        GoalKey.clear();
        Route.clear();
    }

    // ---- moving

    void PlanRoute(const FVector& Dest)
    {
        Route.clear();
        RouteAt = 0;
        NodeBest = 1e10f;
        NodeSince = Now;
        ANavigationPoint* Start = Player->GetAnchor();
        ALevelInfo* Info = Level->GetLevelInfo();
        ANavigationPoint* End = Start ? Info->FindBestEndAnchor(Player, Dest, Start) : nullptr;
        if (Start && End && Start != End)
        {
            TArray<UReachSpec*> Path;
            if (Player->FindPath(Start, End, Path, 0) >= 0.f)
            {
                // the links run from the end back to the start
                for (INT i = Path.Num() - 1; i >= 0; i--)
                    Route.push_back(Path[i]->End->Location);
            }
        }
        Route.push_back(Dest);
    }

    void Steer(const FVector& Dest, const FRotator& View)
    {
        FVector Dir = Dest - Player->Location;
        Dir.Z = 0.f;
        if (Dir.SizeSquared() < 1.f)
        {
            Key(KEY_Forward, false), Key(KEY_Back, false), Key(KEY_Left, false), Key(KEY_Right, false);
            return;
        }
        // the keys move relative to where the player looks, which may be at an enemy
        const FLOAT Yaw = atan2f(Dir.Y, Dir.X) - View.Yaw * (3.14159265f / 32768.f);
        const FLOAT Forward = cosf(Yaw), Right = sinf(Yaw);
        Key(KEY_Forward, Forward > 0.38f);
        Key(KEY_Back, Forward < -0.38f);
        Key(KEY_Right, Right > 0.38f);
        Key(KEY_Left, Right < -0.38f);
    }

    void Stop() { Key(KEY_Forward, false), Key(KEY_Back, false), Key(KEY_Left, false), Key(KEY_Right, false); }

    bool Teleport(const FVector& Where)
    {
        struct
        {
            FVector Location;
            UBOOL bNoCheck;
            UBOOL ReturnValue;
        } Parms = {Where + FVector(0, 0, 40.f), 0, 0};
        Player->ProcessEvent(Player->FindFunctionChecked(FName(TEXT("SetLocation"), FNAME_Intrinsic)), &Parms);
        Player->Velocity = FVector(0, 0, 0);
        return Parms.ReturnValue != 0;
    }

    // whether there is floor under a spot, close enough to stand on: a teleport must not leave the player over a drop
    bool Grounded(const FVector& Spot, FLOAT Depth = 400.f)
    {
        FCheckResult Hit(1.f);
        Level->SingleLineCheck(Hit, Player, Spot - FVector(0, 0, Depth), Spot + FVector(0, 0, 40.f), 0x86, FVector(0.f, 0.f, 0.f));
        return Hit.Actor != nullptr;
    }

    // into a trigger from above, since starting inside one never touches it: over floor that lies within the trigger's
    // height, its middle first, then rings out to most of its radius. A wide trigger's middle can hang over a drop
    bool TeleportInto(AActor* Target)
    {
        const FLOAT Top = Target->CollisionHeight + Player->CollisionHeight + 20.f;
        const FLOAT Depth = Top + Target->CollisionHeight;
        for (INT Ring = 0; Ring <= 3; Ring++)
        {
            const FLOAT Out = Target->CollisionRadius * 0.25f * Ring;
            for (INT Angle = 0; Angle < (Ring ? 8 : 1); Angle++)
            {
                const FVector Spot = Target->Location + FVector(cosf(Angle * 0.785398f) * Out, sinf(Angle * 0.785398f) * Out, Top);
                if (Grounded(Spot, Depth) && Teleport(Spot))
                    return true;
            }
        }
        return TeleportNear(Target);
    }

    // a free spot beside the target, on a path node if one is close, never one over a drop. A goal that hangs in the
    // air (a tracker point or a trigger over a ledge) gets the ground spot nearest it
    bool TeleportNear(AActor* Target)
    {
        ANavigationPoint* Best = nullptr;
        FLOAT BestDist = 1200.f;
        for (ANavigationPoint* Node = Level->GetLevelInfo()->NavigationPointList; Node; Node = Node->nextNavigationPoint)
        {
            const FLOAT D = (Node->Location - Target->Location).Size();
            if (D < BestDist && D > Target->CollisionRadius && !Is(Node, "FlyingPathNode") && Grounded(Node->Location))
            {
                BestDist = D;
                Best = Node;
            }
        }
        if (Best && Teleport(Best->Location))
            return true;
        for (INT Angle = 0; Angle < 8; Angle++)
        {
            const FVector Off(cosf(Angle * 0.785398f), sinf(Angle * 0.785398f), 0.f);
            const FVector Spot = Target->Location + Off * (Target->CollisionRadius + Player->CollisionRadius + 40.f);
            if (Grounded(Spot) && Teleport(Spot))
                return true;
        }
        const FVector Above = Target->Location + FVector(0, 0, Target->CollisionHeight + Player->CollisionHeight);
        return Grounded(Above) && Teleport(Above);
    }

    // ---- fighting

    AActor* PickEnemy()
    {
        AActor* Best = nullptr;
        FLOAT BestDist = 5000.f;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || !Is(Actor, "Pawn") || Actor->bHidden)
                continue;
            const FLOAT D = (Actor->Location - Player->Location).Size();
            if (D >= BestDist || !IsEnemy(static_cast<APawn*>(Actor)) || !CanSee(Actor, Actor->Location))
                continue;
            BestDist = D;
            Best = Actor;
        }
        return Best;
    }

    void KillWaitedEnemies()
    {
        static UClass* Damage = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("DamageType"), 0));
        INT Count = 0;
        for (const FGoal& G : Wanted())
        {
            if (G.Kind == FGoal::Kill && Alive(G.Target))
            {
                G.Target->eventTakeDamage(1000000.f, Player, G.Target->Location, FVector(0, 0, 0), Damage, NAME_None);
                Count++;
            }
        }
        if (Count)
            Fallback("kill", std::to_string(Count) + " enemies");
    }

    // ---- each frame

    // progress is a wait that ended: an event came or the player came near. scripts that loop on timers step all
    // the time and are not progress.
    std::map<AActor*, UObject*> Waiting;

    void Progress()
    {
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || !Is(Actor, "ScriptedController"))
                continue;
            UObject** Current = Field<UObject*>(Actor, TEXT("CurrentAction"));
            UObject* Action = Current ? *Current : nullptr;
            UObject*& Was = Waiting[Actor];
            if (Was && Was != Action)
            {
                LastProgress = Now;
                ProgressSteps++;
            }
            Was = Action && (Is(Action, "ACTION_WaitForEvent") || Is(Action, "ACTION_WaitForPlayer")) ? Action : nullptr;
        }
    }

    void Tick(UEngine* InEngine, UViewport* InViewport, ULevel* InLevel)
    {
        Engine = InEngine;
        Viewport = InViewport;
        Now = appSeconds();
        if (InLevel != Level || MapName != InLevel->GetOuter()->GetName())
            Begin(InLevel);
        PC = Viewport->Actor;
        Player = PC ? PC->Pawn : nullptr;
        // the player going down is a finding: what hit it last, and where it stood
        if (Player && (Player->Health <= 0.f || Player->bIncapacitated) != bWasDown)
        {
            bWasDown = !bWasDown;
            UObject** Type = Field<UObject*>(Player, TEXT("LastHitDamageType"));
            AActor** By = Field<AActor*>(Player, TEXT("LastHitBy"));
            GLog->Logf(TEXT("AT: drive player %s health=%.1f god=%d hit=%s by=%s physics=%d volume=%s base=%s at %.0f,%.0f,%.0f"), bWasDown ? TEXT("down") : TEXT("up"),
                       Player->Health, (INT)PC->bGodMode, Type && *Type ? (*Type)->GetName() : TEXT("none"), By && *By ? (*By)->GetName() : TEXT("none"),
                       (INT)Player->Physics, Player->CurrentPhysicsVolume ? Player->CurrentPhysicsVolume->GetName() : TEXT("none"), Player->Base ? Player->Base->GetName() : TEXT("none"),
                       Player->Location.X, Player->Location.Y, Player->Location.Z);
        }
        // a cinematic or a scripted view owns the player for a while: let go of the keys
        if (!Player || Player->Health <= 0.f || (PC->ViewTarget && PC->ViewTarget != Player && PC->ViewTarget != PC))
        {
            ReleaseAll();
            return;
        }
        if (!bGod)
        {
            bGod = true;
            PC->ProcessEvent(PC->FindFunctionChecked(FName(TEXT("AddCheats"), FNAME_Intrinsic)), nullptr);
            // AIWHA_AUTOPILOT_MORTAL=1 leaves god mode off, for a stretch in which the player can be downed and revived
            const char* Mortal = getenv("AIWHA_AUTOPILOT_MORTAL");
            if (!PC->bGodMode && !(Mortal && *Mortal && *Mortal != '0'))
                Viewport->Exec(TEXT("TheMatulaakLives"), *GLog);
            GLog->Logf(TEXT("AT: drive god=%d"), (INT)PC->bGodMode);
        }
        // the game's own scripts take god mode away again: ACTION_MakeInvulnerable with bMakeGod false, and the end of
        // being revived (the incapacitated state's EndState clears it). It is given back, as a player with the cheat on
        // would type it again
        else if (Now >= NextGodCheck)
        {
            NextGodCheck = Now + 0.5;
            const char* Mortal = getenv("AIWHA_AUTOPILOT_MORTAL");
            if (!PC->bGodMode && !(Mortal && *Mortal && *Mortal != '0'))
            {
                Viewport->Exec(TEXT("TheMatulaakLives"), *GLog);
                GLog->Logf(TEXT("AT: drive god again=%d"), (INT)PC->bGodMode);
            }
            // nor does it go looking for ammo: when a gun with ammo of its own (not the recharging sidearm) runs low it
            // has it filled with the game's ammo cheat (CheatManager.Fierfek, AllAmmo), and takes up its first gun
            // again if it had fallen back to the sidearm
            if (Now >= NextAmmoCheck)
            {
                NextAmmoCheck = Now + 2.0;
                for (AInventory* Item = Player->Inventory; Item; Item = Item->Inventory)
                {
                    AWeapon* Gun = Is(Item, "Weapon") ? (AWeapon*)Item : nullptr;
                    AAmmunition* Ammo = Gun ? Gun->AmmoType : nullptr;
                    if (!Ammo || Ammo->bIsRecharge || Gun->InventoryGroup < 1 || Gun->InventoryGroup > 4 || Ammo->AmmoAmount * 4 >= Ammo->MaxAmmo)
                        continue;
                    GLog->Logf(TEXT("AT: drive ammo %s %d/%d holding %s"), Gun->GetClass()->GetName(), Ammo->AmmoAmount, Ammo->MaxAmmo,
                               Player->Weapon ? Player->Weapon->GetClass()->GetName() : TEXT("none"));
                    Viewport->Exec(TEXT("Fierfek"), *GLog);
                    if (Player->Weapon && Player->Weapon->AmmoType && Player->Weapon->AmmoType->bIsRecharge)
                        Viewport->Exec(*FString::Printf(TEXT("SwitchWeapon %d"), (INT)Gun->InventoryGroup), *GLog);
                    break;
                }
            }
        }
        // what it holds on to may have been destroyed and freed since the last frame: only an actor still in the
        // level's list may be looked at
        if (Enemy && !Present(Enemy))
            Enemy = nullptr;
        if (Goal.Kind != FGoal::None && !Present(Goal.Target))
        {
            GLog->Logf(TEXT("AT: drive reached %s (gone)"), GoalKey.c_str());
            Goal = FGoal();
            GoalKey.clear();
            Route.clear();
        }
        Progress();
        // in PlayerController's Briefing state the player only turns (PlayerMove updates the rotation alone): an intro
        // or a briefing is waited out, not counted as a stall
        if (!strcmp(StateOf(PC), "Briefing"))
            LastProgress = GoalBestTime = Now;
        const double Stalled = Now - LastProgress;

        if (Now >= NextThink)
        {
            NextThink = Now + 0.5;
            if (Goal.Kind != FGoal::None && (!Present(Goal.Target) || !Alive(Goal.Target)))
            {
                GLog->Logf(TEXT("AT: drive reached %s"), GoalKey.c_str());
                Goal = FGoal();
                GoalKey.clear();
            }
            // a use under way is seen through: letting go of the key part way undoes it
            if (!(Goal.Kind == FGoal::Use && UseSince))
                ChooseGoal();
            Enemy = PickEnemy();
        }
        if (Now >= NextReport)
        {
            NextReport = Now + 10.0;
            GLog->Logf(TEXT("AT: drive status t=%.0f pos=%.0f,%.0f,%.0f health=%.0f goal=%s enemy=%s steps=%d stalled=%.0f pcstate=%s"), Now - LevelStart, Player->Location.X,
                       Player->Location.Y, Player->Location.Z, Player->Health, GoalKey.empty() ? "none" : GoalKey.c_str(), Enemy ? Enemy->GetName() : "none", ProgressSteps,
                       Stalled, StateOf(PC));
        }

        // fallbacks for when the scripts stop moving
        if (Stalled > KillAfter && Now >= NextKillFallback)
        {
            NextKillFallback = Now + 30.0;
            KillWaitedEnemies();
        }
        if (Stalled > EventAfter && Goal.Kind != FGoal::None && Goal.Event != NAME_None)
        {
            double& Last = EventsCaused[*Goal.Event];
            if (Now - Last > 60.0)
            {
                Last = Now;
                Fallback("event", std::string(*Goal.Event) + " for " + GoalKey);
                Viewport->Exec(*(FString(TEXT("CauseEvent ")) + *Goal.Event), *GLog);
            }
        }

        // aim: at the enemy in sight, else where it walks
        FRotator View = PC->Rotation;
        AActor* Aim = Enemy && Alive(Enemy) ? Enemy : (Goal.Kind == FGoal::Kill && Alive(Goal.Target) && CanSee(Goal.Target, Is(Goal.Target, "Prop") ? SpotOn(Goal.Target) : Goal.Target->Location) ? Goal.Target : nullptr);
        // while it works something with its hands it looks at that, and god mode keeps it alive. Once it has ordered
        // the squad onto a marker and stepped back it fights again: the squad breaks off a marker to fight what
        // threatens it, and waits for that to be dealt with
        if (Goal.Kind == FGoal::Use && UseSince && !(MarkerPressAt > 0.0 && Now - MarkerPressAt > 1.6))
            Aim = nullptr;
        if (Aim)
        {
            View = (SpotOn(Aim) - Eye()).Rotation();
            Key(KEY_Fire, true);
            if (!FightSince)
                FightSince = Now;
        }
        else
        {
            Key(KEY_Fire, false);
            FightSince = 0.0;
        }

        if (Goal.Kind == FGoal::None)
        {
            Stop();
            Key(KEY_Use, false);
            PC->SetRotation(FRotator(View.Pitch, View.Yaw, 0));
            return;
        }
        AActor* Target = Goal.Target;
        const FLOAT Dist = (Target->Location - Player->Location).Size();
        const FLOAT Flat = Dist2D(Target->Location, Player->Location);
        if (Dist < GoalBest - 64.f)
        {
            GoalBest = Dist;
            GoalBestTime = Now;
        }
        // close enough for what the goal needs
        // once a marker is ordered the player stands back from it and stays there. CTPlayer.SelectTargetType sets no
        // distance on ordering a marker, so it orders one from a few steps back, out of the squad's stack
        const FLOAT Reach = Goal.Kind == FGoal::Use && MarkerPressAt > 0.0 ? 700.f
                          : Goal.Kind == FGoal::Use && Is(Target, "SquadMarker") ? 300.f
                          : Goal.Kind == FGoal::Use ? 110.f + Target->CollisionRadius
                          : Goal.Kind == FGoal::Near ? 200.f
                          : Goal.Kind == FGoal::Kill ? 900.f
                          : 0.f;
        // near is near on the flat: a tracker point often hangs in the air or sits on a ledge above the walk
        const bool bThere = Goal.Kind != FGoal::Touch && Goal.Kind != FGoal::Exit &&
                            (Dist < Reach || (Goal.Kind == FGoal::Near && Flat < 260.f && fabsf(Target->Location.Z - Player->Location.Z) < 300.f)) &&
                            (Goal.Kind != FGoal::Kill || CanSee(Target, Is(Target, "Prop") ? SpotOn(Target) : Target->Location));

        if (bThere && Goal.Kind == FGoal::Use)
        {
            Stop();
            if (!Aim)
                View = (IconOf(Target) - Eye()).Rotation();
            if (!UseSince)
            {
                UseSince = Now;
                MarkerPressAt = 0.0;
                MarkerUnderwayAt = 0.0;
                MarkerFightAt = 0.0;
                GLog->Logf(TEXT("AT: drive use %s dist=%.0f targettype=%d"), Target->GetName(), Dist, (INT)PC->TargetType);
            }
            // tap for a squad marker, hold for what the player does with its own hands. CTPlayer.Use orders the squad
            // onto a marker only when the press comes while the marker is the player's target (target types 4 and
            // 5), so the tap waits for that, with the key let go first
            // 5 would cancel a marker the squad is already carrying out: then it waits for the squad instead
            const bool bTargeted = PC->TargetType == 4;
            const bool bUnderway = PC->TargetType == 5;
            if (bUnderway)
                MarkerUnderwayAt = Now;
            const bool bMarker = Is(Target, "SquadMarker") || bTargeted || bUnderway;
            if (MarkerPressAt > 0.0 && Aim)
                MarkerFightAt = Now;
            if (bMarker)
            {
                // ordered again once a fight that drew the squad off the marker is over
                const bool bAgain = MarkerFightAt > MarkerPressAt && Now - MarkerFightAt > 1.0;
                if ((!MarkerPressAt || bAgain) && bTargeted && !Held[KEY_Use])
                {
                    MarkerPressAt = Now;
                    GLog->Logf(TEXT("AT: drive order %s targettype=%d"), Target->GetName(), (INT)PC->TargetType);
                }
                Key(KEY_Use, MarkerPressAt > 0.0 && Now - MarkerPressAt < 0.3);
                // then steps back out of the squad's way, as a player does: the stack and breach positions are by
                // the marker
                Key(KEY_Back, MarkerPressAt > 0.0 && Now - MarkerPressAt > 0.4 && Now - MarkerPressAt < 1.6);
            }
            else
                Key(KEY_Use, Now - UseSince < 12.0);
            // a marker under way is waited for, up to a minute and a half, while the squad does it, and so is a fight
            // after the order
            const bool bWaiting = Now - UseSince < 90.0 && ((MarkerUnderwayAt > 0.0 && Now - MarkerUnderwayAt < 2.0) ||
                                                            (MarkerFightAt > 0.0 && Now - MarkerFightAt < 3.0));
            const double Since = Max(UseSince, Max(MarkerPressAt, MarkerFightAt));
            if (!bWaiting && Now - Since > (bMarker ? 6.0 : 14.0))
            {
                Key(KEY_Use, false);
                GLog->Logf(TEXT("AT: drive used %s targettype=%d state=%s"), Target->GetName(), (INT)PC->TargetType, StateOf(Target));
                Done.insert(Target);
                Goal = FGoal();
                GoalKey.clear();
                return;
            }
        }
        else
        {
            Key(KEY_Use, false);
            if (bThere && Goal.Kind == FGoal::Near)
            {
                // a few seconds there for a script waiting on the player, then whatever else is wanted
                Stop();
                if (!UseSince)
                    UseSince = Now;
                if (Now - UseSince > 3.0)
                {
                    GLog->Logf(TEXT("AT: drive near %s dist=%.0f"), Target->GetName(), Dist);
                    Done.insert(Target);
                    Goal = FGoal();
                    GoalKey.clear();
                    Route.clear();
                    UseSince = 0.0;
                    return;
                }
            }
            else if (bThere)
            {
                UseSince = 0.0;
                Stop();
                // a prop that twenty seconds of fire in sight leaves whole is not one the player breaks: let it be
                INT* Health = Goal.Kind == FGoal::Kill && Is(Target, "Prop") ? Field<INT>(Target, TEXT("Health")) : nullptr;
                if (Health && (!PropShotAt || *Health != PropHealth))
                {
                    PropShotAt = Now;
                    PropHealth = *Health;
                }
                else if (Health && Now - PropShotAt > 20.0)
                {
                    GLog->Logf(TEXT("AT: drive unhurt %s health=%d"), Target->GetName(), *Health);
                    Done.insert(Target);
                    Goal = FGoal();
                    GoalKey.clear();
                    Route.clear();
                    return;
                }
            }
            else
            {
                UseSince = 0.0;
                if (Route.empty() || Now >= NextRoute)
                {
                    NextRoute = Now + 4.0;
                    PlanRoute(Target->Location);
                }
                while (RouteAt + 1 < Route.size() && Dist2D(Route[RouteAt], Player->Location) < 90.f)
                {
                    RouteAt++;
                    NodeBest = 1e10f;
                    NodeSince = Now;
                }
                const FVector Next = Route[RouteAt];
                const FLOAT NodeDist = Dist2D(Next, Player->Location);
                if (NodeDist < NodeBest - 16.f)
                {
                    NodeBest = NodeDist;
                    NodeSince = Now;
                }
                // a ledge or a step: jump; longer: plan again from where it stands
                if (Now - NodeSince > 2.0 && Now >= JumpUntil + 1.0)
                    JumpUntil = Now + 0.3;
                if (Now - NodeSince > 6.0)
                {
                    NextRoute = 0.0;
                    NodeSince = Now;
                }
                Key(KEY_Jump, Now < JumpUntil);
                if (!Aim)
                    View = FRotator(0, (Next - Player->Location).Rotation().Yaw, 0);
                Steer(Next, View);
            }
        }
        PC->SetRotation(FRotator(View.Pitch, View.Yaw, 0));

        // a trigger is met once the engine has the player touching it, whatever the script then does
        if (Goal.Kind == FGoal::Touch)
        {
            INT Index = 0;
            if (Player->Touching.FindItem(Target, Index) || !Target->bCollideActors)
            {
                GLog->Logf(TEXT("AT: drive touched %s"), Target->GetName());
                Done.insert(Target);
                Goal = FGoal();
                GoalKey.clear();
                Route.clear();
                return;
            }
        }
        // inside a trigger that has not fired: say what the engine has the player touching
        if ((Goal.Kind == FGoal::Touch || Goal.Kind == FGoal::Exit) && Flat < Target->CollisionRadius && fabsf(Target->Location.Z - Player->Location.Z) < Target->CollisionHeight + Player->CollisionHeight &&
            Now - InsideSince > 5.0)
        {
            InsideSince = Now;
            std::string Names;
            for (INT i = 0; i < Player->Touching.Num(); i++)
                Names += std::string(Player->Touching[i] ? Player->Touching[i]->GetName() : "null") + " ";
            std::string Others;
            for (INT i = 0; i < Target->Touching.Num(); i++)
                Others += std::string(Target->Touching[i] ? Target->Touching[i]->GetName() : "null") + " ";
            INT* Count = Field<INT>(Target, TEXT("CurrentTouchCount"));
            GLog->Logf(TEXT("AT: drive inside %s dz=%.0f heights=%.0f,%.0f player %s touches [%s] it touches [%s] collide=%d,%d count=%d state=%s"), Target->GetName(),
                       Player->Location.Z - Target->Location.Z, Player->CollisionHeight, Target->CollisionHeight, Player->GetName(), Names.c_str(), Others.c_str(),
                       (INT)Player->bCollideActors, (INT)Target->bCollideActors, Count ? *Count : -1, StateOf(Target));
            DescribeWaiters(Goal.Event);
        }

        // no headway to the goal: put the player beside it, twice, then try another goal
        // a marker the squad is carrying out is no lack of headway, nor a fight after the order
        if ((MarkerUnderwayAt > 0.0 && Now - MarkerUnderwayAt < 2.0) || (MarkerFightAt > 0.0 && Now - MarkerFightAt < 3.0))
            GoalBestTime = Now;
        if (Now - GoalBestTime > TeleportAfter && !(bThere && Goal.Kind == FGoal::Kill))
        {
            GoalBestTime = Now;
            // the way out is jumped to only when nothing else is wanted: otherwise that would skip what is between
            bool bOnlyExits = true;
            if (Goal.Kind == FGoal::Exit)
                for (const FGoal& G : Wanted())
                    bOnlyExits = bOnlyExits && G.Kind == FGoal::Exit;
            if (GoalTeleports++ < 2 && (Goal.Kind != FGoal::Exit || bOnlyExits))
            {
                Fallback("teleport", GoalKey + " from " + std::to_string((INT)Player->Location.X) + "," + std::to_string((INT)Player->Location.Y) + "," +
                                         std::to_string((INT)Player->Location.Z) + " dist " + std::to_string((INT)Dist));
                if (Goal.Kind == FGoal::Touch || Goal.Kind == FGoal::Exit)
                {
                    TeleportInto(Target);
                }
                else
                    TeleportNear(Target);
                Route.clear();
                GoalBest = 1e10f;
            }
            else
                GiveUp("no headway");
        }
    }
};

FAutopilot GAutopilot;

}

// skip: the level-skip cheat, for when a map has run out of time
void PortAutopilotSkip(UEngine* Engine, UViewport* Viewport)
{
    GAutopilot.Now = appSeconds();
    GAutopilot.Fallback("skip", "Darman");
    GAutopilot.ReleaseAll();
    Viewport->Exec(TEXT("Darman"), *GLog);
}

void PortAutopilotRelease()
{
    GAutopilot.ReleaseAll();
}

void PortAutopilotSummary()
{
    std::string Line;
    for (const auto& Item : GAutopilot.Fallbacks)
        Line += " " + Item.first + "=" + std::to_string(Item.second);
    GLog->Logf(TEXT("AT: drive summary map=%s steps=%d fallbacks%s"), GAutopilot.MapName.c_str(), GAutopilot.ProgressSteps, Line.empty() ? " none" : Line.c_str());
}

void PortAutopilotTick(UEngine* Engine, UViewport* Viewport, ULevel* Level)
{
    // what the aid itself costs, logged every ten seconds: it must not be what slows a map down
    static double Spent = 0.0, Worst = 0.0, NextCostLog = 0.0;
    static INT Ticks = 0;
    const double Start = appSeconds();
    GAutopilot.Tick(Engine, Viewport, Level);
    const double Took = appSeconds() - Start;
    Spent += Took;
    Worst = Took > Worst ? Took : Worst;
    Ticks++;
    if (Start >= NextCostLog)
    {
        if (NextCostLog > 0.0)
            GLog->Logf(TEXT("AT: drive cost ticks=%d mean=%.2fms worst=%.1fms"), Ticks, Ticks ? Spent * 1000.0 / Ticks : 0.0, Worst * 1000.0);
        NextCostLog = Start + 10.0;
        Spent = Worst = 0.0;
        Ticks = 0;
    }
}
