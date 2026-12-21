// dev aid: drives multiplayer tests on one machine. not part of the decompilation. each run logs "NT:" lines.
//
// AIWHA_SERVERTEST=<seconds> on a dedicated server (-SERVER) runs it for that long, then exits:
// - whenever they change, the map, the game's state, each player's name, team, score, kills and deaths, and the
//   teams' scores; every 10 seconds each player's ping as the server has it.
// - when two players on different teams (any two in deathmatch) have pawns, every AIWHA_SERVERTEST_KILLEVERY seconds
//   (4 by default) one is killed by the other, by turns, so kills go each way. in capture the flag and assault the
//   pawns are put on the flags and bases instead, the first two players by turns, and killed in between. 0 kills no one.
// - AIWHA_SERVER_EXEC="SERVERTRAVEL dm_canyon@60,EXIT@90" runs console commands on the server at seconds after start.
//   KICK <name> calls the game's GameInfo.Kick.
//
// AIWHA_AUTOTEST_MODE=mpclient with AIWHA_AUTOTEST=<seconds> on a client runs it for that long, then exits. it logs
// what the client sees: its level, its state, the open menu, each player's name, team, score and deaths and the
// teams' scores whenever they change, and its own ping every 10 seconds. a dead or waiting player presses fire to
// restart, and the team menu gets Enter, which chooses a team by itself. AIWHA_EXEC_SEQ drives the rest.
#include "EngineClasses.h"
#include "UnEngineGlobals.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace
{

template <typename T>
T* NetField(UObject* Object, const TCHAR* Name)
{
    if (!Object)
        return nullptr;
    UProperty* Property = FindField<UProperty>(Object->GetClass(), Name);
    return Property ? reinterpret_cast<T*>(reinterpret_cast<BYTE*>(Object) + Property->Offset) : nullptr;
}

bool NetIsA(UObject* Object, const char* ClassName)
{
    for (UClass* Class = Object->GetClass(); Class; Class = Class->GetSuperClass())
    {
        if (!strcmp(Class->GetName(), ClassName))
            return true;
    }
    return false;
}

INT NetBool(UObject* Object, const TCHAR* Name)
{
    UBoolProperty* Property = Object ? FindField<UBoolProperty>(Object->GetClass(), Name) : nullptr;
    return Property ? (*reinterpret_cast<DWORD*>(reinterpret_cast<BYTE*>(Object) + Property->Offset) & Property->BitMask()) != 0 : -1;
}

const char* NetState(AActor* Actor)
{
    const FStateFrame* Frame = Actor ? Actor->GetStateFrame() : nullptr;
    return Frame && Frame->StateNode ? Frame->StateNode->GetName() : "none";
}

INT TeamIndex(UObject* Info)
{
    UObject** Team = NetField<UObject*>(Info, TEXT("Team"));
    return Team && *Team ? *NetField<INT>(*Team, TEXT("TeamIndex")) : -1;
}

// what the level holds that the tests look at
struct FNetScene
{
    AActor* Game = nullptr;
    AActor* Info = nullptr;
    std::vector<AActor*> Infos;       // player replication infos, players and bots
    std::vector<AController*> Players; // controllers with a replication info: players and bots
    std::vector<AActor*> Objects;     // flags and bases of capture the flag and assault

    explicit FNetScene(ULevel* Level)
    {
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe)
                continue;
            if (NetIsA(Actor, "GameReplicationInfo"))
                Info = Actor;
            else if (NetIsA(Actor, "GameInfo"))
                Game = Actor;
            else if (NetIsA(Actor, "PlayerReplicationInfo"))
                Infos.push_back(Actor);
            else if (NetIsA(Actor, "Controller") && *NetField<UObject*>(Actor, TEXT("PlayerReplicationInfo")))
                Players.push_back(static_cast<AController*>(Actor));
            else if (NetIsA(Actor, "GameObject") || NetIsA(Actor, "CTFBase") || NetIsA(Actor, "GameObjective"))
                Objects.push_back(Actor);
        }
    }

    // the players and the teams' scores, as a line that changes only when they do
    std::string Scores() const
    {
        std::string Line;
        char Text[256];
        for (AActor* Pri : Infos)
        {
            if (NetBool(Pri, TEXT("bOnlySpectator")) == 1)
                continue;
            snprintf(Text, sizeof(Text), "%s[%s team=%d score=%.0f kills=%d deaths=%.0f%s]", Line.empty() ? "" : " ", **NetField<FString>(Pri, TEXT("PlayerName")),
                     TeamIndex(Pri), *NetField<FLOAT>(Pri, TEXT("Score")), *NetField<INT>(Pri, TEXT("Kills")), *NetField<FLOAT>(Pri, TEXT("Deaths")),
                     NetBool(Pri, TEXT("bBot")) == 1 ? " bot" : "");
            Line += Text;
        }
        UObject** Teams = NetField<UObject*>(Info, TEXT("Teams"));
        if (Teams && Teams[0] && Teams[1])
        {
            snprintf(Text, sizeof(Text), " teams=%.0f,%.0f", *NetField<FLOAT>(Teams[0], TEXT("Score")), *NetField<FLOAT>(Teams[1], TEXT("Score")));
            Line += Text;
        }
        return Line;
    }

    std::string Pings() const
    {
        std::string Line;
        char Text[160];
        for (AActor* Pri : Infos)
        {
            snprintf(Text, sizeof(Text), "%s%s=%d", Line.empty() ? "" : " ", **NetField<FString>(Pri, TEXT("PlayerName")), *NetField<BYTE>(Pri, TEXT("Ping")));
            Line += Text;
        }
        return Line;
    }
};

