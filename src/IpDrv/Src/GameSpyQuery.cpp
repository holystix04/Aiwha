#include "GameSpyQuery.h"

#include <cstdlib>
#include <cstring>

namespace GameSpyQuery
{

const uint8_t ServerKeys[13] = {KEY_Hostname, KEY_Gamever, KEY_Hostport, KEY_Mapname, KEY_Gametype, KEY_Numplayers, KEY_Maxplayers,
                                KEY_Gamemode, KEY_Numteams, KEY_Fraglimit, KEY_Timelimit, KEY_DedicatedServer, KEY_FriendlyFire};
const uint8_t PlayerKeys[5] = {KEY_Player, KEY_Score, KEY_Deaths, KEY_Ping, KEY_Team};
const uint8_t TeamKeys[2] = {KEY_TeamName, KEY_TeamScore};
const uint8_t BasicServerKeys[11] = {KEY_Hostname, KEY_Hostport, KEY_Numplayers, KEY_Maxplayers, KEY_Mapname, KEY_Gametype,
                                     KEY_Fraglimit, KEY_Timelimit, KEY_Numteams, KEY_DedicatedServer, KEY_FriendlyFire};

const char* KeyName(int Id)
{
    // GameSpy's key names (gamespymgr 0x100110a0), then the two the game registers at 50
    static const char* const Names[] = {
        "",           "hostname",  "gamename",      "gamever",     "hostport",  "mapname",      "gametype",  "gamevariant",
        "numplayers", "numteams",  "maxplayers",    "gamemode",    "teamplay",  "fraglimit",    "teamfraglimit",
        "timeelapsed", "timelimit", "roundtime",    "roundelapsed", "password", "groupid",      "player_",   "score_",
        "skill_",     "ping_",     "team_",         "deaths_",     "pid_",      "team_t",       "score_t",
    };
    if (Id >= 0 && Id < static_cast<int>(sizeof(Names) / sizeof(Names[0])))
        return Names[Id];
    if (Id == KEY_DedicatedServer)
        return "dedicatedserver";
    if (Id == KEY_FriendlyFire)
        return "friendlyfire";
    return nullptr;
}

// a reply's player and team keys without their ending: "player_" is "player", "score_t" is "score"
static std::string BareName(const std::string& Name)
{
    if (Name.size() > 2 && Name.compare(Name.size() - 2, 2, "_t") == 0)
        return Name.substr(0, Name.size() - 2);
    if (Name.size() > 1 && Name.back() == '_')
        return Name.substr(0, Name.size() - 1);
    return Name;
}

static void Header(FPacket& Out, uint8_t Type, const uint8_t Instance[4])
{
    Out.push_back(Magic0);
    Out.push_back(Magic1);
    Out.push_back(Type);
    Out.insert(Out.end(), Instance, Instance + 4);
}

FPacket MakeLanProbe()
{
    static const uint8_t Zero[4] = {0, 0, 0, 0};
    FPacket Out;
    Header(Out, PACKET_Echo, Zero);
    Out.push_back(0);
    return Out;
}

FPacket MakeFullQuery(const uint8_t Instance[4])
{
    FRequest Request;
    std::memcpy(Request.Instance, Instance, 4);
    for (int i = 0; i < SECTION_Count; i++)
        Request.bAll[i] = true;
    return EncodeRequest(Request);
}

FPacket MakeKeyQuery(const uint8_t Instance[4], const uint8_t* Keys, int NumKeys)
{
    FRequest Request;
    std::memcpy(Request.Instance, Instance, 4);
    Request.Keys[SECTION_Server].assign(Keys, Keys + NumKeys);
    return EncodeRequest(Request);
}

FPacket EncodeRequest(const FRequest& Request)
{
    FPacket Out;
    Header(Out, Request.Type, Request.Instance);
    if (Request.Type == PACKET_Query)
    {
        // gamespymgr 0x10008c80: a count and its ids for each section, 0xff for all of them
        for (int i = 0; i < SECTION_Count; i++)
        {
            if (Request.bAll[i])
            {
                Out.push_back(AllKeys);
                continue;
            }
            const size_t Count = Request.Keys[i].size() < 0xfe ? Request.Keys[i].size() : 0xfe;
            Out.push_back(static_cast<uint8_t>(Count));
            Out.insert(Out.end(), Request.Keys[i].begin(), Request.Keys[i].begin() + Count);
        }
    }
    else
        Out.insert(Out.end(), Request.Payload.begin(), Request.Payload.end());
    return Out;
}

bool ParseRequest(const uint8_t* Data, size_t Size, FRequest& Out)
{
    // gamespymgr 0x100078f0: at least seven bytes, the magic, the type and the instance
    if (Size < 7 || Data[0] != Magic0 || Data[1] != Magic1)
        return false;
    Out = FRequest();
    Out.Type = Data[2];
    std::memcpy(Out.Instance, Data + 3, 4);
    const uint8_t* Body = Data + 7;
    long Left = static_cast<long>(Size - 7);
    if (Out.Type == PACKET_Echo)
    {
        // the pc sends back at most 0x20 bytes of it
        Out.Payload.assign(Body, Body + (Left < 0x20 ? Left : 0x20));
        return true;
    }
    if (Out.Type != PACKET_Query)
        return false;

    // gamespymgr 0x10007480: each section's count, and its ids unless the count is 0 or 0xff. there have to be three
    // bytes before the server's count, two before the players' and one before the teams', and the teams' ids have
    // to fit; else the query gets no reply.
    static const long Needed[SECTION_Count] = {3, 2, 1};
    for (int i = 0; i < SECTION_Count; i++)
    {
        if (Left < Needed[i])
            return false;
        const uint8_t Count = *Body++;
        Left--;
        if (Count == AllKeys)
            Out.bAll[i] = true;
        else if (Count != 0)
        {
            if (Left < Count)
                return false;
            Out.Keys[i].assign(Body, Body + Count);
            Body += Count;
            Left -= Count;
        }
    }
    return true;
}

namespace
{
// the reply as the pc's buffer holds it: 0x800 bytes, a string cut short at the end still ends in a zero
struct FWriter
{
    FPacket Data;

