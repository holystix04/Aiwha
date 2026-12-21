// dev aid: AIWHA_AUTOPILOT=1, with AIWHA_AUTOTEST_MODE=smoke (tools/smoke_maps.py --drive), plays the running map to
// its end in place of a person. port: none of this is the game's; it changes nothing unless the variable is set.
//
// The player gets the game's god mode and is then driven with the keys a player presses: it walks (W, A, S, D) along
// the level's path network, crouches (C) where there is no room to stand, presses Use (F) on what has to be used, and
// shoots (left mouse) at the enemies the game itself calls enemies, with the blaster (2) or, at what takes much more,
// the anti-armour launcher (4). The squad and the enemies fight on their own. So the triggers are touched, the scripted
// sequences, spawns, cinematics and checkpoints run in their order, and the map ends by its own trigger, as it does for
// a player.
//
// What the scripts wait for is read from each ScriptedController's current action: ACTION_WaitForEvent waits for an
// event, and any actor with a property that names that event (Event, a prop's DestroyedState, a charge's ChargeExplode,
// a marker's EventCompleted, a factory's ExhaustedEvent) makes it happen: a trigger to walk into, a use trigger, marker
// or console to use, an enemy to kill, or a counter, dispatcher or script that some other actor triggers in its turn,
// which is followed back. ACTION_WaitForPlayer waits for the player to come near its pawn. A teleporter that leaves the
// map is walked into once it is enabled and nothing else that can be reached is wanted.
//
// Before what the scripts want come, in this order: a squad member that is down (the player holds Use on it), a charge
// that is set and waits for the player to fire it, a droid dispenser at work near by, and what opens the way when no
// path leads to the goal: a door to breach or slice, a barricade to blow up, a panel. What the squad does through a
// marker is ordered there, and ordered again when a fight has drawn the squad off it. A turret that a script wants
// manned is mounted, and shoots what the scripts want destroyed until nothing is left to shoot.
//
// When that is not enough, it falls back, and logs each fallback as an "AT: drive fallback" line:
//   ammo      the weapon is out: the ammunition cheat (Fierfek) stands in for what a person picks up on the way
//   guard     a friend whose death fails the mission was about to die: its health is filled up again
//   teleport  walking to the goal made no headway for a while: the player is put beside it, and the squad round it
//   kill      a fight went on too long: the enemies the scripts wait on, or those round an ordered marker, are killed
//   event     nothing in the scripts moved for a long time: the awaited event is caused with the CauseEvent cheat
//   skip      the map ran out of time: the level-skip cheat (Darman) ends it
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

void PortAutopilotKey(UEngine* Engine, UViewport* Viewport, INT Key, UBOOL bDown);
// PortAiTrace.cpp: an ai pawn's states, script, goals and target on one line
FString PortAiDescribe(APawn* Pawn, APawn* To);

extern INT GPortLevelLoads;

namespace
{

// a class's property by name, looked up once per class and name: FindField walks every property of the class, and the
// goal search asks of every actor many times a second. The names are string literals, so their address is the key.
// A map's own classes are freed when the next map loads, and a new class can then be made at the same address, so
// the autopilot empties this at each new level (Begin)
std::map<std::pair<UClass*, const TCHAR*>, UProperty*> KnownProperties;

UProperty* PropertyOf(UClass* Class, const TCHAR* Name)
{
    const auto Key = std::make_pair(Class, Name);
    auto Found = KnownProperties.find(Key);
    if (Found != KnownProperties.end())
        return Found->second;
    UProperty* Property = FindField<UProperty>(Class, Name);
    KnownProperties[Key] = Property;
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
    KEY_Crouch = 'C',
    KEY_Blaster = '2',
    KEY_AntiArmor = '4',
    KEY_Right = 'D',
    KEY_Use = 'F',
    KEY_Forward = 'W',
    KEY_ArrowUp = 0x26,
    KEY_ArrowDown = 0x28,
    KEY_Enter = 0x0d,
    KEY_Attack = 0x70, // F1, search and destroy
    KEY_FormUp = 0x71, // F2
    KEY_Recall = 0x73, // F4, takes back every order onto a marker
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
        Revive, // a squad member that is down: hold Use on it until it is up
        See,    // a line of sight trigger: go where the player can see what it is for, and look at it
    };
    EKind Kind = None;
    AActor* Target = nullptr;
    FName Event = NAME_None; // the event the goal is for, for the event fallback
    std::string Why;
    bool bSpare = false; // the level goes on without it: only the music waits for it, or it is a searchlight's alarm
    bool bHolds = false; // the script it is for then holds the player in place (a briefing): left for last
    bool bLoops = false; // the script it is for goes back to the same wait after it: a switch, not a step on the way
};

const char* KindName(FGoal::EKind Kind)
{
    static const char* const Names[] = {"none", "touch", "use", "kill", "near", "exit", "revive", "see"};
    return Names[Kind];
}

struct FAutopilot
{
    UEngine* Engine = nullptr;
    UViewport* Viewport = nullptr;
    ULevel* Level = nullptr;
    INT LevelLoad = -1;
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
    INT GoalTeleports = 0, TeleportsRefused = 0;
    std::map<std::string, double> Given; // goals given up on, and when
    std::set<AActor*> Guarded;            // friends kept alive
    std::set<AActor*> Done;               // goals met: a trigger touched, a thing used. scripts that wait in a loop want them again
    std::set<AActor*> ClosedExits;        // ways out seen shut: once the scripts open one, the level is done
    struct FTouched { double At = 0.0; INT Times = 0; };
    AActor* PropShot = nullptr;           // the thing in sight it shoots at, and since when
    double PropSince = 0.0;
    std::map<AActor*, std::pair<double, bool>> GatherAt; // since when it waits for the squad in a trigger, and whether it was fetched
    std::map<AActor*, FTouched> Touched;  // when each trigger was last touched, and how often
    std::map<std::string, double> EventsCaused;

    std::vector<FVector> Route;
    size_t RouteAt = 0;
    bool bClimbs = false; // on the way over what a jump is needed for: jumps at once, and does not step aside
    double NextRoute = 0.0, NodeSince = 0.0, JumpUntil = 0.0, PossessedSince = 0.0;
    FLOAT NodeBest = 1e10f;
    FVector StuckAt = FVector(0, 0, 0);
    double StuckSince = 0.0, CrouchUntil = 0.0, TightUntil = 0.0, SideUntil = 0.0, NextSide = 0.0, NextLook = 0.0, NextAgain = 0.0;
    FVector SideDir = FVector(0, 0, 0);
    FLOAT SideSign = 1.f;

    AActor* Enemy = nullptr;
    AActor* Mark = nullptr; // what the turret it mans shoots at
    double TurretSince = 0.0, TurretIdle = 0.0, MarkHarmedAt = 0.0;
    AActor* HarmedMark = nullptr;
    FLOAT MarkHealth = 0.f;
    double FightSince = 0.0, NextKillFallback = 0.0;

