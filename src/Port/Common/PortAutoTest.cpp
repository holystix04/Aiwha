// dev aid: AIWHA_AUTOTEST=<seconds per level> plays the running map with cheats and logs "AT:" lines.
// it runs weapon and squad commands, tours the path network, completes scripted waits and kills enemies.
#include "EngineClasses.h"
#include "UnEngineGlobals.h"
#include "UnProfile.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <random>

bool GMetalDumpRequest = false;
// the levels LoadMap has loaded (UnGame.cpp)
extern INT GPortLevelLoads;

void PortAutopilotTick(UEngine* Engine, UViewport* Viewport, ULevel* Level);
void PortAutopilotSkip(UEngine* Engine, UViewport* Viewport);
void PortAutopilotRelease();
void PortAutopilotSummary();
double PortAutopilotSinceMet();
void PortSaveStateCommand(UEngine* Engine, const char* Command);

namespace
{

template <typename T>
T* FieldPtr(UObject* Object, const TCHAR* Name)
{
    UProperty* Property = FindField<UProperty>(Object->GetClass(), Name);
    return Property ? reinterpret_cast<T*>(reinterpret_cast<BYTE*>(Object) + Property->Offset) : nullptr;
}

bool IsA(UObject* Object, const char* ClassName)
{
    for (UClass* Class = Object->GetClass(); Class; Class = Class->GetSuperClass())
    {
        if (!strcmp(Class->GetName(), ClassName))
            return true;
    }
    return false;
}

struct FAutoTest
{
    double LevelSeconds = 0.0;
    ULevel* Level = nullptr;
    INT LevelLoad = 0;
    std::string LevelName;
    double LevelStart = 0.0, NextStep = 0.0, NextSolve = 0.0, NextKill = 0.0, NextHealth = 0.0, NextExit = 0.0;
    double WalkUntil = 0.0, NextSave = 0.0;
    FVector WalkDir = FVector(0, 0, 0);
    INT ExitTries = 0;
    bool bCheats = false, bFinished = false;
    INT Team = 0;
    INT Travels = 0;
    size_t Command = 0, Tour = 0, Marker = 0;
    bool bHolding = false;
    bool bAimed = false;
    std::vector<FVector> Stops;
    std::vector<AActor*> Markers;
    std::map<std::string, double> EventTimes;
    std::set<std::string> Reported;

    FVector LastTeleport = FVector(0, 0, 0);
    bool bTeleported = false;

    // a player far below where it was put either went through a floor or was put over a void
    void CheckFall(APawn* Pawn)
    {
        if (!bTeleported || Pawn->Location.Z > LastTeleport.Z - 1500.f || fabsf(Pawn->Location.X - LastTeleport.X) > 400.f || fabsf(Pawn->Location.Y - LastTeleport.Y) > 400.f)
            return;
        bTeleported = false;
        FCheckResult Hit(1.f);
        const FVector Start = LastTeleport + FVector(0, 0, 90.f);
        Level->SingleLineCheck(Hit, Pawn, Start - FVector(0, 0, 20000.f), Start, 0xdf);
        GLog->Logf(TEXT("AT: fell map=%s from=%.0f,%.0f,%.0f now=%.0f floor=%s floorz=%.0f"), LevelName.c_str(), LastTeleport.X, LastTeleport.Y, LastTeleport.Z, Pawn->Location.Z,
                   Hit.Actor ? Hit.Actor->GetName() : "none", Hit.Location.Z);
    }

    void Exec(UViewport* Viewport, const std::string& Command_)
    {
        GLog->Logf(TEXT("AT: exec %s"), Command_.c_str());
        Viewport->Exec(Command_.c_str(), *GLog);
    }

    // the game's Fire is an alias, "Button bFire | Fire", whose Fire runs only on a key press: typed at the console
    // it presses the button and nothing else, so a dead or waiting player never restarts. press the left mouse button.
    void PressFire(UEngine* Engine, UViewport* Viewport)
    {
        GLog->Logf(TEXT("AT: press fire"));
        Engine->InputEvent(Viewport, 0x01, 1, 0.f);
        Engine->InputEvent(Viewport, 0x01, 5, 0.f);
    }

    void Report(const std::string& Line)
    {
        if (Reported.insert(Line).second)
            GLog->Logf(TEXT("AT: %s"), Line.c_str());
    }

    void Teleport(UViewport* Viewport, const FVector& Where)
    {
        // markers and air nodes can sit over a void, where the player would just fall out of the level
        FCheckResult Floor(1.f);
        const FVector Top = Where + FVector(0, 0, 90.f);
        Level->SingleLineCheck(Floor, Viewport->Actor->Pawn, Top - FVector(0, 0, 1000.f), Top, 0xdf);
        if (!Floor.Actor)
        {
            GLog->Logf(TEXT("AT: skip void at %.0f,%.0f,%.0f"), Where.X, Where.Y, Where.Z);
            return;
        }
        char Text[128];
        snprintf(Text, sizeof(Text), "SetCoords %f %f %f", Where.X, Where.Y, Where.Z + 90.f);
        Exec(Viewport, Text);
        LastTeleport = Where;
        bTeleported = true;
    }

    void BeginLevel(ULevel* NewLevel)
    {
        const std::string Previous = LevelName;
        if (NewLevel == Level && Previous == NewLevel->GetOuter()->GetName())
            GLog->Logf(TEXT("AT: %s opened again, its level at the same address"), Previous.c_str());
        Level = NewLevel;
        LevelLoad = GPortLevelLoads;
        LevelSerial++;
        LevelName = Level->GetOuter()->GetName();
        if (!Previous.empty())
        {
            GLog->Logf(TEXT("AT: travel %s -> %s"), Previous.c_str(), LevelName.c_str());
            Travels++;
        }
        GLog->Logf(TEXT("AT: level %s"), LevelName.c_str());
        LevelStart = appSeconds();
        NextStep = NextSolve = NextKill = NextHealth = NextExit = WalkUntil = 0.0;
        bCheats = bHolding = bAimed = false;
        Command = Tour = Marker = ModeStep = 0;
        Stops.clear();
        Markers.clear();
        EventTimes.clear();
        Reported.clear();
    }

