// PlayerPackets.h
//
// A player's name and rewards: PlayerName, PlayerReward.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "math/MathTypes.h"
#include "network/packets/PacketBase.h"

#include <cstdint>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    // PlayerName (host -> client): one player's name and profile character (the host's own and every
    // client's, as their Hello has them), for the names on the puppets and the players' portraits:
    // when a truck spawns, to the players already there (and theirs to it)
    struct PlayerNamePacket
    {
        static constexpr MessageType Type = MessageType::PlayerName;

        PlayerId playerId = UnassignedPlayerId;
        std::string playerName;
        std::string characterModel;         // a model id (empty: none)
        std::uint8_t characterSkin = 0;     // its texture set
        std::uint16_t characterCfg = 0;     // its body parts
    };

    // PlayerReward (host -> client): money the client's player gets (money; below 0: pays) from its
    // story walker's dialogs and quests: every member gets a copy of a reward the host's game gave
    // (the talking member pays what its talk took); numbered per client; the client keeps it until
    // its truck is there
    struct PlayerRewardPacket
    {
        static constexpr MessageType Type = MessageType::PlayerReward;

        std::uint32_t sequence = 0;
        std::int32_t money = 0;      // the amount; below 0: pays
    };

    // MoneyTransfer (client -> host): the client's player gives amount of its money to another player (its
    // player actions window's transfer). The host checks it against its own record of the giver's money and pays
    // it as two PlayerRewards (the giver pays, the receiver gets), then answers MoneyTransferResult.
    struct MoneyTransferPacket
    {
        static constexpr MessageType Type = MessageType::MoneyTransfer;

        PlayerId toPlayerId = UnassignedPlayerId;
        std::int32_t amount = 0;  // above 0
    };

    // MoneyTransferResult (host -> client): to the giver (done or refused) and, when done, to the receiver, after
    // the PlayerRewards that moved the money
    struct MoneyTransferResultPacket
    {
        static constexpr MessageType Type = MessageType::MoneyTransferResult;

        PlayerId fromPlayerId = UnassignedPlayerId;
        PlayerId toPlayerId = UnassignedPlayerId;
        std::int32_t amount = 0;
        bool done = false;

        bool operator==(const MoneyTransferResultPacket&) const = default;
    };

    // PlayerActivity (client -> host): the client's player did something (a key, the mouse) since its
    // last report; sent at most every ActivityReportSeconds (at once while it is AFK). The host counts
    // a player AFK after its afk-minutes without one
    struct PlayerActivityPacket
    {
        static constexpr MessageType Type = MessageType::PlayerActivity;
    };

    // AfkPlayers (host -> client): the players away from their games (no activity for the host's
    // afk-minutes; at most MaximumCaravanMembers) and whether their trucks are protected (the host's
    // afk-protection: ghosts, immortal in the host's game). Sent when it changes and to a client that
    // starts playing, numbered
    struct AfkPlayersPacket
    {
        static constexpr MessageType Type = MessageType::AfkPlayers;

        std::uint32_t sequence = 0;
        std::vector<PlayerId> afkPlayerIds;
        bool protectedTrucks = false;
    };

    // LocationExitWait (host -> client): this player is at the level's exit, and waits for the others
    // there: how many are there of how many counted; total 0: it waits no more
    struct LocationExitWaitPacket
    {
        static constexpr MessageType Type = MessageType::LocationExitWait;

        std::uint8_t present = 0;
        std::uint8_t total = 0;
    };

    // NavPoint (client -> host: its player set, moved or removed its own nav point of a level on the
    // level map; host -> client: a member of its caravan did, playerId, or the caravan's point when
    // it joins): the host's shared-nav-point makes it the caravan's
    struct NavPointPacket
    {
        static constexpr MessageType Type = MessageType::NavPoint;

        std::string levelName;
        bool present = false;  // false: removed
        Vector3 position;
        PlayerId playerId = UnassignedPlayerId;  // host -> client: the member who set it
    };

    // MapCells (client -> host: squares of a level's map its game showed - its truck drove there;
    // host -> client: squares to show, of a member of its caravan or, when it joins, the explored
    // map it gets - the caravan's or its own, the host's map-visibility-sharing): indexes in the level's grid
    struct MapCellsPacket
    {
        static constexpr MessageType Type = MessageType::MapCells;

        std::string levelName;
        std::vector<std::uint16_t> cells;
    };

    // A prototype's prices in a town: what the player pays for one there and gets for one (below 0: the town
    // does not trade it), as the level map keeps them.
    struct TownPrice
    {
        std::int32_t prototypeId = -1;
        float buy = -1.0f;
        float sell = -1.0f;

        bool operator==(const TownPrice& other) const = default;
    };

    // TownPrices (client -> host: a town's prices its game kept for the level map - its player left the
    // town; host -> client: a town's prices to keep, of a member of its caravan or, when it joins, every
    // town's the host's game keeps)
    struct TownPricesPacket
    {
        static constexpr MessageType Type = MessageType::TownPrices;

        std::string levelName;
        std::string townName;
        std::vector<TownPrice> prices;
    };

    // GetUnstuckRequest (client -> host): its player pressed the key that gets a truck unstuck; the host's
    // game runs the game's routine on the player's puppet.
    struct GetUnstuckRequestPacket
    {
        static constexpr MessageType Type = MessageType::GetUnstuckRequest;
    };

    // GetUnstuckResult (host -> client): where that routine left the puppet, for the client's own truck.
    struct GetUnstuckResultPacket
    {
        static constexpr MessageType Type = MessageType::GetUnstuckResult;

        Vector3 position;
        Quaternion rotation;
    };

    // Each packet's bytes, written and read the same way (PlayerPackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const PlayerNamePacket& message);
    bool Read(ByteReader& reader, PlayerNamePacket& message);
    void Write(ByteWriter& writer, const PlayerRewardPacket& message);
    bool Read(ByteReader& reader, PlayerRewardPacket& message);
    void Write(ByteWriter&, const GetUnstuckRequestPacket&);
    bool Read(ByteReader&, GetUnstuckRequestPacket&);
    void Write(ByteWriter& writer, const GetUnstuckResultPacket& message);
    bool Read(ByteReader& reader, GetUnstuckResultPacket& message);
    void Write(ByteWriter& writer, const MoneyTransferPacket& message);
    bool Read(ByteReader& reader, MoneyTransferPacket& message);
    void Write(ByteWriter& writer, const MoneyTransferResultPacket& message);
    bool Read(ByteReader& reader, MoneyTransferResultPacket& message);
    void Write(ByteWriter& writer, const NavPointPacket& message);
    bool Read(ByteReader& reader, NavPointPacket& message);
    void Write(ByteWriter& writer, const MapCellsPacket& message);
    bool Read(ByteReader& reader, MapCellsPacket& message);
    void Write(ByteWriter& writer, const TownPricesPacket& message);
    bool Read(ByteReader& reader, TownPricesPacket& message);
    void Write(ByteWriter& writer, const PlayerActivityPacket& message);
    void Write(ByteWriter& writer, const LocationExitWaitPacket& message);
    bool Read(ByteReader& reader, LocationExitWaitPacket& message);
    void Write(ByteWriter& writer, const AfkPlayersPacket& message);
    bool Read(ByteReader& reader, AfkPlayersPacket& message);
    bool Read(ByteReader& reader, PlayerActivityPacket& message);
}