    // seconds of no headway before each fallback
    double TeleportAfter = 25.0, KillAfter = 120.0, EventAfter = 200.0;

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
        // the classes of the map before may be gone, and others made where they were
        KnownProperties.clear();
        EventFields.clear();
        Level = NewLevel;
        LevelLoad = GPortLevelLoads;
        MapName = Level->GetOuter()->GetName();
        LevelStart = LastProgress = MetAt = Now;
        LiftOn = RideLift = nullptr;
        OrderedOnce.clear();
        if (Tally.Since > 0.0)
            SayTally(LastClock - Tally.Since);
        // every time here is by the map's clock, which starts again with each map: one left from a long map would come due
        // only as late in the next
        NextThink = NextReport = NextGodCheck = NextAmmoCheck = 0.0;
        LastTick = Now;
        bGod = false;
        PossessedSince = 0.0;
        Waiting.clear();
        LeftWhole.clear();
        WalkUpDoors.clear();
        WalkUpSaid.clear();
        LastWants.clear();
        Fallbacks.clear();
        ProgressSteps = 0;
        Goal = FGoal();
        GoalKey.clear();
        Given.clear();
        Done.clear();
        ClosedExits.clear();
        Touched.clear();
        GatherAt.clear();
        PropShot = nullptr;
        Guarded.clear();
        Lookouts.clear();
        SightSaid.clear();
        SeenFrom = nullptr;
        EventsCaused.clear();
        Way = FGoal();
        Reached.clear();
        ReachedAt = -1.0;
        Unhurt.clear();
        Missed.clear();
        Foes.clear();
        Hanging.clear();
        Insides.clear();
        LeftProps.clear();
        Sought.clear();
        bFormedUp = false;
        CalledAt = -100.0;
        RoundFor = nullptr;
        CoverSince = NextCover = DoorAt = 0.0;
        Ward = nullptr;
        CoverHas = 0.f;
        LainAt = 0.0;
        LookedAt = 0.0;
        HarmAt = HarmNearAt = KillAt = NextUnmet = StoodTime = DownSince = 0.0;
        Tally = {};
        Tough.clear();
        Big.clear();
        Untargeted.clear();
        LastEnemy = NextRevive = 0.0;
        ShotAt = nullptr;
        HurtAt = 0.0;
        NextWeapon = 0.0;
        Route.clear();
        NextRoute = NodeSince = JumpUntil = CrouchUntil = TightUntil = SideUntil = NextSide = NextLook = NextAgain = StuckSince = InsideSince = FightSince = NextKillFallback = 0.0;
        Enemy = Mark = nullptr;
        TurretSince = 0.0;
        GLog->Logf(TEXT("AT: drive level %s"), MapName.c_str());
    }

    // in the player's list of what it touches, as ServerUse walks it
    bool Touches(AActor* Actor)
    {
        INT Index = 0;
        return Player && Player->Touching.FindItem(Actor, Index);
    }

    bool Alive(AActor* Actor)
    {
        if (!Actor || Actor->bDeleteMe)
            return false;
        if (Is(Actor, "Pawn"))
            return static_cast<APawn*>(Actor)->Health > 0.f;
        if (Is(Actor, "DroidDispenser"))
            if (FLOAT* Health = Field<FLOAT>(Actor, TEXT("Health")))
                return *Health > 0.f;
        // a prop is broken when its health is gone
        if (Is(Actor, "Prop"))
            if (INT* Health = Field<INT>(Actor, TEXT("Health")))
                return *Health > 0;
        return true;
    }

    bool Present(AActor* Actor)
    {
        // no actor would match the empty slot a destroyed one leaves in the list
        if (!Actor)
            return false;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            // the list has empty slots
            if (Actor && Level->Actors[i] == Actor)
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
        if (!Is(Target, "SquadMarker") && Target->SquadMarker && Target->bDrawHUDMarkerIcon)
            return Target->Location + FVector(0, 0, Target->HUDMarkerIconZOffset);
        AActor* Carrier = IconCarrier(Target);
        return Carrier ? Carrier->Location + FVector(0, 0, Carrier->HUDMarkerIconZOffset) : Target->Location;
    }

    // the actor a squad marker's icon is drawn over
    AActor* IconCarrier(AActor* Target)
    {
        ASquadMarker* Marker = Cast<ASquadMarker>(Target);
        for (INT i = 0; Marker && i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (Actor && !Actor->bDeleteMe && Actor->SquadMarker == Marker && Actor->bDrawHUDMarkerIcon)
                return Actor;
        }
        return nullptr;
    }

    // a squad marker is ordered by looking at its icon, so it is gone to where the icon is when that is far from the
    // marker itself: on RAS_01C the marker for the rear turrets' terminal stands 4250 units from the terminal
    AActor* OrderedAt(AActor* Target)
    {
        AActor* Carrier = Is(Target, "SquadMarker") ? IconCarrier(Target) : nullptr;
        return Carrier && (Carrier->Location - Target->Location).Size() > 600.f ? Carrier : Target;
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

    // what a shot at a place would meet: the script's own Trace with actors, which the weapons use, stops at more than
    // a sight check does
    AActor* ShotMeets(const FVector& At)
    {
        FCheckResult Hit(1.f);
        Level->SingleLineCheck(Hit, Player, At, Eye(), 0x10bf, FVector(0.f, 0.f, 0.f));
        return Hit.Actor;
    }

    // whether a prop can be hit from here, or only something that a shot removes is in between
    bool CanHit(AActor* Prop)
    {
        AActor* Met = CanSee(Prop, SpotOn(Prop)) ? ShotMeets(SpotOn(Prop)) : Level->GetLevelInfo();
        return !Met || Met == Prop || Is(Met, "Pawn") || Is(Met, "Prop");
    }

    // sight of a thing with room to spare to both sides and below: the gun is not where the eye is
    bool ClearShot(AActor* Actor, const FVector& From, const FVector& Ahead)
    {
        const FVector Side = FVector(-Ahead.Y, Ahead.X, 0.f) * 20.f;
        for (const FVector& Off_ : {FVector(0.f, 0.f, 0.f), Side, Side * -1.f, FVector(0.f, 0.f, -20.f)})
        {
            FCheckResult Hit(1.f);
            Level->SingleLineCheck(Hit, Player, SpotOn(Actor), From + Off_, 0x86, FVector(0.f, 0.f, 0.f));
            if (Hit.Actor && Hit.Actor != Actor)
                return false;
        }
        return true;
    }

    // what stands in the way of a step from where the player is towards a place: the player's own box swept a little
    // way that way, from a step's height above the ground
    AActor* BlockedBy(const FVector& Toward, FLOAT Far = 80.f)
    {
        FVector Dir = Toward - Player->Location;
        Dir.Z = 0.f;
        if (Dir.SizeSquared() < 1.f)
            return nullptr;
        Dir = Dir.SafeNormal();
        const FVector Start = Player->Location + FVector(0, 0, 16.f);
        FCheckResult Hit(1.f);
        Level->SingleLineCheck(Hit, Player, Start + Dir * Far, Start, 0xdf, FVector(Player->CollisionRadius, Player->CollisionRadius, Max(Player->CollisionHeight - 16.f, 8.f)));
        return Hit.Actor;
    }

    // a direction to walk around what stands in the way: the nearest to the one wanted in which the player has room
    bool FindSide(const FVector& Toward, bool bStraightToo = false)
    {
        const FVector Dir = Toward - Player->Location;
        const FLOAT Yaw = atan2f(Dir.Y, Dir.X);
        const FVector Start = Player->Location + FVector(0, 0, 16.f);
        const FVector Box(Player->CollisionRadius, Player->CollisionRadius, Max(Player->CollisionHeight - 16.f, 8.f));
        // the same side again first, so it follows an edge instead of going to and fro
        for (INT i = bStraightToo ? 0 : 2; i < 8; i++)
        {
            const FLOAT Angle = (i / 2) * 0.785398f * (i & 1 ? -SideSign : SideSign);
            const FVector Way(cosf(Yaw + Angle), sinf(Yaw + Angle), 0.f);
            FCheckResult Hit(1.f);
            Level->SingleLineCheck(Hit, Player, Start + Way * 160.f, Start, 0xdf, Box);
            if (Hit.Actor)
                continue;
            if (i & 1)
                SideSign = -SideSign;
            SideDir = Way;
            return true;
        }
        return false;
    }

    // a step that way is open to the player crouched but not standing, or there is no room to stand up here
    bool HasToCrouch(const FVector& Toward)
    {
        FVector Dir = Toward - Player->Location;
        Dir.Z = 0.f;
        Dir = Dir.SizeSquared() < 1.f ? Player->Rotation.Vector() : Dir.SafeNormal();
        // the standing and the crouched box, both from a step's height above the feet
        const FVector Feet = Player->Location - FVector(0, 0, Player->CollisionHeight - 20.f);
        const FLOAT Stand = static_cast<AActor*>(Player->GetClass()->GetDefaultObject())->CollisionHeight - 10.f, Crouch = Player->CrouchHeight - 10.f, R = Player->CollisionRadius - 2.f;
        FCheckResult Hit(1.f);
        Level->SingleLineCheck(Hit, Player, Feet + FVector(0, 0, Crouch) + Dir * 70.f, Feet + FVector(0, 0, Crouch), 0xdf, FVector(R, R, Crouch));
        if (Hit.Actor)
            return false;
        Hit = FCheckResult(1.f);
        Level->SingleLineCheck(Hit, Player, Feet + FVector(0, 0, Stand) + Dir * 70.f, Feet + FVector(0, 0, Stand), 0xdf, FVector(R, R, Stand));
        return Hit.Actor != nullptr;
    }

    std::string Describe(AActor* Actor)
    {
        if (!Actor)
            return "nothing";
        std::string Text = std::string(Actor->GetClass()->GetName()) + " " + Actor->GetName() + " state=" + StateOf(Actor) + " tag=" + *Actor->Tag;
        if (INT* Health = Is(Actor, "Prop") ? Field<INT>(Actor, TEXT("Health")) : nullptr)
            Text += " health=" + std::to_string(*Health);
        if (Actor->StaticMesh)
            Text += std::string(" mesh=") + Actor->StaticMesh->GetName();
        if (Actor->SquadMarker)
            Text += std::string(" marker=") + Actor->SquadMarker->GetName();
        return Text;
    }

    // nothing between the eye and what a marker is targeted by, but what carries it
    bool SeesIcon(AActor* Target)
    {
        const FVector Icon = IconOf(Target);
        FCheckResult Hit(1.f);
        Level->SingleLineCheck(Hit, Player, Icon, Eye(), 0x86, FVector(0.f, 0.f, 0.f));
        return !Hit.Actor || Hit.Actor == Target || Hit.Actor->SquadMarker || (Hit.Location - Icon).Size() < 60.f;
    }

    // ---- what the scripts wait for

    // the fields a class names events in: Event, a marker's EventUnderway and EventCompleted, a mover's OpenedEvent, a
    // factory's ExhaustedEvent, and the Event or TransitionEvent inside the structs that say what a panel, a prop or a
    // dispenser does on its way from one state to the next
    struct FEventField
    {
        INT Offset;
        std::string Name;
    };
    std::map<UClass*, std::vector<FEventField>> EventFields;

    const std::vector<FEventField>& FieldsOf(UClass* Class)
    {
        auto Known = EventFields.find(Class);
        if (Known != EventFields.end())
            return Known->second;
        std::vector<FEventField>& Out = EventFields[Class];
        for (TFieldIterator<UProperty> It(Class); It; ++It)
        {
            const std::string Name = It->GetName();
            if (Cast<UNameProperty>(*It) && Name.find("Event") != std::string::npos)
            {
                for (INT i = 0; i < It->ArrayDim; i++)
                    Out.push_back({It->Offset + i * It->GetElementSize(), Name});
            }
            else if (UStructProperty* Struct = Cast<UStructProperty>(*It))
            {
                UNameProperty* Fires = FindField<UNameProperty>(Struct->Struct, TEXT("Event"));
                if (!Fires)
                    Fires = FindField<UNameProperty>(Struct->Struct, TEXT("TransitionEvent"));
                for (INT i = 0; Fires && i < It->ArrayDim; i++)
                    Out.push_back({It->Offset + i * It->GetElementSize() + Fires->Offset, Name});
            }
        }
        return Out;
    }

    // the field an actor names this event in, or nothing when it does not fire it
    std::string FiresIn(AActor* Actor, FName Event)
    {
        for (const FEventField& F : FieldsOf(Actor->GetClass()))
        {
            if (*reinterpret_cast<FName*>(reinterpret_cast<BYTE*>(Actor) + F.Offset) == Event)
                return F.Name;
        }
        // a dispatcher sends a list of events, one after another
        if (Is(Actor, "Dispatcher"))
        {
            UArrayProperty* List = Cast<UArrayProperty>(PropertyOf(Actor->GetClass(), TEXT("Events")));
            UStructProperty* Entry = List ? Cast<UStructProperty>(List->Inner) : nullptr;
            UNameProperty* Sends = Entry ? FindField<UNameProperty>(Entry->Struct, TEXT("Event")) : nullptr;
            const FArray* Events = Sends ? reinterpret_cast<const FArray*>(reinterpret_cast<BYTE*>(Actor) + List->Offset) : nullptr;
            for (INT i = 0; Events && i < Events->Num(); i++)
                if (*reinterpret_cast<FName*>(List->GetAddress(Actor, i) + Sends->Offset) == Event)
                    return "Events";
        }
        return "";
    }

    // a prop that damage cannot hurt: ACTION_MakeInvulnerable sends it to the state None with bMakeGod, where Prop's
    // global TakeDamage subtracts nothing, or to Invulnerable without; it is hurt only in a state of its own such as Damagable
    std::set<AActor*> LeftWhole;
    static bool Invulnerable(AActor* Actor)
    {
        const FStateFrame* Frame = Is(Actor, "Prop") ? Actor->GetStateFrame() : nullptr;
        return Frame && (!Frame->StateNode || Frame->StateNode == Actor->GetClass() || !strcmp(Frame->StateNode->GetName(), "Invulnerable"));
    }

    // Trigger.IsRelevant: an inactive trigger ignores touches, and its type says who may touch it
    bool PlayerTrips(AActor* Actor)
    {
        BYTE* Type = Field<BYTE>(Actor, TEXT("TriggerType"));
        UClass** Proximity = Field<UClass*>(Actor, TEXT("ClassProximityType"));
        const bool bForPlayer = !Type || *Type == 0 || *Type == 1 || *Type == 3 || *Type == 5 || *Type == 7 /* the player's squad */ ||
                                (*Type == 2 && Proximity && *Proximity && Player->GetClass()->IsChildOf(*Proximity));
        return Actor->bCollideActors && BoolOf(Actor, TEXT("bInitiallyActive")) != 0 && bForPlayer;
    }

    // a shut door the player opens by walking up to it: an active trigger at the door sends its mover's tag. Its
    // Door node is bBlocked while the mover is shut, so the way through it is not found otherwise
    std::map<ANavigationPoint*, std::pair<double, bool>> WalkUpDoors;
    bool OpensWhenWalkedUp(ANavigationPoint* Node)
    {
        ADoor* Door = Cast<ADoor>(Node);
        if (!Door || !Door->MyDoor || Door->MyDoor->Tag == NAME_None)
            return false;
        auto& Known = WalkUpDoors[Node];
        if (Known.first > Now)
            return Known.second;
        Known = {Now + 5.0, false};
        for (INT i = 0; i < Level->Actors.Num() && !Known.second; i++)
        {
            AActor* Actor = Level->Actors[i];
            Known.second = Actor && !Actor->bDeleteMe && Is(Actor, "Trigger") && Actor->Event == Door->MyDoor->Tag && PlayerTrips(Actor) &&
                           Dist2D(Actor->Location, Door->Location) < Actor->CollisionRadius + 200.f && Abs(Actor->Location.Z - Door->Location.Z) < Actor->CollisionHeight + 200.f;
        }
        if (Known.second && WalkUpSaid.insert(Node).second)
            GLog->Logf(TEXT("AT: drive goes through %s: a trigger at it opens %s"), Node->GetName(), Door->MyDoor->GetName());
        return Known.second;
    }
    std::set<ANavigationPoint*> WalkUpSaid;

    // a marker the squad can be ordered onto now
    bool Orderable(AActor* Actor)
    {
        if (!Actor || Actor->bDeleteMe || !Is(Actor, "SquadMarker") || strcmp(StateOf(Actor), "Enabled") || BoolOf(Actor, TEXT("bDisabledByAlternate")) == 1)
            return false;
        // a turret that somebody else sits at, or is on the way to, has no marker for the player to target
        return !Is(Actor, "MarkerTurret") || static_cast<ASquadMarker*>(Actor)->eventCurrentMarkerAction() != 0;
    }

    // what works a panel, a door or a charge: the squad, through its marker, or the player's own hands
    AActor* WorkedBy(AActor* Item)
    {
        if (Orderable(Item->SquadMarker))
            return Item->SquadMarker;
        return BoolOf(Item, TEXT("bIsUsable")) == 1 && BoolOf(Item, TEXT("bIsUsableByPlayer")) != 0 && !Item->bHidden ? Item : nullptr;
    }

    // where to walk to touch an actor: a volume's own place is its brush's pivot, which may lie outside it
    // as ALineOfSightTrigger::TickAuthoritative tests it: near enough, and nothing between
    bool Sees(ALineOfSightTrigger* Sight, const FVector& From)
    {
        const FVector To = Sight->SeenActor->Location;
        if ((To - From).SizeSquared() >= Sight->MaxViewDist * Sight->MaxViewDist * 0.9f)
            return false;
        FCheckResult Hit(1.f);
        Level->SingleLineCheck(Hit, Player, To, From + FVector(0, 0, Player->BaseEyeHeight), 0x286, FVector(0.f, 0.f, 0.f));
        return !Hit.Actor || Hit.Actor == Sight->SeenActor;
    }

    // the nearest place on the paths that such a trigger's sight is seen from. looked for again every few seconds, since
    // doors open and windows break
    std::map<AActor*, std::pair<double, FVector>> Lookouts;
    std::set<std::string> NoSightSaid;
    std::set<AActor*> SightSaid;
    AActor* SeenFrom = nullptr;
    double SeenSince = 0.0;
    FVector LookoutOf(ALineOfSightTrigger* Sight)
    {
        if (!Present(Sight->SeenActor))
            return Sight->Location;
        auto Known = Lookouts.find(Sight);
        if (Known != Lookouts.end() && Now - Known->second.first < 5.0)
            return Known->second.second;
        Flood();
        FVector Best = Sight->SeenActor->Location;
        FLOAT BestCost = 1e20f;
        for (const auto& Item : Reached)
            if (Item.second.Cost < BestCost && Sees(Sight, Item.first->Location))
            {
                BestCost = Item.second.Cost;
                Best = Item.first->Location;
            }
        if (BestCost >= 1e20f)
        {
            // a step beside the path may do, past the frame of a window (yyy_01e's tower)
            const FVector Seen = Best;
            std::multimap<FLOAT, ANavigationPoint*> Near;
            for (const auto& Item : Reached)
                Near.insert({(Item.first->Location - Seen).Size(), Item.first});
            const bool bSay = NoSightSaid.insert(std::string(Sight->GetName()) + "/" + std::to_string(Reached.size())).second;
            INT Tried = 0;
            for (const auto& Item : Near)
            {
                if (Item.first > Sight->MaxViewDist + 200.f || ++Tried > 6 || BestCost < 1e20f)
                    break;
                const FVector From = Item.second->Location;
                for (INT i = 0; i < 24 && BestCost >= 1e20f; i++)
                {
                    const FVector Aside = From + FRotator(0, (i % 8) * 8192, 0).Vector() * (60.f * static_cast<FLOAT>(1 + i / 8));
                    if (!Sees(Sight, Aside))
                        continue;
                    FCheckResult Hit(1.f);
                    Level->SingleLineCheck(Hit, Player, Aside, From, 0x286, FVector(20.f, 20.f, 20.f));
                    const bool bOpen = !Hit.Actor;
                    Level->SingleLineCheck(Hit, Player, Aside - FVector(0.f, 0.f, 200.f), Aside, 0x286, FVector(0.f, 0.f, 0.f));
                    if (!bOpen || !Hit.Actor)
                        continue;
                    BestCost = Reached[Item.second].Cost;
                    Best = Aside;
                }
                if (bSay && BestCost >= 1e20f)
                {
                    FCheckResult Hit(1.f);
                    Level->SingleLineCheck(Hit, Player, Seen, From + FVector(0, 0, Player->BaseEyeHeight), 0x286, FVector(0.f, 0.f, 0.f));
                    GLog->Logf(TEXT("AT: drive unseen %s's %s from %s, %.0f of %.0f away: %s at %.0f,%.0f,%.0f is before it"), Sight->GetName(), Sight->SeenActor->GetName(), Item.second->GetName(), Item.first, Sight->MaxViewDist,
                               Hit.Actor ? Hit.Actor->GetName() : "nothing", Hit.Location.X, Hit.Location.Y, Hit.Location.Z);
                }
            }
        }
        Lookouts[Sight] = {Now, Best};
        return Best;
    }

    // the nearest place on the paths that a thing no path comes near is seen from, to shoot it from there
    FVector ShotAtFrom(AActor* Target)
    {
        ANavigationPoint* End = ReachedNear(Target->Location);
        if (End && Off(End, Target->Location) < 900.f)
            return Target->Location;
        auto Known = Lookouts.find(Target);
        if (Known != Lookouts.end() && Now - Known->second.first < 5.0)
            return Known->second.second;
        const FVector To = SpotOn(Target);
        FVector Best = Target->Location;
        FLOAT BestCost = 1e20f;
        for (const auto& Item : Reached)
        {
            const FVector From = Item.first->Location + FVector(0, 0, Player->BaseEyeHeight);
            if (Item.second.Cost >= BestCost || (To - From).Size() > PropRange)
                continue;
            FCheckResult Hit(1.f);
            Level->SingleLineCheck(Hit, Player, To, From, 0x86, FVector(0.f, 0.f, 0.f));
            if (Hit.Actor && Hit.Actor != Target)
                continue;
            BestCost = Item.second.Cost;
            Best = Item.first->Location;
        }
        Lookouts[Target] = {Now, Best};
        return Best;
    }

    static constexpr FLOAT PropRange = 4000.f; // how far off a thing that does not move is shot from

    // where a wide trigger is touched: its middle, or, where the floor there is out of its height (on a slope), the path
    // node inside it that is nearest its middle
    std::map<AActor*, FVector> Insides;
    double LastClock = 0.0;
    // the game time a goal was last met (reached, touched or a marker ordered for the first time on the map): a map
    // still meeting goals is not stuck. a marker ordered over and over is the same goal not met
    double MetAt = 0.0;
    std::set<AActor*> OrderedOnce;
    // the lift the player stands on, where it was and when it last moved
    AMover* LiftOn = nullptr;
    FVector LiftWas = FVector(0, 0, 0);
    double LiftMovedAt = -1e9;
    // the lift the way on is a ride on
    AMover* RideLift = nullptr;
    double DoorAt = 0.0;                   // when a shut door last stood in the way
    std::set<std::string> LeftProps;       // things to shoot that were left once for want of a way in sight of them
    bool bFormedUp = false;
    double CalledAt = -100.0;
    APawn* RoundFor = nullptr; // an enemy that is shot at and not hurt, since when, and its health
    FLOAT RoundHealth = 0.f;
    double RoundSince = 0.0;
    double LainAt = 0.0;                   // the last look at a player that lies on the ground
    FVector InsideOf(AActor* Trigger)
    {
        auto Known = Insides.find(Trigger);
        if (Known != Insides.end())
            return Known->second;
        FVector Place = Trigger->Location;
        FCheckResult Floor(1.f);
        Level->SingleLineCheck(Floor, Player, Place - FVector(0, 0, Trigger->CollisionHeight + Player->CollisionHeight), Place + FVector(0, 0, Trigger->CollisionHeight), 0x86, FVector(0.f, 0.f, 0.f));
        if (!Floor.Actor || Floor.Time <= 0.f)
        {
            FLOAT Best = Trigger->CollisionRadius - 40.f;
            for (ANavigationPoint* Node = Level->GetLevelInfo()->NavigationPointList; Node; Node = Node->nextNavigationPoint)
            {
                const FLOAT D = Dist2D(Node->Location, Trigger->Location);
                if (D < Best && fabsf(Node->Location.Z - Trigger->Location.Z) < Trigger->CollisionHeight + Player->CollisionHeight - 20.f)
                {
                    Best = D;
                    Place = Node->Location;
                }
            }
        }
        return Insides[Trigger] = Place;
    }

    FVector PlaceOf(AActor* Target)
    {
        if (AActor* Carrier = OrderedAt(Target); Carrier != Target)
            return PlaceOf(Carrier);
        if (Is(Target, "Prop") && Alive(Target))
            return ShotAtFrom(Target);
        // a panel is worked from the side it faces
        if (Is(Target, "ActivateItem"))
        {
            FVector Front = Target->Rotation.Vector();
            Front.Z = 0.f;
            return Target->Location + Front.SafeNormal() * 90.f;
        }
        if (ALineOfSightTrigger* Sight = Cast<ALineOfSightTrigger>(Target))
            return LookoutOf(Sight);
        // a turret from the spot its gunner steps up from
        ATurret* Turret = Cast<ATurret>(Target);
        if (Turret && Turret->NavPts.Num() && Turret->NavPts[0])
            return Turret->NavPts[0]->Location;
        AVolume* Volume = Cast<AVolume>(Target);
        if (!Volume && Is(Target, "Trigger") && Target->CollisionRadius > 150.f)
            return InsideOf(Target);
        if (!Volume || Volume->Encompasses(Volume->Location))
            return Target->Location;
        const ANavigationPoint* Best = nullptr;
        for (ANavigationPoint* Node = Level->GetLevelInfo()->NavigationPointList; Node; Node = Node->nextNavigationPoint)
        {
            if (Volume->Encompasses(Node->Location) && (!Best || (Node->Location - Player->Location).SizeSquared() < (Best->Location - Player->Location).SizeSquared()))
                Best = Node;
        }
        return Best ? Best->Location : Target->Location;
    }

    // a factory that is wanted for what it makes. One that is on may make more only with the player in range, so the
    // player goes there. One that is off makes nothing for anybody who comes: on yyy_04b a barricade before it is only
    // blown up when it starts. So what its tag waits for is wanted, and the place itself only if nothing is known of that
    void FactoryGoal(AActor* Factory, FName Event, INT Depth, const std::string& Why, std::vector<FGoal>& Out, std::set<INT>& Seen)
    {
        const bool bOff = !strcmp(StateOf(Factory), "Offline");
        if (!bOff)
            Out.push_back({FGoal::Near, Factory, Event, Why});
        const size_t First = Out.size();
        Providers(Factory->Tag, Depth + 1, Why, Out, Seen);
        if (bOff && Out.size() == First)
        {
            Out.push_back({FGoal::Near, Factory, Event, Why + " (off)"});
            Out.back().bHolds = true;
        }
    }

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
                if (bAny)
                    Providers(Actor->Tag, Depth + 1, Why + " <- factory " + Actor->GetName(), Out, Seen);
                else
                    FactoryGoal(Actor, Event, Depth, Why + " <- factory " + Actor->GetName(), Out, Seen);
                continue;
            }
            const std::string Field_ = FiresIn(Actor, Event);
            if (Field_.empty())
                continue;
            const std::string Here = Why + " <- " + Actor->GetClass()->GetName() + " " + Actor->GetName() + (Field_ == "Event" ? "" : "." + Field_);
            // a turret whose event comes when somebody takes it
            if (ATurret* Turret = Cast<ATurret>(Actor))
            {
                if (Turret->bPlayerUsable && !Turret->Gunner && Turret->Health > 0.f)
                    Out.push_back({FGoal::Use, Actor, Event, Here});
            }
            else if (Is(Actor, "Pawn"))
            {
                if (Alive(Actor) && IsEnemy(static_cast<APawn*>(Actor)))
                    Out.push_back({FGoal::Kill, Actor, Event, Here});
            }
            // a prop that fires the event when it is broken, such as a window to shoot out
            else if (Is(Actor, "Prop"))
            {
                // one held invulnerable is left to what lets it be hurt: on RAS_03C the ship, until both turrets are manned
                if (Alive(Actor) && Actor->bCollideActors && !Invulnerable(Actor))
                    Out.push_back({FGoal::Kill, Actor, Event, Here});
                else if (Alive(Actor) && Actor->bCollideActors && LeftWhole.insert(Actor).second)
                    GLog->Logf(TEXT("AT: drive leaves %s be: it cannot be hurt in state %s"), Actor->GetName(), StateOf(Actor));
            }
            // a droid dispenser: the squad blows it up with a charge, or it is shot to pieces
            else if (Is(Actor, "DroidDispenser"))
            {
                if (Orderable(Actor->SquadMarker))
                    Out.push_back({FGoal::Use, Actor->SquadMarker, Event, Here});
                else if (FLOAT* Health = Field<FLOAT>(Actor, TEXT("Health")))
                    if (*Health > 0.f)
                        Out.push_back({FGoal::Kill, Actor, Event, Here});
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else if (Is(Actor, "Factory"))
            {
                FactoryGoal(Actor, Event, Depth, Here, Out, Seen);
            }
            else if (Is(Actor, "SquadMarker"))
            {
                if (Orderable(Actor))
                    Out.push_back({FGoal::Use, Actor, Event, Here});
                // a marker that is off is turned on by its tag
                else if (!strcmp(StateOf(Actor), "Disabled"))
                    Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else if (Is(Actor, "ActivateItem"))
            {
                // a charge that is set goes off only when the player fires it (HandSignal.FireWeapon), however far
                // away the player is: SetCharge looks no further than 3000 units, and on RAS_02E the way up to the
                // jammer's charge leads further off than that first
                if (IsSet(Actor))
                    Out.push_back({FGoal::Use, Actor, Event, Here + " (fire it)"});
                else if (AActor* By = WorkedBy(Actor))
                    Out.push_back({FGoal::Use, By, Event, Here});
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else if (Is(Actor, "UseTrigger"))
            {
                if (Actor->bCollideActors)
                    Out.push_back({FGoal::Use, Actor, Event, Here});
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else if (Is(Actor, "Mover"))
            {
                // one that opens when it is bumped or stood on, such as a lift
                if (strstr(StateOf(Actor), "Bump") || strstr(StateOf(Actor), "Stand"))
                    Out.push_back({FGoal::Near, Actor, Event, Here});
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else if (Is(Actor, "Trigger"))
            {
                BYTE* Type = Field<BYTE>(Actor, TEXT("TriggerType"));
                if (Actor->bCollideActors && BoolOf(Actor, TEXT("bInitiallyActive")) != 0 && Type && *Type == 4)
                    Out.push_back({FGoal::Kill, Actor, Event, Here + " (shoot)"});
                else if (PlayerTrips(Actor))
                    Out.push_back({FGoal::Touch, Actor, Event, Here});
                // a trigger that is off is turned on by its tag
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else if (ALineOfSightTrigger* Sight = Cast<ALineOfSightTrigger>(Actor))
            {
                // what is hidden is not drawn, and the trigger takes only what is drawn (yyy_01c's LineOfSightTrigger0)
                if (Sight->bEnabled && !Sight->bTriggered && Present(Sight->SeenActor) && !Sight->SeenActor->bHidden)
                    Out.push_back({FGoal::See, Actor, Event, Here});
                else if (!Sight->bEnabled)
                    Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else if (Is(Actor, "Volume") || Is(Actor, "Teleporter"))
            {
                // a volume may be for one class of pawn only
                UClass** Proximity = Field<UClass*>(Actor, TEXT("ClassProximityType"));
                if (Actor->bCollideActors && BoolOf(Actor, TEXT("bEnabled")) != 0 && !(Proximity && *Proximity && !Player->GetClass()->IsChildOf(*Proximity)))
                {
                    Out.push_back({FGoal::Touch, Actor, Event, Here});
                    // the light of a searchlight, which moves with it and is to be kept out of
                    Out.back().bSpare = Is(Actor, "MovingPhysicsVolume");
                }
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
            }
            else
                Providers(Actor->Tag, Depth + 1, Here, Out, Seen);
        }
        // a script that triggers the event further on, or sets the collision of what has it as its tag (a way out that
        // does not collide is opened so), and what it waits for first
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
            // a script that has been cleared is at action -1
            for (INT j = Max(*At, 0); j < Actions->Num(); j++)
            {
                UObject* Action = (*Actions)[j];
                FName* Fires = !Action                            ? nullptr
                             : Is(Action, "ACTION_TriggerEvent") ? Field<FName>(Action, TEXT("Event"))
                             : Is(Action, "ACTION_SetCollision") ? Field<FName>(Action, TEXT("CollideActorTag"))
                                                                : nullptr;
                if (Fires && *Fires == Event)
                {
                    Waits(Controller, Depth + 1, Why + " <- script " + (*Script)->GetName(), Out, Seen);
                    break;
                }
            }
        }
    }

    // what a script waits for loses the mission, as the death of someone to be kept alive does: nothing to help along
    bool Fails(AActor* Controller)
    {
        AActor** Script = Field<AActor*>(Controller, TEXT("SequenceScript"));
        TArray<UObject*>* Actions = Script && *Script ? Field<TArray<UObject*>>(*Script, TEXT("Actions")) : nullptr;
        INT* At = Field<INT>(Controller, TEXT("ActionNum"));
        bool bPastWait = false;
        for (INT i = At ? Max(*At, 0) : 0; Actions && i < Actions->Num(); i++)
        {
            UObject* Action = (*Actions)[i];
            if (Action && Is(Action, "ACTION_FailMission") && !bPastWait)
                return true;
            // or kills the player outright
            FName* Hurt = Action && Is(Action, "ACTION_HurtActor") ? Field<FName>(Action, TEXT("TargetTag")) : nullptr;
            FLOAT* Amount = Hurt ? Field<FLOAT>(Action, TEXT("Amount")) : nullptr;
            if (Hurt && *Hurt != NAME_None && *Hurt == Player->Tag && Amount && *Amount >= 1000.f)
                return true;
            // up to the wait after this one; the kill may come after a second wait, for what the first one leads to
            if (Action && At && i > *At && (Is(Action, "ACTION_WaitForEvent") || Is(Action, "ACTION_WaitForPlayer")))
                bPastWait = true;
        }
        return false;
    }

    // what one scripted controller waits for
    // whether a script, from where it is, goes on to put the player in the Briefing state
    bool Holds(AActor* Controller)
    {
        AActor** Script = Field<AActor*>(Controller, TEXT("SequenceScript"));
        TArray<UObject*>* Actions = Script && *Script ? Field<TArray<UObject*>>(*Script, TEXT("Actions")) : nullptr;
        INT* At = Field<INT>(Controller, TEXT("ActionNum"));
        for (INT j = At ? Max(*At, 0) : 0; Actions && j < Actions->Num(); j++)
        {
            UObject* Action = (*Actions)[j];
            if (Action && Is(Action, "ACTION_Briefing") && BoolOf(Action, TEXT("bEndBriefing")) != 1)
                return true;
        }
        return false;
    }

    // whether a script goes back to the wait it is at, or to before it, without another wait on the way
    bool GoesBack(AActor* Controller)
    {
        AActor** Script = Field<AActor*>(Controller, TEXT("SequenceScript"));
        TArray<UObject*>* Actions = Script && *Script ? Field<TArray<UObject*>>(*Script, TEXT("Actions")) : nullptr;
        INT* At = Field<INT>(Controller, TEXT("ActionNum"));
        for (INT j = At ? Max(*At + 1, 0) : 0; At && Actions && j < Actions->Num(); j++)
        {
            UObject* Action = (*Actions)[j];
            if (!Action || Is(Action, "ACTION_WaitForEvent"))
                return false;
            if (Is(Action, "ACTION_GotoAction"))
            {
                INT* To = Field<INT>(Action, TEXT("ActionNumber"));
                return To && *To <= *At;
            }
            if (Is(Action, "ACTION_GotoLabel"))
            {
                FString* To = Field<FString>(Action, TEXT("LabelName"));
                for (INT k = 0; To && k <= *At && k < Actions->Num(); k++)
                {
                    FString* Label = (*Actions)[k] && Is((*Actions)[k], "ACTION_Label") ? Field<FString>((*Actions)[k], TEXT("LabelName")) : nullptr;
                    if (Label && *Label == *To)
                        return true;
                }
                return false;
            }
        }
        return false;
    }

    void Waits(AActor* Controller, INT Depth, const std::string& Why, std::vector<FGoal>& Out, std::set<INT>& Seen)
    {
        UObject** Current = Field<UObject*>(Controller, TEXT("CurrentAction"));
        UObject* Action = Current ? *Current : nullptr;
        if (!Action || strcmp(StateOf(Controller), "Scripting") || Fails(Controller))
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
        else
            Conditions(Controller, Depth, Why, Out, Seen);
    }

    // the condition actor an ACTION_IfCondition reads, found by its tag as the action finds it
    AActor* ConditionOf(FName Tag)
    {
        for (INT i = 0; Tag != NAME_None && i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (Actor && !Actor->bDeleteMe && Actor->Tag == Tag && Is(Actor, "TriggeredCondition"))
                return Actor;
        }
        return nullptr;
    }

    // the ACTION_IfConditions a script reads from where it is on, or all of them if it goes round: on RAS_02E the
    // level ends in a script that waits a second and goes back until JammerDestroyed and NoMoreBadGuys are both set
    std::vector<FName> ConditionsRead(AActor* Controller)
    {
        std::vector<FName> Tags;
        AActor** Script = Field<AActor*>(Controller, TEXT("SequenceScript"));
        TArray<UObject*>* Actions = Script && *Script ? Field<TArray<UObject*>>(*Script, TEXT("Actions")) : nullptr;
        INT* At = Field<INT>(Controller, TEXT("ActionNum"));
        if (!Actions || !At)
            return Tags;
        for (INT j = GoesBack(Controller) ? 0 : Max(*At, 0); j < Actions->Num(); j++)
        {
            UObject* Action = (*Actions)[j];
            if (Action && Is(Action, "ACTION_WaitForEvent"))
                break;
            FName* Tag = Action && Is(Action, "ACTION_IfCondition") ? Field<FName>(Action, TEXT("TriggeredConditionTag")) : nullptr;
            if (Tag && *Tag != NAME_None)
                Tags.push_back(*Tag);
        }
        return Tags;
    }

    // what sets each condition the script reads that is not met: TriggeredCondition.Trigger sets it when its tag is sent
    void Conditions(AActor* Controller, INT Depth, const std::string& Why, std::vector<FGoal>& Out, std::set<INT>& Seen)
    {
        for (FName Tag : ConditionsRead(Controller))
        {
            AActor* Condition = ConditionOf(Tag);
            if (!Condition)
            {
                if (ConditionSaid.insert(Tag.GetIndex()).second)
                    GLog->Logf(TEXT("AT: drive finds no condition %s for %s"), *Tag, Controller->GetName());
                continue;
            }
            if (BoolOf(Condition, TEXT("bEnabled")) != 1)
                Providers(Tag, Depth, Why + " if " + *Tag, Out, Seen);
        }
    }
    std::set<INT> ConditionSaid;

    // god mode keeps the player going after the mission is lost, which no player could. So a friend whose death a
    // script waits for to fail the mission is kept alive with it, once it is badly hurt
    APawn* Ward = nullptr;

    // whether a pawn is after the friend that has to live
    bool After(AActor* Foe, APawn* Friend)
    {
        AController* C = Friend && Present(Friend) && Alive(Friend) ? static_cast<APawn*>(Foe)->Controller : nullptr;
        return C && (C->Enemy == Friend || C->Target == Friend);
    }

    // the nearest to that friend of those after it, once it has lost some of its health: a player stays and helps
    AActor* Harasser()
    {
        if (!Ward || !Present(Ward) || !Alive(Ward) || Ward->Health > Ward->MaxHealth * 0.85f)
            return nullptr;
        AActor* Best = nullptr;
        FLOAT BestDist = 3000.f;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            APawn* Foe = Cast<APawn>(Level->Actors[i]);
            if (!Foe || Foe->bDeleteMe || Foe->bHidden || !Alive(Foe) || !IsEnemy(Foe) || !After(Foe, Ward) || Unhurt.count(Foe) || (Given.count(KeyOf({FGoal::Kill, Foe, NAME_None, ""})) && Now - Given[KeyOf({FGoal::Kill, Foe, NAME_None, ""})] < 60.0))
                continue;
            const FLOAT D = (Foe->Location - Ward->Location).Size() * (Foe == Goal.Target ? 0.5f : 1.f);
            if (D < BestDist && (CanSee(Foe, Foe->Location) || PathLeads(Foe->Location)))
            {
                BestDist = D;
                Best = Foe;
            }
        }
        return Best;
    }

    void Guard()
    {
        Ward = nullptr;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Controller = Level->Actors[i];
            if (!Controller || Controller->bDeleteMe || !Is(Controller, "ScriptedController") || !Fails(Controller))
                continue;
            UObject** Current = Field<UObject*>(Controller, TEXT("CurrentAction"));
            FName* Event = Current && *Current && Is(*Current, "ACTION_WaitForEvent") ? Field<FName>(*Current, TEXT("ExternalEvent")) : nullptr;
            if (!Event || *Event == NAME_None)
                continue;
            for (INT j = 0; j < Level->Actors.Num(); j++)
            {
                APawn* Friend = Cast<APawn>(Level->Actors[j]);
                if (!Friend || Friend->bDeleteMe || Friend == Player || Friend->Event != *Event || !Alive(Friend) || IsEnemy(Friend))
                    continue;
                Ward = Friend;
                if (Friend->Health > Friend->MaxHealth * 0.25f)
                    continue;
                Friend->Health = Friend->MaxHealth;
                AActor** By = Field<AActor*>(Friend, TEXT("LastHitBy"));
                APawn* Hitter = By ? Cast<APawn>(*By) : nullptr;
                if (Hitter && !Hitter->bDeleteMe)
                    Explain(Hitter, "guards against", std::string("hit ") + Friend->GetName());
                if (Guarded.insert(Friend).second)
                    Fallback("guard", std::string(Friend->GetName()) + ", whose death fails the mission");
            }
        }
    }

    // the nearest turret the player may take
    AActor* FreeTurret(AActor* For)
    {
        AActor* Best = nullptr;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            ATurret* Turret = Cast<ATurret>(Level->Actors[i]);
            if (!Turret || Turret->bDeleteMe || !Turret->bPlayerUsable || Turret->Gunner || Turret->Health <= 0.f || Given.count(KeyOf({FGoal::Use, Turret, NAME_None, ""})))
                continue;
            // one that cannot turn to it is no use for it (ATurret::IsTargetInYawRange): on RAS_03B the missile turret
            // by the grate stops about ten degrees short of it, and the player sat in it, never firing, to the skip
            if (For && !Turret->bUnlimitedYaw && !Turret->IsTargetInYawRange(For->Location))
            {
                if (NoSightSaid.insert(std::string(Turret->GetName()) + "/turns to " + For->GetName()).second)
                    GLog->Logf(TEXT("AT: drive turret %s cannot turn to %s (yaw %d to %d)"), Turret->GetName(), For->GetName(), Turret->MinYaw, Turret->MaxYaw);
                continue;
            }
            if (!Best || (Turret->Location - Player->Location).SizeSquared() < (Best->Location - Player->Location).SizeSquared())
                Best = Turret;
        }
        return Best;
    }

    // whether an event sets off more than music: on yyy_06d the trigger by the first turret also turns the next door on,
    // through a dispatcher that no script waits for
    bool Moves(FName Event)
    {
        for (INT i = 0; Event != NAME_None && i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (Actor && !Actor->bDeleteMe && Actor->Tag == Event &&
                (Is(Actor, "Dispatcher") || Is(Actor, "Counter") || Is(Actor, "Mover") || Is(Actor, "ActivateItem") || Is(Actor, "SquadMarker") || Is(Actor, "Trigger")))
                return true;
        }
        return false;
    }

    std::vector<FGoal> Wanted()
    {
        std::vector<FGoal> Out;
        std::set<INT> Seen;
        // the scripts that go round in a circle come after those that go on (on yyy_04f one makes the last target
        // solid at the window it is shot from, another makes it air again below, and both wait again), and those that
        // only change the music come last: what they alone wait for holds nothing up
        for (INT Pass = 0; Pass < 3; Pass++)
        {
            const size_t First = Out.size();
            for (INT i = 0; i < Level->Actors.Num(); i++)
            {
                AActor* Actor = Level->Actors[i];
                if (!Actor || Actor->bDeleteMe)
                    continue;
                if (Is(Actor, "ScriptedController"))
                {
                    AActor** Script = Field<AActor*>(Actor, TEXT("SequenceScript"));
                    const bool bMusic = Script && *Script && Is(*Script, "IMuseTrigger");
                    // one that goes round reading conditions is a step on the way, not a switch
                    UObject** Current = Field<UObject*>(Actor, TEXT("CurrentAction"));
                    const bool bPolls = Current && *Current && !Is(*Current, "ACTION_WaitForEvent") && !ConditionsRead(Actor).empty();
                    if (Pass == (bMusic ? 2 : GoesBack(Actor) && !bPolls ? 1 : 0))
                        Waits(Actor, 0, std::string("script ") + (Script && *Script ? (*Script)->GetName() : "?"), Out, Seen);
                }
                else if (Pass == 0 && Is(Actor, "Teleporter"))
                {
                    FString* Url = Field<FString>(Actor, TEXT("URL"));
                    if (Url && strpbrk(**Url, "/#") && BoolOf(Actor, TEXT("bEnabled")) != 0 && Actor->bCollideActors)
                        Out.push_back({FGoal::Exit, Actor, NAME_None, std::string("exit to ") + **Url});
                    // a way out that is off is turned on by its tag (Teleporter.Trigger) or made solid by a script's
                    // ACTION_SetCollision: what does that is what the end waits for, whether or not a script waits on
                    // it too
                    else if (Url && strpbrk(**Url, "/#") && Actor->Tag != NAME_None && Actor->Tag != Actor->GetClass()->GetFName())
                    {
                        ClosedExits.insert(Actor);
                        Providers(Actor->Tag, 0, std::string("exit ") + Actor->GetName() + " off, tag " + *Actor->Tag, Out, Seen);
                    }
                }
            }
            for (size_t i = First; Pass == 1 && i < Out.size(); i++)
                Out[i].bLoops = true;
            for (size_t i = First; Pass == 2 && i < Out.size(); i++)
                Out[i].bSpare = !Moves(Out[i].Event);
        }
        // what takes so much is there for a turret to shoot
        if (strcmp(StateOf(PC), "PlayerManningTurret"))
        {
            for (FGoal& G : Out)
            {
                INT* Health = G.Kind == FGoal::Kill && Is(G.Target, "Prop") ? Field<INT>(G.Target, TEXT("Health")) : nullptr;
                AActor* Turret = Health && *Health >= 5000 ? FreeTurret(G.Target) : nullptr;
                if (Turret)
                {
                    G.Why += std::string(" with ") + Turret->GetName();
                    G.Kind = FGoal::Use;
                    G.Target = Turret;
                }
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

    // the path network as the player can walk it now, searched once from where it stands: what each node costs to reach
    // and the link it is reached by. the engine's own FindPath answers for one pair of nodes, and gives nothing when the
    // node next to a goal is one no link leads to
    struct FReached
    {
        FLOAT Cost;
        UReachSpec* By;
    };
    std::map<ANavigationPoint*, FReached> Reached;
    double ReachedAt = -1.0;
    FVector ReachedFrom = FVector(0, 0, 0);

    void Flood()
    {
        if (Now - ReachedAt < 0.4 && ReachedAt <= Now && (Player->Location - ReachedFrom).SizeSquared() < 40000.f)
            return;
        ReachedAt = Now;
        ReachedFrom = Player->Location;
        Reached.clear();
        std::multimap<FLOAT, ANavigationPoint*> Open;
        // starts at the player's anchor, or at the nearest nodes it could walk straight to
        ANavigationPoint* Anchor = Player->GetAnchor();
        if (Anchor && !Anchor->bBlocked)
        {
            Reached[Anchor] = {(Anchor->Location - Player->Location).Size(), nullptr};
            Open.insert({Reached[Anchor].Cost, Anchor});
        }
        Spread(Open);
        // the anchor may be a spot with few links or none: then also from the nearest nodes in sight
        if (Reached.size() < 40)
        {
            std::multimap<FLOAT, ANavigationPoint*> Near;
            for (ANavigationPoint* Node = Level->GetLevelInfo()->NavigationPointList; Node; Node = Node->nextNavigationPoint)
            {
                const FLOAT D = (Node->Location - Player->Location).Size() + 2.f * fabsf(Node->Location.Z - Player->Location.Z);
                if (D < 1500.f && !Node->bBlocked && Node->PathList.Num())
                    Near.insert({D, Node});
            }
            INT Taken = 0;
            for (const auto& Item : Near)
            {
                FCheckResult Hit(1.f);
                Level->SingleLineCheck(Hit, Player, Item.second->Location, Player->Location, 0x86, FVector(8.f, 8.f, 8.f));
                if ((Hit.Actor && Hit.Actor != Item.second) || Reached.count(Item.second))
                    continue;
                Reached[Item.second] = {Item.first, nullptr};
                Open.insert({Item.first, Item.second});
                if (++Taken >= 4)
                    break;
            }
            Spread(Open);
        }
    }

    void Spread(std::multimap<FLOAT, ANavigationPoint*>& Open)
    {
        while (!Open.empty())
        {
            const FLOAT Cost = Open.begin()->first;
            ANavigationPoint* Node = Open.begin()->second;
            Open.erase(Open.begin());
            if (Cost > Reached[Node].Cost)
                continue;
            for (INT i = 0; i < Node->PathList.Num(); i++)
            {
                UReachSpec* Spec = Node->PathList[i];
                if (!Spec || !Spec->End || (Spec->End->bBlocked && !OpensWhenWalkedUp(Spec->End)) || !Spec->CanPawnTravelLink(Player))
                    continue;
                const FLOAT New = Cost + static_cast<FLOAT>(Spec->Distance);
                auto Known = Reached.find(Spec->End);
                if (Known == Reached.end() || New < Known->second.Cost)
                {
                    Reached[Spec->End] = {New, Spec};
                    Open.insert({New, Spec->End});
                }
            }
        }
    }

    // how far a node leaves the player from a place: a floor above or below is further than it looks
    static FLOAT Off(const ANavigationPoint* Node, const FVector& To) { return Dist2D(Node->Location, To) + 3.f * fabsf(Node->Location.Z - To.Z); }

    // the reached node that leaves the player nearest a place, or null
    ANavigationPoint* ReachedNear(const FVector& To)
    {
        Flood();
        ANavigationPoint* Best = nullptr;
        FLOAT BestOff = 1e20f;
        for (const auto& Item : Reached)
        {
            // a little further is as good when it is on the way
            const FLOAT D = Off(Item.first, To) + 0.02f * Item.second.Cost;
            if (D < BestOff)
            {
                BestOff = D;
                Best = Item.first;
            }
        }
        return Best;
    }

    // where no path reaches a place: the reached node from which the map's own links lead nearest to it, counting the
    // links into nodes that are blocked for now. On RAS_01B the way down to Trigger19 goes through Door1, whose trigger
    // starts the scene that kicks over the crate blocking the links further on; the reached node nearest the place as
    // the crow flies is a dead end behind the first door. Null when no chain of links leads there at all
    ANavigationPoint* LinksLeadNear(const FVector& To)
    {
        Flood();
        ANavigationPoint* Last = NodeNear(To);
        if (!Last || Reached.empty())
            return nullptr;
        // backwards from the node by the place, over every link the player's pawn could take were nothing blocked
        std::map<ANavigationPoint*, std::vector<UReachSpec*>> Into;
        for (ANavigationPoint* Node = Level->GetLevelInfo()->NavigationPointList; Node; Node = Node->nextNavigationPoint)
            for (INT i = 0; i < Node->PathList.Num(); i++)
            {
                UReachSpec* Spec = Node->PathList[i];
                if (Spec && Spec->Start && Spec->End && Spec->CanPawnTravelLink(Player))
                    Into[Spec->End].push_back(Spec);
            }
        std::map<ANavigationPoint*, FLOAT> Left;
        std::multimap<FLOAT, ANavigationPoint*> Open;
        Left[Last] = 0.f;
        Open.insert({0.f, Last});
        while (!Open.empty())
        {
            const FLOAT Cost = Open.begin()->first;
            ANavigationPoint* Node = Open.begin()->second;
            Open.erase(Open.begin());
            if (Cost > Left[Node])
                continue;
            for (UReachSpec* Spec : Into[Node])
            {
                const FLOAT New = Cost + static_cast<FLOAT>(Spec->Distance);
                auto Known = Left.find(Spec->Start);
                if (Known == Left.end() || New < Known->second)
                {
                    Left[Spec->Start] = New;
                    Open.insert({New, Spec->Start});
                }
            }
        }
        ANavigationPoint* Best = nullptr;
        FLOAT BestLeft = 1e20f;
        for (const auto& Item : Reached)
        {
            auto Known = Left.find(Item.first);
            if (Known == Left.end())
                continue;
            const FLOAT D = Known->second + 0.02f * Item.second.Cost;
            if (D < BestLeft)
            {
                BestLeft = D;
                Best = Item.first;
            }
        }
        return Best;
    }

    // the nearest path node to a place, for path lengths between places. one with no links is none: a map's player
    // start stands outside the network (GEO_03D's, GEO_04A's), and so do some perches, and FindPath from or to one
    // finds nothing
    ANavigationPoint* NodeNear(const FVector& Where)
    {
        ANavigationPoint* Best = nullptr;
        FLOAT BestDist = 1e20f;
        for (ANavigationPoint* Node = Level->GetLevelInfo()->NavigationPointList; Node; Node = Node->nextNavigationPoint)
        {
            const FLOAT D = (Node->Location - Where).SizeSquared();
            if (D < BestDist && !Node->bBlocked && Node->PathList.Num())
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

    // from the player: the walk, and what is left of the way when the paths end short of it
    FLOAT WalkCost(const FVector& To)
    {
        ANavigationPoint* End = ReachedNear(To);
        const FLOAT Straight = (To - Player->Location).Size();
        if (!End || Straight < 200.f)
            return Straight * (End ? 1.f : 3.f);
        const FLOAT Rest = Off(End, To);
        return Reached[End].Cost + Rest * (Rest > 400.f ? 3.f : 1.f);
    }

    FLOAT PathCost(AActor* Target) { return WalkCost(Target->Location); }

    // the level's paths lead from the player to a place: as near it as any path node is
    bool PathLeads(const FVector& To)
    {
        if ((To - Player->Location).Size() < 300.f)
            return true;
        FLOAT Any = 1e20f;
        for (ANavigationPoint* Node = Level->GetLevelInfo()->NavigationPointList; Node; Node = Node->nextNavigationPoint)
            Any = Min(Any, Off(Node, To));
        ANavigationPoint* End = ReachedNear(To);
        return End && Off(End, To) < Any + 300.f;
    }

    // still to be worked: a marker that can be ordered, or a thing its marker or the player's hands work
    bool Workable(AActor* Target) { return Is(Target, "SquadMarker") ? Orderable(Target) : Is(Target, "ActivateItem") ? WorkedBy(Target) != nullptr : Target->bCollideActors != 0; }

    bool ComesNear(const FGoal& G)
    {
        const FVector To = PlaceOf(G.Target);
        const FLOAT Enough = 700.f + G.Target->CollisionRadius;
        // a place to walk into may be close by behind a wall: a node nearer to it that cannot be reached tells (the
        // trigger of a door on yyy_01d, taken for near from the room next to it)
        if ((G.Kind == FGoal::Touch || G.Kind == FGoal::Near) && !PathLeads(To))
            return false;
        if ((To - Player->Location).Size() < Enough || CanSee(G.Target, Is(G.Target, "Prop") ? SpotOn(G.Target) : To))
            return true;
        ANavigationPoint* End = ReachedNear(To);
        return End && Off(End, To) < Enough;
    }

    // what opens a way: a door to breach or slice, a barricade to blow up, a panel to work. the one the player can
    // walk to that costs least on the way to a place. with Range, only those that close to the player
    // a lift to a place no path leads to: a mover standing where the player can step on it, with a key position
    // elsewhere near the place. On geo_05a the way on from the second charge is a lift pod that rises 12,176 units,
    // set off through a script by the trigger on it, and no path runs up the shaft
    AMover* LiftTo(const FVector& To)
    {
        AMover* Best = nullptr;
        FLOAT BestOff = 0.f;
        const FLOAT Far = (To - Player->Location).Size();
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AMover* Lift = Cast<AMover>(Level->Actors[i]);
            if (!Lift || Lift->bDeleteMe || !Lift->bCollideActors || Lift->NumKeys < 2 ||
                FVector(Lift->Location.X - Player->Location.X, Lift->Location.Y - Player->Location.Y, 0.f).Size() > 3000.f ||
                std::fabs(Lift->Location.Z - Player->Location.Z) > 600.f)
                continue;
            for (INT Key = 0; Key < Lift->NumKeys && Key < 24; Key++)
            {
                const FVector At = Lift->BasePos + Lift->KeyPos[Key];
                const FLOAT Off = (At - To).Size();
                // a key that takes a rider somewhere else, and much nearer the place
                if (std::fabs(At.Z - Lift->Location.Z) > 400.f && Off + 2000.f < Far && (!Best || Off < BestOff))
                    Best = Lift, BestOff = Off;
            }
        }
        return Best;
    }

    // what sets a lift going when the player steps on it: a trigger on it, or else the lift itself, to stand on
    AActor* LiftStep(AMover* Lift)
    {
        if (!Lift->GetPrimitive())
            return Lift;
        const FBox Box = Lift->GetPrimitive()->GetCollisionBoundingBox(Lift).ExpandBy(64.f);
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (Actor && !Actor->bDeleteMe && Is(Actor, "Trigger") && Actor->bCollideActors && BoolOf(Actor, TEXT("bInitiallyActive")) != 0 &&
                Actor->Location.X >= Box.Min.X && Actor->Location.X <= Box.Max.X && Actor->Location.Y >= Box.Min.Y && Actor->Location.Y <= Box.Max.Y &&
                Actor->Location.Z >= Box.Min.Z && Actor->Location.Z <= Box.Max.Z)
                return Actor;
        }
        return Lift;
    }

    AActor* Opener(const FVector& To, FLOAT Range = 0.f)
    {
        AActor* Best = nullptr;
        FLOAT BestCost = 1e20f;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe)
                continue;
            AActor* By = nullptr;
            if (Is(Actor, "MarkerDoorBreachNative") || Is(Actor, "MarkerHackDoorNative") || Is(Actor, "MarkerDemolitionNative") || Is(Actor, "MarkerHackTerminalNative"))
                By = Orderable(Actor) ? Actor : nullptr;
            else if (Is(Actor, "ActivateItem") && !Is(Actor, "BactaDispenser") && !Is(Actor, "ActivateTrap") && !Is(Actor, "ProximityMine"))
                By = WorkedBy(Actor);
            else if (Is(Actor, "UseTrigger"))
                By = Actor->bCollideActors ? Actor : nullptr;
            if (!By || Done.count(By) || Given.count(std::string("use ") + By->GetName()))
                continue;
            const FLOAT Away = (By->Location - Player->Location).Size();
            if (Range > 0.f && Away > Range)
                continue;
            // the nodes by a door are shut with it, so near is near enough
            ANavigationPoint* End = ReachedNear(By->Location);
            if (Away > 700.f && !(End && Off(End, By->Location) < 900.f))
                continue;
            const FLOAT Cost = PathCost(By) + (By->Location - To).Size();
            if (Cost < BestCost)
            {
                BestCost = Cost;
                Best = By;
            }
        }
        return Best;
    }

    // something in the way that has to be dealt with before the goal: found when the player is stuck, or when no path
    // leads to the goal
    FGoal Way;
    std::set<std::string> NoPathSaid;
    bool bGoalNoPath = false;
    INT AimTurn = 0;
    double HandsAt = 0.0, FightFirst = 0.0, LastTick = 0.0;
    std::map<AActor*, INT> Untargeted;
    double GoalLooked = 0.0, LastEnemy = 0.0, NextRevive = 0.0;

    // the first door that stands in the way ahead, past the next node too: a player going to and fro before it has no way on
    AActor* ShutAhead(FLOAT Far)
    {
        FVector From = Player->Location;
        for (size_t i = RouteAt; i < Route.size() && Far > 0.f; i++)
        {
            FVector Leg = Route[i] - From;
            const FLOAT Size = Leg.Size();
            if (Size < 1.f)
                continue;
            FCheckResult Hit(1.f);
            Level->SingleLineCheck(Hit, Player, From + Leg * (Min(Size, Far) / Size), From, 0x2 /* movers */, FVector(10.f, 10.f, 10.f));
            if (Hit.Actor && Is(Hit.Actor, "Mover"))
                return Hit.Actor;
            Far -= Size;
            From = Route[i];
        }
        return nullptr;
    }

    void Clear(AActor* Block)
    {
        if (!Block)
            return;
        // what takes more than a few seconds' fire is not there for the player to shoot out of the way
        INT* Health = Is(Block, "Prop") ? Field<INT>(Block, TEXT("Health")) : nullptr;
        if (Is(Block, "Prop") && Alive(Block) && !Done.count(Block) && (!Health || *Health < 2500))
            Way = {FGoal::Kill, Block, NAME_None, "in the way"};
        // a bacta dispenser opens nothing
        else if (Orderable(Block->SquadMarker) && !Is(Block->SquadMarker, "MarkerGetBacta") && !Done.count(Block->SquadMarker))
            Way = {FGoal::Use, Block->SquadMarker, NAME_None, "in the way"};
        else if (Is(Block, "ActivateItem") && WorkedBy(Block) && !Is(WorkedBy(Block), "MarkerGetBacta") && !Done.count(WorkedBy(Block)))
            Way = {FGoal::Use, WorkedBy(Block), NAME_None, "in the way"};
        else if (Is(Block, "Mover"))
        {
            // a door that something opens: what triggers it
            std::vector<FGoal> Out;
            std::set<INT> Seen;
            Providers(Block->Tag, 0, "in the way " + std::string(Block->GetName()), Out, Seen);
            // or a trigger that names the door itself, and what turns that trigger on
            for (INT i = 0; i < Level->Actors.Num(); i++)
            {
                AActor* Actor = Level->Actors[i];
                AActor** Direct = Actor && !Actor->bDeleteMe && Is(Actor, "Trigger") ? Field<AActor*>(Actor, TEXT("DirectTrigger")) : nullptr;
                if (!Direct || *Direct != Block)
                    continue;
                if (BoolOf(Actor, TEXT("bInitiallyActive")) == 0)
                    Providers(Actor->Tag, 0, "in the way " + std::string(Block->GetName()), Out, Seen);
                else if (Actor->bCollideActors)
                    Out.push_back({FGoal::Touch, Actor, NAME_None, "in the way " + std::string(Block->GetName())});
            }
            FLOAT BestDist = 1e20f;
            for (const FGoal& G : Out)
            {
                const FLOAT D = (G.Target->Location - Player->Location).Size();
                if (D < BestDist && !Done.count(G.Target) && !Given.count(KeyOf(G)))
                {
                    BestDist = D;
                    Way = G;
                }
            }
        }
        if (Way.Kind != FGoal::None)
            GLog->Logf(TEXT("AT: drive clear %s %s because %s"), KindName(Way.Kind), Describe(Way.Target).c_str(), Way.Why.c_str());
    }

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
            // a log line holds only so much, and a map may name fifty factories: those last, and each once
            std::string Said, Factories;
            std::set<std::string> Named;
            for (const FGoal& G : Goals)
            {
                if (Named.insert(KeyOf(G)).second)
                    (Is(G.Target, "Factory") ? Factories : Said) += KeyOf(G) + (G.bLoops ? " (loops)" : G.bSpare ? " (spare)" : "") + ", ";
            }
            GLog->Logf(TEXT("AT: drive wants %d: %s"), (INT)Goals.size(), (Said + Factories).substr(0, 900).c_str());
        }
        // a trigger that fires each time and was touched before a script came to wait for it is touched again. Not for a
        // script that goes round in a circle, which would wait for it for ever
        for (const FGoal& G : Goals)
        {
            auto Was = G.Kind == FGoal::Touch && !G.bLoops && !G.bSpare && Done.count(G.Target) ? Touched.find(G.Target) : Touched.end();
            if (Was == Touched.end() || Was->second.Times >= 3 || Now - Was->second.At < 20.0 || !G.Target->bCollideActors || !Is(G.Target, "Trigger") ||
                BoolOf(G.Target, TEXT("bTriggerOnceOnly")) != 0 || BoolOf(G.Target, TEXT("bInitiallyActive")) != 1)
                continue;
            INT Index = 0;
            if (!Player->Touching.FindItem(G.Target, Index))
            {
                Done.erase(G.Target);
                Given.erase(KeyOf(G));
                GLog->Logf(TEXT("AT: drive touches %s again"), G.Target->GetName());
            }
        }
        // a thing to shoot that is in sight, and that no path comes near, is shot from where the player stands: a step
        // further may lose it again
        for (const FGoal& G : Goals)
        {
            if (G.Kind != FGoal::Kill || G.bSpare || !Is(G.Target, "Prop") || Done.count(G.Target) || (Given.count(KeyOf(G)) && Now - Given[KeyOf(G)] < 60.0) ||
                (G.Target->Location - Player->Location).Size() > PropRange ||
                (!CanHit(G.Target) && !(Goal.Target == G.Target && PropShot == G.Target && Now - PropSince < 60.0)))
                continue;
            ANavigationPoint* End = ReachedNear(G.Target->Location);
            if (End && Off(End, G.Target->Location) < 900.f)
                continue;
            if (Goal.Target != G.Target || PropShot != G.Target)
            {
                SetGoal(G, WalkCost(PlaceOf(G.Target)), "what is in sight");
                PropShot = G.Target;
                PropSince = Now;
            }
            else if (Now - PropSince > 60.0)
            {
                GiveUp("not hurt from here");
                continue;
            }
            return;
        }
        // a squad member that is down is seen to once nothing shoots
        if (Goal.Kind == FGoal::Revive)
        {
            if (static_cast<APawn*>(Goal.Target)->IsIncapacitated())
                return;
            Goal = FGoal();
            GoalKey.clear();
        }
        // nothing shoots, or there is nobody left to fight or to take an order
        AActor* Down = ((!Enemy && Now - LastEnemy > 1.0) || NoneUp()) && Now > NextRevive ? Downed() : nullptr;
        if (Down)
        {
            SetGoal({FGoal::Revive, Down, NAME_None, "squad member down"}, WalkCost(Down->Location), "the squad");
            return;
        }
        // hurt, with nothing shooting: to a bacta dispenser near by
        if (AActor* Station = !Enemy && Now - LastEnemy > 1.0 ? Bacta() : nullptr)
        {
            if (Goal.Target != Station)
                SetGoal({FGoal::Use, Station, NAME_None, "hurt"}, WalkCost(Station->Location), "bacta");
            return;
        }
        // a charge that is set waits for the player to fire it
        if (AActor* Charge = SetCharge())
        {
            if (Goal.Target != Charge)
                SetGoal({FGoal::Use, Charge, NAME_None, "the charge is set"}, WalkCost(Charge->Location), "the charge");
            return;
        }
        // a droid dispenser at work near by is blown up first: what it makes would break off everything else
        if (AActor* Marker = DispenserMarker())
        {
            if (Goal.Target != Marker)
                SetGoal({FGoal::Use, Marker, NAME_None, "a dispenser at work"}, WalkCost(Marker->Location), "the dispenser");
            return;
        }
        // a friend whose death ends the mission is helped
        if (AActor* Foe = Harasser())
        {
            if (Goal.Target != Foe)
                SetGoal({FGoal::Kill, Foe, NAME_None, std::string("it is after ") + Ward->GetName()}, WalkCost(Foe->Location), Ward->GetName());
            return;
        }
        // what stands in the way comes first
        if (Way.Kind != FGoal::None && (!Present(Way.Target) || !Alive(Way.Target) || Done.count(Way.Target) || Given.count(KeyOf(Way))))
            Way = FGoal();
        if (Way.Kind != FGoal::None)
        {
            if (Goal.Kind == FGoal::None || KeyOf(Way) != GoalKey)
                SetGoal(Way, PathCost(Way.Target), "the way");
            return;
        }
        // a squad marker close by is ordered as soon as it is wanted, before anything else: the squad takes its time
        // over one, and a map may run a timer meanwhile (GEO_01C's Sun Fac escapes some 55 s after the door opens)
        static FGoal CloseTracker;
        const FGoal* Close = nullptr;
        AActor* Marked = TrackerActor();
        auto IsClose = [&](AActor* Marker)
        {
            auto Gave = Given.find(std::string("use ") + Marker->GetName());
            return Orderable(Marker) && !Done.count(Marker) && (Gave == Given.end() || Now - Gave->second >= 60.0) &&
                   (Marker->Location - Player->Location).Size() < (Marker == Goal.Target ? 2500.f : 1500.f) &&
                   fabsf(Marker->Location.Z - Player->Location.Z) < 400.f;
        };
        for (const FGoal& G : Goals)
            if (!Close && !G.bSpare && G.Kind == FGoal::Use && IsClose(G.Target))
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
            // one no path led to is looked at again every few seconds: a way may have opened
            if (!Close && Goal.Kind != FGoal::None && KeyOf(G) == GoalKey && !Done.count(G.Target) && !(Now - GoalLooked > 6.0 && (bGoalNoPath || !ComesNear(G))))
                return;
        }
        // what lies on the way to where the player is heading comes first, and of that what is nearest: a trigger
        // for a "wrong way" line or a side room costs its whole detour
        FVector Dest;
        std::string DestName;
        const bool bDest = Destination(Dest, DestName);
        const FLOAT Direct = bDest ? WalkCost(Dest) : 0.f;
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
            FLOAT Cost = WalkCost(PlaceOf(G.Target));
            if (bDest && G.Kind != FGoal::Exit)
                Cost = 0.5f * Cost + (Cost + PathCost(G.Target->Location, NodeNear(G.Target->Location), Dest) - Direct);
            // the way out only when the scripts want nothing else: it is often open long before the level is done.
            // Not so one the scripts have opened since it was seen shut (on GEO_03D the last script makes it solid):
            // that is the level's end, and the dialog triggers and side rooms still wanted are left, as a player
            // leaves them
            if (G.Kind == FGoal::Exit && !ClosedExits.count(G.Target))
                Cost += 1e9f;
            else if (G.bHolds)
                Cost += 5e8f;
            // after a way out that can be walked to
            if (G.bSpare || G.bLoops)
                Cost += 2e9f;
            // what no path comes near (behind a sealed door, up a tree) comes after a way out that can be walked to
            if (!ComesNear(G))
                Cost += 1.5e9f;
            if (Cost < BestCost)
            {
                BestCost = Cost;
                Best = &G;
            }
        }
        // the objective tracker itself, when nothing the scripts want is on the way to it
        static FGoal Tracker;
        // a charge that is set is nothing to stand beside
        if (Marked && Marked->SquadMarker && !strcmp(StateOf(Marked->SquadMarker), "Completed"))
            Marked = nullptr;
        // a pickup is used too: touching it gives only more of what the player already carries (Pickup.Touch)
        const bool bUse = Marked && (Is(Marked, "UseTrigger") || Is(Marked, "SquadMarker") || Is(Marked, "Pickup") ||
                                     (Is(Marked, "ActivateItem") && BoolOf(Marked, TEXT("bIsUsable"))));
        // given up on a minute ago at most, as the scripts' goals are: on ras_04d the last terminal's marker was tried
        // while a script still held it Disabled, and the tracker never went back to it once it was on
        const auto GivenLately = [&](const std::string& Key) { auto It = Given.find(Key); return It != Given.end() && Now - It->second < 60.0; };
        // nor when no path comes near the tracker's thing either, and what the scripts want is nearer: on RAS_01B the
        // start corridor has no path node, the trigger the scripts want is straight down it, and the tracker's squad
        // member is a floor below, through the corridor's wall
        const auto TrackerNoNearer = [&]() {
            return Best && (PlaceOf(Best->Target) - Player->Location).Size() < (PlaceOf(Marked) - Player->Location).Size() &&
                   !ComesNear({FGoal::Near, Marked, NAME_None, "objective tracker"});
        };
        if (!Close && bDest && Marked && (Direct > 400.f || bUse) && (!Best || BestCost > Direct * 1.5f) && !Done.count(Marked) &&
            !GivenLately(std::string("near ") + Marked->GetName()) && !GivenLately(std::string("use ") + Marked->GetName()) && !TrackerNoNearer())
        {
            // already heading there: its timers go on, or no fallback would ever come
            if (Goal.Target == Marked && Goal.Why == "objective tracker")
                return;
            // what the player works with its hands (a charge to plant, a panel to slice) is used, the rest is gone to
            Tracker = {bUse ? FGoal::Use : FGoal::Near, Marked, NAME_None, "objective tracker"};
            Best = &Tracker;
            BestCost = Direct;
        }
        // nothing the scripts say: work what can be worked, nearest the way out, then walk to the way out
        static FGoal Idle;
        if (!Best && Goal.Kind != FGoal::None && Goal.Why == "nothing else to do" && !Done.count(Goal.Target) && (Goal.Kind != FGoal::Use || Workable(Goal.Target)))
            return;
        if (!Best && Goal.Kind == FGoal::None && Now - LastProgress > 10.0)
        {
            if (AActor* By = Opener(bDest ? Dest : Player->Location))
                Idle = {FGoal::Use, By, NAME_None, "nothing else to do"};
            else if (bDest && Marked && !Done.count(Marked))
                Idle = {FGoal::Near, Marked, NAME_None, "nothing else to do"};
            else
                Idle = FGoal();
            if (Idle.Kind != FGoal::None && !Given.count(KeyOf(Idle)))
            {
                Best = &Idle;
                BestCost = PathCost(Idle.Target);
            }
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
        // the same one again: its clocks go on
        const bool bSame = Goal.Kind != FGoal::None && KeyOf(*Best) == GoalKey;
        GoalLooked = Now;
        bGoalNoPath = false;
        // no path leads there: something on the way has to be opened first
        if (!PathLeads(PlaceOf(Best->Target)))
        {
            AActor* By = Best->Kind == FGoal::Use && (Best->Target->Location - Player->Location).Size() < 500.f ? nullptr : Opener(PlaceOf(Best->Target));
            if (By && By != Best->Target)
            {
                Way = {FGoal::Use, By, NAME_None, "no path to " + KeyOf(*Best)};
                SetGoal(Way, PathCost(By), "the way");
                return;
            }
            // a lift that goes there
            if (AMover* Lift = LiftTo(PlaceOf(Best->Target)))
            {
                AActor* Step = LiftStep(Lift);
                const FGoal Ride = {Step == Lift ? FGoal::Near : FGoal::Touch, Step, NAME_None, std::string("a lift towards ") + KeyOf(*Best)};
                if (!Done.count(Step) && !Given.count(KeyOf(Ride)))
                {
                    GLog->Logf(TEXT("AT: drive lift %s from %.0f,%.0f,%.0f for %s"), Lift->GetName(), Lift->Location.X, Lift->Location.Y, Lift->Location.Z, KeyOf(*Best).c_str());
                    Way = Ride;
                    RideLift = Lift;
                    SetGoal(Way, WalkCost(Lift->Location), "the lift");
                    return;
                }
            }
            bGoalNoPath = true;
            // nothing left to open a way with: what was let go of before it was done is taken up again
            if (Now >= NextAgain)
            {
                NextAgain = Now + 20.0;
                for (auto Item = Done.begin(); Item != Done.end();)
                {
                    AActor* Marker = *Item;
                    const bool bOpens = Present(Marker) && (Is(Marker, "MarkerDoorBreachNative") || Is(Marker, "MarkerHackDoorNative") || Is(Marker, "MarkerDemolitionNative") || Is(Marker, "MarkerHackTerminalNative"));
                    const char* State = bOpens ? StateOf(Marker) : "";
                    if (!strcmp(State, "Enabled") || !strcmp(State, "Setup") || !strcmp(State, "Executed"))
                    {
                        GLog->Logf(TEXT("AT: drive unfinished %s state=%s"), Marker->GetName(), State);
                        Untargeted.erase(Marker);
                        Item = Done.erase(Item);
                    }
                    else
                        ++Item;
                }
            }
            const std::string Said = MapName + KeyOf(*Best);
            if (NoPathSaid.insert(Said).second)
            {
                ANavigationPoint* End = ReachedNear(PlaceOf(Best->Target));
                GLog->Logf(TEXT("AT: drive nopath to %s: %d nodes reached, the nearest %s at %.0f,%.0f,%.0f is %.0f off"), KeyOf(*Best).c_str(), (INT)Reached.size(), End ? End->GetName() : "none",
                           End ? End->Location.X : 0.f, End ? End->Location.Y : 0.f, End ? End->Location.Z : 0.f, End ? Off(End, PlaceOf(Best->Target)) : -1.f);
                // the walk starts nowhere, or next to nowhere: what Flood asked of the nodes by the player, the nearest
                // first, and why the links out of what it reached were not taken
                if (Reached.size() < 3)
                {
                    for (const auto& Item : Reached)
                        for (INT j = 0; j < Item.first->PathList.Num(); j++)
                        {
                            UReachSpec* Spec = Item.first->PathList[j];
                            if (!Spec || !Spec->End)
                                continue;
                            GLog->Logf(TEXT("AT: drive nowhere: reached %s, its link to %s flags 0x%x: end blocked %d, end radius %.0f, jump %d, may travel %d"), Item.first->GetName(),
                                       Spec->End->GetName(), Spec->reachFlags, (INT)Spec->End->bBlocked, Spec->End->CollisionRadius, (INT)Spec->bJump,
                                       (INT)Spec->CanPawnTravelLink(Player));
                        }
                    ANavigationPoint* Anchor = Player->GetAnchor();
                    GLog->Logf(TEXT("AT: drive nowhere at %.0f,%.0f,%.0f physics %d base %s, anchor %s"), Player->Location.X, Player->Location.Y, Player->Location.Z,
                               (INT)Player->Physics, Player->Base ? Player->Base->GetName() : "none", Anchor ? Anchor->GetName() : "none");
                    std::multimap<FLOAT, ANavigationPoint*> Near;
                    for (ANavigationPoint* Node = Level->GetLevelInfo()->NavigationPointList; Node; Node = Node->nextNavigationPoint)
                        Near.insert({(Node->Location - Player->Location).Size(), Node});
                    INT Shown = 0;
                    for (const auto& Item : Near)
                    {
                        if (++Shown > 8)
                            break;
                        ANavigationPoint* Node = Item.second;
                        FCheckResult Hit(1.f);
                        Level->SingleLineCheck(Hit, Player, Node->Location, Player->Location, 0x86, FVector(8.f, 8.f, 8.f));
                        // Flood seeds from those under 1500 by its measure, with links, in sight
                        const FLOAT Measure = Item.first + 2.f * fabsf(Node->Location.Z - Player->Location.Z);
                        GLog->Logf(TEXT("AT: drive nowhere: %s (%s) %.0f away (measure %.0f), %.0f below, links %d, blocked %d, line %s%s, reached %d"), Node->GetName(),
                                   Node->GetClass()->GetName(), Item.first, Measure, Player->Location.Z - Node->Location.Z, Node->PathList.Num(), (INT)Node->bBlocked,
                                   Hit.Actor && Hit.Actor != Node ? "blocked by " : "clear", Hit.Actor && Hit.Actor != Node ? Hit.Actor->GetName() : "", (INT)Reached.count(Node));
                    }
                }
                // what could be worked, and why it was not
                for (INT i = 0; i < Level->Actors.Num(); i++)
                {
                    AActor* Actor = Level->Actors[i];
                    if (!Actor || Actor->bDeleteMe || !(Is(Actor, "SquadMarker") || Is(Actor, "ActivateItem") || Is(Actor, "UseTrigger")) || (Actor->Location - Player->Location).Size() > 4000.f)
                        continue;
                    ANavigationPoint* By = ReachedNear(Actor->Location);
                    GLog->Logf(TEXT("AT: drive workable %s at %.0f,%.0f,%.0f state=%s usable=%d done=%d off=%.0f"), Describe(Actor).c_str(), Actor->Location.X, Actor->Location.Y, Actor->Location.Z,
                               StateOf(Actor), BoolOf(Actor, TEXT("bIsUsable")), (INT)Done.count(Actor), By ? Off(By, Actor->Location) : -1.f);
                }
                // the shut nodes at the edge of what it can reach
                INT Shown = 0;
                for (const auto& Item : Reached)
                {
                    for (INT i = 0; i < Item.first->PathList.Num() && Shown < 8; i++)
                    {
                        ANavigationPoint* Next = Item.first->PathList[i] ? Item.first->PathList[i]->End : nullptr;
                        if (!Next || Reached.count(Next) || Is(Next, "FlyPoint"))
                            continue;
                        Shown++;
                        GLog->Logf(TEXT("AT: drive edge %s to %s %s at %.0f,%.0f,%.0f blocked=%d tag=%s"), Item.first->GetName(), Next->GetClass()->GetName(), Next->GetName(), Next->Location.X,
                                   Next->Location.Y, Next->Location.Z, (INT)Next->bBlocked, *Next->Tag);
                    }
                }
            }
        }
        if (!bSame)
            SetGoal(*Best, BestCost, bDest ? DestName : "none");
    }

    void SetGoal(const FGoal& New, FLOAT BestCost, const std::string& DestName)
    {
        Goal = New;
        // what the squad can work through a marker is ordered there, but for the bacta the player itself needs
        if (Goal.Kind == FGoal::Use && Is(Goal.Target, "ActivateItem") && !Is(Goal.Target, "BactaDispenser") && Orderable(Goal.Target->SquadMarker) && !Done.count(Goal.Target->SquadMarker))
            Goal.Target = Goal.Target->SquadMarker;
        GoalKey = KeyOf(Goal);
        GoalSince = GoalBestTime = StuckSince = Now;
        GoalBest = 1e10f;
        GoalTeleports = 0;
        AimTurn = 0;
        UseSince = FightFirst = FoughtFor = HandsAt = 0.0;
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
                   BestCost, DestName.c_str(), Goal.Why.c_str());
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
        bClimbs = false;
        NodeBest = 1e10f;
        NodeSince = Now;
        ReachedAt = -1.0;
        ANavigationPoint* End = (Dest - Player->Location).Size() < 200.f ? nullptr : ReachedNear(Dest);
        // no path reaches the goal: as far as the links go towards it, which may open what blocks the rest on the way,
        // and the goal is looked at again from there
        if (End && bGoalNoPath)
        {
            if (ANavigationPoint* Along = LinksLeadNear(Dest))
            {
                if (Along != End && NoSightSaid.insert(GoalKey + "/links").second)
                    GLog->Logf(TEXT("AT: drive no path to %s: as far as the links go, to %s rather than %s"), GoalKey.c_str(), Along->GetName(), End->GetName());
                End = Along;
            }
            // and no chain of links leads there either: not back to a node that leaves the player further from the goal
            // than it already is, but straight on (RAS_01B's start corridor, where the only node is the player start)
            else if (Off(End, Dest) > Dist2D(Player->Location, Dest) + 3.f * fabsf(Player->Location.Z - Dest.Z))
            {
                if (NoSightSaid.insert(GoalKey + "/straight").second)
                    GLog->Logf(TEXT("AT: drive no path to %s and no links towards it: straight on, not back to %s"), GoalKey.c_str(), End->GetName());
                End = nullptr;
            }
        }
        // where the paths end short of an exit the game's own icon shows the way out: over crates that only a player
        // climbs (yyy_06b). from a node with a clear way at the height of a jump to a place before it, from where one more
        // jump is enough
        FVector Sign(0.f, 0.f, 0.f), Before(0.f, 0.f, 0.f);
        if (Goal.Kind == FGoal::Exit && End && Off(End, Dest) > 700.f)
        {
            for (INT i = 0; i < Level->Actors.Num(); i++)
            {
                AActor* Icon = Level->Actors[i];
                if (!Icon || Icon->bDeleteMe || Icon->bHidden || !Is(Icon, "EndLevelIconProp") || (Icon->Location - Dest).Size() > 2500.f)
                    continue;
                FLOAT Nearest = 1200.f;
                for (const auto& Item : Reached)
                {
                    const FVector From = Item.first->Location + FVector(0.f, 0.f, 90.f);
                    const FLOAT D = Dist2D(From, Icon->Location);
                    if (D >= Nearest || fabsf(From.Z - Icon->Location.Z) > 300.f)
                        continue;
                    const FVector At(Icon->Location.X, Icon->Location.Y, From.Z);
                    FCheckResult Hit(1.f);
                    Level->SingleLineCheck(Hit, Player, At - FVector(0.f, 0.f, 250.f), At, 0x86, FVector(20.f, 20.f, 2.f));
                    const FLOAT Top = Hit.Location.Z;
                    Level->SingleLineCheck(Hit, Player, From - FVector(0.f, 0.f, 250.f), From, 0x86, FVector(20.f, 20.f, 2.f));
                    const FLOAT Floor = Hit.Location.Z;
                    for (INT k = 0; k < 48; k++)
                    {
                        const FVector Front = At + FRotator(0, (k % 16) * 4096, 0).Vector() * (150.f + 50.f * static_cast<FLOAT>(k / 16));
                        Level->SingleLineCheck(Hit, Player, Front - FVector(0.f, 0.f, 250.f), Front, 0x86, FVector(20.f, 20.f, 2.f));
                        if (!Hit.Actor || Hit.Location.Z < Top - 105.f || Hit.Location.Z > Floor + 105.f)
                            continue;
                        Level->SingleLineCheck(Hit, Player, At, Front, 0x86, FVector(20.f, 20.f, 20.f));
                        if (Hit.Actor && Hit.Actor != Icon)
                            continue;
                        Level->SingleLineCheck(Hit, Player, Front, From, 0x86, FVector(20.f, 20.f, 20.f));
                        if (Hit.Actor && Hit.Actor != Icon)
                            continue;
                        Nearest = D;
                        End = Item.first;
                        Before = FVector(Front.X, Front.Y, Item.first->Location.Z);
                        Sign = FVector(At.X, At.Y, Item.first->Location.Z);
                        break;
                    }
                }
            }
            if (!Sign.IsZero() && NoSightSaid.insert(GoalKey + "/sign").second)
                GLog->Logf(TEXT("AT: drive the way out's sign is at %.0f,%.0f, reached from %s by %.0f,%.0f"), Sign.X, Sign.Y, End->GetName(), Before.X, Before.Y);
            // once past it, or on the way over, not back to the node
            if (!Sign.IsZero() && Dist2D(Sign, Player->Location) < Dist2D(Sign, End->Location) - 50.f)
                End = nullptr;
        }
        for (ANavigationPoint* Node = End; Node;)
        {
            Route.insert(Route.begin(), Node->Location);
            UReachSpec* By = Reached[Node].By;
            Node = By ? By->Start : nullptr;
        }
        // the first node may be behind the player when the second is already in reach
        if (Now >= TightUntil && Route.size() > 1 && Dist2D(Route[1], Player->Location) < Dist2D(Route[1], Route[0]) && fabsf(Route[1].Z - Player->Location.Z) < 60.f)
        {
            FCheckResult Hit(1.f);
            Level->SingleLineCheck(Hit, Player, Route[1], Player->Location, 0x86, FVector(20.f, 20.f, 20.f));
            if (!Hit.Actor)
                Route.erase(Route.begin());
        }
        if (!Sign.IsZero() && Dist2D(Sign, Dest) < Dist2D(Player->Location, Dest) + 50.f)
        {
            // it may be a narrow gap: no corner is cut
            TightUntil = Now + 3.0;
            bClimbs = Dist2D(Player->Location, Sign) < 700.f;
            if (End || Dist2D(Player->Location, Sign) > 100.f)
                Route.push_back(Before);
            Route.push_back(Sign);
        }
        Route.push_back(Dest);
    }

    // turns the view as a player's mouse does: a gun's kick springs back to where the view was when it began, and that
    // moves along with the mouse (APlayerController::UpdateRotation). Left behind, it draws every shot off by degrees.
    // What the kick added since the last frame is held against, as a player does in a long burst
    FRotator Looked = FRotator(0, 0, 0);
    double LookedAt = 0.0;
    void Look(const FRotator& View)
    {
        FRotator Set = View;
        AWeapon* Gun = Player ? Player->Weapon : nullptr;
        if (Gun && Gun->bApplyKick)
        {
            const INT Pitch = static_cast<SWORD>(PC->Rotation.Pitch - Looked.Pitch), Yaw = static_cast<SWORD>(PC->Rotation.Yaw - Looked.Yaw);
            if (Now - LookedAt < 0.2 && Abs(Pitch) < 1000 && Abs(Yaw) < 1000)
            {
                Set.Pitch -= Pitch;
                Set.Yaw -= Yaw;
            }
            Gun->InitRotation = View;
        }
        PC->SetRotation(Set);
        Looked = Set;
        LookedAt = Now;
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
        // never over the edge of a chasm: what is wanted may be on the other side, or hang over it. a drop is taken only
        // where the way goes down as far
        const FVector Ahead = Player->Location + Dir.SafeNormal() * 90.f;
        if (Player->Physics == 1 /* walking */ && !Grounded(Ahead, Clamp(Player->Location.Z - Dest.Z + 400.f, 700.f, 3000.f)) && Grounded(Player->Location, 200.f))
        {
            Stop();
            return;
        }
        const FLOAT Forward = cosf(Yaw), Right = sinf(Yaw);
        Key(KEY_Forward, Forward > 0.38f);
        Key(KEY_Back, Forward < -0.38f);
        Key(KEY_Right, Right > 0.38f);
        Key(KEY_Left, Right < -0.38f);
    }

    void Stop() { Key(KEY_Forward, false), Key(KEY_Back, false), Key(KEY_Left, false), Key(KEY_Right, false); }

    // a volume that blocks the player and overlaps its cylinder at a spot: FarMoveActor does not test volumes. On
    // geo_05a three thin ones that block players make the cage of the last lift, and a player put at the centre of the
    // trigger on its pod stood in the east one, so the pod, rising, could not carry it and went back down
    // (Mover.EncroachingOn)
    AActor* VolumeAt(const FVector& At)
    {
        const FVector Extent(Player->CollisionRadius, Player->CollisionRadius, Player->CollisionHeight);
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            FCheckResult Hit(1.f);
            if (Actor && !Actor->bDeleteMe && Actor->IsAVolume() && Actor->bCollideActors && Actor->bBlockPlayers && Actor->GetPrimitive() &&
                !Actor->GetPrimitive()->PointCheck(Hit, Actor, At, Extent, 0))
                return Actor;
        }
        return nullptr;
    }

    // a spot refused (SetLocation fails where the player would not fit) is only counted; the one taken is logged
    bool Teleport(const FVector& Where)
    {
        const bool bPlaced = Place(Player, Where);
        if (bPlaced)
            GLog->Logf(TEXT("AT: drive teleported to %.0f,%.0f,%.0f after %d refused, now at %.0f,%.0f,%.0f"), Where.X, Where.Y, Where.Z + 40.f, TeleportsRefused,
                       Player->Location.X, Player->Location.Y, Player->Location.Z);
        if (!bPlaced)
        {
            // why FarMoveActor refused the spot: the world geometry FindSpot tests (and whether it could shift the box
            // clear), or, if a test move passes, a pawn or mover it would encroach; and what the lines up and down hit
            const FVector At = Where + FVector(0, 0, 40.f);
            const FVector Extent(Player->CollisionRadius, Player->CollisionRadius, Player->CollisionHeight);
            FCheckResult World(1.f), Up(1.f), Down(1.f);
            const bool bWorld = Level->EncroachingWorldGeometry(World, At, Extent, 0, Level->GetLevelInfo()) != 0;
            const FVector Was = Player->Location;
            const bool bTestMove = Level->FarMoveActor(Player, At, 1, 0, 0) != 0;
            if (Player->Location != Was)
                Level->FarMoveActor(Player, Was, 0, 1, 0);
            Level->SingleLineCheck(Up, Player, At + FVector(0, 0, 1000.f), At, 0x86, FVector(0.f, 0.f, 0.f));
            Level->SingleLineCheck(Down, Player, At - FVector(0, 0, 1000.f), At, 0x86, FVector(0.f, 0.f, 0.f));
            GLog->Logf(TEXT("AT: drive teleport refused at %.0f,%.0f,%.0f: world %s, test move %s, up %s %.0f, down %s %.0f (half height %.0f)"), At.X, At.Y, At.Z,
                       bWorld ? (World.Actor ? World.Actor->GetName() : TEXT("BSP")) : TEXT("clear"), bTestMove ? TEXT("passes (a pawn or mover in the way)") : TEXT("fails"),
                       Up.Actor ? Up.Actor->GetName() : TEXT("none"), Up.Time * 1000.f, Down.Actor ? Down.Actor->GetName() : TEXT("none"), Down.Time * 1000.f, Player->CollisionHeight);
        }
        TeleportsRefused = bPlaced ? 0 : TeleportsRefused + 1;
        return bPlaced;
    }

    static bool Place(APawn* Pawn, const FVector& Where)
    {
        struct
        {
            FVector Location;
            UBOOL bNoCheck;
            UBOOL ReturnValue;
        } Parms = {Where + FVector(0, 0, 40.f), 0, 0};
        Pawn->ProcessEvent(Pawn->FindFunctionChecked(FName(TEXT("SetLocation"), FNAME_Intrinsic)), &Parms);
        Pawn->Velocity = FVector(0, 0, 0);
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
    // height, its middle first, then rings out to its edge. A wide trigger's middle can hang over a drop. The ring at the
    // edge is geo_04d's: there the ring inside it puts the player against a thin wall at the back of the exit lift, and
    // the lift goes up without it
    bool TeleportInto(AActor* Target)
    {
        const FLOAT Top = Target->CollisionHeight + Player->CollisionHeight + 20.f;
        const FLOAT Depth = Top + Target->CollisionHeight;
        // a spot clear of the volumes that block players first, and one inside them only if there is no other (GEO_04D's
        // exit lift is set off from inside one)
        for (INT Pass = 0; Pass < 2; Pass++)
            for (INT Ring = 0; Ring <= 4; Ring++)
            {
                const FLOAT Out = Target->CollisionRadius * 0.25f * Ring;
                for (INT Angle = 0; Angle < (Ring ? 8 : 1); Angle++)
                {
                    const FVector Spot = Target->Location + FVector(cosf(Angle * 0.785398f) * Out, sinf(Angle * 0.785398f) * Out, Top);
                    if (!Grounded(Spot, Depth))
                        continue;
                    if (AActor* Volume = Pass == 0 ? VolumeAt(Spot + FVector(0, 0, 40.f)) : nullptr)
                    {
                        GLog->Logf(TEXT("AT: drive teleport spot %.0f,%.0f,%.0f put off: inside %s, which blocks players"), Spot.X, Spot.Y, Spot.Z + 40.f, Volume->GetName());
                        continue;
                    }
                    if (Teleport(Spot))
                        return true;
                }
            }
        return TeleportNear(Target);
    }

    // AIWHA_AUTOPILOT_MORTAL=1 leaves god mode off, for a stretch in which the player can be downed and revived
    static bool Mortal()
    {
        const char* Value = getenv("AIWHA_AUTOPILOT_MORTAL");
        return Value && *Value && *Value != '0';
    }

    // without god mode the player that is down has the helmet's menu: it asks the squad to revive it (the second
    // entry), with the arrow keys and Enter, and again after a while if nobody came
    double DownSince = 0.0;
    void AskForRevive()
    {
        if (!DownSince)
            DownSince = Now;
        const double Turn = fmod(Now - DownSince, 15.0);
        const bool bMenu = !strcmp(StateOf(PC), "CtrlIncapacitated") && PC->Helmet && Turn > 3.0 && Turn < 5.0;
        const INT Item = bMenu ? PC->Helmet->IncapMenuSelectedItem : 1;
        const bool bPress = fmod(Now, 0.4) < 0.2;
        Key(KEY_ArrowDown, bMenu && Item < 1 && bPress);
        Key(KEY_ArrowUp, bMenu && Item > 1 && bPress);
        const bool bEnter = bMenu && Item == 1 && Turn > 4.5;
        if (bEnter && !Held[KEY_Enter])
            GLog->Logf(TEXT("AT: drive asks to be revived, down for %.0f s, squad %s"), Now - DownSince, NoneUp() ? TEXT("all down") : TEXT("up"));
        Key(KEY_Enter, bEnter);
    }

    // a bacta dispenser a player that is hurt would go to
    AActor* Bacta()
    {
        if (!Mortal() || Player->Health > Player->MaxHealth * (Goal.Kind == FGoal::Use && Is(Goal.Target, "BactaDispenser") ? 0.95f : 0.5f))
            return nullptr;
        AActor* Best = nullptr;
        FLOAT BestCost = 4000.f;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || Actor->bHidden || !Is(Actor, "BactaDispenser") || BoolOf(Actor, TEXT("bIsUsable")) != 1 || !PathLeads(PlaceOf(Actor)))
                continue;
            const FLOAT Cost = WalkCost(PlaceOf(Actor));
            if (Cost < BestCost)
            {
                BestCost = Cost;
                Best = Actor;
            }
        }
        return Best;
    }

    // without god mode a player whose shields are gone steps out of the line of fire until they are back: to the nearest
    // path node that no enemy in sight of the player can see
    std::vector<FVector> CoverWay;
    size_t CoverStep = 0;
    double CoverSince = 0.0, NextCover = 0.0;
    FLOAT CoverHas = 0.f;

    bool TakeCover(const FRotator& View)
    {
        const FLOAT Has = Player->Health + Player->Shields;
        const bool bHit = Has < CoverHas - 0.5f;
        CoverHas = Has;
        if (!CoverSince && bHit && Player->Shields <= 0.f && Now >= NextCover && Player->Physics == 1 /* walking */)
        {
            NextCover = Now + 2.0;
            std::vector<FVector> Eyes;
            for (INT i = 0; i < Level->Actors.Num(); i++)
            {
                APawn* Foe = Cast<APawn>(Level->Actors[i]);
                if (Foe && !Foe->bDeleteMe && !Foe->bHidden && Foe->Health > 0.f && IsEnemy(Foe) && (Foe->Location - Player->Location).Size() < 6000.f && CanSee(Foe, Foe->Location))
                    Eyes.push_back(Foe->Location + FVector(0, 0, Foe->BaseEyeHeight));
            }
            if (Eyes.empty())
                return false;
            Flood();
            ANavigationPoint* Best = nullptr;
            FLOAT BestCost = 1800.f;
            for (const auto& Item : Reached)
            {
                if (Item.second.Cost >= BestCost || Is(Item.first, "Door") || Is(Item.first, "LiftCenter"))
                    continue;
                bool bSeen = false;
                for (const FVector& From : Eyes)
                {
                    FCheckResult Hit(1.f);
                    bSeen = bSeen || Level->SingleLineCheck(Hit, Player, Item.first->Location, From, 0x86, FVector(0.f, 0.f, 0.f));
                }
                if (bSeen)
                    continue;
                Best = Item.first;
                BestCost = Item.second.Cost;
            }
            if (!Best)
                return false;
            CoverWay.clear();
            CoverStep = 0;
            for (ANavigationPoint* Node = Best; Node;)
            {
                CoverWay.insert(CoverWay.begin(), Node->Location);
                UReachSpec* By = Reached[Node].By;
                Node = By ? By->Start : nullptr;
            }
            CoverSince = Now;
            GLog->Logf(TEXT("AT: drive cover at %s, %.0f away, from %d enemies, health=%.0f"), Best->GetName(), BestCost, (INT)Eyes.size(), Player->Health);
        }
        if (!CoverSince)
            return false;
        const double Held = Now - CoverSince;
        if (Player->Shields >= 0.95f * Player->MaxShields || Held > 15.0)
        {
            GLog->Logf(TEXT("AT: drive out of cover after %.0f s, health=%.0f shields=%.0f"), Held, Player->Health, Player->Shields);
            CoverSince = 0.0;
            NextCover = Now + 4.0;
            Route.clear();
            NextRoute = 0.0;
            return false;
        }
        GoalBestTime += Now - LastClock;
        UseSince = 0.0;
        Key(KEY_Use, false);
        Key(KEY_Jump, false);
        while (CoverStep < CoverWay.size() && Dist2D(CoverWay[CoverStep], Player->Location) < 60.f)
            CoverStep++;
        Look(FRotator(View.Pitch, View.Yaw, 0));
        if (CoverStep < CoverWay.size())
            Steer(CoverWay[CoverStep], View);
        else
            Stop();
        return true;
    }

    // what the player takes and what it and its squad deal, each minute
    struct
    {
        double Since = 0.0;
        FLOAT Last = 0.f, Taken = 0.f, Healed = 0.f, Dealt = 0.f, Squad = 0.f;
        INT Killed = 0, SquadKilled = 0;
        std::map<std::string, std::pair<INT, FLOAT>> By;
    } Tally;

    // the script keeps LastHitBy, and where that hit was, when a pawn hurts itself or nobody did (a fall, a volume): then
    // only the time of the last hit and its damage type are new
    FVector HitSpot = FVector(0.f, 0.f, 0.f);
    FLOAT HitTime = 0.f;
    bool bHitSelf = false;
    bool HitBySelf()
    {
        if (Player->LastHitLocalTime != HitTime)
        {
            bHitSelf = Player->LastHitLocation == HitSpot;
            HitTime = Player->LastHitLocalTime;
            HitSpot = Player->LastHitLocation;
        }
        return bHitSelf;
    }

    void WatchTally()
    {
        const FLOAT Has = Max(Player->Health, 0.f) + Max(Player->Shields, 0.f);
        if (!Tally.Since)
        {
            Tally.Since = Now;
            Tally.Last = Has;
        }
        (Has < Tally.Last ? Tally.Taken : Tally.Healed) += fabsf(Has - Tally.Last);
        if (Has < Tally.Last - 0.5f)
        {
            // whose hits they were, how many and how much together
            auto& Hits = Tally.By[HitBySelf() ? "itself or nobody" : Player->LastHitBy ? Player->LastHitBy->GetClass()->GetName() : "none"];
            Hits.first++;
            Hits.second += Tally.Last - Has;
        }
        Tally.Last = Has;
        if (Now - Tally.Since >= 60.0)
            SayTally(Now - Tally.Since);
    }

    void SayTally(double Seconds)
    {
        GLog->Logf(TEXT("AT: drive tally seconds=%.0f taken=%.0f regained=%.0f dealt=%.0f squad dealt=%.0f killed=%d squad killed=%d left=%.0f"), Seconds, Tally.Taken, Tally.Healed, Tally.Dealt, Tally.Squad,
                   Tally.Killed, Tally.SquadKilled, Tally.Last);
        for (const auto& Item : Tally.By)
            GLog->Logf(TEXT("AT: drive tally by %s hits=%d damage=%.0f"), Item.first.c_str(), Item.second.first, Item.second.second);
        Tally = {};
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
            if (D < BestDist && D > Target->CollisionRadius && Node->PathList.Num() && !Node->bBlocked && !Is(Node, "FlyingPathNode") && Grounded(Node->Location))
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

    static bool IsSet(AActor* Actor) { return Is(Actor, "DemolitionCharge") && !strcmp(StateOf(Actor), "Armed"); }

    AActor* SetCharge()
    {
        AActor* Best = nullptr;
        FLOAT BestDist = 3000.f;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || !IsSet(Actor) || Done.count(Actor) || Given.count(KeyOf({FGoal::Use, Actor, NAME_None, ""})))
                continue;
            const FLOAT D = (Actor->Location - Player->Location).Size();
            if (D < BestDist)
            {
                BestDist = D;
                Best = Actor;
            }
        }
        return Best;
    }

    // the demolition marker of the nearest droid dispenser that is at work, when the player can walk to it
    AActor* DispenserMarker()
    {
        AActor* Best = nullptr;
        FLOAT BestCost = 2500.f;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || !Is(Actor, "DroidDispenser") || strcmp(StateOf(Actor), "Online"))
                continue;
            AActor* Marker = Actor->SquadMarker;
            if (!Marker || !Orderable(Marker) || Done.count(Marker) || Given.count(KeyOf({FGoal::Use, Marker, NAME_None, ""})) || !PathLeads(Marker->Location))
                continue;
            const FLOAT Cost = WalkCost(Marker->Location);
            if (Cost < BestCost)
            {
                BestCost = Cost;
                Best = Marker;
            }
        }
        return Best;
    }

    // the player has a squad and every other member of it is down
    bool NoneUp()
    {
        bool bDown = false;
        for (INT i = 0; Player->Squad && i < Player->Squad->SquadMembers.Num(); i++)
        {
            APawn* Member = Player->Squad->SquadMembers[i].Pawn;
            if (!Member || Member == Player || Member->bDeleteMe)
                continue;
            if (!Member->IsIncapacitated())
                return false;
            bDown = true;
        }
        return bDown;
    }

    // the player was put somewhere: the squad, which would have walked with it, is put on the path nodes around it. An
    // order given there would otherwise wait for members that have no way to come
    void BringSquad()
    {
        std::vector<std::pair<FLOAT, ANavigationPoint*>> Nodes;
        for (ANavigationPoint* Node = Level->GetLevelInfo()->NavigationPointList; Node; Node = Node->nextNavigationPoint)
        {
            const FLOAT D = (Node->Location - Player->Location).Size();
            if (D > 100.f && D < 1500.f && fabsf(Node->Location.Z - Player->Location.Z) < 200.f && !Is(Node, "FlyPoint"))
                Nodes.push_back({D, Node});
        }
        std::sort(Nodes.begin(), Nodes.end());
        size_t At = 0;
        for (INT i = 0; Player->Squad && i < Player->Squad->SquadMembers.Num(); i++)
        {
            APawn* Member = Player->Squad->SquadMembers[i].Pawn;
            if (!Member || Member == Player || Member->bDeleteMe || (Member->Location - Player->Location).Size() < 1500.f)
                continue;
            while (At < Nodes.size() && !Place(Member, Nodes[At].second->Location))
                At++;
            At++;
        }
    }

    // a squad member holds a marker the player ordered it onto, a turret say
    bool OnMarker()
    {
        for (INT i = 0; Player->Squad && i < Player->Squad->SquadMembers.Num(); i++)
        {
            APawn* Member = Player->Squad->SquadMembers[i].Pawn;
            if (Member && Member != Player && !Member->bDeleteMe && Member->SquadMarker)
                return true;
        }
        return false;
    }

    // how far off the nearest squad member on its feet is, or 1e20 with none
    FLOAT NearestMate()
    {
        FLOAT Best = 1e20f;
        for (INT i = 0; Player->Squad && i < Player->Squad->SquadMembers.Num(); i++)
        {
            APawn* Member = Player->Squad->SquadMembers[i].Pawn;
            if (Member && Member != Player && !Member->bDeleteMe && !Member->IsIncapacitated())
                Best = Min(Best, (Member->Location - Player->Location).Size());
        }
        return Best;
    }

    // the nearest squad member that is down and not far off, or wherever it is once all of them are
    AActor* Downed()
    {
        AActor* Best = nullptr;
        FLOAT BestCost = NoneUp() ? 1e9f : 5000.f;
        for (INT i = 0; Player->Squad && i < Player->Squad->SquadMembers.Num(); i++)
        {
            APawn* Member = Player->Squad->SquadMembers[i].Pawn;
            if (!Member || Member == Player || Member->bDeleteMe || !Member->IsIncapacitated())
                continue;
            const FLOAT Cost = WalkCost(Member->Location);
            if (Cost < BestCost)
            {
                BestCost = Cost;
                Best = Member;
            }
        }
        return Best;
    }

    // an enemy that ten seconds of fire has not hurt stands behind something the sight check does not see, or out of
    // the weapon's reach: it is left alone for a while
    std::map<AActor*, double> Unhurt;
    std::map<AActor*, INT> Missed;
    AActor* ShotAt = nullptr;
    FLOAT ShotHealth = 0.f;
    double ShotSince = 0.0, HurtAt = 0.0, FoughtFor = 0.0;

    void WatchFire()
    {
        if (!Enemy)
            return;
        const FLOAT Health = static_cast<APawn*>(Enemy)->Health;
        if (Enemy != ShotAt || Health != ShotHealth)
        {
            if (Enemy == ShotAt && Health < ShotHealth)
            {
                HurtAt = Now;
                Unhurt.erase(Enemy);
                Missed.erase(Enemy);
            }
            ShotAt = Enemy;
            ShotHealth = Health;
            ShotSince = Now;
        }
        else if (Now - ShotSince > 10.0)
        {
            // the longer the more often it was so: with several of them it would shoot at one after the other for ever
            const INT Times = ++Missed[Enemy];
            Unhurt[Enemy] = Now + 20.0 * (1 << Min(Times - 1, 4));
            Enemy = nullptr;
            ShotAt = nullptr;
        }
    }

    // a weapon that is out: the blaster or the pistol when they have rounds, else the ammunition cheat, since the
    // player walks past what a person would pick up
    double NextWeapon = 0.0;

    INT RoundsFor(const char* Ammo)
    {
        for (AInventory* Item = Player->Inventory; Item; Item = Item->Inventory)
        {
            if (!strcmp(Item->GetClass()->GetName(), Ammo))
                if (INT* Amount = Field<INT>(Item, TEXT("AmmoAmount")))
                    return *Amount;
        }
        return -1;
    }

    // what takes much more than a blaster gives: known by the health it was first seen with
    std::set<AActor*> Tough, Big;
    bool IsTough(AActor* Actor)
    {
        if (static_cast<APawn*>(Actor)->Health > 250.f)
            Tough.insert(Actor);
        return Tough.count(Actor) != 0;
    }

    // from a tough enemy close by the player steps back, firing: near, it strikes, and the launcher needs the distance
    bool BackOff(AActor* From, const FRotator& View)
    {
        if (!From || !Is(From, "Pawn") || !IsTough(From) || Dist2D(From->Location, Player->Location) > 600.f)
            return false;
        if (Now >= NextSide)
        {
            NextSide = Now + 0.5;
            SideUntil = FindSide(Player->Location * 2.f - From->Location, true) ? Now + 0.6 : 0.0;
        }
        if (Now >= SideUntil)
            return false;
        Steer(Player->Location + SideDir * 200.f, View);
        return true;
    }

    // the blaster, or the anti-armour launcher against what takes much more than a blaster gives, when it is far enough
    // off. the game draws the pistol, which loads itself, when a weapon is out; without rounds for the blaster the
    // ammunition cheat stands in for what a person would have picked up on the way
    void WatchAmmo()
    {
        Key(KEY_Blaster, false);
        Key(KEY_AntiArmor, false);
        // the hand signal, a grenade and the like are held only for a moment
        if (Now < NextWeapon || !Player->Weapon || strncmp(Player->Weapon->GetClass()->GetName(), "DC1", 3))
            return;
        const char* Has = Player->Weapon->GetClass()->GetName();
        // a thing far off that the rifle has not broken in a few seconds takes the launcher too
        INT* Whole = !Enemy && PropShot && Goal.Target == PropShot && Goal.Kind == FGoal::Kill && Now - PropSince > 6.0 ? Field<INT>(PropShot, TEXT("Health")) : nullptr;
        const bool bHeavy = ((Enemy && IsTough(Enemy) && static_cast<APawn*>(Enemy)->Health > 100.f && RocketClear(Enemy)) || (Whole && *Whole > 100)) && RoundsFor("DC17mAntiArmorAmmo") > 0;
        if (!strcmp(Has, bHeavy ? "DC17mAntiArmor" : "DC17mBlaster") || RoundsFor(bHeavy ? "DC17mAntiArmorAmmo" : "DC17mBlasterAmmo") < 0)
            return;
        NextWeapon = Now + 3.0;
        Key(bHeavy ? KEY_AntiArmor : KEY_Blaster, true);
    }

    // a friend in the blast of a rocket at an enemy
    bool FriendBy(AActor* Foe)
    {
        auto In = [&](APawn* Friend) { return Friend && Friend != Player && Present(Friend) && (Friend->Location - Foe->Location).Size() < 350.f; };
        for (INT i = 0; Player->Squad && i < Player->Squad->SquadMembers.Num(); i++)
            if (In(Player->Squad->SquadMembers[i].Pawn))
                return true;
        return In(Ward);
    }

    // what the launcher's rocket takes from the player when it goes off that far away. the game's own numbers: the scripts
    // give 256 units, the pc's Properties package 800
    FLOAT RocketHurts(FLOAT Dist)
    {
        for (AInventory* Item = Player->Inventory; Item; Item = Item->Inventory)
        {
            const AAmmunition* Ammo = !strcmp(Item->GetClass()->GetName(), "DC17mAntiArmorAmmo") ? Cast<AAmmunition>(Item) : nullptr;
            const AProjectile* Shot = Ammo && Ammo->ProjectileClass ? Cast<AProjectile>(Ammo->ProjectileClass->GetDefaultObject()) : nullptr;
            if (Shot && Shot->DamageRadius > 0.f)
                return Shot->Damage * Clamp(1.f - (Dist - Player->CollisionRadius) / Shot->DamageRadius, 0.f, 1.f);
        }
        return 0.f;
    }

    // the rocket goes off out of the player's reach and its friends': not on a big body close by, nor on what stands just
    // beside the way to it. a player that can die does not give half of what it has left for a shot
    bool RocketClear(AActor* Foe)
    {
        auto Near = [&](FLOAT Dist) { return Dist < 400.f || (!PC->bGodMode && RocketHurts(Dist) * 2.f > Player->Health + Player->Shields); };
        if (Near((Foe->Location - Player->Location).Size() - Foe->CollisionRadius) || FriendBy(Foe))
            return false;
        FCheckResult Hit(1.f);
        const FVector From = Eye();
        Level->SingleLineCheck(Hit, Player, Foe->Location, From, 0x10bf, FVector(10.f, 10.f, 10.f));
        return !Hit.Actor || Hit.Actor == Foe || !Near((Hit.Location - From).Size());
    }

    AActor* PickEnemy()
    {
        AActor* Best = nullptr;
        FLOAT BestDist = 5000.f;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || !Is(Actor, "Pawn") || Actor->bHidden)
                continue;
            // what is after a friend that has to live counts as much nearer
            const FLOAT D = (Actor->Location - Player->Location).Size() * (Ward && After(Actor, Ward) ? 0.3f : 1.f);
            if (D >= BestDist || !IsEnemy(static_cast<APawn*>(Actor)) || !CanSee(Actor, Actor->Location))
                continue;
            auto Left = Unhurt.find(Actor);
            if (Left != Unhurt.end() && Now < Left->second)
                continue;
            BestDist = D;
            Best = Actor;
        }
        return Best;
    }

    // on a turret the mouse turns the turret and the view follows it. It turns, no faster than its own speed, towards
    // what the scripts want destroyed, the one the objective tracker shows first, or else towards the nearest enemy
    void ManTurret()
    {
        ATurret* Turret = Cast<ATurret>(PC->Machine);
        const FLOAT Delta = Clamp((FLOAT)(Now - LastTick), 0.f, 0.1f);
        LastTick = Now;
        Stop();
        if (!Turret)
            return;
        if (!TurretSince)
        {
            TurretSince = TurretIdle = Now;
            Mark = HarmedMark = nullptr;
            GLog->Logf(TEXT("AT: drive mounted %s"), Turret->GetName());
            Goal = FGoal();
            GoalKey.clear();
            Route.clear();
            UseSince = 0.0;
        }
        if (Mark && (!Present(Mark) || !Alive(Mark)))
            Mark = nullptr;
        if (Now >= NextThink)
        {
            NextThink = Now + 0.5;
            AActor* Next = nullptr;
            FVector Where;
            std::string What;
            const bool bShown = Destination(Where, What);
            FLOAT Best = 1e20f;
            for (const FGoal& G : Wanted())
            {
                const FLOAT D = (G.Target->Location - (bShown ? Where : Player->Location)).Size();
                if (G.Kind == FGoal::Kill && D < Best && CanSee(G.Target, SpotOn(G.Target)))
                {
                    Best = D;
                    Next = G.Target;
                }
            }
            if (!Next)
                Next = PickEnemy();
            if (Next != Mark && Next)
                GLog->Logf(TEXT("AT: drive turret %s at %s"), Turret->GetName(), Describe(Next).c_str());
            Mark = Next;
        }
        // a mark that takes no harm for a minute is nothing to shoot from here: the turret cannot hit it, or does it no
        // harm (on RAS_04C the walker's cannon hit the regulator once, and then nothing more for five minutes)
        if (Mark)
        {
            INT* PropHealth = Is(Mark, "Prop") ? Field<INT>(Mark, TEXT("Health")) : nullptr;
            const FLOAT Health = PropHealth ? static_cast<FLOAT>(*PropHealth) : Mark->IsA(APawn::StaticClass()) ? static_cast<APawn*>(Mark)->Health : 0.f;
            if (Mark != HarmedMark || Health < MarkHealth)
                MarkHarmedAt = Now;
            HarmedMark = Mark;
            MarkHealth = Health;
            if (Now - MarkHarmedAt > 60.0 && NoSightSaid.insert(std::string("unharmed ") + Mark->GetName()).second)
                GLog->Logf(TEXT("AT: drive turret %s does %s no harm in 60 s"), Turret->GetName(), Mark->GetName());
        }
        if (Mark && Now - MarkHarmedAt <= 60.0)
        {
            TurretIdle = Now;
            const FRotator Want = (SpotOn(Mark) - Eye()).Rotation();
            const auto Off = [](INT Angle) { return (FLOAT)(SWORD)(Angle & 65535); };
            const FLOAT Yaw = Off(Want.Yaw - PC->Rotation.Yaw), Pitch = Off(Want.Pitch - PC->Rotation.Pitch), Most = Turret->Speed * Delta;
            Turret->Yaw += (INT)Clamp(Yaw * 0.5f, -Most, Most);
            Turret->Pitch += (INT)Clamp(Pitch * 0.5f, -Most, Most);
            // pressed again each second: some guns fire once a press, as the launcher does
            Key(KEY_Fire, fabsf(Yaw) < 600.f && fabsf(Pitch) < 600.f && fmod(Now - TurretSince, 1.0) < 0.7);
            if (Now >= NextReport)
            {
                NextReport = Now + 10.0;
                INT* Health = Is(Mark, "Prop") ? Field<INT>(Mark, TEXT("Health")) : nullptr;
                GLog->Logf(TEXT("AT: drive turret t=%.0f off=%.0f,%.0f at %s health=%d"), Now - LevelStart, Yaw, Pitch, Mark->GetName(), Health ? *Health : 0);
            }
        }
        else
            Key(KEY_Fire, false);
        // nothing to shoot for a while: steps down, with the key that got it on, and leaves the turret be
        if (Now - TurretIdle > 20.0)
            Given[KeyOf({FGoal::Use, Turret, NAME_None, ""})] = Now;
        Key(KEY_Use, Now - TurretIdle > 20.0 && fmod(Now, 2.0) < 0.3);
    }

    // what each enemy has been through, so that a fallback can say why it was still alive. A pawn's address may be
    // another's later, and all that are spawned have one name: one that is dead or gone is forgotten at the next look
    struct FFoe
    {
        INT Look = 0;
        FLOAT First = 0.f, Health = 0.f;
        double Since = 0.0, HurtAt = 0.0, MovedAt = 0.0, SeenAt = 0.0;
        FVector At = FVector(0, 0, 0);
    };
    std::map<AActor*, FFoe> Foes;
    INT FoeLook = 0;
    double NextUnmet = 0.0;
    FVector StoodAt = FVector(0, 0, 0); // the last ground under the player
    double StoodTime = 0.0;
    INT Thinks = 0, AirThinks = 0; // looks at the level since the last status line, and those with the player in the air
    double HarmAt = 0.0; // when the player or its squad last hurt an enemy
    double HarmNearAt = 0.0, KillAt = 0.0; // and one within 1500 units of the player, and last killed one

    void WatchFoes()
    {
        FoeLook++;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            APawn* Foe = Cast<APawn>(Level->Actors[i]);
            if (!Foe || Foe->bDeleteMe || (!Foes.count(Foe) && (Foe->Health <= 0.f || !IsEnemy(Foe))))
                continue;
            FFoe& F = Foes[Foe];
            if (!F.Look)
            {
                F.First = F.Health = Foe->Health;
                F.Since = F.MovedAt = Now;
                F.At = Foe->Location;
            }
            F.Look = Foe->Health > 0.f ? FoeLook : -1;
            if (Foe->Health < F.Health)
            {
                F.HurtAt = Now;
                AActor** By = Field<AActor*>(Foe, TEXT("LastHitBy"));
                APawn* Hitter = By ? Cast<APawn>(*By) : nullptr;
                if (Hitter && (Hitter == Player || (Hitter->Squad && Hitter->Squad == Player->Squad)))
                {
                    HarmAt = Now;
                    if ((Foe->Location - Player->Location).Size() < 1500.f)
                        HarmNearAt = Now;
                    if (Foe->Health <= 0.f)
                        KillAt = Now;
                    (Hitter == Player ? Tally.Dealt : Tally.Squad) += F.Health - Max(Foe->Health, 0.f);
                    if (Foe->Health <= 0.f)
                        (Hitter == Player ? Tally.Killed : Tally.SquadKilled)++;
                }
            }
            F.Health = Foe->Health;
            if ((Foe->Location - F.At).Size() > 60.f)
            {
                F.At = Foe->Location;
                F.MovedAt = Now;
            }
            if (Foe->Health > 0.f && CanSee(Foe, Foe->Location))
                F.SeenAt = Now;
        }
        for (auto It = Foes.begin(); It != Foes.end();)
            It = It->second.Look == FoeLook ? std::next(It) : Foes.erase(It);
    }

    // a pawn that falls without moving hangs in the air: with its box stuck in something it never lands, and one that is
    // down is then never revived. Says once a minute what a step down meets
    std::map<AActor*, std::pair<FVector, double>> Hanging;
    void WatchHanging()
    {
        for (auto It = Hanging.begin(); It != Hanging.end();)
            It = Present(It->first) ? std::next(It) : Hanging.erase(It);
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            APawn* Pawn = Cast<APawn>(Level->Actors[i]);
            if (!Pawn || Pawn->bDeleteMe)
                continue;
            if (Pawn->Physics != 2 /* falling */ || (Hanging.count(Pawn) && (Hanging[Pawn].first - Pawn->Location).Size() > 8.f))
            {
                Hanging.erase(Pawn);
                continue;
            }
            auto& Hang = Hanging.insert({Pawn, {Pawn->Location, Now}}).first->second;
            if (Now - Hang.second < 5.0)
                continue;
            Hang.second = Now + 55.0;
            FCheckResult All(1.f), World(1.f);
            const FVector Box(Pawn->CollisionRadius, Pawn->CollisionRadius, Pawn->CollisionHeight), To = Pawn->Location - FVector(0, 0, 40.f);
            Level->SingleLineCheck(All, Pawn, To, Pawn->Location, 0x9f, Box);
            Level->SingleLineCheck(World, Pawn, To, Pawn->Location, 0x86, Box);
            GLog->Logf(TEXT("AT: drive hangs %s %s at %.0f,%.0f,%.0f down=%d speed=%.0f base=%s size=%.0fx%.0f collide=%d block=%d a step down meets %s time=%.2f normal=%.2f,%.2f,%.2f, of the world %s time=%.2f normal=%.2f,%.2f,%.2f"),
                       Pawn->GetClass()->GetName(), Pawn->GetName(), Pawn->Location.X, Pawn->Location.Y, Pawn->Location.Z, (INT)Pawn->IsIncapacitated(), Pawn->Velocity.Size(), Pawn->Base ? Pawn->Base->GetName() : "none",
                       Pawn->CollisionRadius, Pawn->CollisionHeight, (INT)Pawn->bCollideActors, (INT)Pawn->bBlockActors, Describe(All.Actor).c_str(), All.Time, All.Normal.X, All.Normal.Y, All.Normal.Z, Describe(World.Actor).c_str(),
                       World.Time, World.Normal.X, World.Normal.Y, World.Normal.Z);
        }
    }

    // who an enemy that a fallback deals with was, and what it was doing
    void Explain(APawn* Foe, const char* Verb, const std::string& Why)
    {
        auto Known = Foes.find(Foe);
        const FFoe F = Known != Foes.end() ? Known->second : FFoe();
        auto Ago = [&](double At) { return At > 0.0 ? std::to_string((INT)(Now - At)) + "s" : std::string("never"); };
        ANavigationPoint* End = ReachedNear(Foe->Location);
        GLog->Logf(TEXT("AT: drive %s %s %s (%s) at %.0f,%.0f,%.0f dist=%.0f dz=%.0f health=%.0f/%.0f known=%s hurt=%s moved=%s seen=%s walk=%.0f short=%.0f | %s"), Verb, Foe->GetClass()->GetName(), Foe->GetName(),
                   Why.c_str(), Foe->Location.X, Foe->Location.Y, Foe->Location.Z, (Foe->Location - Player->Location).Size(), Foe->Location.Z - Player->Location.Z, Foe->Health, F.First, Ago(F.Since).c_str(),
                   Ago(F.HurtAt).c_str(), Ago(F.MovedAt).c_str(), Ago(F.SeenAt).c_str(), WalkCost(Foe->Location), End ? Off(End, Foe->Location) : -1.f, *PortAiDescribe(Foe, Player));
    }

    // why walking did not do: before a teleport
    void ExplainTeleport(AActor* Target)
    {
        ANavigationPoint* End = ReachedNear(PlaceOf(Target));
        const FVector Next = RouteAt < Route.size() ? Route[RouteAt] : PlaceOf(Target);
        AActor* Block = BlockedBy(Next);
        std::string Mates;
        for (INT i = 0; Player->Squad && i < Player->Squad->SquadMembers.Num(); i++)
        {
            APawn* Member = Player->Squad->SquadMembers[i].Pawn;
            if (Member && Member != Player && !Member->bDeleteMe)
                Mates += std::string(" ") + Member->GetName() + (Member->IsIncapacitated() ? "/down/" : "/up/") + std::to_string((INT)(Member->Location - PlaceOf(Target)).Size());
        }
        GLog->Logf(TEXT("AT: drive halted %s in %s pos=%.0f,%.0f,%.0f goal at %.0f,%.0f,%.0f path=%d nodes=%d nearest=%s short=%.0f next=%.0f,%.0f,%.0f (%d of %d) block=%s enemy=%s since=%.0f squad%s"), GoalKey.c_str(), StateOf(Target),
                   Player->Location.X, Player->Location.Y, Player->Location.Z, Target->Location.X, Target->Location.Y, Target->Location.Z, (INT)!bGoalNoPath, (INT)Reached.size(), End ? End->GetName() : "none",
                   End ? Off(End, PlaceOf(Target)) : -1.f, Next.X, Next.Y, Next.Z, (INT)RouteAt, (INT)Route.size(), Block ? Block->GetName() : "none", Enemy ? Enemy->GetName() : "none", Now - GoalSince, Mates.c_str());
        if (Goal.Kind == FGoal::Kill && Is(Target, "Pawn"))
            Explain(static_cast<APawn*>(Target), "halted before", "seen " + std::to_string((INT)CanSee(Target, Target->Location)));
    }

    // what each squad member does while a marker waits for it, and who has the marker's turret
    void ExplainMates(AActor* Target, const char* Why)
    {
        AActor** Anchor = Is(Target, "SquadMarker") ? Field<AActor*>(Target, TEXT("Anchor")) : nullptr;
        ATurret* Turret = Anchor ? Cast<ATurret>(*Anchor) : nullptr;
        GLog->Logf(TEXT("AT: drive unmet %s (%s) state=%s action=%d after %.0f s, ordered %d%s"), Target->GetName(), Why, StateOf(Target), Is(Target, "SquadMarker") ? (INT)static_cast<ASquadMarker*>(Target)->eventCurrentMarkerAction() : -1,
                   Now - GoalSince, (INT)(MarkerPressAt > 0.0),
                   !Turret ? "" : (std::string(" gunner=") + (Turret->Gunner ? Turret->Gunner->GetName() : "none") + " reserved by " + (Turret->ReservedBy ? std::string(Turret->ReservedBy->GetName()) + (Alive(Turret->ReservedBy) ? " alive" : " dead") : "none")).c_str());
        for (INT i = 0; Player->Squad && i < Player->Squad->SquadMembers.Num(); i++)
        {
            APawn* Member = Player->Squad->SquadMembers[i].Pawn;
            if (Member && Member != Player && !Member->bDeleteMe)
                GLog->Logf(TEXT("AT: drive mate %s at %.0f,%.0f,%.0f, %.0f from it, health=%.0f down=%d | %s"), Member->GetName(), Member->Location.X, Member->Location.Y, Member->Location.Z, (Member->Location - Target->Location).Size(),
                           Member->Health, (INT)Member->IsIncapacitated(), *PortAiDescribe(Member, Player));
        }
    }

    // nothing moves: no wait of a script has ended for so long, and no enemy was hurt by the player or the squad for a
    // while either. A fight that goes on is headway, but not for ever: a dispenser may go on making droids
    bool NoHeadway(double After) { return Now - LastProgress > 3.0 * After || (Now - LastProgress > After && Now - HarmAt > 45.0); }

    // whether a way out can be walked to
    bool WayOut(const std::vector<FGoal>& Goals)
    {
        for (const FGoal& G : Goals)
            if (G.Kind == FGoal::Exit && ComesNear(G))
                return true;
        return false;
    }

    // an enemy that most of a minute of going after it does not bring in sight is left when the way out is open: it may
    // stand behind something the paths know nothing of, as those outside the ramp that shuts behind the squad on yyy_01b
    std::map<AActor*, double> Sought;

    void SeekFoe()
    {
        if (Goal.Kind != FGoal::Kill || !Is(Goal.Target, "Pawn") || !Alive(Goal.Target))
            return;
        double& For = Sought[Goal.Target];
        For = CanSee(Goal.Target, Goal.Target->Location) ? 0.0 : For + 0.5;
        if (For < 45.0 || !WayOut(Wanted()))
            return;
        Explain(static_cast<APawn*>(Goal.Target), "leaves", "not in sight after 45 s");
        For = 0.0;
        GiveUp("not to be found, and the way out is open");
    }

    void KillWaitedEnemies()
    {
        static UClass* Damage = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("DamageType"), 0));
        INT Count = 0, Props = 0;
        auto Kill = [&](AActor* Target, const std::string& Why)
        {
            if (Is(Target, "Pawn"))
                Explain(static_cast<APawn*>(Target), "killed", Why);
            else
                GLog->Logf(TEXT("AT: drive killed %s %s (%s) at %.0f,%.0f,%.0f dist=%.0f state=%s sight=%d walk=%.0f"), Target->GetClass()->GetName(), Target->GetName(), Why.c_str(), Target->Location.X, Target->Location.Y,
                           Target->Location.Z, (Target->Location - Player->Location).Size(), StateOf(Target), (INT)CanSee(Target, SpotOn(Target)), WalkCost(PlaceOf(Target)));
            Target->eventTakeDamage(1000000.f, Player, Target->Location, FVector(0, 0, 0), Damage, NAME_None);
            (Is(Target, "Pawn") ? Count : Props)++;
            if (Alive(Target))
            {
                INT* PropHealth = Is(Target, "Prop") ? Field<INT>(Target, TEXT("Health")) : nullptr;
                GLog->Logf(TEXT("AT: drive kill left %s whole: state %s health %d"), Target->GetName(), StateOf(Target), PropHealth ? *PropHealth : (Is(Target, "Pawn") ? (INT)static_cast<APawn*>(Target)->Health : -1));
            }
        };
        // one the player has not met is left alone: it may sit behind a door that is still shut, waiting to be woken
        auto Met = [&](AActor* Actor)
        {
            auto Known = Foes.find(Actor);
            return !Is(Actor, "Pawn") || Actor == Goal.Target || Now - LastProgress > 3.0 * KillAfter || (Known != Foes.end() && Known->second.SeenAt > 0.0 && Now - Known->second.SeenAt < 60.0);
        };
        // and a thing to shoot is let be while the way out can be walked to: the map does not need it
        const std::vector<FGoal> All = Wanted();
        const bool bWayOut = WayOut(All);
        for (const FGoal& G : All)
        {
            if (G.Kind == FGoal::Kill && Alive(G.Target) && Met(G.Target) && (Is(G.Target, "Pawn") || !bWayOut))
                Kill(G.Target, G.Why);
        }
        // a squad that is shot at breaks off a marker again and again: what is around it goes too
        if (Goal.Kind == FGoal::Use && (Is(Goal.Target, "SquadMarker") || Is(Goal.Target, "ActivateItem")))
        {
            for (INT i = 0; i < Level->Actors.Num(); i++)
            {
                AActor* Actor = Level->Actors[i];
                if (!Actor || Actor->bDeleteMe || Actor->bHidden || !Is(Actor, "Pawn") || !IsEnemy(static_cast<APawn*>(Actor)) || (Actor->Location - Goal.Target->Location).Size() > 2500.f || !Met(Actor))
                    continue;
                Kill(Actor, "round " + GoalKey + "/" + StateOf(Goal.Target));
            }
        }
        if (Count || Props)
            Fallback("kill", std::to_string(Count) + " enemies and " + std::to_string(Props) + " things, goal " + (GoalKey.empty() ? "none" : GoalKey));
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
        // the map's own clock, so a run with AIWHA_FIXED_STEP plays the same map in less real time. a map started again
        // (a load, or a new level where the last one was in memory) turns it back. A map opened again has the last
        // one's name, and now and then its level is allocated where the last one was: the engine's count of loads
        // tells a new level (UnGame.cpp)
        const double Clock = InLevel->GetLevelInfo()->TimeSeconds;
        const bool bAgain = Clock < Now;
        LastClock = Now;
        Now = Clock;
        if (InLevel != Level || bAgain || GPortLevelLoads != LevelLoad || MapName != InLevel->GetOuter()->GetName())
            Begin(InLevel);
        PC = Viewport->Actor;
        Player = PC ? PC->Pawn : nullptr;
        // the player going down is a finding: what hit it last, and where it stood
        if (Player && (Player->Health <= 0.f || Player->bIncapacitated) != bWasDown)
        {
            bWasDown = !bWasDown;
            UObject** Type = Field<UObject*>(Player, TEXT("LastHitDamageType"));
            GLog->Logf(TEXT("AT: drive player %s health=%.1f god=%d hit=%s by=%s physics=%d volume=%s base=%s at %.0f,%.0f,%.0f"), bWasDown ? TEXT("down") : TEXT("up"),
                       Player->Health, (INT)PC->bGodMode, Type && *Type ? (*Type)->GetName() : TEXT("none"), HitBySelf() ? TEXT("itself or nobody") : Player->LastHitBy ? Player->LastHitBy->GetName() : TEXT("none"),
                       (INT)Player->Physics, Player->CurrentPhysicsVolume ? Player->CurrentPhysicsVolume->GetName() : TEXT("none"), Player->Base ? Player->Base->GetName() : TEXT("none"),
                       Player->Location.X, Player->Location.Y, Player->Location.Z);
        }
        if (Player)
            WatchTally();
        if (Mortal() && Player && Player->bIncapacitated)
        {
            // the time on the ground is not time without headway
            const double Lain = LainAt > 0.0 ? Now - LainAt : 0.0;
            LainAt = Now;
            for (double* Since : {&GoalSince, &GoalBestTime, &StuckSince, &NodeSince, &LastProgress})
                *Since += Lain;
            const bool bAsk = Player->Health < 1.f;
            Stop();
            Key(KEY_Fire, false);
            Key(KEY_Use, false);
            if (bAsk)
                AskForRevive();
            return;
        }
        LainAt = 0.0;
        if (DownSince > 0.0)
        {
            DownSince = 0.0;
            ReleaseAll();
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
            if (!PC->bGodMode && !Mortal())
                Viewport->Exec(TEXT("TheMatulaakLives"), *GLog);
            GLog->Logf(TEXT("AT: drive god=%d"), (INT)PC->bGodMode);
        }
        // the game's own scripts take god mode away again: ACTION_MakeInvulnerable with bMakeGod false, and the end of
        // being revived (the incapacitated state's EndState clears it). It is given back, as a player with the cheat on
        // would type it again
        else if (Now >= NextGodCheck)
        {
            NextGodCheck = Now + 0.5;
            if (!PC->bGodMode && !Mortal())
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
                    Fallback("ammo", Gun->GetClass()->GetName());
                    GLog->Logf(TEXT("AT: drive ammo %s %d/%d holding %s"), Gun->GetClass()->GetName(), Ammo->AmmoAmount, Ammo->MaxAmmo,
                               Player->Weapon ? Player->Weapon->GetClass()->GetName() : TEXT("none"));
                    Viewport->Exec(TEXT("Fierfek"), *GLog);
                    if (Player->Weapon && Player->Weapon->AmmoType && Player->Weapon->AmmoType->bIsRecharge)
                        Viewport->Exec(*FString::Printf(TEXT("SwitchWeapon %d"), (INT)Gun->InventoryGroup), *GLog);
                    break;
                }
            }
        }
        // with god mode on a fall into a chasm does not end: back to where it last stood. Without it the fall kills
        if (Player->Physics == 1 /* walking */ && Grounded(Player->Location, 200.f))
        {
            StoodAt = Player->Location;
            StoodTime = Now;
        }
        else if (PC->bGodMode && StoodTime > 0.0 && Now - StoodTime > 3.0 && Player->Location.Z < StoodAt.Z - 2000.f && (Player->Physics == 2 /* falling */ || Player->Physics == 3 /* swimming */))
        {
            Fallback("teleport", "back from a fall");
            Teleport(StoodAt);
            StoodTime = Now;
            Route.clear();
        }
        // what it holds on to may have been destroyed and freed since the last frame: only an actor still in the
        // level's list may be looked at
        if (Enemy && !Present(Enemy))
            Enemy = nullptr;
        if (Goal.Kind != FGoal::None && !Present(Goal.Target))
        {
            GLog->Logf(TEXT("AT: drive reached %s (gone)"), GoalKey.c_str());
            MetAt = Now;
            Goal = FGoal();
            GoalKey.clear();
            Route.clear();
        }
        Progress();
        // in PlayerController's Briefing state the player only turns (PlayerMove updates the rotation alone): an intro
        // or a briefing is waited out, not counted as a stall
        if (!strcmp(StateOf(PC), "Briefing"))
            LastProgress = GoalBestTime = Now;
        // a lift that carries the player is ridden to its end, not walked off: while it has moved within the last
        // second (its flags are no guide: geo_05a's first lift keeps one set at the top)
        AMover* Lift = Cast<AMover>(Player->Base);
        if (Lift != LiftOn || (Lift && (Lift->Location - LiftWas).SizeSquared() > 1.f))
        {
            LiftMovedAt = Lift == LiftOn ? Now : -1e9;
            LiftOn = Lift;
            LiftWas = Lift ? Lift->Location : FVector(0, 0, 0);
        }
        if (Lift && Now - LiftMovedAt < 1.0)
        {
            // riding the lift the way on was: that step is done, whoever set it going (on geo_05a a squad member may
            // touch the trigger on the pod first)
            if (Lift == RideLift && Way.Kind != FGoal::None)
            {
                GLog->Logf(TEXT("AT: drive rides %s"), Lift->GetName());
                Done.insert(Way.Target);
                if (KeyOf(Way) == GoalKey)
                {
                    Goal = FGoal();
                    GoalKey.clear();
                }
                Way = FGoal();
                RideLift = nullptr;
            }
            ReleaseAll();
            LastProgress = GoalBestTime = Now;
            return;
        }
        const double Stalled = Now - LastProgress;

        if (!strcmp(StateOf(PC), "PlayerManningTurret"))
        {
            ManTurret();
            return;
        }
        TurretSince = 0.0;

        if (Now >= NextThink)
        {
            Thinks++;
            AirThinks += Player->Physics == 2 /* falling */;
            NextThink = Now + 0.5;
            if (Goal.Kind != FGoal::None && (!Present(Goal.Target) || (Goal.Kind != FGoal::Revive && !Alive(Goal.Target))))
            {
                GLog->Logf(TEXT("AT: drive reached %s"), GoalKey.c_str());
                MetAt = Now;
                Goal = FGoal();
                GoalKey.clear();
            }
            // a use under way is seen through: letting go of the key part way undoes it
            // in the air the paths under the player are not the ones it will walk
            // an order has nobody to carry it out once the whole squad is down
            const bool bLost = Goal.Kind == FGoal::Use && Is(Goal.Target, "SquadMarker") && NoneUp();
            if ((bLost || !((Goal.Kind == FGoal::Use || Goal.Kind == FGoal::Revive) && UseSince)) && Player->Physics != 2 /* falling */)
                ChooseGoal();
            Guard();
            WatchFoes();
            WatchHanging();
            WatchFire();
            Enemy = PickEnemy();
            SeekFoe();
            // what the scripts want destroyed is in sight: enemies further off can wait
            if (Enemy && Goal.Kind == FGoal::Kill && Is(Goal.Target, "Prop") && (Enemy->Location - Player->Location).Size() > 500.f &&
                (Goal.Target == PropShot || ((Goal.Target->Location - Player->Location).Size() < 900.f && CanHit(Goal.Target))))
                Enemy = nullptr;
            WatchAmmo();
            if (Enemy)
                LastEnemy = Now;
        }
        if (Now >= NextReport)
        {
            NextReport = Now + 10.0;
            GLog->Logf(TEXT("AT: drive status t=%.0f pos=%.0f,%.0f,%.0f health=%.0f goal=%s enemy=%s%s steps=%d stalled=%.0f weapon=%s/%d/%d pcstate=%s physics=%d%s base=%s"), Now - LevelStart, Player->Location.X,
                       Player->Location.Y, Player->Location.Z, Player->Health, GoalKey.empty() ? "none" : (GoalKey + (Goal.Kind == FGoal::Use ? std::string("/") + StateOf(Goal.Target) : "")).c_str(), Enemy ? Enemy->GetClass()->GetName() : "none",
                       Enemy ? (" (" + std::to_string((INT)static_cast<APawn*>(Enemy)->Health) + " health, " + std::to_string((INT)(Enemy->Location - Player->Location).Size()) + " away)").c_str() : "", ProgressSteps,
                       Stalled, Player->Weapon ? Player->Weapon->GetClass()->GetName() : "none", RoundsFor("DC17mBlasterAmmo"), RoundsFor("DC17mAntiArmorAmmo"), StateOf(PC), (INT)Player->Physics,
                       AirThinks ? (" (in the air at " + std::to_string(AirThinks) + " of " + std::to_string(Thinks) + " looks)").c_str() : "", Player->Base ? Player->Base->GetName() : "none");
            AirThinks = Thinks = 0;
        }

        // fallbacks for when the scripts stop moving
        if (NoHeadway(KillAfter) && Now >= NextKillFallback)
        {
            NextKillFallback = Now + 30.0;
            KillWaitedEnemies();
        }
        if (NoHeadway(EventAfter) && Goal.Kind != FGoal::None && Goal.Event != NAME_None)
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
        AActor* Aim = Enemy && Alive(Enemy) ? Enemy : (Goal.Kind == FGoal::Kill && Alive(Goal.Target) && (Is(Goal.Target, "Prop") ? CanHit(Goal.Target) : CanSee(Goal.Target, Goal.Target->Location)) ? Goal.Target : nullptr);
        // while it works something with its hands it looks at that, and god mode keeps it alive. Once it has ordered
        // the squad onto a marker and stepped back it fights again: the squad breaks off a marker to fight what
        // threatens it, and waits for that to be dealt with
        // a marker to be ordered, and the whole squad still in a fight far behind: called, as a player would, or whoever
        // is sent comes back to it through that fight alone
        const bool bToOrder = Goal.Kind == FGoal::Use && Orderable(Goal.Target);
        if (bToOrder && Now - CalledAt > 20.0 && NearestMate() > 2500.f && NearestMate() < 1e20f)
        {
            GLog->Logf(TEXT("AT: drive calls the squad, the nearest is %.0f off"), NearestMate());
            CalledAt = Now;
            bFormedUp = true;
        }
        if (Goal.Kind != FGoal::Touch)
            Key(KEY_FormUp, Now - CalledAt < 0.2);
        // formed up, for this or for a trigger that wanted all of them there: free to attack again
        if (bFormedUp && Goal.Kind != FGoal::Touch && Now - CalledAt > 0.5 && (NearestMate() < 1200.f || Now - CalledAt > 40.0) && (bToOrder || !Goal.Target || !Is(Goal.Target, "SquadMarker")))
        {
            if (Held[KEY_Attack])
                bFormedUp = false;
            Key(KEY_Attack, bFormedUp);
        }
        // what threatens it is shot before the squad is ordered: an enemy in the way takes the marker's place as target
        const bool bFirstFight = Aim && Goal.Kind == FGoal::Use && UseSince && MarkerPressAt == 0.0 && Is(Goal.Target, "SquadMarker") && FightFirst < 30.0;
        if (bFirstFight)
        {
            FightFirst += Now - LastTick;
            GoalBestTime = Now;
            UseSince = Now;
        }
        else if (Goal.Kind == FGoal::Use && UseSince && !(MarkerPressAt > 0.0 && Now - MarkerPressAt > 1.6))
            Aim = nullptr;
        // a fight that goes well on the way is no lack of headway, for a while. One at long range that kills nothing is
        // not going well: on geo_01a the player stood 800 units short of the bacta's marker for four minutes, hitting
        // droids 2000 to 2600 units off that the level kept sending, and on Tatooine's run 3300 to 4300 off
        if (HarmAt > 0.0 && Now - HarmAt < 5.0 && FoughtFor < 180.0 && (Now - HarmNearAt < 5.0 || Now - KillAt < 30.0))
        {
            FoughtFor += Now - LastTick;
            GoalBestTime += Now - LastTick;
        }
        LastTick = Now;
        // a fight that does not end: every so often a look back at the marker, to order it again
        const bool bReorder = Goal.Kind == FGoal::Use && UseSince && MarkerPressAt > 0.0 && Now - MarkerPressAt > 12.0 && Is(Goal.Target, "SquadMarker") && !strcmp(StateOf(Goal.Target), "Enabled");
        if (bReorder && fmod(Now - MarkerPressAt, 12.0) < 4.0)
            Aim = nullptr;
        if (Now < TightUntil && !(Goal.Kind == FGoal::Kill && Aim == Goal.Target))
            Aim = nullptr;
        if (Aim)
        {
            // what flies in an arc, as the launcher's rocket does, is aimed above the target by what it falls on the way
            FVector At = SpotOn(Aim);
            const AAmmunition* Ammo = Player->Weapon ? Player->Weapon->AmmoType : nullptr;
            const AProjectile* Shot = Ammo && !Ammo->bInstantHit && Ammo->ProjectileClass ? Cast<AProjectile>(Ammo->ProjectileClass->GetDefaultObject()) : nullptr;
            if (Shot && Shot->Physics == 2 /* falling */ && Shot->Speed > 100.f && Player->CurrentPhysicsVolume)
            {
                const FLOAT Takes = (At - Eye()).Size() / Shot->Speed;
                At.Z -= 0.5f * Player->CurrentPhysicsVolume->Gravity.Z * Takes * Takes;
            }
            View = (At - Eye()).Rotation();
            // the launcher fires once a press, and at the press, along the view as it still is: into the door the player
            // has just turned round from, unless it waits until it looks at the target
            const bool bLooks = Abs(static_cast<SWORD>(PC->Rotation.Yaw - View.Yaw)) < 700 && Abs(static_cast<SWORD>(PC->Rotation.Pitch - View.Pitch)) < 700;
            Key(KEY_Fire, !Player->Weapon || strcmp(Player->Weapon->GetClass()->GetName(), "DC17mAntiArmor") || (bLooks && fmod(Now, 1.0) < 0.5 && (Aim != Enemy || RocketClear(Enemy))));
            if (!FightSince)
                FightSince = Now;
        }
        else
        {
            Key(KEY_Fire, false);
            FightSince = 0.0;
        }
        // a scavenger droid on its head (the controller's state PlayerPossessed, where AltFire is Fire): it strikes at
        // the droid with taps of fire, as a player does. God mode keeps the drill from ending it, so it would wait for ever
        if (!strcmp(StateOf(PC), "PlayerPossessed"))
        {
            if (!PossessedSince)
            {
                PossessedSince = Now;
                GLog->Logf(TEXT("AT: drive has a scavenger droid on its head"));
            }
            Key(KEY_Fire, fmod(Now - PossessedSince, 0.4) < 0.2);
        }
        else if (PossessedSince)
        {
            GLog->Logf(TEXT("AT: drive threw off the droid after %.1fs"), Now - PossessedSince);
            PossessedSince = 0.0;
        }

        if (Mortal() && TakeCover(View))
            return;

        if (Goal.Kind == FGoal::None)
        {
            Stop();
            Key(KEY_Use, false);
            Look(FRotator(View.Pitch, View.Yaw, 0));
            return;
        }
        AActor* Target = Goal.Target;
        // a marker whose icon is far from it is near when its icon is, and a panel that carries the icon when the
        // player stands where it is worked from: with no squad to order, CTPlayer.SelectTargetType offers the panel
        // itself only from the side it faces, and from behind it offers the marker, which ExecuteMarker refuses
        AActor* const Carrier = OrderedAt(Target);
        const FVector Near = Carrier != Target && Is(Carrier, "ActivateItem") ? PlaceOf(Target) : Carrier->Location;
        const FLOAT Dist = (Near - Player->Location).Size();
        const FLOAT Flat = Dist2D(Near, Player->Location);
        // what is left of the way there: a long way round is headway too
        FLOAT Left = Dist;
        if (RouteAt < Route.size())
        {
            Left = (Route[RouteAt] - Player->Location).Size();
            for (size_t i = RouteAt + 1; i < Route.size(); i++)
                Left += (Route[i] - Route[i - 1]).Size();
        }
        // not before the way is planned: the straight line is shorter than any way round
        if (!Route.empty() && Left < GoalBest - 64.f)
        {
            GoalBest = Left;
            GoalBestTime = Now;
        }
        // close enough for what the goal needs
        // once a marker is ordered the player stands back from it and stays there. CTPlayer.SelectTargetType sets no
        // distance on ordering a marker, so it orders one from a few steps back, out of the squad's stack
        const FLOAT Reach = Goal.Kind == FGoal::Use && (MarkerPressAt > 0.0 || (UseSince && Aim)) ? 1200.f
                          // closer when it could not be targeted from there, or when something hides it
                          : Goal.Kind == FGoal::Use && Is(Target, "SquadMarker") && Carrier != Target && Is(Carrier, "ActivateItem") ? 80.f
                          : Goal.Kind == FGoal::Use && Is(Target, "SquadMarker") ? (Untargeted.count(Target) || !SeesIcon(Target) ? 130.f : 300.f)
                          // out of its blast
                          : Goal.Kind == FGoal::Use && IsSet(Target) ? (CanSee(Target, Target->Location) && !Untargeted.count(Target) ? 900.f : 250.f)
                          // CTPlayer.SelectTargetType offers a turret within 160 units of it or 128 of its gunner's spot
                          : Goal.Kind == FGoal::Use && Is(Target, "Turret") ? 150.f
                          // PlayerController.ServerUse takes a pickup only from what the pawn touches
                          : Goal.Kind == FGoal::Use && Is(Target, "Pickup") ? 0.f
                          : Goal.Kind == FGoal::Use ? 110.f + Target->CollisionRadius
                          : Goal.Kind == FGoal::Revive ? 110.f + Target->CollisionRadius
                          : Goal.Kind == FGoal::Near ? 200.f
                          // one its shots did not hurt from where it stood is walked up to
                          : Goal.Kind == FGoal::Kill && Unhurt.count(Target) ? 250.f
                          // where no path leads any nearer it is shot from where it can be seen
                          : Goal.Kind == FGoal::Kill ? (bGoalNoPath || Is(Target, "Prop") ? PropRange : 900.f)
                          : 0.f;
        // near is near on the flat: a tracker point often hangs in the air or sits on a ledge above the walk
        ALineOfSightTrigger* Sight = Goal.Kind == FGoal::See ? Cast<ALineOfSightTrigger>(Target) : nullptr;
        if (Sight && (Sight->bTriggered || !Present(Sight->SeenActor)))
        {
            GLog->Logf(TEXT("AT: drive saw %s"), *FString(Sight->SeenActorTag.operator*()));
            Done.insert(Target);
            Goal = FGoal();
            GoalKey.clear();
            Route.clear();
            return;
        }
        // looked at for some seconds from here without the trigger taking it, it is walked on towards for as long again
        bool bSeen = Sight && Sees(Sight, Player->Location);
        if (!bSeen || SeenFrom != Sight)
            SeenSince = Now;
        SeenFrom = bSeen ? Sight : nullptr;
        if (bSeen && Now - SeenSince > 3.0)
        {
            if (SightSaid.insert(Sight).second)
            {
                const FVector Dir = (Sight->SeenActor->Location - Player->Location).SafeNormal();
                FCheckResult Hit(1.f);
                Level->SingleLineCheck(Hit, Sight, Sight->SeenActor->Location, Player->Location + Player->eventEyePosition(), 0x286, FVector(0.f, 0.f, 0.f));
                GLog->Logf(TEXT("AT: drive unnoticed %s's %s: looks %.3f of %.3f, drawn %.2f s ago, before it %s, hidden=%d"), Sight->GetName(), Sight->SeenActor->GetName(), PC->Rotation.Vector() | Dir, Sight->RequiredViewDir,
                           Player->Level->TimeSeconds - Sight->SeenActor->LastRenderTime, Hit.Actor ? Hit.Actor->GetName() : "nothing", (INT)Sight->SeenActor->bHidden);
            }
            bSeen = false;
            if (Now - SeenSince > 6.0)
                SeenSince = Now;
        }
        const bool bThere = Goal.Kind == FGoal::See ? bSeen : Goal.Kind != FGoal::Touch && Goal.Kind != FGoal::Exit &&
                            (Dist < Reach || (Is(Target, "Turret") && Goal.Kind == FGoal::Use && (PlaceOf(Target) - Player->Location).Size() < 100.f) ||
                             (Is(Target, "Pickup") && Goal.Kind == FGoal::Use && Touches(Target)) || (Goal.Kind == FGoal::Near && Flat < 260.f && fabsf(Target->Location.Z - Player->Location.Z) < 300.f)) &&
                            (Goal.Kind != FGoal::Kill || (Is(Target, "Prop") ? CanHit(Target) : CanSee(Target, Target->Location)));

        // shots at a thing that do nothing hit something nearer, such as the sill below the eye's line: up to what the
        // player stands behind, and onto it, but over no edge
        if (Goal.Kind == FGoal::Kill && Target == PropShot && PropShotAt && Now - PropShotAt > 3.0)
        {
            FVector On = Target->Location - Player->Location;
            On.Z = 0.f;
            On = Player->Location + On.SafeNormal() * 60.f;
            // from where it stands a post may hide it that a few steps to one side do not
            FVector Side(0.f, 0.f, 0.f);
            const FVector Ahead = (On - Player->Location) * (1.f / 60.f);
            for (INT i = 1; i <= 6 && Side.IsZero() && !ClearShot(Target, Eye(), Ahead) && Player->Physics != 2 /* falling */; i++)
                for (INT Hand = -1; Hand <= 1 && Side.IsZero(); Hand += 2)
                {
                    const FVector Step = FVector(-Ahead.Y, Ahead.X, 0.f) * (Hand * i * 25.f);
                    if (ClearShot(Target, Eye() + Step, Ahead) && Grounded(Player->Location + Step, 150.f))
                        Side = Step;
                }
            if (!Side.IsZero())
            {
                Key(KEY_Fire, false);
                Key(KEY_Jump, false);
                Steer(Player->Location + Side, PC->Rotation);
                return;
            }
            const bool bStep = BlockedBy(On, 40.f) != nullptr;
            const double Turn = fmod(Now - PropShotAt - 3.0, 5.0);
            // two seconds to get up there, three to look and shoot
            if (Turn < 2.0 && (bStep || Player->Physics == 2 /* falling */ || Grounded(On, 200.f)))
            {
                Key(KEY_Fire, false);
                Key(KEY_Jump, bStep && Turn < 0.3);
                View = FRotator(0, (On - Player->Location).Rotation().Yaw, 0);
                Look(View);
                Steer(On, View);
                return;
            }
            Key(KEY_Jump, false);
            if (!CanSee(Target, SpotOn(Target)))
            {
                Stop();
                return;
            }
        }

        if (bThere && Goal.Kind == FGoal::Revive)
        {
            Stop();
            Aim = nullptr;
            Key(KEY_Fire, false);
            View = (Target->Location - Eye()).Rotation();
            if (!UseSince)
            {
                UseSince = Now;
                GLog->Logf(TEXT("AT: drive revive %s dist=%.0f targettype=%d"), Target->GetClass()->GetName(), Dist, (INT)PC->TargetType);
            }
            // a body lies where it fell, not always where its actor is: look around it
            if (PC->TargetType != 3 && !Held[KEY_Use] && Now - UseSince > 1.5)
            {
                const double Turn = (Now - UseSince) * 3.0;
                const FLOAT Wide = 800.f + 500.f * (FLOAT)fmod(Now - UseSince, 8.0);
                View.Yaw += appRound(Wide * cosf((FLOAT)Turn));
                View.Pitch += appRound(0.6f * Wide * sinf((FLOAT)Turn));
            }
            // held from when the game has it as the player's target; let go and pressed again when it does not take
            Key(KEY_Use, (PC->TargetType == 3 || Held[KEY_Use]) && fmod(Now - UseSince, 9.0) < 8.5);
            const bool bUp = !static_cast<APawn*>(Target)->IsIncapacitated();
            if (bUp || Now - UseSince > 24.0)
            {
                Key(KEY_Use, false);
                GLog->Logf(TEXT("AT: drive revived %s up=%d after %.1f s targettype=%d"), Target->GetClass()->GetName(), (INT)bUp, Now - UseSince, (INT)PC->TargetType);
                NextRevive = Now + (bUp ? 0.0 : 30.0);
                // time spent on the squad is no standstill
                if (bUp)
                    HarmAt = Now;
                Goal = FGoal();
                GoalKey.clear();
                return;
            }
        }
        else if (bThere && Goal.Kind == FGoal::Use)
        {
            const bool bBack = BackOff(Aim, View);
            if (!bBack)
                Stop();
            if (!Aim)
            {
                // at the marker's icon; when that does not make it the player's target, at the marker and at what it is
                // on in turn
                FVector At = Is(Target, "Turret") ? SpotOn(Target) : IconOf(Target);
                const INT Turn = UseSince && Is(Target, "SquadMarker") && !MarkerPressAt && PC->TargetType != 4 && PC->TargetType != 8 ? (INT)((Now - UseSince) / 1.2) % 3 : AimTurn;
                AimTurn = Turn;
                AActor** Anchor = Field<AActor*>(Target, TEXT("Anchor"));
                if (Turn == 1)
                    At = Target->Location;
                else if (Turn == 2 && Anchor && *Anchor)
                    At = (*Anchor)->Location;
                View = (At - Eye()).Rotation();
            }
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
            if (IsSet(Target))
            {
                // 9 is a charge that is set: a press fires it. The squad gets a moment to step away
                View = (Target->Location - Eye()).Rotation();
                Key(KEY_Use, PC->TargetType == 9 && Now - UseSince > 2.0 && fmod(Now - UseSince, 3.0) < 0.3);
                Look(FRotator(View.Pitch, View.Yaw, 0));
                if (Now - UseSince > 15.0)
                {
                    Key(KEY_Use, false);
                    GLog->Logf(TEXT("AT: drive unfired %s targettype=%d dist=%.0f"), Target->GetName(), (INT)PC->TargetType, Dist);
                    if (++Untargeted[Target] > 2)
                        Done.insert(Target);
                    Goal = FGoal();
                    GoalKey.clear();
                }
                return;
            }
            if (Is(Target, "Pickup"))
            {
                // CTPlayer.Use passes a press on to ServerUse only when the player's target is none of the things a
                // press goes to instead (an enemy, 7, has the squad engage it); looking at the pickup makes it the
                // target (6). Taken, it is gone
                View = (Target->Location - Eye()).Rotation();
                PC->SetRotation(FRotator(View.Pitch, View.Yaw, 0));
                const BYTE Type = PC->TargetType;
                Key(KEY_Use, (Type == 0 || Type == 1 || Type == 6 || Type == 10) && fmod(Now - UseSince, 1.0) < 0.3);
                if (Now - UseSince > 8.0)
                {
                    Key(KEY_Use, false);
                    GLog->Logf(TEXT("AT: drive untaken %s targettype=%d"), Target->GetName(), (INT)Type);
                    GiveUp("not taken");
                    UseSince = 0.0;
                }
                return;
            }
            if (Is(Target, "Turret"))
            {
                // 12 is a turret to mount
                Key(KEY_Use, PC->TargetType == 12 && fmod(Now - UseSince, 2.0) < 0.3);
                Look(FRotator(View.Pitch, View.Yaw, 0));
                if (Now - UseSince > 12.0)
                {
                    Key(KEY_Use, false);
                    GiveUp("not mounted");
                    UseSince = 0.0;
                }
                return;
            }
            const bool bTargeted = PC->TargetType == 4;
            const bool bUnderway = PC->TargetType == 5;
            if (bUnderway)
                MarkerUnderwayAt = Now;
            const bool bMarker = Is(Target, "SquadMarker") || bTargeted || bUnderway;
            const double Hold = Is(Target, "ActivateItem") ? 45.0 : 12.0;
            // a fight after the order holds the goal for the minute and a half a marker is waited for (bWaiting), and no
            // longer: on geo_01a the player, alone at the bacta's marker, ordered it and then shot droids 3000 units off
            // for the rest of the map, each shot putting off the goal's end and its lack of headway
            if (MarkerPressAt > 0.0 && Aim && Now - UseSince < 90.0)
                MarkerFightAt = Now;
            if (bMarker)
            {
                // ordered again once a fight that drew the squad off the marker is over
                const bool bAgain = MarkerFightAt > MarkerPressAt && Now - MarkerFightAt > 1.0;
                if ((!MarkerPressAt || bAgain || bReorder) && bTargeted && !Held[KEY_Use])
                {
                    MarkerPressAt = Now;
                    GLog->Logf(TEXT("AT: drive order %s targettype=%d"), Target->GetName(), (INT)PC->TargetType);
                    if (OrderedOnce.insert(Target).second)
                        MetAt = Now;
                }
                // close by, what is targeted may be the thing itself (8, a panel): then the player's own hands do it
                const bool bHands = PC->TargetType == 8 && !MarkerPressAt;
                if (bHands || (Held[KEY_Use] && !MarkerPressAt))
                    HandsAt = Now;
                // a panel the squad was ordered onto and does not get to: called off (5), it is the player's to work
                const bool bCancel = bUnderway && Is(Target, "ActivateItem") && Now - UseSince > 15.0 && fmod(Now - UseSince, 4.0) < 0.3;
                Key(KEY_Use, MarkerPressAt > 0.0 ? Now - MarkerPressAt < 0.3 : bHands || bCancel);
                // then steps back out of the squad's way, as a player does: the stack and breach positions are by
                // the marker
                if (!bBack)
                    Key(KEY_Back, MarkerPressAt > 0.0 && Now - MarkerPressAt > 0.4 && Now - MarkerPressAt < 1.6);
            }
            else
            {
                // a press counts only while the panel is the player's target (8); then it is held until it is done
                const bool bUsing = !strcmp(StateOf(PC), "UsingItem");
                Key(KEY_Use, Now - UseSince < Hold && (!Is(Target, "ActivateItem") || bUsing || (PC->TargetType == 8 && fmod(Now - UseSince, 3.0) < 2.5)));
            }
            // a panel worked by hand takes its time, up to most of a minute, and is no longer usable when it is done
            const bool bWorked = !bMarker && Is(Target, "ActivateItem") && UseSince < Now - 1.0 && BoolOf(Target, TEXT("bIsUsable")) == 0;
            if (!strcmp(StateOf(PC), "UsingItem"))
                GoalBestTime = Now;
            // the squad takes its time over an order, but not half a minute to come
            if (Is(Target, "SquadMarker") && MarkerPressAt > 0.0 && Now - MarkerPressAt > 25.0 && Now - NextUnmet > 30.0 && (!strcmp(StateOf(Target), "Setup") || !strcmp(StateOf(Target), "Enabled")))
            {
                NextUnmet = Now;
                ExplainMates(Target, "waiting");
            }
            // done, or shut off by the level: nothing to wait for, whatever fight goes on
            const bool bOver = Is(Target, "SquadMarker") && Now - UseSince > 1.0 && (!strcmp(StateOf(Target), "Completed") || !strcmp(StateOf(Target), "Disabled"));
            // a marker under way is waited for, up to a minute and a half, while the squad does it, and so is a fight
            // after the order
            const bool bWaiting = Now - UseSince < 90.0 && ((MarkerUnderwayAt > 0.0 && Now - MarkerUnderwayAt < 2.0) ||
                                                            (MarkerFightAt > 0.0 && Now - MarkerFightAt < 3.0));
            // a marker that is only a place to fight from is done once the squad is on it, and so is one of which the
            // script waits for the start
            const bool bPost = !(Is(Target, "MarkerDoorBreachNative") || Is(Target, "MarkerHackDoorNative") || Is(Target, "MarkerHackTerminalNative") ||
                                 Is(Target, "MarkerDemolitionNative") || Is(Target, "MarkerDisarmTrapNative") || Is(Target, "MarkerSetProximityMineNative"));
            const bool bTaken = bPost && Is(Target, "SquadMarker") && MarkerPressAt > 0.0 && Now - MarkerPressAt > 1.0 && !strcmp(StateOf(Target), "Executed");
            const double Since = bTaken ? 0.0 : Max(Max(UseSince, HandsAt), Max(MarkerPressAt, MarkerFightAt));
            if ((!bWaiting || bTaken || bOver) && (bWorked || bOver || Now - Since > (bMarker ? 6.0 : Hold + 2.0)))
            {
                Key(KEY_Use, false);
                GLog->Logf(TEXT("AT: drive used %s targettype=%d state=%s"), Target->GetName(), (INT)PC->TargetType, StateOf(Target));
                // not done: a marker that could not be targeted, or that the squad broke off, and a panel let go of
                // before it was worked. tried again, from closer
                if ((Orderable(Target) || (Is(Target, "ActivateItem") && WorkedBy(Target))) && ++Untargeted[Target] < 4)
                {
                    ExplainMates(Target, "again");
                    GLog->Logf(TEXT("AT: drive again %s try %d dist=%.0f icon=%.0f,%.0f,%.0f seen=%d ordered=%d"), Target->GetName(), Untargeted[Target] + 1, Dist, IconOf(Target).X, IconOf(Target).Y,
                               IconOf(Target).Z, (INT)SeesIcon(Target), (INT)(MarkerPressAt > 0.0));
                    UseSince = MarkerPressAt = MarkerUnderwayAt = MarkerFightAt = FightFirst = HandsAt = 0.0;
                    return;
                }
                // a marker that was off and never ordered is not done: a script may turn it on later (on ras_04d the
                // last terminal's marker, tried before its script was there); it is given up on for a while
                if (Is(Target, "SquadMarker") && !strcmp(StateOf(Target), "Disabled") && MarkerPressAt == 0.0)
                    Given[GoalKey] = Now;
                else
                    Done.insert(Target);
                Goal = FGoal();
                GoalKey.clear();
                return;
            }
        }
        else
        {
            Key(KEY_Use, false);
            if (bThere && Goal.Kind == FGoal::See)
            {
                Stop();
                View = (Sight->SeenActor->Location - Eye()).Rotation();
            }
            else if (bThere && Goal.Kind == FGoal::Near)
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
                // shots that do not hurt an enemy in sight meet something nearer, as the cannon its gunner sits behind
                // (yyy_04c): round it, a step at a time
                APawn* Foe = Cast<APawn>(Target);
                if (!Foe || Aim != Target || Foe != RoundFor || Foe->Health != RoundHealth)
                {
                    RoundFor = Foe;
                    RoundHealth = Foe ? Foe->Health : 0.f;
                    RoundSince = Now;
                }
                if (Foe && Now - RoundSince > 4.0 && fmod(Now - RoundSince, 3.0) > 1.0)
                {
                    if (Now >= SideUntil)
                        SideUntil = FindSide(Target->Location) ? Now + 1.0 : 0.0;
                    if (Now < SideUntil)
                        Steer(Player->Location + SideDir * 200.f, View);
                    else
                        Stop();
                }
                else if (!BackOff(Aim, View))
                    Stop();
                // a prop that twenty seconds of fire in sight leaves whole is not one the player breaks, or not yet: let it
                // be for a minute
                INT* Health = Goal.Kind == FGoal::Kill && Aim == Target && Is(Target, "Prop") ? Field<INT>(Target, TEXT("Health")) : nullptr;
                if (Health && (!PropShotAt || *Health != PropHealth))
                {
                    PropShotAt = Now;
                    PropHealth = *Health;
                }
                else if (Health && Now - PropShotAt > 20.0)
                {
                    GLog->Logf(TEXT("AT: drive unhurt %s health=%d, a shot meets %s"), Target->GetName(), *Health, Describe(ShotMeets(SpotOn(Target))).c_str());
                    Given[GoalKey] = Now;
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
                    PlanRoute(PlaceOf(Target));
                }
                while (RouteAt + 1 < Route.size() && Dist2D(Route[RouteAt], Player->Location) < (Now < TightUntil ? 30.f : 90.f))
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
                if (Now - NodeSince > (bClimbs ? 0.5 : 2.0) && Now >= JumpUntil + 1.0)
                    JumpUntil = Now + 0.3;
                if (Now - NodeSince > 6.0)
                {
                    NextRoute = 0.0;
                    NodeSince = Now;
                }
                // walking on the spot, by the player's own movement: a new plan starts the node's clock again
                if (Dist2D(Player->Location, StuckAt) > 64.f)
                {
                    StuckAt = Player->Location;
                    StuckSince = Now;
                }
                // first look where it walks: aimed at an enemy the keys only move in eight directions, and corners cut
                // short catch on what stands there
                else if (Now - StuckSince > 1.5 && Now >= TightUntil)
                {
                    TightUntil = Now + 5.0;
                    NextRoute = 0.0;
                }
                else if (Now - StuckSince > 4.0)
                {
                    StuckSince = Now;
                    AActor* Block = BlockedBy(Next);
                    if (Way.Kind == FGoal::None)
                        Clear(Block);
                    GLog->Logf(TEXT("AT: drive stuck at %.0f,%.0f,%.0f towards %.0f,%.0f,%.0f node %d of %d for %s, against %s"), Player->Location.X, Player->Location.Y,
                               Player->Location.Z, Next.X, Next.Y, Next.Z, (INT)RouteAt, (INT)Route.size(), GoalKey.c_str(), Describe(Block).c_str());
                }
                // to and fro before something shut is no headway either
                if (Way.Kind == FGoal::None && Now - GoalBestTime > 6.0 && Now >= NextLook)
                {
                    NextLook = Now + 3.0;
                    AActor* Block = ShutAhead(500.f);
                    if (!Block)
                        Block = BlockedBy(Next, 300.f);
                    if (Is(Block, "Mover"))
                        DoorAt = Now;
                    if (Block && !Is(Block, "Pawn"))
                        Clear(Block);
                }
                // something that a plan and a jump do not get past is walked around
                if (!bClimbs && Now < TightUntil && Now >= NextSide && Now - StuckSince > 1.0 && Dist2D(Next, Player->Location) > 60.f)
                {
                    NextSide = Now + 2.0;
                    AActor* Block = BlockedBy(Next);
                    if (Block && !Is(Block, "Mover") && !HasToCrouch(Next) && FindSide(Next))
                        SideUntil = Now + 1.2;
                }
                if (HasToCrouch(Next))
                    CrouchUntil = Now + 0.6;
                Key(KEY_Crouch, Now < CrouchUntil);
                Key(KEY_Jump, Now < JumpUntil && Now >= CrouchUntil);
                if (!Aim)
                    View = FRotator(0, (Next - Player->Location).Rotation().Yaw, 0);
                Steer(Now < SideUntil ? Player->Location + SideDir * 200.f : Next, View);
            }
        }
        Look(FRotator(View.Pitch, View.Yaw, 0));

        // a trigger is met once the engine has the player touching it, whatever the script then does
        if (Goal.Kind == FGoal::Touch)
        {
            INT Index = 0;
            if (Player->Touching.FindItem(Target, Index) || !Target->bCollideActors)
            {
                // one that wants the whole squad in it: the player waits there for the others, who follow
                INT* Need = Is(Target, "Trigger") && Target->bCollideActors && BoolOf(Target, TEXT("bMustExceedCountSimultaneously")) == 1 ? Field<INT>(Target, TEXT("TouchThreshold")) : nullptr;
                INT* Have = Field<INT>(Target, TEXT("CurrentTouchCount"));
                if (Need && Have && *Have < *Need && (GatherAt[Target].first == 0.0 || Now - GatherAt[Target].first < 120.0))
                {
                    auto& Since = GatherAt[Target];
                    if (Since.first == 0.0)
                        Since.first = Now;
                    // in its middle, so that those who follow at a distance come in too
                    if (Dist2D(Target->Location, Player->Location) > 60.f)
                        Steer(Target->Location, View);
                    else
                        Stop();
                    // one may have stayed behind in a fight: the squad is told to form up, as a player would, and is given time
                    const double Waited = Now - Since.first;
                    if (Waited > 3.0 && fmod(Waited, 20.0) > 3.0 && fmod(Waited, 20.0) < 3.2 && !Held[KEY_FormUp])
                        GLog->Logf(TEXT("AT: drive orders the squad to form up, %d of %d there"), *Have, *Need);
                    Key(KEY_FormUp, Waited > 3.0 && fmod(Waited, 20.0) > 3.0 && fmod(Waited, 20.0) < 3.2);
                    // one at a turret stays there until the order is taken back
                    Key(KEY_Recall, Waited > 3.0 && fmod(Waited, 20.0) > 4.0 && fmod(Waited, 20.0) < 4.2 && OnMarker());
                    bFormedUp = bFormedUp || Waited > 3.0;
                    if (!Since.second && Waited > 90.0)
                    {
                        Since.second = true;
                        ExplainMates(Target, "not all there");
                        Fallback("teleport", std::string("the squad to ") + Target->GetName());
                        BringSquad();
                    }
                    GoalBestTime = Now;
                    return;
                }
                Key(KEY_FormUp, false);
                Key(KEY_Recall, false);
                GLog->Logf(TEXT("AT: drive touched %s"), Target->GetName());
                MetAt = Now;
                Done.insert(Target);
                Touched[Target].At = Now;
                Touched[Target].Times++;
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
        // nor is a big one that takes minutes to shoot down (a spider droid has 5000 health), while the shots tell
        if (Enemy && (Big.count(Enemy) || (static_cast<APawn*>(Enemy)->Health >= 1000.f && Big.insert(Enemy).second)) && Now - HurtAt < 8.0)
            GoalBestTime = Now;
        // where no path leads the level may only be waiting for a scene to end before it opens the way
        const double Halted = Now - GoalBestTime;
        // before a shut door the script that opens it may still be at its lines (the double door of yyy_04f)
        if (Halted > (bGoalNoPath ? 2.4 * TeleportAfter : TeleportAfter) && !(bThere && Goal.Kind == FGoal::Kill) && (Halted > 3.6 * TeleportAfter || !DoorAt || Now - DoorAt > 20.0))
        {
            GoalBestTime = Now;
            // things to shoot that no way leads in sight of are left for a while, all that the same script waits for:
            // often the fight they belong to has gone by, and the map goes on without them
            if (Goal.Kind == FGoal::Kill && Is(Goal.Target, "Prop") && LeftProps.insert(GoalKey).second)
            {
                const std::string Waits = Goal.Why.substr(0, Goal.Why.find(" <- "));
                for (const FGoal& G : Wanted())
                {
                    if (G.Kind == FGoal::Kill && Is(G.Target, "Prop") && G.Why.compare(0, Waits.size(), Waits) == 0 && LeftProps.insert(KeyOf(G)).second)
                        Given[KeyOf(G)] = Now;
                }
                GiveUp("no way in sight of it");
                return;
            }
            if (Ward && Goal.Kind == FGoal::Kill && After(Goal.Target, Ward))
            {
                GiveUp("no way to what is after the friend");
                return;
            }
            // the way out is jumped to only when nothing else is wanted, or from near by (over a pile of crates the
            // player would climb, say): otherwise that would skip what is between
            bool bOnlyExits = true;
            if (Goal.Kind == FGoal::Exit)
                for (const FGoal& G : Wanted())
                    bOnlyExits = bOnlyExits && (G.Kind == FGoal::Exit || G.bLoops || G.bSpare);
            if (GoalTeleports++ < 2 && (Goal.Kind != FGoal::Exit || bOnlyExits || Dist < 2000.f || ClosedExits.count(Target)))
            {
                ExplainTeleport(Target);
                Fallback("teleport", GoalKey + " from " + std::to_string((INT)Player->Location.X) + "," + std::to_string((INT)Player->Location.Y) + "," +
                                         std::to_string((INT)Player->Location.Z) + " dist " + std::to_string((INT)Dist));
                const bool bMoved = Goal.Kind == FGoal::Touch || Goal.Kind == FGoal::Exit ? TeleportInto(Target) : TeleportNear(OrderedAt(Target));
                if (!bMoved)
                    GLog->Logf(TEXT("AT: drive teleport found no spot: %d refused"), TeleportsRefused);
                TeleportsRefused = 0;
                BringSquad();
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
    GAutopilot.Fallback("skip", "Darman");
    GAutopilot.ReleaseAll();
    Viewport->Exec(TEXT("Darman"), *GLog);
}

// game seconds since the autopilot last met a goal on the map it plays
double PortAutopilotSinceMet()
{
    return GAutopilot.Now - GAutopilot.MetAt;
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