    void Collect()
    {
        std::vector<FVector> Paths;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor)
                continue;
            if (IsA(Actor, "NavigationPoint"))
                Paths.push_back(Actor->Location);
            else if (!strncmp(Actor->GetClass()->GetName(), "Marker", 6) || IsA(Actor, "UseTrigger") || !strcmp(Actor->GetClass()->GetName(), "Trigger"))
                Markers.push_back(Actor);
        }
        const size_t Step = Paths.size() > 40 ? Paths.size() / 40 : 1;
        for (size_t i = 0; i < Paths.size(); i += Step)
            Stops.push_back(Paths[i]);
        if (Markers.size() > 25)
        {
            std::vector<AActor*> Some;
            for (size_t i = 0; i < Markers.size(); i += Markers.size() / 25 + 1)
                Some.push_back(Markers[i]);
            Markers = Some;
        }
        // explosive charge spots (barricades, doors) always get used, and first, since exits can sit behind them
        std::vector<AActor*> Charges;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (Actor && IsA(Actor, "ExplosiveCharge"))
                Charges.push_back(Actor);
        }
        Markers.insert(Markers.begin(), Charges.begin(), Charges.end());
        GLog->Logf(TEXT("AT: paths %d stops %d markers %d"), (INT)Paths.size(), (INT)Stops.size(), (INT)Markers.size());
        ReportEndPath();
    }

    UViewport* Viewport_ = nullptr;

    void CheckPawns()
    {
        INT Pawns = 0, Enemies = 0, Frozen = 0;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || !IsA(Actor, "Pawn"))
                continue;
            Pawns++;
            const FVector& L = Actor->Location;
            if (std::isnan(L.X) || std::isnan(L.Y) || std::isnan(L.Z))
                Report(std::string("nan location ") + Actor->GetName());
            const BYTE* Team = FieldPtr<BYTE>(Actor, TEXT("TeamIndex"));
            if (Team && (*Team == 4 || *Team == 5 || *Team == 8))
                Enemies++;
            if (Actor->Mesh && !Actor->IsAnimating(0) && !Actor->bHidden)
            {
                Frozen++;
                Report(std::string("not animating ") + Actor->GetClass()->GetName());
            }
        }
        APawn* Player = Viewport_ && Viewport_->Actor ? Viewport_->Actor->Pawn : nullptr;
        GLog->Logf(TEXT("AT: pawns %d enemies %d frozen %d t=%.0f at %.0f,%.0f,%.0f"), Pawns, Enemies, Frozen, appSeconds() - LevelStart, Player ? Player->Location.X : 0.f, Player ? Player->Location.Y : 0.f, Player ? Player->Location.Z : 0.f);
    }

    void KillEnemies(APawn* Player)
    {
        static UClass* Damage = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("DamageType"), 0));
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || Actor == Player || !IsA(Actor, "Pawn"))
                continue;
            const BYTE* Team = FieldPtr<BYTE>(Actor, TEXT("TeamIndex"));
            if (Team && (*Team == 4 || *Team == 5 || *Team == 8))
                Actor->eventTakeDamage(1000000.f, Player, Actor->Location, FVector(0, 0, 0), Damage, NAME_None);
        }
    }

    // steps every scripted controller that waits on something the player would do
    void Solve(UViewport* Viewport, APawn* Player)
    {
        const double Now = appSeconds();
        std::string Waiting;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || !IsA(Actor, "ScriptedController"))
                continue;
            UObject** CurrentPtr = FieldPtr<UObject*>(Actor, TEXT("CurrentAction"));
            UObject* Action = CurrentPtr ? *CurrentPtr : nullptr;
            if (!Action)
                continue;
            const char* ClassName = Action->GetClass()->GetName();
            Waiting += ClassName;
            Waiting += " ";
            if (!strcmp(ClassName, "ACTION_WaitForEvent"))
            {
                FName* Event = FieldPtr<FName>(Action, TEXT("ExternalEvent"));
                const std::string Name = **Event;
                double& Last = EventTimes[Name];
                if (Now - Last > 25.0)
                {
                    Last = Now;
                    Exec(Viewport, std::string("Trig ") + Name);
                }
            }
            else if (!strcmp(ClassName, "ACTION_WaitForPlayer"))
            {
                AController* Controller = static_cast<AController*>(Actor);
                const FVector Target = Controller->Pawn ? Controller->Pawn->Location : Actor->Location;
                double& Last = EventTimes[std::string("player ") + Actor->GetName()];
                if (Now - Last > 15.0)
                {
                    Last = Now;
                    Teleport(Viewport, Target);
                }
            }
        }
        LastWaiting = Waiting;
    }


    // true for a collision action aimed at a teleporter that leaves the level
    bool TargetsExit(UObject* Action)
    {
        if (!IsA(Action, "ACTION_SetCollision"))
            return false;
        const FName Target = *FieldPtr<FName>(Action, TEXT("CollideActorTag"));
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            FString* Url = Actor && IsA(Actor, "Teleporter") ? FieldPtr<FString>(Actor, TEXT("URL")) : nullptr;
            if (Url && strpbrk(**Url, "/#") && Actor->Tag == Target)
                return true;
        }
        return false;
    }

    // reports where each script that ends the level has got to
    void ReportEndPath()
    {
        INT Sequences = 0;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || !IsA(Actor, "ScriptedSequence"))
                continue;
            TArray<UObject*>* Actions = FieldPtr<TArray<UObject*>>(Actor, TEXT("Actions"));
            INT End = -1;
            for (INT j = 0; Actions && j < Actions->Num(); j++)
            {
                if ((*Actions)[j] && (IsA((*Actions)[j], "ACTION_ChangeLevel") || TargetsExit((*Actions)[j])))
                    End = j;
            }
            if (End < 0)
                continue;
            Sequences++;
            std::string Line = std::string("end script ") + Actor->GetName() + " tag=" + *Actor->Tag + " actions=" + std::to_string(Actions->Num()) + " exitaction=" + std::to_string(End);
            INT Runners = 0;
            for (INT k = 0; k < Level->Actors.Num(); k++)
            {
                AActor* Runner = Level->Actors[k];
                if (!Runner || Runner->bDeleteMe || !IsA(Runner, "ScriptedController") || *FieldPtr<AActor*>(Runner, TEXT("SequenceScript")) != Actor)
                    continue;
                Runners++;
                UObject* Current = *FieldPtr<UObject*>(Runner, TEXT("CurrentAction"));
                Line += " at=" + std::to_string(*FieldPtr<INT>(Runner, TEXT("ActionNum"))) + " " + (Current ? Current->GetClass()->GetName() : "none");
                FName* Event = Current ? FieldPtr<FName>(Current, TEXT("ExternalEvent")) : nullptr;
                if (Event)
                    Line += std::string(":") + **Event;
            }
            if (!Runners)
                Line += " not running";
            FString* Url = FieldPtr<FString>((*Actions)[End], TEXT("URL"));
            if (Url)
                Line += std::string(" url=") + **Url;
            Report(Line);
        }
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            FString* Url = Actor && !Actor->bDeleteMe && IsA(Actor, "Teleporter") ? FieldPtr<FString>(Actor, TEXT("URL")) : nullptr;
            if (!Url || !strpbrk(**Url, "/#"))
                continue;
            Sequences++;
            Report(std::string("end teleporter ") + Actor->GetName() + " url=" + **Url + " enabled=" + std::to_string(BoolField(Actor, TEXT("bEnabled"))) + " collide=" + std::to_string((INT)Actor->bCollideActors) + " static=" + std::to_string((INT)Actor->bStatic) + " world=" + std::to_string((INT)Actor->bWorldGeometry) + " nze=" + std::to_string((INT)Actor->bBlockNonZeroExtentTraces) + " pawnsonly=" + std::to_string((INT)Actor->bOnlyAffectPawns) + " r=" + std::to_string((INT)Actor->CollisionRadius) + " h=" + std::to_string((INT)Actor->CollisionHeight));
        }
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (Actor && IsA(Actor, "ExplosiveCharge"))
                Report(std::string("end charge ") + Actor->GetName() + " state=" + StateName(Actor) + " deleted=" + std::to_string((INT)Actor->bDeleteMe));
        }
        if (!Sequences)
            Report("end script none");
    }

    // logs the state a save has to bring back
    void LogState(const char* Label, APlayerController* PC)
    {
        APawn* Pawn = PC->Pawn;
        INT Actors = 0, Weapons = 0, Pawns = 0;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe)
                continue;
            Actors++;
            Weapons += IsA(Actor, "Inventory") && Actor->Owner == Pawn;
            Pawns += IsA(Actor, "Pawn");
        }
        FLOAT* Health = Pawn ? FieldPtr<FLOAT>(Pawn, TEXT("Health")) : nullptr;
        GLog->Logf(TEXT("AT: state %s map=%s pos=%.0f,%.0f,%.0f health=%.0f items=%d pawns=%d actors=%d pcstate=%s time=%.1f"), Label, LevelName.c_str(),
                   Pawn ? Pawn->Location.X : 0.f, Pawn ? Pawn->Location.Y : 0.f, Pawn ? Pawn->Location.Z : 0.f, Health ? *Health : -1.f, Weapons, Pawns, Actors,
                   PC->GetStateFrame() && PC->GetStateFrame()->StateNode ? PC->GetStateFrame()->StateNode->GetName() : "none", PC->Level->TimeSeconds);
    }


    // lists script data the warnings point at: missing condition actors and empty action slots
    void DumpScripts()
    {
        std::set<std::string> Conditions;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (Actor && IsA(Actor, "TriggeredCondition"))
                Conditions.insert(*Actor->Tag);
        }
        for (INT Index = 0; Index < Level->Actors.Num(); Index++)
        {
            AActor* It = Level->Actors[Index];
            if (!It)
                continue;
            TArray<UObject*>* Actions = FieldPtr<TArray<UObject*>>(It, TEXT("Actions"));
            if (!Actions)
                continue;
            std::string Line;
            bool bNull = false;
            for (INT i = 0; i < Actions->Num(); i++)
            {
                UObject* Action = (*Actions)[i];
                bNull |= !Action;
                Line += Action ? Action->GetClass()->GetName() + 7 : "NULL";
                Line += " ";
                if (Action && !strcmp(Action->GetClass()->GetName(), "ACTION_IfCondition"))
                {
                    FName* Tag = FieldPtr<FName>(Action, TEXT("TriggeredConditionTag"));
                    GLog->Logf(TEXT("AT: ifcondition %s tag=%s found=%d"), It->GetName(), **Tag, (INT)Conditions.count(**Tag));
                }
            }
            if (bNull)
                GLog->Logf(TEXT("AT: nullaction %s: %s"), It->GetName(), Line.c_str());
        }
    }


    // equips each carried weapon, fires it at a summoned droid and logs ammo, projectiles and damage
    std::vector<std::string> WeaponNames;
    size_t WeaponIndex = 0;
    int WeaponPhase = 0;
    bool bGrenade = false;
    AActor* Dummy = nullptr;

    AActor* FindNewest(const char* ClassName)
    {
        for (INT i = Level->Actors.Num() - 1; i >= 0; i--)
        {
            AActor* Actor = Level->Actors[i];
            if (Actor && !Actor->bDeleteMe && !strcmp(Actor->GetClass()->GetName(), ClassName))
                return Actor;
        }
        return nullptr;
    }

    void LogWeapon(const char* Label, APawn* Pawn)
    {
        AWeapon* Weapon = Pawn->Weapon;
        AActor* Ammo = Weapon ? *FieldPtr<AActor*>(Weapon, TEXT("AmmoType")) : nullptr;
        INT* Count = Ammo ? FieldPtr<INT>(Ammo, TEXT("AmmoAmount")) : nullptr;
        INT Projectiles = 0;
        for (INT i = 0; i < Level->Actors.Num(); i++)
            Projectiles += Level->Actors[i] && !Level->Actors[i]->bDeleteMe && IsA(Level->Actors[i], "Projectile");
        FLOAT* Health = Dummy && !Dummy->bDeleteMe ? FieldPtr<FLOAT>(Dummy, TEXT("Health")) : nullptr;
        GLog->Logf(TEXT("AT: weapon %s %s anim=%d ammo=%d proj=%d target=%.0f"), Label, Weapon ? Weapon->GetClass()->GetName() : "none", Weapon ? (INT)Weapon->IsAnimating(0) : -1,
                   Count ? *Count : -1, Projectiles, Health ? *Health : -1.f);
    }

    void RunWeapons(UEngine* Engine, UViewport* Viewport, APawn* Pawn, double Now)
    {
        if (Now < NextStep)
            return;
        NextStep = Now + 1.5;
        if (WeaponNames.empty())
        {
            for (AActor* Item = Pawn->Inventory; Item; Item = Item->Inventory)
            {
                if (IsA(Item, "Weapon"))
                    WeaponNames.push_back(std::string(Item->GetClass()->GetOuter()->GetName()) + "." + Item->GetClass()->GetName());
            }
            GLog->Logf(TEXT("AT: weapons %d"), (INT)WeaponNames.size());
        }
        if (WeaponIndex >= WeaponNames.size())
        {
            GLog->Logf(TEXT("AT: weapons done"));
            Engine->Exec(TEXT("EXIT"), *GLog);
            NextStep = Now + 1000.0;
            return;
        }
        switch (WeaponPhase++)
        {
        case 0:
            bGrenade = false;
            for (AActor* Item = Pawn->Inventory; Item; Item = Item->Inventory)
            {
                BYTE* Type = FieldPtr<BYTE>(Item, TEXT("WeaponType"));
                if (Type && *Type == 3 && WeaponNames[WeaponIndex].find(Item->GetClass()->GetName()) != std::string::npos)
                {
                    bGrenade = true;
                    *FieldPtr<AActor*>(Pawn, TEXT("CurrentGrenade")) = Item;
                }
            }
            if (!bGrenade)
                Exec(Viewport, "GetWeapon " + WeaponNames[WeaponIndex]);
            break;
        case 1:
        {
            static UClass* DroidClass = UObject::StaticLoadClass(AActor::StaticClass(), nullptr, TEXT("CTCharacters.BattleDroid"), nullptr, 0, nullptr);
            const FVector Dir = Viewport->Actor->Rotation.Vector();
            Dummy = Level->SpawnActor(DroidClass, NAME_None, Pawn->Location + FVector(Dir.X, Dir.Y, 0.f) * 250.f, FRotator(0, 0, 0));
            GLog->Logf(TEXT("AT: target %s"), Dummy ? Dummy->GetName() : "none");
            break;
        }
        case 2: LogWeapon(bGrenade ? "grenade" : "start", Pawn); Exec(Viewport, bGrenade ? "ThrowGrenade" : "Fire"); break;
        case 3: LogWeapon("firing", Pawn); break;
        case 4: Exec(Viewport, "StopFire"); LogWeapon("fired", Pawn); Exec(Viewport, "AltFire"); break;
        case 5: Exec(Viewport, "StopFire"); LogWeapon("alt", Pawn); Exec(Viewport, "ForceReload"); break;
        case 6:
            LogWeapon("reload", Pawn);
            if (Dummy && !Dummy->bDeleteMe)
                Viewport->Actor->XLevel->DestroyActor(Dummy);
            Dummy = nullptr;
            WeaponPhase = 0;
            WeaponIndex++;
            break;
        }
    }


    void LogSquad(const char* Label, APawn* Player)
    {
        std::string Line;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || Actor == Player || !IsA(Actor, "Pawn") || static_cast<APawn*>(Actor)->Squad != Player->Squad)
                continue;
            char Text[320];
            AController* Controller = static_cast<APawn*>(Actor)->Controller;
            const FStateFrame* Frame = Controller ? Controller->GetStateFrame() : nullptr;
            snprintf(Text, sizeof(Text), "%s:%.0f,%s,%s,v%.0f ", Actor->GetClass()->GetName(), (Actor->Location - Player->Location).Size(), Controller ? Controller->GetClass()->GetName() : "none",
                     Frame && Frame->StateNode ? Frame->StateNode->GetName() : "-", Actor->Velocity.Size());
            Line += Text;
        }
        GLog->Logf(TEXT("AT: squad %s %s"), Label, Line.c_str());
    }

    size_t ModeStep = 0;
    int MenuPhase = 0;

    // scripted checks with fixed times. returns true while a mode owns the tick.
    bool RunMode(const std::string& Mode, UEngine* Engine, UViewport* Viewport, APlayerController* PC, double Age)
    {
        struct FStep { double At; const char* Command; };
        static const FStep Save[] = {
            {25, "=state before"}, {26, "#SaveGame attest"}, {33, "=state saved"}, {34, "$teleport"}, {38, "=state moved"},
            {40, "LoadGame attest"}, {62, "=state loaded"}, {80, "=state later"}, {82, "@"}};
        static const FStep Incap[] = {
            {20, "=state alive"}, {21, "!damage"}, {25, "=state hit1"}, {35, "=state wait1"}, {60, "=state wait2"}, {62, "Revive"},
            {66, "=state revived"}, {68, "!damage"}, {72, "=state hit2"}, {110, "=state wait3"}, {112, "@"}};
        const FStep* Steps = Mode == "save" ? Save : Incap;
        const size_t Count = Mode == "save" ? sizeof(Save) / sizeof(Save[0]) : sizeof(Incap) / sizeof(Incap[0]);
        while (ModeStep < Count && Age >= Steps[ModeStep].At)
        {
            const char* Command_ = Steps[ModeStep++].Command;
            if (Command_[0] == '=')
                LogState(Command_ + 7, PC);
            else if (Command_[0] == '#')
                Engine->Exec(Command_ + 1, *GLog);
            else if (Command_[0] == '$')
            {
                if (!Stops.empty())
                    Teleport(Viewport, Stops[Stops.size() / 2]);
            }
            else if (Command_[0] == '@')
                Engine->Exec(TEXT("EXIT"), *GLog);
            else if (Command_[0] == '!')
            {
                if (PC->Pawn)
                {
                    static UClass* Damage = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("DamageType"), 0));
                    PC->Pawn->eventTakeDamage(100000.f, nullptr, PC->Pawn->Location, FVector(0, 0, 0), Damage, NAME_None);
                }
            }
            else
                Exec(Viewport, Command_);
        }
        return true;
    }

    // opens each menu class in turn over the running level
    bool RunMenus(UViewport* Viewport, double Now)
    {
        static std::vector<std::string> Names = [] {
            std::vector<std::string> Out;
            const char* Text = getenv("AIWHA_AUTOTEST_MENUS");
            std::string Rest = Text ? Text : "";
            while (!Rest.empty())
            {
                const size_t Comma = Rest.find(',');
                Out.push_back(Rest.substr(0, Comma));
                Rest = Comma == std::string::npos ? "" : Rest.substr(Comma + 1);
            }
            return Out;
        }();
        if (Now < NextStep)
            return true;
        NextStep = Now + 1.0;
        if (ModeStep >= Names.size())
        {
            GLog->Logf(TEXT("AT: menus done"));
            GEngine->Exec(TEXT("EXIT"), *GLog);
            NextStep = Now + 1000.0;
            return true;
        }
        if (MenuPhase == 0)
            
        {
            struct { FString Menu; UBOOL bDisconnect; FString Msg1; FString Msg2; } Parms;
            Parms.Menu = FString(Names[ModeStep].c_str());
            Parms.bDisconnect = 0;
            static FName NAME_ClientOpenMenu(TEXT("ClientOpenMenu"), FNAME_Intrinsic);
            Viewport->Actor->ProcessEvent(Viewport->Actor->FindFunctionChecked(NAME_ClientOpenMenu), &Parms);
        }
        else if (MenuPhase == 2)
            GMetalDumpRequest = true;
        else if (MenuPhase == 3)
        {
            UObject* Console = Viewport->Console;
            if (Console)
                Console->ProcessEvent(Console->FindFunctionChecked(FName(TEXT("KeyMenuClose"), FNAME_Intrinsic)), nullptr);
            ModeStep++;
        }
        MenuPhase = (MenuPhase + 1) % 4;
        return true;
    }

    std::string LastWaiting;

    const char* StateName(AActor* Actor)
    {
        const FStateFrame* Frame = Actor->GetStateFrame();
        return Frame && Frame->StateNode ? Frame->StateNode->GetName() : "none";
    }

    bool MovePawn(APawn* Pawn, const FVector& Where)
    {
        struct
        {
            FVector Location;
            UBOOL bNoCheck;
            UBOOL ReturnValue;
        } Params = {Where + FVector(0, 0, 60.f), 0, 0};
        Pawn->ProcessEvent(Pawn->FindFunctionChecked(FName(TEXT("SetLocation"), FNAME_Intrinsic)), &Params);
        GLog->Logf(TEXT("AT: team move %s to %.0f,%.0f,%.0f ok=%d"), Pawn->GetName(), Where.X, Where.Y, Where.Z, Params.ReturnValue);
        return Params.ReturnValue != 0;
    }

    void KillPawn(APawn* Victim, APawn* Killer)
    {
        static UClass* Damage = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("DamageType"), 0));
        GLog->Logf(TEXT("AT: team kill %s by %s"), Victim->GetName(), Killer->GetName());
        Victim->eventTakeDamage(1000000.f, Killer, Victim->Location, FVector(0, 0, 0), Damage, NAME_None);
    }

    static INT BoolField(UObject* Object, const TCHAR* Name)
    {
        UBoolProperty* Property = FindField<UBoolProperty>(Object->GetClass(), Name);
        return Property ? (*reinterpret_cast<DWORD*>(reinterpret_cast<BYTE*>(Object) + Property->Offset) & Property->BitMask()) != 0 : -1;
    }

    static INT TeamOf(AActor* Controller_)
    {
        UObject* Info = *FieldPtr<UObject*>(Controller_, TEXT("PlayerReplicationInfo"));
        UObject* Team = Info ? *FieldPtr<UObject*>(Info, TEXT("Team")) : nullptr;
        return Team ? *FieldPtr<INT>(Team, TEXT("TeamIndex")) : -1;
    }

    // two real players on opposite teams. the host moves and kills both pawns, the client only reports what replicates.
    void RunTeam(UEngine* Engine, UViewport* Viewport, APlayerController* PC, bool bHost, double Now, double Age)
    {
        AActor* Info = nullptr;
        AActor* Game = nullptr;
        AActor* Flags[2] = {nullptr, nullptr};
        std::vector<APlayerController*> Players;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe)
                continue;
            if (IsA(Actor, "GameReplicationInfo"))
                Info = Actor;
            else if (IsA(Actor, "GameInfo"))
                Game = Actor;
            else if (IsA(Actor, "CTFFlag"))
                Flags[*FieldPtr<BYTE>(Actor, TEXT("TeamNum")) & 1] = Actor;
            else if (IsA(Actor, "PlayerController"))
                Players.push_back(static_cast<APlayerController*>(Actor));
        }
        UObject** Teams = Info ? FieldPtr<UObject*>(Info, TEXT("Teams")) : nullptr;
        char Line[256];
        snprintf(Line, sizeof(Line), "team status score=%.0f,%.0f flags=%s,%s held=%d,%d game=%s pc=%s", Teams && Teams[0] ? *FieldPtr<FLOAT>(Teams[0], TEXT("Score")) : -1.f,
                 Teams && Teams[1] ? *FieldPtr<FLOAT>(Teams[1], TEXT("Score")) : -1.f, Flags[0] ? StateName(Flags[0]) : "none", Flags[1] ? StateName(Flags[1]) : "none",
                 Flags[0] ? BoolField(Flags[0], TEXT("bHeld")) : -1, Flags[1] ? BoolField(Flags[1], TEXT("bHeld")) : -1, Game ? StateName(Game) : "client", StateName(PC));
        Report(Line);
        // the client outlasts the host so it sees the whole match and the travel
        if (Age >= LevelSeconds + (bHost ? 0.0 : 40.0) || (Travels >= (bHost ? 1 : 2) && Age >= 40.0))
        {
            if (!bFinished)
            {
                bFinished = true;
                GLog->Logf(TEXT("AT: team end %s"), Line);
                Engine->Exec(TEXT("EXIT"), *GLog);
            }
            return;
        }
        if (!PC->Pawn && Age >= 12.0 && Now >= NextHealth)
        {
            NextHealth = Now + 3.0;
            // the team menu takes Enter, whose default is auto select (the pad's A reached it only while a
            // controller was on, and none is by default); a dead or waiting player presses fire
            if (!strcmp(StateName(PC), "ChooseTeam"))
            {
                GLog->Logf(TEXT("AT: press enter"));
                Engine->InputEvent(Viewport, 0x0d, 1, 0.f);
                Engine->InputEvent(Viewport, 0x0d, 5, 0.f);
            }
            else
                PressFire(Engine, Viewport);
        }
        if (!bHost || !Game || !strcmp(StateName(Game), "MatchOver") || Now < NextStep || Age < 16.0)
            return;
        APlayerController* Other = nullptr;
        for (APlayerController* Player : Players)
        {
            if (Player != PC)
                Other = Player;
        }
        const INT HostTeam = TeamOf(PC);
        const INT OtherTeam = Other ? TeamOf(Other) : -1;
        if (!Other || HostTeam < 0 || OtherTeam < 0 || HostTeam == OtherTeam || !PC->Pawn || !Other->Pawn)
        {
            char Wait[96];
            snprintf(Wait, sizeof(Wait), "team waiting players=%d teams=%d,%d", (INT)Players.size(), HostTeam, OtherTeam);
            Report(Wait);
            return;
        }
        NextStep = Now + 3.0;
        const size_t Step = ModeStep++;
        if (!Flags[0] || !Flags[1])
        {
            // team deathmatch: three kills each way, then the host wins it
            if (Step >= 3 && Step < 6)
                KillPawn(PC->Pawn, Other->Pawn);
            else
                KillPawn(Other->Pawn, PC->Pawn);
            return;
        }
        // both captures, a dropped flag returned by its team, then host captures until the match ends
        switch (Step)
        {
        case 0: MovePawn(PC->Pawn, Flags[OtherTeam]->Location); break;
        case 1: MovePawn(PC->Pawn, Flags[HostTeam]->Location); break;
        case 2: MovePawn(Other->Pawn, Flags[HostTeam]->Location); break;
        case 3: MovePawn(Other->Pawn, Flags[OtherTeam]->Location); break;
        case 4: MovePawn(PC->Pawn, Flags[OtherTeam]->Location); break;
        case 5: KillPawn(PC->Pawn, Other->Pawn); break;
        case 6: MovePawn(Other->Pawn, Flags[OtherTeam]->Location); break;
        default: MovePawn(PC->Pawn, Flags[(Step & 1) ? OtherTeam : HostTeam]->Location); break;
        }
    }

    // AIWHA_AUTOTEST_MODE=smoke, for tools/smoke_maps.py: the map named on the command line (Entry when none is) runs
    // for the test's seconds of game time and nothing is cheated. a menu that pauses the game, as the briefing shown
    // when loading ends and the hint screens do, gets Enter as a key press (a driven run lets the credits roll). AIWHA_AUTOTEST_SHOTS="5,30" asks for a
    // frame dump at those game times, and each pausing menu gets one too.
    // with AIWHA_AUTOPILOT=1 the player is driven through the map instead (PortAutopilot.cpp), and a map still
    // running at the end of its time is ended with the level-skip cheat. AIWHA_SMOKE_FOLLOW=1 then follows each
    // map's travel to the next one, so a whole campaign plays in one run, until Entry (the menus) has run its time,
    // or until the map AIWHA_SMOKE_UNTIL names starts.
    // AIWHA_SMOKE_SAVECHECK=<seconds> quick-saves each map that long after it starts, then quick-loads that save 20
    // seconds later, and logs the player's state at both, so the two can be compared.
    std::string SmokeTarget;
    // the saves written so far and their times, to log each checkpoint and save as it is written
    std::map<std::string, QWORD> SmokeSaves;
    double SmokeNextSaveScan = 0.0;
    bool bSmokeSavesSeen = false;
    bool bSmokeSkipped = false;
    double SmokeSkipAt = 0.0;
    double SmokeNextExtended = 0.0;
    INT SmokeSaveStep = 0;
    INT ProfileSerial = 0;
    FLOAT SmokeNextState = 15.f;
    // which of the levels begun so far is the map's; a new level can be allocated where the last one was
    INT LevelSerial = 0, SmokeSerial = 0;
    FLOAT SmokeStart = 0.f, SmokeLastTime = 0.f;
    double SmokeRealStart = 0.0, SmokeNextStatus = 0.0, SmokeMenuSince = 0.0, SmokeNextPress = 0.0, SmokeLastFrames = 0.0;
    std::string SmokeMenu;
    std::vector<double> SmokeShots;
    size_t SmokeShot = 0;
    INT SmokeFrames = 0, SmokeStatusFrames = 0, SmokePresses = 0;
    bool bSmokeMenuShot = false, bSmokeEnterDown = false, bSmokeYesChosen = false;
    INT SmokeLoads = 0, SmokeAsked = 0;   // loads of the last save after a death, and how many were asked for

    static std::string Lower(std::string Text)
    {
        for (char& C : Text)
            C = static_cast<char>(tolower(static_cast<unsigned char>(C)));
        return Text;
    }

    // logs each save file written or rewritten since the last look: "AT: smoke saved <container>/<file> t=<game s>"
    void ScanSaves(FLOAT Time)
    {
        FString Root = GSys->SavePath;
        TArray<FString> Folders = GFileManager->FindFiles(*(Root * TEXT("*")), 0, 1);
        for (INT i = 0; i < Folders.Num(); i++)
        {
            TArray<FString> Files = GFileManager->FindFiles(*(Root * *Folders[i] * TEXT("*.cts")), 1, 0);
            for (INT j = 0; j < Files.Num(); j++)
            {
                const QWORD Stamp = GFileManager->GetFileTime(*(Root * *Folders[i] * *Files[j]));
                const std::string Name = std::string(*Folders[i]) + "/" + *Files[j];
                auto Known = SmokeSaves.find(Name);
                if (Known != SmokeSaves.end() && Known->second == Stamp)
                    continue;
                SmokeSaves[Name] = Stamp;
                if (bSmokeSavesSeen)
                {
                    GLog->Logf(TEXT("AT: smoke saved %s map=%s t=%.1f"), Name.c_str(), SmokeTarget.c_str(), Time);
                    if (SmokeSaveStep == 1 && Name.find("QuickSave") != std::string::npos)
                        SmokeSaveStep = 2;
                }
            }
        }
        bSmokeSavesSeen = true;
    }

    // the map has not started yet: says so every ten seconds, so the log shows that the game runs, and gives up after
    // two minutes, since a hint screen that nobody closes keeps a map paused for ever and looks like a hang
    double SmokeWaitStart = 0.0, SmokeNextWait = 0.0;
    void SmokeWait(UEngine* Engine, double Now, const char* What)
    {
        if (SmokeWaitStart == 0.0)
        {
            SmokeWaitStart = Now;
            SmokeNextWait = Now + 10.0;
        }
        if (Now < SmokeNextWait)
            return;
        SmokeNextWait = Now + 10.0;
        GLog->Logf(TEXT("AT: smoke waiting for %s target=%s level=%s real=%.1f"), What, SmokeTarget.c_str(), LevelName.c_str(), Now - SmokeWaitStart);
        if (Now - SmokeWaitStart < 120.0)
            return;
        bFinished = true;
        GLog->Logf(TEXT("AT: smoke gave up waiting for %s"), What);
        Engine->Exec(TEXT("EXIT"), *GLog);
    }

    void RunSmoke(UEngine* Engine, UViewport* Viewport)
    {
        if (bFinished)
            return;
        const double Now = appSeconds();
        if (SmokeTarget.empty())
        {
            // the map is the command line's first word, unless that is an option
            std::string Word = appCmdLine();
            Word = Word.substr(Word.find_first_not_of(' ') == std::string::npos ? Word.size() : Word.find_first_not_of(' '));
            Word = Word.substr(0, Word.find_first_of(" ?"));
            if (Word.empty() || Word[0] == '-')
                Word = "Entry";
            SmokeTarget = Lower(Word.substr(0, Word.rfind('.')));
            const char* Text = getenv("AIWHA_AUTOTEST_SHOTS");
            std::string Rest = Text ? Text : "";
            while (!Rest.empty())
            {
                const size_t Comma = Rest.find(',');
                SmokeShots.push_back(atof(Rest.c_str()));
                Rest = Comma == std::string::npos ? "" : Rest.substr(Comma + 1);
            }
        }
        // AIWHA_SMOKE_PROFILE=<name>: a new profile of that name, made and loaded at the start, as a player has one.
        // without one the game names its saves after no profile and the save folder refuses them. the map is then
        // opened again, so it starts with the profile's player as a player's map does (a save keeps the player's
        // name, and a map loaded before the profile was would keep the wrong one)
        static INT ProfileStep = 0;
        static const char* const Profile = getenv("AIWHA_SMOKE_PROFILE");
        if (Profile && ProfileStep == 0 && GProfileManager)
        {
            ProfileStep = 1;
            char Command_[160];
            snprintf(Command_, sizeof(Command_), "PROFILE NEW DEVICE=0 NAME=%s FACE=0", Profile);
            Engine->Exec(Command_, *GLog);
            snprintf(Command_, sizeof(Command_), "PROFILE LOAD DEVICE=0 NAME=%s", Profile);
            Engine->Exec(Command_, *GLog);
            GLog->Logf(TEXT("AT: smoke profile %s, opening %s again"), *GProfileManager->GetCurrentProfileName(), SmokeTarget.c_str());
            snprintf(Command_, sizeof(Command_), "OPEN %s", SmokeTarget.c_str());
            Engine->Exec(Command_, *GLog);
            ProfileSerial = LevelSerial;
            return;
        }
        if (Profile && ProfileStep == 1)
        {
            if (LevelSerial == ProfileSerial)
            {
                SmokeWait(Engine, Now, "the map to open again");
                return;
            }
            ProfileStep = 2;
            SmokeWaitStart = 0.0;
        }
        if (bSmokeEnterDown)
        {
            bSmokeEnterDown = false;
            Engine->InputEvent(Viewport, 0x0d, 5, 0.f);
        }
        ALevelInfo* Info = Level->GetLevelInfo();
        if (!SmokeSerial)
        {
            if (Lower(LevelName) != SmokeTarget)
            {
                SmokeWait(Engine, Now, "the map");
                return;
            }
            SmokeSerial = LevelSerial;
            SmokeStart = Info->TimeSeconds;
            SmokeRealStart = SmokeLastFrames = Now;
            SmokeNextStatus = Now + 5.0;
            GLog->Logf(TEXT("AT: smoke start map=%s"), LevelName.c_str());
        }
        else if (LevelSerial != SmokeSerial || Info->TimeSeconds < SmokeLastTime)
        {
            // the map ended itself: a briefing that goes on to its level, or a level that was finished or started
            // again, which shows only in its clock when the new level has the old one's name and place in memory
            static const bool bDrive = getenv("AIWHA_AUTOPILOT") != nullptr;
            static const bool bFollow = getenv("AIWHA_SMOKE_FOLLOW") != nullptr;
            // a quick load starts the same map again: that is the save check, not the map's end
            if (SmokeSaveStep == 3 && Lower(LevelName) == SmokeTarget)
            {
                SmokeSaveStep = 4;
                SmokeSerial = LevelSerial;
                SmokeLastTime = Info->TimeSeconds;
                GLog->Logf(TEXT("AT: smoke reloaded map=%s"), LevelName.c_str());
                return;
            }
            // so is the last save loaded after a death, for a driven run: it plays on, five times at most
            if (bDrive && SmokeAsked > SmokeLoads && SmokeLoads < 5 && Lower(LevelName) == SmokeTarget)
            {
                SmokeLoads = SmokeAsked;
                SmokeSerial = LevelSerial;
                SmokeStart += Info->TimeSeconds - SmokeLastTime;
                SmokeLastTime = Info->TimeSeconds;
                SmokeNextState = Info->TimeSeconds - SmokeStart;
                GLog->Logf(TEXT("AT: smoke reloaded map=%s after a death, load %d, game=%.1f"), LevelName.c_str(), SmokeLoads, SmokeLastTime - SmokeStart);
                return;
            }
            GLog->Logf(TEXT("AT: smoke left map=%s for=%s real=%.1f how=%s game=%.1f"), SmokeTarget.c_str(), LevelName.c_str(), Now - SmokeRealStart,
                       bSmokeSkipped ? "skip" : "own", SmokeLastTime - SmokeStart);
            if (bDrive)
                PortAutopilotSummary();
            if (!bFollow)
            {
                bFinished = true;
                Engine->Exec(TEXT("EXIT"), *GLog);
                return;
            }
            // on to the next map as the next part of the run, unless it is the one AIWHA_SMOKE_UNTIL names
            static const char* const Until = getenv("AIWHA_SMOKE_UNTIL");
            if (Until && Lower(LevelName) == Lower(Until))
            {
                bFinished = true;
                GLog->Logf(TEXT("AT: smoke start map=%s"), LevelName.c_str());
                GLog->Logf(TEXT("AT: smoke done map=%s t=0.0 real=0.0 frames=0 until"), Lower(LevelName).c_str());
                Engine->Exec(TEXT("EXIT"), *GLog);
                return;
            }
            SmokeTarget = Lower(LevelName);
            SmokeSerial = LevelSerial;
            SmokeStart = Info->TimeSeconds;
            SmokeRealStart = SmokeLastFrames = Now;
            SmokeNextStatus = Now + 5.0;
            SmokeShot = 0;
            SmokeFrames = SmokeStatusFrames = 0;
            SmokeMenu.clear();
            bSmokeSkipped = false;
            SmokeSaveStep = 0;
            SmokeNextState = 15.f;
            GLog->Logf(TEXT("AT: smoke start map=%s"), LevelName.c_str());
        }
        SmokeFrames++;
        SmokeLastTime = Info->TimeSeconds;
        const FLOAT Time = Info->TimeSeconds - SmokeStart;
        APlayerController* PC = Viewport->Actor;
        AMenu* Menu = Viewport->Console ? Viewport->Console->CurMenu : nullptr;
        const std::string MenuName = Menu ? reinterpret_cast<UObject*>(Menu)->GetClass()->GetName() : "none";
        const bool bPaused = Info->Pauser != nullptr;
        if (MenuName != SmokeMenu)
        {
            SmokeMenu = MenuName;
            SmokeMenuSince = Now;
            SmokeNextPress = Now + 2.5;
            bSmokeMenuShot = false;
            GLog->Logf(TEXT("AT: smoke menu %s paused=%d t=%.1f real=%.1f"), MenuName.c_str(), (INT)bPaused, Time, Now - SmokeRealStart);
        }
        if (Now >= SmokeNextSaveScan)
        {
            SmokeNextSaveScan = Now + 1.0;
            ScanSaves(Time);
        }
        static const bool bDrive = getenv("AIWHA_AUTOPILOT") != nullptr;
        if (bDrive)
        {
            if (Menu && bPaused)
                PortAutopilotRelease();
            else
                PortAutopilotTick(Engine, Viewport, Level);
        }
        // what a map change has to carry: the player's health, items and squad, 15 s into each map and every
        // minute after, so the last of one map can be set beside the first of the next
        if (bDrive && PC && PC->Pawn && !(Menu && bPaused) && Time >= SmokeNextState)
        {
            PortSaveStateCommand(Engine, SmokeNextState <= 15.f ? "STATE smoke-arrived" : "STATE smoke-play");
            SmokeNextState = (SmokeNextState <= 15.f ? 0.f : SmokeNextState) + 60.f;
        }
        static const char* const SaveCheck = getenv("AIWHA_SMOKE_SAVECHECK");
        if (SaveCheck && PC && PC->Pawn && !(Menu && bPaused) && !bSmokeSkipped)
        {
            const FLOAT SaveAt = static_cast<FLOAT>(atof(SaveCheck));
            if (SmokeSaveStep == 0 && Time >= SaveAt)
            {
                SmokeSaveStep = 1;
                PortSaveStateCommand(Engine, "STATE smoke-saved");
                Viewport->Exec(TEXT("QuickSave"), *GLog);
                GLog->Logf(TEXT("AT: smoke quicksave t=%.1f"), Time);
            }
            else if (SmokeSaveStep == 1 && Time >= SaveAt + 20.f)
            {
                // the game's own QuickSave refuses some maps, such as the prologue
                SmokeSaveStep = 5;
                GLog->Logf(TEXT("AT: smoke quicksave refused t=%.1f"), Time);
            }
            else if (SmokeSaveStep == 2 && Time >= SaveAt + 20.f)
            {
                SmokeSaveStep = 3;
                PortSaveStateCommand(Engine, "STATE smoke-before-load");
                GLog->Logf(TEXT("AT: smoke quickload t=%.1f"), Time);
                Viewport->Exec(TEXT("QuickLoad"), *GLog);
            }
            else if (SmokeSaveStep == 4 && Time >= 3.f)
            {
                SmokeSaveStep = 5;
                PortSaveStateCommand(Engine, "STATE smoke-loaded");
            }
        }
        if (Menu && bPaused)
        {
            if (!bSmokeMenuShot && Now - SmokeMenuSince >= 1.5)
            {
                bSmokeMenuShot = true;
                GMetalDumpRequest = true;
                GLog->Logf(TEXT("AT: smoke shot menu=%s t=%.1f"), MenuName.c_str(), Time);
            }
            // a driven run watches the credits to their end: they close by themselves and go to the menus
            else if (bDrive && MenuName == "CTCreditsMenu" && Now - SmokeMenuSince < 600.0)
            {
                if (Now >= SmokeNextPress + 45.0)
                {
                    SmokeNextPress = Now;
                    GMetalDumpRequest = true;
                    GLog->Logf(TEXT("AT: smoke shot menu=%s after=%.0f"), MenuName.c_str(), Now - SmokeMenuSince);
                }
            }
            // a player that died without god mode is asked whether to load the last save: a question starts on its NO,
            // and YES is to the right of it
            else if (bDrive && MenuName == "MenuQuestionYesNo" && !bSmokeYesChosen && Now >= SmokeNextPress)
            {
                bSmokeYesChosen = true;
                SmokeAsked++;
                SmokeNextPress = Now + 0.5;
                GLog->Logf(TEXT("AT: smoke chooses yes"));
                Engine->InputEvent(Viewport, 0x27, 1, 0.f);
                Engine->InputEvent(Viewport, 0x27, 5, 0.f);
            }
            else if (Now >= SmokeNextPress)
            {
                bSmokeYesChosen = false;
                SmokeNextPress = Now + 3.0;
                SmokePresses++;
                GLog->Logf(TEXT("AT: smoke enter menu=%s press=%d"), MenuName.c_str(), SmokePresses);
                Engine->InputEvent(Viewport, 0x0d, 1, 0.f);
                bSmokeEnterDown = true;
            }
        }
        else if (SmokeShot < SmokeShots.size() && Time >= SmokeShots[SmokeShot])
        {
            SmokeShot++;
            GMetalDumpRequest = true;
            GLog->Logf(TEXT("AT: smoke shot t=%.1f"), Time);
        }
        // AIWHA_AUTOTEST_GRACE / AIWHA_AUTOTEST_MAX (tools/smoke_maps.py --grace, --max-seconds): a driven map that
        // met a goal within the last GRACE seconds of game time is not skipped at its time but played on, up to MAX
        static const double Grace = getenv("AIWHA_AUTOTEST_GRACE") ? atof(getenv("AIWHA_AUTOTEST_GRACE")) : 0.0;
        static const double MaxSeconds = getenv("AIWHA_AUTOTEST_MAX") ? atof(getenv("AIWHA_AUTOTEST_MAX")) : 0.0;
        const bool bExtended = Time >= LevelSeconds && bDrive && !bSmokeSkipped && SmokeTarget != "entry" && Grace > 0.0 && Time < MaxSeconds &&
                               PortAutopilotSinceMet() < Grace;
        if (bExtended && Now >= SmokeNextExtended)
        {
            GLog->Logf(TEXT("AT: smoke extended t=%.1f met=%.1f"), Time, PortAutopilotSinceMet());
            SmokeNextExtended = Now + 30.0;
        }
        if (Now >= SmokeNextStatus || (Time >= LevelSeconds && !bExtended))
        {
            INT Actors = 0, Pawns = 0;
            for (INT i = 0; i < Level->Actors.Num(); i++)
            {
                AActor* Actor = Level->Actors[i];
                if (!Actor || Actor->bDeleteMe)
                    continue;
                Actors++;
                if (IsA(Actor, "Pawn"))
                    Pawns++;
            }
            APawn* Pawn = PC ? PC->Pawn : nullptr;
            AActor* View = PC ? PC->ViewTarget : nullptr;
            GLog->Logf(TEXT("AT: smoke status t=%.1f real=%.1f fps=%.0f actors=%d pawns=%d pawn=%s pos=%.0f,%.0f,%.0f view=%s state=%s menu=%s paused=%d"), Time, Now - SmokeRealStart,
                       (SmokeFrames - SmokeStatusFrames) / Max(Now - SmokeLastFrames, 0.001), Actors, Pawns, Pawn ? Pawn->GetClass()->GetName() : "none", Pawn ? Pawn->Location.X : 0.f,
                       Pawn ? Pawn->Location.Y : 0.f, Pawn ? Pawn->Location.Z : 0.f, View ? View->GetClass()->GetName() : "none", PC ? StateName(PC) : "none", MenuName.c_str(), (INT)bPaused);
            SmokeNextStatus = Now + 10.0;
            SmokeStatusFrames = SmokeFrames;
            SmokeLastFrames = Now;
        }
        // a driven map still running at the end of its time is skipped; the menus' map, and a skip that does not
        // travel, end the run
        if (bExtended)
        {
            // played on: neither skipped nor ended
        }
        else if (Time >= LevelSeconds && bDrive && !bSmokeSkipped && SmokeTarget != "entry")
        {
            bSmokeSkipped = true;
            SmokeSkipAt = Now;
            PortAutopilotSkip(Engine, Viewport);
        }
        else if (Time >= LevelSeconds && (!bDrive || SmokeTarget == "entry" || Now - SmokeSkipAt > 30.0))
        {
            bFinished = true;
            if (bDrive)
                PortAutopilotSummary();
            GLog->Logf(TEXT("AT: smoke done map=%s t=%.1f real=%.1f frames=%d"), SmokeTarget.c_str(), Time, Now - SmokeRealStart, SmokeFrames);
            Engine->Exec(TEXT("EXIT"), *GLog);
        }
    }

    void Tick(UEngine* Engine, UViewport* Viewport)
    {
        Viewport_ = Viewport;
        ULevel* Current = static_cast<UGameEngine*>(Engine)->GLevel;
        if (!Current)
            return;
        const std::string CurrentName = Current->GetOuter()->GetName();
        // a map opened again has the last one's name, and now and then its level is allocated where the last one was
        if (Current != Level || GPortLevelLoads != LevelLoad || CurrentName != LevelName)
            BeginLevel(Current);
        static const char* const SmokeMode = getenv("AIWHA_AUTOTEST_MODE");
        if (SmokeMode && !strcmp(SmokeMode, "smoke"))
        {
            RunSmoke(Engine, Viewport);
            return;
        }
        APlayerController* PC = Viewport->Actor;
        const double Now = appSeconds();
        const double Age = Now - LevelStart;
        static const char* const TeamMode = getenv("AIWHA_AUTOTEST_MODE");
        if (PC && TeamMode && (!strcmp(TeamMode, "teamhost") || !strcmp(TeamMode, "teamclient")))
        {
            RunTeam(Engine, Viewport, PC, !strcmp(TeamMode, "teamhost"), Now, Age);
            return;
        }
        if (PC && !PC->Pawn && Age >= 12.0 && Now >= NextStep)
        {
            // multiplayer starts as a waiting player, and a dead one restarts the same way
            NextStep = Now + 3.0;
            const FStateFrame* Frame = PC->GetStateFrame();
            const char* State = Frame && Frame->StateNode ? Frame->StateNode->GetName() : "none";
            Report(std::string("waiting in ") + State);
            if (!strcmp(State, "ChooseTeam") || (Team++ % 2) == 0)
                Exec(Viewport, "ChangeTeam 0");
            PressFire(Engine, Viewport);
        }
        // the campaign ends on Entry, which has no pawn to reach the timeout below
        static const char* const TravelLimit = getenv("AIWHA_AUTOTEST_TRAVELS");
        if (TravelLimit && Travels >= atoi(TravelLimit) && LevelName == "Entry" && Age >= 10.0 && !bFinished)
        {
            bFinished = true;
            GLog->Logf(TEXT("AT: finished on Entry"));
            Engine->Exec(TEXT("EXIT"), *GLog);
            return;
        }
        if (!PC || !PC->Pawn)
            return;
        if (Age < 12.0)
            return;
        if (!bCheats)
        {
            bCheats = true;
            PC->ProcessEvent(PC->FindFunctionChecked(FName(TEXT("AddCheats"), FNAME_Intrinsic)), nullptr);
            if (!getenv("AIWHA_AUTOTEST_MORTAL"))
                Exec(Viewport, "TheMatulaakLives");
            Exec(Viewport, "AllWeapons");
            Exec(Viewport, "Loaded");
            Collect();
        }
        static const std::string Mode = getenv("AIWHA_AUTOTEST_MODE") ? getenv("AIWHA_AUTOTEST_MODE") : "";
        if (Mode == "dump")
        {
            if (!ModeStep++)
            {
                DumpScripts();
                Engine->Exec(TEXT("EXIT"), *GLog);
            }
            return;
        }
        if (Mode == "menu")
        {
            RunMenus(Viewport, Now);
            return;
        }
        if (Mode == "squad")
        {
            static const struct { double At; const char* What; } Script[] = {
                {20, "=start"}, {60, "=t60"}, {80, "=scripted"}, {100, "=t100"}, {81, "$"}, {82, "SquadRecall"}, {90, "=near8"}, {115, "=near33"}, {116, "SetStanceHold"},
                {117, "$"}, {135, "=hold"}, {136, "SetStanceOffensive"}, {137, "SquadRecall"}, {165, "=follow"}, {167, "@"}};
            while (ModeStep < sizeof(Script) / sizeof(Script[0]) && Age >= Script[ModeStep].At)
            {
                const char* What = Script[ModeStep++].What;
                if (What[0] == '=')
                    LogSquad(What + 1, PC->Pawn);
                else if (What[0] == '$' && getenv("AIWHA_AUTOTEST_NOTP"))
                    continue;
                else if (What[0] == '$')
                {
                    // the path node closest to 1200 units away
                    AActor* Best = nullptr;
                    FLOAT BestError = 1e10f;
                    for (INT i = 0; i < Level->Actors.Num(); i++)
                    {
                        AActor* Actor = Level->Actors[i];
                        if (!Actor || !IsA(Actor, "NavigationPoint"))
                            continue;
                        const FLOAT Error = fabsf((Actor->Location - PC->Pawn->Location).Size() - 1200.f);
                        if (Error < BestError)
                        {
                            BestError = Error;
                            Best = Actor;
                        }
                    }
                    if (Best)
                        Teleport(Viewport, Best->Location);
                }
                else if (What[0] == '@')
                    Engine->Exec(TEXT("EXIT"), *GLog);
                else
                    Exec(Viewport, What);
            }
            return;
        }
        if (Mode == "movie")
        {
            if (Age >= 14.0 && !ModeStep++)
                Exec(Viewport, std::string("PlayMovie 0 1 0 0 ") + getenv("AIWHA_AUTOTEST_MENUS"));
            if (Age >= LevelSeconds)
                Engine->Exec(TEXT("EXIT"), *GLog);
            return;
        }
        if (Mode == "weapons")
        {
            RunWeapons(Engine, Viewport, PC->Pawn, Now);
            return;
        }
        if (Mode == "skip")
        {
            if (Now >= NextHealth)
            {
                NextHealth = Now + 5.0;
                CheckPawns();
            }
            if (Age >= LevelSeconds && !ModeStep++)
                Exec(Viewport, "Darman");
            if (ModeStep && Age >= LevelSeconds + 20.0)
            {
                GLog->Logf(TEXT("AT: skip failed %s"), LevelName.c_str());
                Engine->Exec(TEXT("EXIT"), *GLog);
            }
            return;
        }
        if (Mode == "pad")
        {
            if (Now >= NextHealth)
            {
                NextHealth = Now + 1.0;
                APawn* Pawn = PC->Pawn;
                AWeapon* Weapon = Pawn->Weapon;
                AActor* Ammo = Weapon ? *FieldPtr<AActor*>(Weapon, TEXT("AmmoType")) : nullptr;
                INT* Count = Ammo ? FieldPtr<INT>(Ammo, TEXT("AmmoAmount")) : nullptr;
                GLog->Logf(TEXT("AT: pad t=%.0f pos=%.0f,%.0f,%.0f yaw=%d pitch=%d weapon=%s ammo=%d phys=%d crouch=%d state=%s"), Age, Pawn->Location.X, Pawn->Location.Y, Pawn->Location.Z,
                           PC->Rotation.Yaw & 0xffff, PC->Rotation.Pitch & 0xffff, Weapon ? Weapon->GetClass()->GetName() : "none", Count ? *Count : -1, (INT)Pawn->Physics, (INT)Pawn->bIsCrouched,
                           PC->GetStateFrame() && PC->GetStateFrame()->StateNode ? PC->GetStateFrame()->StateNode->GetName() : "none");
            }
            return;
        }
        if (!Mode.empty())
        {
            RunMode(Mode, Engine, Viewport, PC, Age);
            return;
        }
        CheckFall(PC->Pawn);
        // stress for saves during play: AIWHA_AUTOTEST_SAVEEVERY=<seconds>
        static const char* const SaveEvery = getenv("AIWHA_AUTOTEST_SAVEEVERY");
        if (SaveEvery && Now >= NextSave)
        {
            NextSave = Now + atof(SaveEvery);
            char Command_[64];
            snprintf(Command_, sizeof(Command_), "SaveGame atstress%d", static_cast<INT>(std::random_device()() & 0xffff));
            GLog->Logf(TEXT("AT: stress save"));
            Engine->Exec(Command_, *GLog);
        }
        if (Now >= NextHealth)
        {
            NextHealth = Now + 6.0;
            CheckPawns();
            ReportEndPath();
        }
        static const char* const MaxTravels = getenv("AIWHA_AUTOTEST_TRAVELS");
        if (Age >= LevelSeconds || (MaxTravels && Travels >= atoi(MaxTravels) && Age >= 40.0))
        {
            if (!bFinished)
            {
                bFinished = true;
                ReportEndPath();
                GLog->Logf(TEXT("AT: timeout %s waiting %s"), LevelName.c_str(), LastWaiting.c_str());
                Engine->Exec(TEXT("EXIT"), *GLog);
            }
            return;
        }
        static const char* const Commands[] = {
            "SwitchWeapon 1", "Fire", "StopFire", "AltFire", "ForceReload", "SwitchWeapon 2", "Fire", "StopFire", "AltFire",
            "SwitchWeapon 3", "Fire", "StopFire", "ForceReload", "SwitchWeapon 4", "Fire", "StopFire", "AltFire",
            "SwitchWeapon 5", "Fire", "StopFire", "ThrowGrenade", "NextWeapon", "Fire", "StopFire", "PrevWeapon",
            "ToggleHeadlamp", "GotoVisionMode 2", "GotoVisionMode 1", "GotoVisionMode 0", "ToggleHeadlamp",
            "SquadEngage", "SquadRecall", "SetStanceHold", "SetStanceDefensive", "SetStanceOffensive", "ToggleCautious",
            "CancelAllOrders", "CancelAllMarkers", "Jump", "ShowWeaponState", "ListInventory"};
        const size_t CommandCount = sizeof(Commands) / sizeof(Commands[0]);
        if (Now >= NextStep)
        {
            NextStep = Now + (Command < CommandCount ? 1.2 : 1.8);
            if (Command < CommandCount)
                Exec(Viewport, Commands[Command++]);
            else if (Tour < Stops.size())
                Teleport(Viewport, Stops[Tour++]);
            else if (Marker < Markers.size())
            {
                if (bHolding)
                {
                    AActor* Target = Markers[Marker];
                    FLOAT* Fraction = Target && !Target->bDeleteMe ? FieldPtr<FLOAT>(Target, TEXT("FractionComplete")) : nullptr;
                    GLog->Logf(TEXT("AT: used %s target=%d fraction=%.2f state=%s"), Target ? Target->GetName() : TEXT("none"), (INT)*FieldPtr<BYTE>(PC, TEXT("TargetType")),
                        Fraction ? *Fraction : -1.f, Target ? StateName(Target) : "");
                    Exec(Viewport, "StopUse");
                    bHolding = false;
                    bAimed = false;
                    Marker++;
                }
                else if (bAimed)
                {
                    // the player picks its target in its own tick, so Use waits a moment after aiming
                    AActor* Aimed = Markers[Marker];
                    AActor* Picked = *FieldPtr<AActor*>(PC, TEXT("Target"));
                    GLog->Logf(TEXT("AT: use %s target=%d picked=%s dist=%.0f r=%.0f h=%.0f collide=%d zero=%d hidden=%d hit=%.0f"), Aimed->GetName(),
                        (INT)*FieldPtr<BYTE>(PC, TEXT("TargetType")), Picked ? Picked->GetName() : TEXT("none"), (Aimed->Location - PC->Pawn->Location).Size(),
                        Aimed->CollisionRadius, Aimed->CollisionHeight, (INT)Aimed->bCollideActors, (INT)Aimed->bBlockZeroExtentTraces, (INT)Aimed->bHidden,
                        (FieldPtr<FVector>(PC, TEXT("HitLocation"))->operator-(Aimed->Location)).Size());
                    Exec(Viewport, "Use");
                    bHolding = true;
                    // a charge is placed and then armed in one long use; the hold ends early once it is armed
                    NextStep = Now + (IsA(Aimed, "ExplosiveCharge") ? 25.0 : 7.0);
                }
                else
                {
                    AActor* Target = Markers[Marker];
                    bool bAlive = false;
                    for (INT i = 0; i < Level->Actors.Num() && !bAlive; i++)
                        bAlive = Level->Actors[i] == Target;
                    if (!bAlive || Target->bDeleteMe)
                        Marker++;
                    else
                    {
                        // stand a little off and face it, since activate items check the player looks at them
                        FVector Away = PC->Pawn->Location - Target->Location;
                        Away.Z = 0.f;
                        Away = Away.SizeSquared() > 1.f ? Away.SafeNormal() : FVector(1, 0, 0);
                        // activate items are used from their front (SelectTargetType compares view with their facing)
                        if (IsA(Target, "ActivateItem"))
                        {
                            Away = Target->Rotation.Vector();
                            Away.Z = 0.f;
                            Away = Away.SafeNormal();
                        }
                        Teleport(Viewport, Target->Location + Away * 90.f);
                        PC->SetRotation((Target->Location - (PC->Pawn->Location + FVector(0, 0, PC->Pawn->BaseEyeHeight))).Rotation());
                        bAimed = true;
                        NextStep = Now + 0.5;
                    }
                }
            }
        }
        if (WalkUntil > 0.0 && Now >= WalkUntil)
        {
            std::string Names;
            for (INT i = 0; i < PC->Pawn->Touching.Num(); i++)
                Names += std::string(PC->Pawn->Touching[i] ? PC->Pawn->Touching[i]->GetClass()->GetName() : "null") + " ";
            GLog->Logf(TEXT("AT: walked to %.0f,%.0f,%.0f phys=%d touching %s"), PC->Pawn->Location.X, PC->Pawn->Location.Y, PC->Pawn->Location.Z, (INT)PC->Pawn->Physics, Names.c_str());
            WalkUntil = 0.0;
        }
        if (bHolding && Marker < Markers.size() && Markers[Marker] && IsA(Markers[Marker], "ExplosiveCharge"))
        {
            const std::string State = StateName(Markers[Marker]);
            if (State == "Armed" || State == "Explode")
                NextStep = Min(NextStep, Now);
        }
        // the player turns its own view each tick, so the aim at a marker being used is kept up every frame
        if ((bAimed || bHolding) && Marker < Markers.size() && Markers[Marker] && !Markers[Marker]->bDeleteMe && PC->Pawn)
        {
            const FRotator Aim = (Markers[Marker]->Location - (PC->Pawn->Location + FVector(0, 0, PC->Pawn->BaseEyeHeight))).Rotation();
            PC->SetRotation(Aim);
            PC->Pawn->SetRotation(FRotator(0, Aim.Yaw, 0));
        }
        if (Now < WalkUntil)
        {
            PC->Pawn->Velocity = FVector(WalkDir.X * 440.f, WalkDir.Y * 440.f, PC->Pawn->Velocity.Z);
            PC->Pawn->Acceleration = WalkDir * 2048.f;
        }
        static const bool bExitFirst = getenv("AIWHA_AUTOTEST_EXITFIRST") != nullptr;
        if (Now >= NextExit && ((Tour >= Stops.size() && Marker >= Markers.size()) || (bExitFirst && Age >= 20.0)))
        {
            NextExit = Now + 10.0;
            for (INT i = 0; i < Level->Actors.Num(); i++)
            {
                AActor* Actor = Level->Actors[i];
                FString* Url = Actor && !Actor->bDeleteMe && IsA(Actor, "Teleporter") ? FieldPtr<FString>(Actor, TEXT("URL")) : nullptr;
                if (Url && strpbrk(**Url, "/#") && BoolField(Actor, TEXT("bEnabled")) == 1 && Actor->bCollideActors)
                {
                    // starting inside a trigger never touches it. even tries drop the pawn in from above, at rings
                    // inside its radius since exits can be wide triggers around solid scenery; odd tries walk it in.
                    bool bMoved = false;
                    if (ExitTries++ % 2 == 0)
                    {
                        for (FLOAT Ring = 0.f; Ring <= 0.9f && !bMoved; Ring += 0.15f)
                        {
                            for (INT Angle = 0; Angle < 8 && !bMoved; Angle++)
                                bMoved = MovePawn(PC->Pawn, Actor->Location + FVector(cosf(Angle * 0.785398f), sinf(Angle * 0.785398f), 0) * Actor->CollisionRadius * Ring + FVector(0, 0, Actor->CollisionHeight + 100.f));
                        }
                    }
                    else
                    {
                        // walk in from the closest path node, at floor level as a player would
                        AActor* Start = nullptr;
                        FLOAT Best = 1500.f;
                        for (INT k = 0; k < Level->Actors.Num(); k++)
                        {
                            AActor* Node = Level->Actors[k];
                            if (!Node || Node == Actor || !IsA(Node, "NavigationPoint"))
                                continue;
                            const FLOAT Dist = (Node->Location - Actor->Location).Size();
                            if (Dist < Best && Dist > Actor->CollisionRadius)
                            {
                                Best = Dist;
                                Start = Node;
                            }
                        }
                        if (Start && MovePawn(PC->Pawn, Start->Location))
                        {
                            FVector Dir = Actor->Location - Start->Location;
                            Dir.Z = 0.f;
                            WalkDir = Dir.SafeNormal();
                            WalkUntil = Now + Dir.Size() / 440.0 + 1.0;
                        }
                    }
                    break;
                }
            }
        }
        if (Now >= NextKill && Command >= CommandCount)
        {
            NextKill = Now + 12.0;
            KillEnemies(PC->Pawn);
        }
        if (Now >= NextSolve && Tour >= Stops.size())
        {
            NextSolve = Now + 1.5;
            Solve(Viewport, PC->Pawn);
        }
    }
};

}

