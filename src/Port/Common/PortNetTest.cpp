// dev aid: drives multiplayer tests on one machine. not part of the decompilation. each run logs "NT:" lines.
//
// AIWHA_SERVERTEST=<seconds> on a dedicated server (-SERVER), or on a listen server running mpclient below, runs it
// for that long, then exits:
// - whenever they change, the map, the game's state, each player's name, team, score, kills and deaths, and the
//   teams' scores; every 10 seconds each player's ping as the server has it.
// - when two players on different teams (any two in deathmatch) have pawns, every AIWHA_SERVERTEST_KILLEVERY seconds
//   (4 by default) one is killed by the other, by turns, so kills go each way. in capture the flag and assault the
//   pawns are put on the flags and bases instead, the first two players by turns, and killed in between. 0 kills no one.
// - AIWHA_SERVERTEST_MEETEVERY=<seconds> (0, off, by default) instead brings two such players together: every so
//   often the pawn of one is put a few metres in front of the other's, facing it, and nothing else is done. clients
//   that fight (AIWHA_MP_FIGHT) then see each other and shoot, so the kills are the game's own.
// - AIWHA_SERVER_EXEC="SERVERTRAVEL dm_canyon@60,EXIT@90" runs console commands on the server at seconds after start.
//   KICK <name> calls the game's GameInfo.Kick.
//
// AIWHA_AUTOTEST_MODE=mpclient with AIWHA_AUTOTEST=<seconds> on a client runs it for that long, then exits. it logs
// what the client sees: its level, its state, the open menu, each player's name, team, score and deaths (kills are
// not replicated) and the teams' scores whenever they change, and its own ping every 10 seconds with the position
// corrections the server has sent it so far (adjusts=). a dead or waiting
// player presses fire to restart, and the team menu gets Enter, which chooses a team by itself. AIWHA_EXEC_SEQ drives
// the rest.
//
// AIWHA_MP_FIGHT=1 with it makes the client play: while it has a pawn and no menu is open it turns to the nearest
// living pawn of another player (another team's in team games), walks towards it (W), strafes (A, D) and holds fire
// (left mouse) while it can see it, and otherwise walks and turns to look for one. it presses only keys and turns the
// view, as a player does, so the shots and the damage go through the game's own weapons, and the kills are scored
// with the shooter as their instigator. logs "NT: client fight" when its target changes.
#include "EngineClasses.h"
#include "UnEngineGlobals.h"

// the levels LoadMap has loaded (UnGame.cpp)
extern INT GPortLevelLoads;
// the position corrections this client has received (UnPendingLevel.cpp)
extern INT GPortPositionAdjusts;

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

