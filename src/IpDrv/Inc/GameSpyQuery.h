// port: the packets the pc's gamespymgr.dll sent and answered on the lan, written from what that dll does. it held
// GameSpy's query and reporting (version 2) and its server browser; this is the part of both a lan needs: the echo a
// browser broadcasts to find servers, the query it then sends each one, and the server's reply. nothing here knows the
// engine, so the tests build it alone.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace GameSpyQuery
{

// the server's query port (gamespymgr 0x10002e80 passes 0x2b82 to its reporting). a second server on the machine
// takes the next free port: the reporting tries 100 of them (gamespymgr 0x10007f40).
constexpr uint16_t QueryPort = 11138;
constexpr int QueryPortTries = 100;
// the ports a lan search broadcasts to (gamespymgr 0x10002150 passes 0x2b82 and 0x2bb4)
constexpr uint16_t LanFirstPort = 11138;
constexpr uint16_t LanLastPort = 11188;
// how long a lan search listens for answers to its broadcast, in ms (gamespymgr 0x1000b080)
constexpr unsigned LanListenMs = 2000;
// how long the browser waits for a server's reply to a query, in ms (gamespymgr 0x100091c0)
constexpr unsigned QueryTimeoutMs = 2500;
// how many queries the browser has out at once (gamespymgr 0x100014f0 makes its browser with 10)
constexpr int MaxConcurrentQueries = 10;
// the largest reply a server sends (gamespymgr 0x10007190 builds it in 0x800 bytes)
constexpr size_t MaxReply = 0x800;
// the game's name at GameSpy
constexpr const char* GameName = "swrcommando";

// the first two bytes of every packet to a server
constexpr uint8_t Magic0 = 0xfe;
constexpr uint8_t Magic1 = 0xfd;

// packet types. a server answers a query and an echo (gamespymgr 0x100078f0); the rest are the master server's.
enum PacketType : uint8_t
{
    PACKET_Query = 0x00,
    PACKET_Challenge = 0x01,
    PACKET_Echo = 0x02,
    PACKET_Heartbeat = 0x03,
    PACKET_AddError = 0x04,
    PACKET_EchoResponse = 0x05,
    PACKET_ClientMessage = 0x06,
    PACKET_ClientMessageAck = 0x07,
};

// a key count of 0xff in a query asks for every key the server has, by name
constexpr uint8_t AllKeys = 0xff;

// the key ids the game uses. 1 to 29 are GameSpy's own, 50 and 51 the game's (gamespymgr 0x10001550).
enum KeyId : uint8_t
{
    KEY_Hostname = 1,
    KEY_Gamename = 2,
    KEY_Gamever = 3,
    KEY_Hostport = 4,
    KEY_Mapname = 5,
    KEY_Gametype = 6,
    KEY_Gamevariant = 7,
    KEY_Numplayers = 8,
    KEY_Numteams = 9,
    KEY_Maxplayers = 10,
    KEY_Gamemode = 11,
    KEY_Teamplay = 12,
    KEY_Fraglimit = 13,
    KEY_Teamfraglimit = 14,
    KEY_Timeelapsed = 15,
    KEY_Timelimit = 16,
    KEY_Roundtime = 17,
    KEY_Roundelapsed = 18,
    KEY_Password = 19,
    KEY_Groupid = 20,
    KEY_Player = 21,
    KEY_Score = 22,
    KEY_Skill = 23,
    KEY_Ping = 24,
    KEY_Team = 25,
    KEY_Deaths = 26,
    KEY_Pid = 27,
    KEY_TeamName = 28,
    KEY_TeamScore = 29,
    KEY_DedicatedServer = 50,
    KEY_FriendlyFire = 51,
};

// the name a key goes by in a reply, or null for an id the game never registered. player and team keys end in _
// or _t, and a reply names them without the player's number.
const char* KeyName(int Id);

// the sections of a query and a reply
enum Section
{
    SECTION_Server = 0,
    SECTION_Player = 1,
    SECTION_Team = 2,
    SECTION_Count = 3,
};

// the keys a server reports in each section (gamespymgr 0x10001990), in its order
extern const uint8_t ServerKeys[13];
extern const uint8_t PlayerKeys[5];
extern const uint8_t TeamKeys[2];
// the keys the pc's browser asks an internet server for first (gamespymgr 0x10002150)
extern const uint8_t BasicServerKeys[11];

typedef std::vector<uint8_t> FPacket;

// a packet to a server: its type, the 4 bytes the reply carries back, and what follows
struct FRequest
{
    uint8_t Type = PACKET_Query;
    uint8_t Instance[4] = {0, 0, 0, 0};
    // a query: for each section whether it asks for every key, else the ids it asks for (none leaves it out)
    bool bAll[SECTION_Count] = {false, false, false};
    std::vector<uint8_t> Keys[SECTION_Count];
    // an echo: what the server sends back
    std::vector<uint8_t> Payload;
};

// the echo a lan search broadcasts: type 2, instance 0, one zero byte (gamespymgr 0x1000b540)
FPacket MakeLanProbe();
// a query for every key of every section, as the browser sends a server it found on the lan
FPacket MakeFullQuery(const uint8_t Instance[4]);
// a query for these server keys only and no players or teams, as the browser sends first to an internet server
FPacket MakeKeyQuery(const uint8_t Instance[4], const uint8_t* Keys, int NumKeys);
FPacket EncodeRequest(const FRequest& Request);
// false for what is not a packet a server answers. a query's counts are read as the pc's server reads them
// (gamespymgr 0x10007480), and one whose counts and ids do not fit in it is not answered.
bool ParseRequest(const uint8_t* Data, size_t Size, FRequest& Out);

// what the server reports about itself, asked of the game when a query comes in. empty strings are sent for what
// it does not know.
class FReporter
{
public:
    virtual ~FReporter() {}
    virtual std::string ServerValue(uint8_t Key) = 0;
    // how many players and teams there are (the pc's count_callback)
    virtual int NumPlayers() = 0;
    virtual int NumTeams() = 0;
    virtual std::string PlayerValue(uint8_t Key, int Player) = 0;
    virtual std::string TeamValue(uint8_t Key, int Team) = 0;
};

// the server's reply to a query or an echo, or an empty packet for one it ignores. a query's reply is laid out as
// the pc's (gamespymgr 0x10007190): type 0 and the instance, then each section asked for. a section asked by name
// gives name and value pairs (server) or the names and then the values (players, teams), ended by an empty name;
// one asked by id gives only the values, in the order asked. players and teams first give their count in two bytes,
// high byte first. the reply stops at 0x800 bytes.
FPacket BuildReply(const FRequest& Request, FReporter& Reporter);

// a server's reply to a query, as the browser reads it
struct FReply
{
    uint8_t Instance[4] = {0, 0, 0, 0};
    // the server's keys and values, by name
    std::vector<std::pair<std::string, std::string>> Server;
    // each player's or team's keys and values, the keys by name without the trailing number
    std::vector<std::vector<std::pair<std::string, std::string>>> Players;
    std::vector<std::vector<std::pair<std::string, std::string>>> Teams;

    // a value by key name, or Default
    std::string Value(const std::string& Key, const std::string& Default = std::string()) const;
    int IntValue(const std::string& Key, int Default) const;
    static std::string Find(const std::vector<std::pair<std::string, std::string>>& Pairs, const std::string& Key, const std::string& Default);
};

// reads the reply to Sent. false when it is not a query reply or ends early.
bool ParseReply(const uint8_t* Data, size_t Size, const FRequest& Sent, FReply& Out);
// true for an echo reply (type 5), the answer a lan search waits for
bool IsEchoReply(const uint8_t* Data, size_t Size);

} // namespace GameSpyQuery