void Say(std::string& Last, const std::string& Line)
{
    if (Line == Last)
        return;
    Last = Line;
    GLog->Logf(TEXT("NT: %s"), Line.c_str());
}

// commands at seconds after start, "COMMAND@seconds,..."
std::vector<std::pair<double, std::string>> ParseTimed(const char* Text)
{
    std::vector<std::pair<double, std::string>> Out;
    std::string Rest = Text ? Text : "";
    while (!Rest.empty())
    {
        const size_t Comma = Rest.find(',');
        const std::string Item = Rest.substr(0, Comma);
        Rest = Comma == std::string::npos ? "" : Rest.substr(Comma + 1);
        const size_t At = Item.rfind('@');
        if (At != std::string::npos)
            Out.emplace_back(atof(Item.c_str() + At + 1), Item.substr(0, At));
    }
    return Out;
}

struct FServerTest
{
    double Seconds = 0.0, Start = 0.0, KillEvery = 4.0, NextKill = 0.0, NextPing = 0.0, LevelStart = 0.0;
    std::vector<std::pair<double, std::string>> Commands;
    size_t NextCommand = 0;
    ULevel* Level = nullptr;
    std::string LevelName, LastLine, LastScores, LastPings, LastWait;
    INT Turn = 0;
    bool bExited = false;

    void Kill(APawn* Victim, APawn* Killer)
    {
        static UClass* Damage = Cast<UClass>(UObject::StaticFindObject(UClass::StaticClass(), ANY_PACKAGE, TEXT("DamageType"), 0));
        GLog->Logf(TEXT("NT: kill %s by %s"), **NetField<FString>(*NetField<UObject*>(Victim->Controller, TEXT("PlayerReplicationInfo")), TEXT("PlayerName")),
                   **NetField<FString>(*NetField<UObject*>(Killer->Controller, TEXT("PlayerReplicationInfo")), TEXT("PlayerName")));
        Victim->eventTakeDamage(1000000.f, Killer, Victim->Location, FVector(0, 0, 0), Damage, NAME_None);
    }

    void Move(APawn* Pawn, AActor* Where)
    {
        struct
        {
            FVector Location;
            UBOOL bNoCheck;
            UBOOL ReturnValue;
        } Params = {Where->Location + FVector(0, 0, 60.f), 0, 0};
        Pawn->ProcessEvent(Pawn->FindFunctionChecked(FName(TEXT("SetLocation"), FNAME_Intrinsic)), &Params);
        GLog->Logf(TEXT("NT: move %s to %s (%s) ok=%d"), **NetField<FString>(*NetField<UObject*>(Pawn->Controller, TEXT("PlayerReplicationInfo")), TEXT("PlayerName")),
                   Where->GetName(), NetState(Where), Params.ReturnValue);
    }

    // the flag or base of a team, of a class
    static AActor* Object(const FNetScene& Scene, const char* Class, INT Team, bool bHiddenToo = false)
    {
        for (AActor* Actor : Scene.Objects)
        {
            const BYTE* Num = NetField<BYTE>(Actor, TEXT("TeamNum"));
            if (NetIsA(Actor, Class) && Num && (*Num & 1) == Team && (bHiddenToo || !Actor->bHidden))
                return Actor;
        }
        return nullptr;
    }