void PortAutopilotKey(UEngine* Engine, UViewport* Viewport, INT Key, UBOOL bDown);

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

    // the players and the teams' scores, as a line that changes only when they do. Kills is not replicated (neither
    // the script's replication block nor the native list has it, on the pc as here): a client learns it only from
    // MPPlayer.ClientSendStats when the stats screen asks, so a client's line leaves it out. the scoreboard draws
    // score and deaths.
    std::string Scores(bool bKills = true) const
    {
        std::string Line;
        char Text[256];
        for (AActor* Pri : Infos)
        {
            if (NetBool(Pri, TEXT("bOnlySpectator")) == 1)
                continue;
            char Kills[32] = "";
            if (bKills)
                snprintf(Kills, sizeof(Kills), " kills=%d", *NetField<INT>(Pri, TEXT("Kills")));
            snprintf(Text, sizeof(Text), "%s[%s team=%d score=%.0f%s deaths=%.0f%s]", Line.empty() ? "" : " ", **NetField<FString>(Pri, TEXT("PlayerName")),
                     TeamIndex(Pri), *NetField<FLOAT>(Pri, TEXT("Score")), Kills, *NetField<FLOAT>(Pri, TEXT("Deaths")),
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

// for a long run: the mean frame time since the last call, the level's actors and the open channels of its connections
std::string Load(ULevel* Level, INT& Frames, double& Since, double Now)
{
    INT Actors = 0;
    for (INT i = 0; i < Level->Actors.Num(); i++)
        Actors += Level->Actors(i) != nullptr;
    INT Channels = 0, Connections = 0;
    if (UNetDriver* Driver = Level->NetDriver)
    {
        if (Driver->ServerConnection)
            Channels += Driver->ServerConnection->OpenChannels.Num(), Connections++;
        for (INT i = 0; i < Driver->ClientConnections.Num(); i++)
            Channels += Driver->ClientConnections(i)->OpenChannels.Num(), Connections++;
    }
    char Text[160];
    snprintf(Text, sizeof(Text), "frame=%.1fms actors=%d connections=%d channels=%d",
             Frames && Since > 0.0 ? (Now - Since) * 1000.0 / Frames : 0.0, Actors, Connections, Channels);
    Frames = 0;
    Since = Now;
    return Text;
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
    double Seconds = 0.0, Start = 0.0, KillEvery = 4.0, NextKill = 0.0, NextPing = 0.0, LevelStart = 0.0, MeetEvery = 0.0;
    INT Frames = 0;
    double FramesSince = 0.0;
    std::vector<std::pair<double, std::string>> Commands;
    size_t NextCommand = 0;
    ULevel* Level = nullptr;
    INT LevelLoad = 0;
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

    // puts Mover's pawn in front of Other's, facing it, at the first spot it fits
    void Meet(APawn* Mover, APawn* Other)
    {
        const FVector Ahead = Other->Rotation.Vector();
        const FVector Dir = FVector(Ahead.X, Ahead.Y, 0.f).SafeNormal();
        const FVector Side(-Dir.Y, Dir.X, 0.f);
        const FVector Tries[] = {Dir * 450.f, Dir * 300.f, Side * 350.f, Side * -350.f, Dir * -350.f, Dir * 180.f};
        for (const FVector& Offset : Tries)
        {
            struct
            {
                FVector Location;
                UBOOL bNoCheck;
                UBOOL ReturnValue;
            } Params = {Other->Location + Offset, 0, 0};
            Mover->ProcessEvent(Mover->FindFunctionChecked(FName(TEXT("SetLocation"), FNAME_Intrinsic)), &Params);
            if (!Params.ReturnValue)
                continue;
            FCheckResult Hit(1.f);
            Mover->XLevel->SingleLineCheck(Hit, Mover, Other->Location, Mover->Location, 0x86, FVector(0.f, 0.f, 0.f));
            if (Hit.Actor && Hit.Actor != Other)
                continue;
            const FRotator Facing = (Other->Location - Mover->Location).Rotation();
            Mover->SetRotation(FRotator(0, Facing.Yaw, 0));
            if (Mover->Controller)
            {
                // the client keeps its own view; the server's is put the same way until the client's next move
                Mover->Controller->SetRotation(FRotator(0, Facing.Yaw, 0));
            }
            GLog->Logf(TEXT("NT: meet %s at %s"), **NetField<FString>(*NetField<UObject*>(Mover->Controller, TEXT("PlayerReplicationInfo")), TEXT("PlayerName")),
                       **NetField<FString>(*NetField<UObject*>(Other->Controller, TEXT("PlayerReplicationInfo")), TEXT("PlayerName")));
            return;
        }
        GLog->Logf(TEXT("NT: meet found no spot"));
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
        const bool bMeet = MeetEvery > 0.0;
        if ((KillEvery <= 0.0 && !bMeet) || Now < NextKill || !Scene.Game || strcmp(NetState(Scene.Game), "MatchInProgress"))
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
        if (bMeet)
        {
            NextKill = Now + MeetEvery;
            Turn++;
            Meet(Victim->Pawn, Killer->Pawn);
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
        if (Current != Level || GPortLevelLoads != LevelLoad || Name != LevelName)
        {
            LevelLoad = GPortLevelLoads;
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
        Frames++;
        if (Now >= NextPing)
        {
            NextPing = Now + 10.0;
            LastPings.clear();
            Say(LastPings, "server pings " + Scene.Pings());
            GLog->Logf(TEXT("NT: server load %s"), Load(Level, Frames, FramesSince, Now).c_str());
        }
        Act(Scene, Now);
    }
};

// AIWHA_MP_FIGHT: the keys and the view of a player who looks for the others and shoots them
struct FClientFight
{
    enum { KEY_Fire = 0x01, KEY_Left = 'A', KEY_Forward = 'W', KEY_Right = 'D' };
    bool bDown[256] = {};
    AActor* Target = nullptr;
    FVector LastSpot = FVector(0, 0, 0);
    double NextStrafe = 0.0, NextTurn = 0.0, NextStuckCheck = 0.0;
    INT Strafe = 0, TurnStep = 0;

    void Key(UEngine* Engine, UViewport* Viewport, INT Code, bool bWant)
    {
        if (bDown[Code] == bWant)
            return;
        bDown[Code] = bWant;
        PortAutopilotKey(Engine, Viewport, Code, bWant);
    }

    void Release(UEngine* Engine, UViewport* Viewport)
    {
        static const INT Codes[] = {KEY_Fire, KEY_Left, KEY_Forward, KEY_Right};
        for (INT Code : Codes)
            Key(Engine, Viewport, Code, false);
        Target = nullptr;
    }

    static bool Sees(ULevel* Level, APawn* Own, AActor* Other)
    {
        FCheckResult Hit(1.f);
        // the world and the actors that block, as the autopilot's sight check traces
        Level->SingleLineCheck(Hit, Own, Other->Location + FVector(0, 0, Other->CollisionHeight * 0.4f), Own->Location + FVector(0, 0, Own->BaseEyeHeight), 0x86,
                               FVector(0.f, 0.f, 0.f));
        return !Hit.Actor || Hit.Actor == Other;
    }

    void Tick(UEngine* Engine, UViewport* Viewport, ULevel* Level, APlayerController* PC, double Now)
    {
        APawn* Own = PC->Pawn;
        if (!Own || Own->Health <= 0)
        {
            Release(Engine, Viewport);
            return;
        }
        const INT OwnTeam = TeamIndex(*NetField<UObject*>(PC, TEXT("PlayerReplicationInfo")));
        AActor* Best = nullptr;
        bool bBestSeen = false;
        FLOAT BestDist = 0.f;
        for (INT i = 0; i < Level->Actors.Num(); i++)
        {
            AActor* Actor = Level->Actors[i];
            if (!Actor || Actor->bDeleteMe || Actor == Own || !Actor->IsA(APawn::StaticClass()))
                continue;
            APawn* Other = static_cast<APawn*>(Actor);
            UObject** Pri = NetField<UObject*>(Other, TEXT("PlayerReplicationInfo"));
            if (Other->Health <= 0 || !Pri || !*Pri || Other->bHidden)
                continue;
            const INT Team = TeamIndex(*Pri);
            if (OwnTeam >= 0 && Team == OwnTeam)
                continue;
            const bool bSeen = Sees(Level, Own, Other);
            const FLOAT Dist = (Other->Location - Own->Location).Size();
            if (!Best || (bSeen && !bBestSeen) || (bSeen == bBestSeen && Dist < BestDist))
            {
                Best = Other;
                bBestSeen = bSeen;
                BestDist = Dist;
            }
        }
        if (Best != Target)
        {
            Target = Best;
            UObject** Pri = Best ? NetField<UObject*>(Best, TEXT("PlayerReplicationInfo")) : nullptr;
            GLog->Logf(TEXT("NT: client fight target %s dist=%.0f seen=%d"), Pri && *Pri ? **NetField<FString>(*Pri, TEXT("PlayerName")) : "none", BestDist, bBestSeen);
        }
        FRotator View = PC->Rotation;
        if (Best)
        {
            const FVector Eye = Own->Location + FVector(0, 0, Own->BaseEyeHeight);
            const FRotator To = (Best->Location + FVector(0, 0, Best->CollisionHeight * 0.4f) - Eye).Rotation();
            View = bBestSeen ? To : FRotator(0, To.Yaw, 0);
        }
        // walk on, and turn away from a wall the pawn has stopped against
        if (Now >= NextStuckCheck)
        {
            const bool bStuck = (Own->Location - LastSpot).Size() < 40.f;
            LastSpot = Own->Location;
            NextStuckCheck = Now + 1.0;
            if (bStuck && (!Best || !bBestSeen))
            {
                NextTurn = 0.0;
                TurnStep += 1;
            }
        }
        if ((!Best || !bBestSeen) && Now >= NextTurn)
        {
            NextTurn = Now + 3.0;
            TurnStep += 1;
        }
        if (!Best || !bBestSeen)
            View.Yaw += (TurnStep % 4) * 16384 + (TurnStep / 4 % 2) * 8192;
        if (Now >= NextStrafe)
        {
            NextStrafe = Now + 1.2;
            Strafe = (Strafe + 1) % 3;
        }
        PC->SetRotation(FRotator(View.Pitch, View.Yaw, 0));
        Key(Engine, Viewport, KEY_Fire, Best && bBestSeen);
        Key(Engine, Viewport, KEY_Forward, !Best || !bBestSeen || BestDist > 500.f);
        Key(Engine, Viewport, KEY_Left, Best && bBestSeen && Strafe == 1);
        Key(Engine, Viewport, KEY_Right, Best && bBestSeen && Strafe == 2);
    }
};

struct FClientTest
{
    double Seconds = 0.0, Start = 0.0, NextPress = 0.0, NextPing = 0.0, LevelStart = 0.0;
    INT Frames = 0;
    double FramesSince = 0.0;
    ULevel* Level = nullptr;
    INT LevelLoad = 0;
    std::string LevelName, LastLine, LastScores, LastPings, LastMenu;
    bool bExited = false, bFight = false;
    FClientFight Fight;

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
        if (Current != Level || GPortLevelLoads != LevelLoad || Name != LevelName)
        {
            LevelLoad = GPortLevelLoads;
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
        Frames++;
        char Text[200];
        snprintf(Text, sizeof(Text), "client map=%s state=%s pawn=%d net=%d", LevelName.c_str(), NetState(PC), PC->Pawn != nullptr, Level->GetLevelInfo()->NetMode);
        Say(LastLine, Text);
        Say(LastScores, "client scores " + Scene.Scores(false));
        if (Now >= NextPing)
        {
            NextPing = Now + 10.0;
            UObject* Own = *NetField<UObject*>(PC, TEXT("PlayerReplicationInfo"));
            snprintf(Text, sizeof(Text), "client pings own=%d adjusts=%d all: ", Own ? *NetField<BYTE>(Own, TEXT("Ping")) : -1,
                     GPortPositionAdjusts);
            LastPings.clear();
            Say(LastPings, Text + Scene.Pings());
            GLog->Logf(TEXT("NT: client load %s"), Load(Level, Frames, FramesSince, Now).c_str());
        }
        // a client (NM_Client), or the player of a listen server (NM_ListenServer), who plays as a client does
        const bool bClient = Level->GetLevelInfo()->NetMode == 3 || Level->GetLevelInfo()->NetMode == 2;
        if (bFight && bClient && !(Menu && *Menu))
            Fight.Tick(Engine, Viewport, Level, PC, Now);
        else if (bFight)
            Fight.Release(Engine, Viewport);
        if (PC->Pawn || Now < NextPress || Now - LevelStart < 8.0 || !bClient)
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
        if (const char* Every = getenv("AIWHA_SERVERTEST_MEETEVERY"))
            Out.MeetEvery = atof(Every);
        Out.Commands = ParseTimed(getenv("AIWHA_SERVER_EXEC"));
        return Out;
    }();
    Test.Tick(Engine);
}

// AIWHA_AUTOTEST_MODE=mpclient, from RunAutoTest
void RunNetClientTest(UEngine* Engine, UViewport* Viewport, double Seconds)
{
    // on a listen server the server test runs here, as the launcher runs it only for a dedicated server
    ULevel* Level = static_cast<UGameEngine*>(Engine)->GLevel;
    if (Level && Level->GetLevelInfo()->NetMode == 2)
        RunServerTest(Engine);
    static FClientTest Test = [Seconds] {
        FClientTest Out;
        Out.Seconds = Seconds;
        Out.Start = appSeconds();
        const char* Fight = getenv("AIWHA_MP_FIGHT");
        Out.bFight = Fight && atoi(Fight) != 0;
        return Out;
    }();
    Test.Tick(Engine, Viewport);
}
