// PacketBase.h
//
// What every packet needs: the player id type, the protocol's version and limits, and the message
// types (each one a packet of packets/*.h).

#pragma once

#include <cstddef>
#include <cstdint>

using PlayerId = std::uint8_t;

namespace NetworkProtocol
{
    class ByteWriter;  // ByteStream.h: each packet's Write and Read
    class ByteReader;

    constexpr std::uint32_t Magic = 0x4F434D45;  // "EMCO"
    // Every message carries this number and a message of another version is refused: raise it with
    // any change to a message's format or meaning.
    constexpr std::uint8_t Version = 159;
    constexpr PlayerId ServerPlayerId = 0;  // the host (the server) in messages: never a player
    constexpr PlayerId UnassignedPlayerId = 0xFF;
    // A component of a place (m), a speed (m/s, rad/s) or a direction in a message, at most: far beyond any level's
    // size and any speed of the game, so only a broken or a forged value is refused (ByteReader::ReadVector).
    constexpr float MaximumVectorComponent = 1.0e6f;
    constexpr std::size_t MaximumPrototypeNameLength = 63;
    constexpr std::size_t MaximumObjectNameLength = 63;
    constexpr std::size_t MaximumDialogReplies = 24;   // the replies a talk offers after an npc line
    constexpr std::size_t MaximumDialogJobLines = 8;   // the lines of a talk's job list
    // A nickname, in characters: what fits the town list's name button and the lobby's two lines
    // with the game's font, about 8 pixels a Latin and 9.5 a Cyrillic letter.
    constexpr std::size_t MaximumPlayerNameLength = 15;
    constexpr std::size_t MaximumLevelNameLength = 63;
    constexpr std::size_t MaximumMapCells = 65535;  // squares of one level's map in a MapCells
    constexpr std::size_t MaximumTownPrices = 255;  // prototypes of one town in a TownPrices
    constexpr std::size_t MaximumPickedUpItems = 64;  // item objects a TakeChestsResult names for their lines
    constexpr std::size_t MaximumAppearanceParts = 32;  // keeps an Appearance below ~4 KB without saves
    constexpr std::size_t MaximumSerializedPartBytes = 4096;  // a serialized part, compressed (a gun is ~200 bytes)
    constexpr std::size_t MaximumWeapons = 16;          // weapons' ammunition one vehicle sends
    constexpr std::size_t MaximumSceneVehicles = 32;    // vehicles one script creates (a big ambush)
    constexpr std::size_t MaximumMessageBoxAnswers = 16; // message boxes one scene script shows
    constexpr std::size_t MaximumModelNameLength = 127; // a scene object's model or node
    constexpr std::size_t MaximumDestroyedPlayers = 32; // PlayerLives (more than MaximumPlayers)
    constexpr std::size_t MaximumCaravanMembers = 32;   // CaravanState (more than MaximumPlayers)
    constexpr std::size_t MaximumChatLength = 120;      // a ChatMessage's text
    constexpr std::size_t MaximumVoiceFrameBytes = 400; // a VoiceFrame's Opus packet (20 ms; ~60 at 24 kbit/s)
    constexpr std::size_t MaximumObjectDataBytes = 256 * 1024;  // a serialized game object, compressed (ObjectXmlCodec)
    constexpr std::size_t MaximumNoticeNames = 4;       // a ChatNotice's player names
    constexpr std::size_t MaximumChestItems = 12;       // the items of one chest sent (one fits a datagram)
    constexpr std::size_t MaximumReplacedChests = 16;   // the chests one InventoryChange replaces
    constexpr std::size_t MaximumInventoryItems = 128;  // kinds of items in an OwnInventory
    // item objects of one truck's trunk, slots and window ground in a message (OwnInventory, OwnInventoryApplied,
    // InventoryChange): far above what a trunk's grid holds, so a list is never cut
    constexpr std::size_t MaximumTrunkObjects = 1024;
    constexpr std::size_t MaximumTakenItems = 48;       // kinds of items in a TakeChestsResult
    constexpr std::size_t MaximumTakenParts = 4;        // guns put onto slots in a TakeChestsResult
    constexpr std::size_t MaximumChangedKinds = 255;    // trunk kinds in an InventoryChange (above any trunk's)
    constexpr std::size_t MaximumChangedSlots = 16;     // gun slots in an InventoryChange(Result) (above any truck's)
    constexpr std::size_t MaximumTownGates = 16;        // the town gates of one SceneEvent part
    constexpr std::size_t MaximumLeaveQuestionTowns = 16;  // the towns of a TownLeaveQuestions
    constexpr std::size_t MaximumStaticAutoGuns = 12;   // the turrets of one SceneEvent part
    constexpr std::size_t MaximumStaticAutoGunAims = 12;  // the aims of one StaticAutoGunAims message
    constexpr std::size_t MaximumBossObjects = 6;       // the boss objects of one SceneEvent part
    constexpr std::size_t MaximumBossDamages = 8;       // the boss damages of one SceneEvent part
    constexpr std::size_t MaximumBossActions = 12;      // the boss parts' actions of one SceneEvent part
    constexpr std::size_t MaximumBossProgress = 16;     // the bosses' progress of one SceneEvent part
    // a turret's key: its object name, or its barricade's name and a suffix (StaticAutoGunsManager)
    constexpr std::size_t MaximumStaticAutoGunKeyLength = MaximumObjectNameLength + 16;
    constexpr std::size_t MaximumTownArticles = 48;     // one town's articles in one SceneEvent part
    constexpr std::size_t MaximumTownDealAmounts = 24;  // parts or guns of one TownDeal
    constexpr std::size_t MaximumDealStorageObjects = 8;  // the storage objects one TownDeal bought
    constexpr std::size_t MaximumTradeWindowMoves = 12;  // the moves of one TradeWindowMove
    constexpr std::uint8_t StorageKindCount = 4;        // a town's storages (EngineTown::StorageKind)
    constexpr std::size_t MaximumSlotNameLength = 31;   // a vehicle's part slot (VehiclePrototypes)
    constexpr std::size_t MaximumLossDebris = 8;        // the debris of one part loss (a wheel, a gun's 2 splinters)
    constexpr std::size_t MaximumBreakableDebris = 32;  // the pieces of one broken breakable object (its model's parts)
    constexpr std::size_t MaximumPartGroups = 16;       // a part's breakable groups (GroupsHealth: Main, Breakable1..14)
    constexpr std::size_t MaximumSceneQuests = 14;      // the quest states of one SceneEvent part
    constexpr std::size_t MaximumQuestNameLength = 63;  // a quest's name (quests.xml's are short)
    constexpr std::size_t MaximumQuestItems = 16;       // the player's quest items (the game has a few)
    constexpr std::size_t MaximumSceneSpokenCounts = 14;    // the npcs' spoken counts of one SceneEvent part
    constexpr std::size_t MaximumSceneStoryVariables = 8;   // the story variables of one SceneEvent part
    constexpr std::size_t MaximumStoryTextLength = 63;      // a story variable's name or text, a record's text
    constexpr std::size_t MaximumSceneStoryRecords = 7;     // the journal and map records of one SceneEvent part
    constexpr std::size_t MaximumJournalBytes = 64 * 1024;  // the journal's histories or books, compressed (ObjectXmlCodec)
    constexpr std::size_t MaximumSceneTolerances = 128;     // the sides' tolerances of one SceneEvent part
    constexpr std::size_t MaximumSceneTownJobs = 6;         // the towns' jobs of one SceneEvent part
    constexpr std::size_t MaximumVotes = 4;                 // a walker's votes in one VoteState
    constexpr std::size_t MaximumVoteArguments = 2;         // a vote's reason's %1s, %2s
    constexpr std::size_t MaximumVoteTextLength = 63;       // a vote's reason text id, an argument
    constexpr std::uint8_t MaximumDeathKind = 4;        // a vehicle's (EngineVehicle::DeathKind's last, UnknownDamage)
    constexpr std::int32_t MaximumSkin = 15;           // a TownDeal's skin
    // skins 0 .. 7: the ones every build's skin window offers; a build may offer more
    // (EngineVehicle::GetSkinCount), bought only with extra-skins
    constexpr std::int32_t CommonSkinCount = 8;
    // a WorldVehicles datagram stays below this (no IP fragmentation on usual networks)
    constexpr std::size_t MaximumDatagramSize = 1200;
    // a part of a reliable message of many serialized objects (chests, storages) stays below this
    // (GameNetworkingSockets carries a reliable message of up to 512 KB)
    constexpr std::size_t MaximumReliablePartSize = 60 * 1024;