    void Act(const FNetScene& Scene, double Now)
    {
        if (KillEvery <= 0.0 || Now < NextKill || !Scene.Game || strcmp(NetState(Scene.Game), "MatchInProgress"))
            return;
        std::vector<AController*> Alive;
        for (AController* Player : Scene.Players)
        {
            if (Player->Pawn && Player->Pawn->Health > 0)
                Alive.push_back(Player);
        }
        const bool bTeams = Scene.Info && NetField<UObject*>(Scene.Info, TEXT("Teams")) && NetField<UObject*>(Scene.Info, TEXT("Teams"))[1];
        // a pair on different teams, by turns
        AController* Victim = nullptr;
        AController* Killer = nullptr;
        for (size_t i = 0; i < Alive.size() && !Victim; i++)
        {
            AController* Candidate = Alive[(Turn + i) % Alive.size()];
            for (size_t j = 1; j < Alive.size(); j++)
            {
                AController* Other = Alive[(Turn + i + j) % Alive.size()];
                const INT TeamA = TeamIndex(*NetField<UObject*>(Candidate, TEXT("PlayerReplicationInfo")));
                const INT TeamB = TeamIndex(*NetField<UObject*>(Other, TEXT("PlayerReplicationInfo")));
                if (!bTeams || (TeamA >= 0 && TeamB >= 0 && TeamA != TeamB))
                {
                    Victim = Candidate;
                    Killer = Other;
                    break;
                }
            }
        }
        if (!Victim)
        {
            char Text[96];
            snprintf(Text, sizeof(Text), "waiting players=%d alive=%d", static_cast<INT>(Scene.Players.size()), static_cast<INT>(Alive.size()));
            Say(LastWait, Text);
            return;
        }
        NextKill = Now + KillEvery;
        const INT Step = Turn++;
        const bool bFlags = NetIsA(Scene.Game, "CTFGame");
        if (!bFlags || Step % 3 == 2)
        {
            Kill(Victim->Pawn, Killer->Pawn);
            return;
        }
        // flag games: the attacker goes to the other team's flag, then to its own base, by turns. in assault the
        // attackers carry their own flag, the only one shown, to the defenders' hidden flag.
        AController* Runner = (Step / 3) % 2 ? Killer : Victim;
        const INT Team = TeamIndex(*NetField<UObject*>(Runner, TEXT("PlayerReplicationInfo")));
        if (Team < 0)
            return;
        AActor* Target = nullptr;
        if (NetIsA(Scene.Game, "ASGame"))
        {
            const INT Attackers = *NetField<INT>(Scene.Game, TEXT("AttackingTeam"));
            Runner = nullptr;
            for (AController* Player : Alive)
                if (TeamIndex(*NetField<UObject*>(Player, TEXT("PlayerReplicationInfo"))) == Attackers)
                    Runner = Player;
            if (!Runner)
                return;
            Target = Step % 3 == 0 ? Object(Scene, "GameObject", Attackers) : Object(Scene, "GameObject", 1 - Attackers, true);
        }
        else
            Target = Step % 3 == 0 ? Object(Scene, "GameObject", 1 - Team) : Object(Scene, "CTFBase", Team);
        if (Target)
            Move(Runner->Pawn, Target);
    }

    void Tick(UEngine* Engine)
    {
        const double Now = appSeconds();
        const double Age = Now - Start;
        while (NextCommand < Commands.size() && Age >= Commands[NextCommand].first)
        {
            const std::string& Command = Commands[NextCommand].second;
            GLog->Logf(TEXT("NT: server exec %s"), Command.c_str());
            ULevel* Level_ = static_cast<UGameEngine*>(Engine)->GLevel;
            AGameInfo* Game = Level_ ? Level_->GetLevelInfo()->Game : nullptr;
            if (!strncmp(Command.c_str(), "KICK ", 5) && Game)
            {
                // the game's GameInfo.Kick, which AccessControl.Kick does by destroying the player's controller. no
                // command of the pc's reaches it.
                struct { FString Name; } Parms;
                Parms.Name = Command.c_str() + 5;
                Game->ProcessEvent(Game->FindFunctionChecked(FName(TEXT("Kick"), FNAME_Intrinsic)), &Parms);
            }
            else
                Engine->Exec(Command.c_str(), *GLog);
            NextCommand++;
        }
        if (Age >= Seconds && !bExited)
        {
            bExited = true;
            GLog->Logf(TEXT("NT: server done"));
            Engine->Exec(TEXT("EXIT"), *GLog);
        }
        ULevel* Current = static_cast<UGameEngine*>(Engine)->GLevel;
        if (!Current)
            return;
        const std::string Name = Current->GetOuter()->GetName();
        if (Current != Level || Name != LevelName)
        {
            GLog->Logf(TEXT("NT: server level %s"), Name.c_str());
            Level = Current;
            LevelName = Name;
            LevelStart = Now;
            NextKill = Now + 8.0;
            Turn = 0;
        }
        FNetScene Scene(Level);
        char Text[160];
        snprintf(Text, sizeof(Text), "server map=%s game=%s %s", LevelName.c_str(), Scene.Game ? Scene.Game->GetClass()->GetName() : "none", Scene.Game ? NetState(Scene.Game) : "");
        Say(LastLine, Text);
        Say(LastScores, "server scores " + Scene.Scores());
        if (Now >= NextPing)
        {
            NextPing = Now + 10.0;
            LastPings.clear();
            Say(LastPings, "server pings " + Scene.Pings());
        }
        Act(Scene, Now);
    }
};