// dev aid for AIWHA_EXEC_SEQ: "STATE <label>" logs what a save or a map change has to keep (the player's place,
// health, shields and items with their ammunition, and each squad member), "SQUADHEALTH <n>" gives the player
// n health and the squad members n - 10, n - 20, ... so the values can be told apart afterwards, and "CHEATS" gives
// the player its cheat commands ("PLAYER Darman" then skips to the next map as the end of a map does).
void PortSaveStateCommand(UEngine* Engine, const char* Command)
{
    UGameEngine* Game = Cast<UGameEngine>(Engine);
    APlayerController* PC = Engine->Client && Engine->Client->Viewports.Num() ? Engine->Client->Viewports[0]->Actor : nullptr;
    if (!Game || !Game->GLevel || !PC)
    {
        GLog->Logf(TEXT("SaveState: %s: no player"), Command);
        return;
    }
    APawn* Pawn = PC->Pawn;
    if (!strcmp(Command, "CHEATS"))
    {
        PC->ProcessEvent(PC->FindFunctionChecked(FName(TEXT("AddCheats"), FNAME_Intrinsic)), nullptr);
        return;
    }
    if (!strncmp(Command, "SQUADHEALTH ", 12))
    {
        FLOAT Health = static_cast<FLOAT>(atof(Command + 12));
        if (!Pawn)
            return;
        Pawn->Health = Health;
        for (INT i = 0; Pawn->Squad && i < Pawn->Squad->SquadMembers.Num(); i++)
        {
            APawn* Member = Pawn->Squad->SquadMembers[i].Pawn;
            if (Member && Member != Pawn)
                Member->Health = (Health -= 10.f);
        }
        return;
    }
    std::string Items;
    for (AInventory* Item = Pawn ? Pawn->Inventory : nullptr; Item; Item = Item->Inventory)
    {
        if (!Items.empty())
            Items += " ";
        Items += Item->GetClass()->GetName();
        AAmmunition** Ammo = IsA(Item, "Weapon") ? FieldPtr<AAmmunition*>(Item, TEXT("AmmoType")) : nullptr;
        INT* Amount = IsA(Item, "Ammunition") ? FieldPtr<INT>(Item, TEXT("AmmoAmount")) : nullptr;
        if (Ammo && *Ammo)
            Amount = FieldPtr<INT>(*Ammo, TEXT("AmmoAmount"));
        if (Amount)
            Items += ":" + std::to_string(*Amount);
    }
    std::string Squad;
    for (INT i = 0; Pawn && Pawn->Squad && i < Pawn->Squad->SquadMembers.Num(); i++)
    {
        APawn* Member = Pawn->Squad->SquadMembers[i].Pawn;
        if (!Member || Member == Pawn)
            continue;
        char Text[160];
        snprintf(Text, sizeof(Text), "%s%s:%.0f@%.0f,%.0f,%.0f", Squad.empty() ? "" : " ", Member->GetClass()->GetName(), Member->Health,
            Member->Location.X, Member->Location.Y, Member->Location.Z);
        Squad += Text;
    }
    INT Actors = 0;
    // every pawn a player controller holds: what GameInfo.Login needs to hand a loaded save's player back
    // (no Player on the controller, health above 0, OwnerName the URL's Name)
    std::string Players;
    for (INT i = 0; i < Game->GLevel->Actors.Num(); i++)
    {
        AActor* Actor = Game->GLevel->Actors[i];
        Actors += Actor && !Actor->bDeleteMe;
        APawn* Other = Cast<APawn>(Actor);
        APlayerController* Owner = Other && !Other->bDeleteMe ? Cast<APlayerController>(Other->Controller) : nullptr;
        if (!Owner)
            continue;
        char Text[200];
        snprintf(Text, sizeof(Text), "%s%s:%s owner=%s health=%.0f player=%s%s", Players.empty() ? "" : " ", Other->GetName(), Owner->GetName(),
            *Other->OwnerName, Other->Health, Owner->Player ? Owner->Player->GetName() : "none", Owner == PC ? " (viewport's)" : "");
        Players += Text;
    }
    // the difficulty in force, as the game options' SetDifficultyLevel leaves it on the player
    const FLOAT* Damage = FieldPtr<FLOAT>(PC, TEXT("DifficultyDamageModifier"));
    const BYTE* MeleeHelp = FieldPtr<BYTE>(PC, TEXT("MeleeAimingHelp"));
    // what the controls change: the view's pitch, the weapon in hand, crouching and the field of view
    GLog->Logf(TEXT("SaveState: %s controls pitch=%d weapon=%s crouch=%d fov=%.1f"), Command + (strncmp(Command, "STATE ", 6) ? 0 : 6),
        PC->Rotation.Pitch & 0xffff, Pawn && Pawn->Weapon ? Pawn->Weapon->GetClass()->GetName() : TEXT("none"),
        Pawn ? (INT)Pawn->bIsCrouched : -1, PC->FovAngle);
    GLog->Logf(TEXT("SaveState: %s players %s"), Command + (strncmp(Command, "STATE ", 6) ? 0 : 6), Players.c_str());
    GLog->Logf(TEXT("SaveState: %s difficulty damage=%.2f melee help=%d"), Command + (strncmp(Command, "STATE ", 6) ? 0 : 6),
        Damage ? *Damage : -1.f, MeleeHelp ? (INT)*MeleeHelp : -1);
    GLog->Logf(TEXT("SaveState: %s profile=%s map=%s pos=%.0f,%.0f,%.0f yaw=%d health=%.0f shields=%.0f progress=%d time=%.1f actors=%d items=[%s] squad=[%s]"),
        Command + (strncmp(Command, "STATE ", 6) ? 0 : 6), GProfileManager ? *GProfileManager->GetCurrentProfileName() : TEXT(""), Game->GLevel->GetOuter()->GetName(), Pawn ? Pawn->Location.X : 0.f, Pawn ? Pawn->Location.Y : 0.f,
        Pawn ? Pawn->Location.Z : 0.f, PC->Rotation.Yaw & 0xffff, Pawn ? Pawn->Health : -1.f, Pawn ? Pawn->Shields : -1.f, PC->LevelProgress,
        PC->Level->TimeSeconds, Actors, Items.c_str(), Squad.c_str());
}

// AIWHA_AUTOTEST_MODE=mpclient: PortNetTest.cpp
void RunNetClientTest(UEngine* Engine, UViewport* Viewport, double Seconds);

void RunAutoTest(UEngine* Engine, UViewport* Viewport)
{
    static const char* Text = getenv("AIWHA_AUTOTEST");
    if (!Text || !Viewport)
        return;
    static const bool bNetClient = getenv("AIWHA_AUTOTEST_MODE") && !strcmp(getenv("AIWHA_AUTOTEST_MODE"), "mpclient");
    if (bNetClient)
    {
        RunNetClientTest(Engine, Viewport, atof(Text));
        return;
    }
    static FAutoTest Test = [] {
        FAutoTest Out;
        Out.LevelSeconds = atof(Text);
        return Out;
    }();
    Test.Tick(Engine, Viewport);
}