    // A number missing from this list is not used: an old build's message of that number must not decode as another.
    enum class MessageType : std::uint8_t
    {
        Hello = 1,
        Welcome = 2,
        State = 3,
        Leave = 4,
        WorldVehicles = 6,
        WorldVehicleRemoved = 7,
        Appearance = 8,
        PlayerHealth = 9,
        SceneEvent = 10,
        LevelChange = 12,
        Spawn = 13,
        GameTime = 14,
        Join = 15,
        Weather = 16,
        PlayerName = 18,
        PlayerLives = 22,
        AdminCommand = 26,
        RadarSettings = 30,
        CaravanState = 32,
        CaravanLeader = 34,
        ChatMessage = 36,
        TakeChests = 42,
        TakeChestsResult = 43,
        OwnInventory = 44,
        InventoryChange = 46,
        InventoryChangeResult = 47,
        TownRequest = 48,
        TownRequestAck = 49,
        TownDeal = 52,
        TownDealResult = 53,
        GameTimeRequest = 54,
        PhysicsMoves = 56,
        GunReloadRequest = 57,
        GunReloadResult = 58,
        Dialog = 59,
        PlayerReward = 60,
        VoteCast = 64,
        VoteState = 65,
        CinematicSkip = 67,
        TradeWindowOpen = 70,
        TradeWindowMove = 71,
        TradeWindowCancel = 72,
        TradeWindowDeal = 73,
        OwnInventoryApplied = 75,
        HostRoleCommand = 77,
        ServerStats = 78,
        MessageBoxQuestion = 79,
        MessageBoxAnswer = 80,
        VoiceFrame = 81,
        QuestChange = 82,  // client -> host: a quest change its game made and did not do (blocked)
        WorldVehicleDestroyed = 83,  // host -> client: a world vehicle died (reliable: its snapshots may be lost)
        PlayerActivity = 85,   // client -> host: its player did something (keys, mouse)
        AfkPlayers = 86,       // host -> client: the players away from their games (AFK)
        NavPoint = 87,         // both: the caravan's own nav point of a level set or removed
        MapCells = 88,         // both: squares of a level's map shown (its fog of war), the explored map
        StaticAutoGunAims = 89,  // host -> client: (unreliable) the host's turrets' aims in one update
        Shots = 90,            // client -> host: its truck's guns' shots
        ShotResults = 91,      // host -> client: its shots counted, its targets' health
        JoinRefused = 92,      // host -> client: it is not taken (its nickname is taken, kicked, banned, the server full)
        PrototypeNames = 93,   // host -> client: its prototypes' names in id order, when the client joins
        LocationExitWait = 94, // host -> client: at a level's exit, how many are there of how many
        GetUnstuckRequest = 95,  // client -> host: its player pressed the key that gets a truck unstuck
        GetUnstuckResult = 96,   // host -> client: where the game's routine left its puppet
        SceneProgress = 97,      // client -> host: (unreliable) how many of the host's scene events its game has
        TownPrices = 98,         // both: a town's prices kept for the level map (the caravan's)
        WorldVehicleSpawn = 99,  // host -> client: a world vehicle is in the host's world: the client makes its copy
        PersonalTrigger = 100,   // client -> host: a personal trigger fired in its game: the host runs it for its player
        MoneyTransfer = 101,     // client -> host: its player gives some of its money to another player
        MoneyTransferResult = 102,  // host -> client: a money transfer done (giver and receiver) or refused (giver)
        AdminTruckStates = 103,     // host -> client: the players' trucks an admin made invincible or without collisions
        PersonalCutsceneEnd = 104,  // both: a player's personal cutscene ended (client: in its game; host: its longest time)
        CinematicCopyEnded = 105,   // client -> host: its copy of the shared cutscene played all of it
    };
}