struct FClientTest
{
    double Seconds = 0.0, Start = 0.0, NextPress = 0.0, NextPing = 0.0, LevelStart = 0.0;
    ULevel* Level = nullptr;
    std::string LevelName, LastLine, LastScores, LastPings, LastMenu;
    bool bExited = false;

    void Press(UEngine* Engine, UViewport* Viewport, INT Key, const char* Name)
    {
        GLog->Logf(TEXT("NT: client press %s"), Name);
        // a press and a release, as the port's input sends them
        Engine->InputEvent(Viewport, Key, 1, 0.f);
        Engine->InputEvent(Viewport, Key, 5, 0.f);
    }

    void Tick(UEngine* Engine, UViewport* Viewport)
    {
        const double Now = appSeconds();
        if (Now - Start >= Seconds && !bExited)
        {
            bExited = true;
            GLog->Logf(TEXT("NT: client done"));
            Engine->Exec(TEXT("EXIT"), *GLog);
            return;
        }
        ULevel* Current = static_cast<UGameEngine*>(Engine)->GLevel;
        if (!Current || !Viewport)
            return;
        const std::string Name = Current->GetOuter()->GetName();
        if (Current != Level || Name != LevelName)
        {
            GLog->Logf(TEXT("NT: client level %s"), Name.c_str());
            Level = Current;
            LevelName = Name;
            LevelStart = Now;
        }
        UObject** Menu = NetField<UObject*>(Viewport->Console, TEXT("CurMenu"));
        Say(LastMenu, std::string("client menu ") + (Menu && *Menu ? (*Menu)->GetClass()->GetPathName() : "none"));
        APlayerController* PC = Viewport->Actor;
        if (!PC)
            return;
        FNetScene Scene(Level);
        char Text[200];
        snprintf(Text, sizeof(Text), "client map=%s state=%s pawn=%d net=%d", LevelName.c_str(), NetState(PC), PC->Pawn != nullptr, Level->GetLevelInfo()->NetMode);
        Say(LastLine, Text);
        Say(LastScores, "client scores " + Scene.Scores());
        if (Now >= NextPing)
        {
            NextPing = Now + 10.0;
            UObject* Own = *NetField<UObject*>(PC, TEXT("PlayerReplicationInfo"));
            snprintf(Text, sizeof(Text), "client pings own=%d all: ", Own ? *NetField<BYTE>(Own, TEXT("Ping")) : -1);
            LastPings.clear();
            Say(LastPings, Text + Scene.Pings());
        }
        if (PC->Pawn || Now < NextPress || Now - LevelStart < 8.0 || Level->GetLevelInfo()->NetMode != 3) // only a client: NM_Client
            return;
        NextPress = Now + 3.0;
        if (!strcmp(NetState(PC), "ChooseTeam") || (Menu && *Menu && NetIsA(*Menu, "MenuChooseTeam")))
            Press(Engine, Viewport, 0x0d, "enter");
        else if (!(Menu && *Menu))
        {
            // the game's Fire is an alias that runs only on a key press, so press the button
            Press(Engine, Viewport, 0x01, "fire");
        }
    }
};

}

// called from the launcher's main loop on a dedicated server
void RunServerTest(UEngine* Engine)
{
    static const char* Text = getenv("AIWHA_SERVERTEST");
    if (!Text || !Engine)
        return;
    static FServerTest Test = [] {
        FServerTest Out;
        Out.Seconds = atof(Text);
        Out.Start = appSeconds();
        if (const char* Every = getenv("AIWHA_SERVERTEST_KILLEVERY"))
            Out.KillEvery = atof(Every);
        Out.Commands = ParseTimed(getenv("AIWHA_SERVER_EXEC"));
        return Out;
    }();
    Test.Tick(Engine);
}

// AIWHA_AUTOTEST_MODE=mpclient, from RunAutoTest
void RunNetClientTest(UEngine* Engine, UViewport* Viewport, double Seconds)
{
    static FClientTest Test = [Seconds] {
        FClientTest Out;
        Out.Seconds = Seconds;
        Out.Start = appSeconds();
        return Out;
    }();
    Test.Tick(Engine, Viewport);
}