    bool Full() const { return Data.size() >= MaxReply; }
    void Byte(uint8_t Value)
    {
        if (!Full())
            Data.push_back(Value);
    }
    void String(const std::string& Text)
    {
        if (Full())
            return;
        size_t Len = Text.size() + 1;
        if (Len > MaxReply - Data.size())
            Len = MaxReply - Data.size();
        Data.insert(Data.end(), Text.begin(), Text.begin() + (Len - 1));
        Data.push_back(0);
    }
};

std::string Value(FReporter& Reporter, int Section, uint8_t Key, int Index)
{
    switch (Section)
    {
    case SECTION_Server:
        return Reporter.ServerValue(Key);
    case SECTION_Player:
        return Reporter.PlayerValue(Key, Index);
    default:
        return Reporter.TeamValue(Key, Index);
    }
}

// gamespymgr 0x10007190, one section
void WriteSection(FWriter& Out, FReporter& Reporter, int Section, bool bAll, std::vector<uint8_t> Keys)
{
    if (!bAll && Keys.empty())
        return;
    int Count = 1;
    if (Section != SECTION_Server)
    {
        if (MaxReply - Out.Data.size() < 2)
            return;
        Count = Section == SECTION_Player ? Reporter.NumPlayers() : Reporter.NumTeams();
        if (Count < 0)
            Count = 0;
        Out.Byte(static_cast<uint8_t>((Count >> 8) & 0xff));
        Out.Byte(static_cast<uint8_t>(Count & 0xff));
    }
    if (bAll)
    {
        // every key the server has: its name, and for the server its value too
        const uint8_t* List = Section == SECTION_Server ? ServerKeys : Section == SECTION_Player ? PlayerKeys : TeamKeys;
        const size_t Num = Section == SECTION_Server ? sizeof(ServerKeys) : Section == SECTION_Player ? sizeof(PlayerKeys) : sizeof(TeamKeys);
        Keys.assign(List, List + Num);
        for (uint8_t Key : Keys)
        {
            const char* Name = KeyName(Key);
            Out.String(Name ? Name : "unknown");
            if (Section == SECTION_Server)
                Out.String(Value(Reporter, Section, Key, 0));
        }
        if (Out.Full())
            return;
        Out.Byte(0);
        if (Section == SECTION_Server)
            return;
    }
    for (int i = 0; i < Count; i++)
    {
        for (uint8_t Key : Keys)
            Out.String(Value(Reporter, Section, Key, i));
    }
}
} // namespace

FPacket BuildReply(const FRequest& Request, FReporter& Reporter)
{
    FWriter Out;
    if (Request.Type == PACKET_Echo)
    {
        Out.Byte(PACKET_EchoResponse);
        Out.Data.insert(Out.Data.end(), Request.Instance, Request.Instance + 4);
        Out.Data.insert(Out.Data.end(), Request.Payload.begin(), Request.Payload.end());
        return Out.Data;
    }
    if (Request.Type != PACKET_Query)
        return FPacket();
    Out.Byte(PACKET_Query);
    Out.Data.insert(Out.Data.end(), Request.Instance, Request.Instance + 4);
    for (int i = 0; i < SECTION_Count; i++)
        WriteSection(Out, Reporter, i, Request.bAll[i], Request.Keys[i]);
    return Out.Data;
}

namespace
{
struct FReader
{
    const uint8_t* Data;
    size_t Size;
    size_t Pos = 0;

