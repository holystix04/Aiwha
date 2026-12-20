// the lan query packets of GameSpyQuery.h: the bytes the pc's gamespymgr.dll sent and answered, and reading them
// back. needs no game files and no network.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "GameSpyQuery.h"

using namespace GameSpyQuery;

namespace
{
int Failures = 0;

void Check(bool Condition, const char* What)
{
    if (!Condition)
    {
        printf("FAIL: %s\n", What);
        Failures++;
    }
}

FPacket Bytes(std::initializer_list<int> List)
{
    FPacket Out;
    for (int Value : List)
        Out.push_back(static_cast<uint8_t>(Value));
    return Out;
}

// a server with two players and two teams
class FTestReporter : public FReporter
{
public:
    std::string ServerValue(uint8_t Key) override
    {
        switch (Key)
        {
        case KEY_Hostname:
            return "Test Server";
        case KEY_Hostport:
            return "7777";
        case KEY_Mapname:
            return "Canyon";
        case KEY_Gametype:
            return "DM";
        case KEY_Numplayers:
            return "2";
        case KEY_Maxplayers:
            return "8";
        case KEY_DedicatedServer:
            return "1";
        case KEY_FriendlyFire:
            return "50";
        case KEY_Gamemode:
            return "openplaying";
        default:
            // what the game leaves empty
            return std::string();
        }
    }
    int NumPlayers() override { return 2; }
    int NumTeams() override { return 2; }
    std::string PlayerValue(uint8_t Key, int Player) override
    {
        switch (Key)
        {
        case KEY_Player:
            return Player == 0 ? "Boss" : "Fixer";
        case KEY_Score:
            return Player == 0 ? "5" : "3";
        case KEY_Deaths:
            return "1";
        case KEY_Ping:
            return Player == 0 ? "0" : "42";
        case KEY_Team:
            return std::to_string(Player);
        default:
            return std::string();
        }
    }
    std::string TeamValue(uint8_t Key, int Team) override { return std::string(); }
};

void TestRequests()
{
    // the lan search's echo, as gamespymgr 0x1000b540 builds it
    Check(MakeLanProbe() == Bytes({0xfe, 0xfd, 0x02, 0, 0, 0, 0, 0}), "lan probe bytes");

    const uint8_t Instance[4] = {0x11, 0x22, 0x33, 0x44};
    Check(MakeFullQuery(Instance) == Bytes({0xfe, 0xfd, 0x00, 0x11, 0x22, 0x33, 0x44, 0xff, 0xff, 0xff}), "full query bytes");
    const uint8_t Keys[2] = {KEY_Hostname, KEY_Mapname};
    Check(MakeKeyQuery(Instance, Keys, 2) == Bytes({0xfe, 0xfd, 0x00, 0x11, 0x22, 0x33, 0x44, 2, 1, 5, 0, 0}), "key query bytes");

    FRequest Request;
    const FPacket Full = MakeFullQuery(Instance);
    Check(ParseRequest(Full.data(), Full.size(), Request), "full query parses");
    Check(Request.Type == PACKET_Query && Request.bAll[0] && Request.bAll[1] && Request.bAll[2], "full query asks for all");
    Check(memcmp(Request.Instance, Instance, 4) == 0, "instance read");

    const FPacket Keyed = Bytes({0xfe, 0xfd, 0x00, 1, 2, 3, 4, 2, 1, 5, 1, 21, 0});
    Check(ParseRequest(Keyed.data(), Keyed.size(), Request), "keyed query parses");
    Check(Request.Keys[0] == Bytes({1, 5}) && Request.Keys[1] == Bytes({21}) && Request.Keys[2].empty(), "keyed query keys");

    // what the pc's server does not answer
    const FPacket Short = Bytes({0xfe, 0xfd, 0x00, 1, 2, 3});
    Check(!ParseRequest(Short.data(), Short.size(), Request), "short packet ignored");
    const FPacket BadMagic = Bytes({0xfe, 0xfe, 0x00, 1, 2, 3, 4, 0xff, 0xff, 0xff});
    Check(!ParseRequest(BadMagic.data(), BadMagic.size(), Request), "wrong magic ignored");
    // three bytes have to follow the header, and the keys have to fit
    const FPacket NoTeams = Bytes({0xfe, 0xfd, 0x00, 1, 2, 3, 4, 0xff, 0xff});
    Check(!ParseRequest(NoTeams.data(), NoTeams.size(), Request), "query without the team count ignored");
    const FPacket Overrun = Bytes({0xfe, 0xfd, 0x00, 1, 2, 3, 4, 5, 1, 2, 0, 0});
    Check(!ParseRequest(Overrun.data(), Overrun.size(), Request), "query whose keys run past the end ignored");
    const FPacket Heartbeat = Bytes({0xfe, 0xfd, 0x03, 1, 2, 3, 4, 0});
    Check(!ParseRequest(Heartbeat.data(), Heartbeat.size(), Request), "master server packet ignored");
}

void TestEcho()
{
    FTestReporter Reporter;
    FRequest Request;
    const FPacket Probe = MakeLanProbe();
    Check(ParseRequest(Probe.data(), Probe.size(), Request) && Request.Type == PACKET_Echo, "probe parses as an echo");
    const FPacket Reply = BuildReply(Request, Reporter);
    Check(Reply == Bytes({0x05, 0, 0, 0, 0, 0}), "echo reply bytes");
    Check(IsEchoReply(Reply.data(), Reply.size()), "echo reply seen as one");

    // the pc echoes at most 0x20 bytes
    FPacket Long = Bytes({0xfe, 0xfd, 0x02, 9, 8, 7, 6});
    for (int i = 0; i < 40; i++)
        Long.push_back(static_cast<uint8_t>(i));
    Check(ParseRequest(Long.data(), Long.size(), Request), "long echo parses");
    const FPacket LongReply = BuildReply(Request, Reporter);
    Check(LongReply.size() == 5 + 0x20 && LongReply[1] == 9 && LongReply[5 + 0x1f] == 0x1f, "long echo cut at 0x20 bytes");
}

void TestFullReply()
{
    FTestReporter Reporter;
    const uint8_t Instance[4] = {1, 2, 3, 4};
    const FPacket Query = MakeFullQuery(Instance);
    FRequest Request;
    ParseRequest(Query.data(), Query.size(), Request);
    const FPacket Reply = BuildReply(Request, Reporter);

    // the start of it, byte for byte: type, instance, then name and value pairs
    const char Start[] = "\x00\x01\x02\x03\x04hostname\0Test Server\0gamever\0\0hostport\0" "7777\0";
    Check(Reply.size() > sizeof(Start) - 1 && memcmp(Reply.data(), Start, sizeof(Start) - 1) == 0, "full reply starts as the pc's");
    // the server's keys end with an empty name, then the players' count, names and values
    const std::string Text(Reply.begin(), Reply.end());
    const char Players[] = "friendlyfire\0" "50\0\0\x00\x02player_\0score_\0deaths_\0ping_\0team_\0\0Boss\0" "5\0" "1\0" "0\0" "0\0Fixer\0";
    Check(Text.find(std::string(Players, sizeof(Players) - 1)) != std::string::npos, "player section as the pc's");
    const char Teams[] = "\x00\x02team_t\0score_t\0\0\0\0\0\0";
    Check(Reply.size() >= sizeof(Teams) - 1 && memcmp(Reply.data() + Reply.size() - (sizeof(Teams) - 1), Teams, sizeof(Teams) - 1) == 0,
          "team section as the pc's");

    FReply Parsed;
    Check(ParseReply(Reply.data(), Reply.size(), Request, Parsed), "full reply parses");
    Check(memcmp(Parsed.Instance, Instance, 4) == 0, "reply instance");
    Check(Parsed.Server.size() == sizeof(ServerKeys), "every server key read");
    Check(Parsed.Value("hostname") == "Test Server" && Parsed.IntValue("hostport", 0) == 7777, "server values read");
    Check(Parsed.Value("gamever", "none").empty(), "an empty value stays empty");
    Check(Parsed.Value("password", "none") == "none", "a missing key gives the default");
    Check(Parsed.IntValue("dedicatedserver", 0) == 1 && Parsed.IntValue("friendlyfire", 0) == 50, "custom keys read");
    Check(Parsed.Players.size() == 2, "two players read");
    if (Parsed.Players.size() == 2)
    {
        Check(FReply::Find(Parsed.Players[1], "player", "") == "Fixer", "player name read without the ending");
        Check(FReply::Find(Parsed.Players[1], "ping", "") == "42", "player ping read");
        Check(FReply::Find(Parsed.Players[1], "team", "") == "1", "player team read");
    }
    Check(Parsed.Teams.size() == 2 && Parsed.Teams[0].size() == 2, "teams read");
}

void TestKeyedReply()
{
    FTestReporter Reporter;
    const uint8_t Instance[4] = {0xaa, 0xbb, 0xcc, 0xdd};
    const FPacket Query = MakeKeyQuery(Instance, BasicServerKeys, sizeof(BasicServerKeys));
    FRequest Request;
    Check(ParseRequest(Query.data(), Query.size(), Request), "basic query parses");
    const FPacket Reply = BuildReply(Request, Reporter);
    // values only, in the order asked, and nothing for players or teams
    const char Expected[] = "\x00\xaa\xbb\xcc\xdd" "Test Server\0" "7777\0" "2\0" "8\0" "Canyon\0" "DM\0\0\0\0" "1\0" "50\0";
    Check(Reply.size() == sizeof(Expected) - 1 && memcmp(Reply.data(), Expected, Reply.size()) == 0, "keyed reply as the pc's");
    FReply Parsed;
    Check(ParseReply(Reply.data(), Reply.size(), Request, Parsed), "keyed reply parses");
    Check(Parsed.Value("mapname") == "Canyon" && Parsed.Value("gametype") == "DM" && Parsed.IntValue("maxplayers", 0) == 8,
          "keyed values read by name");
    Check(Parsed.Players.empty() && Parsed.Teams.empty(), "no players asked, none read");

    // players by id: the count, then the values
    FRequest PlayerQuery;
    PlayerQuery.Keys[SECTION_Server] = Bytes({KEY_Hostname});
    PlayerQuery.Keys[SECTION_Player] = Bytes({KEY_Player, KEY_Ping});
    const FPacket PlayerPacket = EncodeRequest(PlayerQuery);
    ParseRequest(PlayerPacket.data(), PlayerPacket.size(), Request);
    const FPacket PlayerReply = BuildReply(Request, Reporter);
    const char PlayerExpected[] = "\x00\x00\x00\x00\x00Test Server\0\x00\x02" "Boss\0" "0\0" "Fixer\0" "42\0";
    Check(PlayerReply.size() == sizeof(PlayerExpected) - 1 && memcmp(PlayerReply.data(), PlayerExpected, PlayerReply.size()) == 0,
          "keyed player reply as the pc's");
    Check(ParseReply(PlayerReply.data(), PlayerReply.size(), Request, Parsed) && Parsed.Players.size() == 2
              && FReply::Find(Parsed.Players[0], "player", "") == "Boss",
          "keyed player reply parses");
}

void TestBadReplies()
{
    FTestReporter Reporter;
    const uint8_t Instance[4] = {1, 2, 3, 4};
    const FPacket Query = MakeFullQuery(Instance);
    FRequest Request;
    ParseRequest(Query.data(), Query.size(), Request);
    const FPacket Reply = BuildReply(Request, Reporter);
    FReply Parsed;
    // cut anywhere, it does not parse; and an echo reply is not a query reply
    bool bAllRefused = true;
    for (size_t Size = 0; Size < Reply.size(); Size++)
        bAllRefused = bAllRefused && !ParseReply(Reply.data(), Size, Request, Parsed);
    Check(bAllRefused, "a cut reply is refused");
    const FPacket Echo = Bytes({0x05, 0, 0, 0, 0, 0});
    Check(!ParseReply(Echo.data(), Echo.size(), Request, Parsed), "an echo reply is not a query reply");
}

// a server whose name fills the reply: the pc stops at 0x800 bytes, the last string still ending in a zero
class FLongReporter : public FTestReporter
{
public:
    std::string ServerValue(uint8_t Key) override
    {
        return Key == KEY_Hostname ? std::string(3000, 'x') : FTestReporter::ServerValue(Key);
    }
};

void TestLongReply()
{
    FLongReporter Reporter;
    const uint8_t Instance[4] = {1, 2, 3, 4};
    const FPacket Query = MakeFullQuery(Instance);
    FRequest Request;
    ParseRequest(Query.data(), Query.size(), Request);
    const FPacket Reply = BuildReply(Request, Reporter);
    Check(Reply.size() == MaxReply && Reply.back() == 0, "reply stops at 0x800 bytes");
}

void TestKeyNames()
{
    Check(std::string(KeyName(KEY_Hostname)) == "hostname" && std::string(KeyName(KEY_Hostport)) == "hostport", "server key names");
    Check(std::string(KeyName(KEY_Player)) == "player_" && std::string(KeyName(KEY_TeamScore)) == "score_t", "player and team key names");
    Check(std::string(KeyName(KEY_DedicatedServer)) == "dedicatedserver" && std::string(KeyName(KEY_FriendlyFire)) == "friendlyfire",
          "the game's own key names");
    Check(KeyName(40) == nullptr, "an unregistered key has no name");
}
} // namespace

int main()
{
    TestRequests();
    TestEcho();
    TestFullReply();
    TestKeyedReply();
    TestBadReplies();
    TestLongReply();
    TestKeyNames();
    if (Failures)
    {
        printf("%d failed\n", Failures);
        return 1;
    }
    printf("gamespy tests passed\n");
    return 0;
}