    bool String(std::string& Out)
    {
        const void* End = std::memchr(Data + Pos, 0, Size - Pos);
        if (!End)
            return false;
        const size_t Len = static_cast<const uint8_t*>(End) - (Data + Pos);
        Out.assign(reinterpret_cast<const char*>(Data + Pos), Len);
        Pos += Len + 1;
        return true;
    }
    bool Count(int& Out)
    {
        if (Size - Pos < 2)
            return false;
        Out = Data[Pos] << 8 | Data[Pos + 1];
        Pos += 2;
        return true;
    }
};

typedef std::vector<std::pair<std::string, std::string>> FPairs;

bool ReadRows(FReader& In, bool bAll, const std::vector<uint8_t>& Keys, std::vector<FPairs>& Rows)
{
    if (!bAll && Keys.empty())
        return true;
    int Count;
    if (!In.Count(Count))
        return false;
    std::vector<std::string> Names;
    if (bAll)
    {
        std::string Name;
        while (true)
        {
            if (!In.String(Name))
                return false;
            if (Name.empty())
                break;
            Names.push_back(BareName(Name));
        }
    }
    else
    {
        for (uint8_t Key : Keys)
        {
            const char* Name = KeyName(Key);
            Names.push_back(BareName(Name ? Name : "unknown"));
        }
    }
    Rows.resize(Count);
    for (int i = 0; i < Count; i++)
    {
        for (const std::string& Name : Names)
        {
            std::string Text;
            if (!In.String(Text))
                return false;
            Rows[i].emplace_back(Name, Text);
        }
    }
    return true;
}
} // namespace

bool ParseReply(const uint8_t* Data, size_t Size, const FRequest& Sent, FReply& Out)
{
    // gamespymgr 0x10008f60: type 0, then the instance
    if (Size < 5 || Data[0] != PACKET_Query)
        return false;
    Out = FReply();
    std::memcpy(Out.Instance, Data + 1, 4);
    FReader In{Data, Size, 5};
    if (Sent.bAll[SECTION_Server])
    {
        std::string Name, Text;
        while (true)
        {
            if (!In.String(Name))
                return false;
            if (Name.empty())
                break;
            if (!In.String(Text))
                return false;
            Out.Server.emplace_back(Name, Text);
        }
    }
    else
    {
        for (uint8_t Key : Sent.Keys[SECTION_Server])
        {
            std::string Text;
            if (!In.String(Text))
                return false;
            const char* Name = KeyName(Key);
            Out.Server.emplace_back(Name ? Name : "unknown", Text);
        }
    }
    return ReadRows(In, Sent.bAll[SECTION_Player], Sent.Keys[SECTION_Player], Out.Players)
        && ReadRows(In, Sent.bAll[SECTION_Team], Sent.Keys[SECTION_Team], Out.Teams);
}

bool IsEchoReply(const uint8_t* Data, size_t Size)
{
    return Size >= 5 && Data[0] == PACKET_EchoResponse;
}

std::string FReply::Find(const std::vector<std::pair<std::string, std::string>>& Pairs, const std::string& Key, const std::string& Default)
{
    for (const auto& Pair : Pairs)
    {
        if (Pair.first == Key)
            return Pair.second;
    }
    return Default;
}

std::string FReply::Value(const std::string& Key, const std::string& Default) const
{
    return Find(Server, Key, Default);
}

int FReply::IntValue(const std::string& Key, int Default) const
{
    for (const auto& Pair : Server)
    {
        if (Pair.first == Key)
            return std::atoi(Pair.second.c_str());
    }
    return Default;
}

} // namespace GameSpyQuery
