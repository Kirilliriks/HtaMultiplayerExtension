// NetworkProtocol.h
//
// The messages exchanged between the host and the clients over their connections
// (NetworkTransport: GameNetworkingSockets). Every message starts with
//     uint32 magic ("EMCO"), uint8 protocol version, uint8 message type
// followed by the message body. All values are little endian; floats are IEEE 754.
//
// Every message is reliable - it arrives once, in order - except the ones whose packet says
// unreliable (sent often, the next one replaces a lost one). A receiver that cannot use one yet (a client
// whose truck is not there) keeps it until it can; one about a level it does not have is dropped
// (the host's LevelChange comes before what is about the next level).
//
// Each message is a packet of network/packets: its struct holds exactly the fields that message
// carries, with what the message is for and who sends it; the packets are grouped by what they are
// about (ConnectionPackets.h, VehiclePackets.h, TownPackets.h, ...), and each group's .cpp writes and
// reads their bytes (ByteStream.h), each packet's Write next to its Read. The message types, the
// protocol's version and its limits are in PacketBase.h. A Message is any one packet.

#pragma once

#include "network/packets/AdminPackets.h"
#include "network/packets/CaravanPackets.h"
#include "network/packets/ChatPackets.h"
#include "network/packets/ConnectionPackets.h"
#include "network/packets/DialogPackets.h"
#include "network/packets/InventoryPackets.h"
#include "network/packets/PacketBase.h"
#include "network/packets/PlayerPackets.h"
#include "network/packets/ScenePackets.h"
#include "network/packets/ShotPackets.h"
#include "network/packets/TownPackets.h"
#include "network/packets/VehiclePackets.h"
#include "network/packets/WorldPackets.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace NetworkProtocol
{
    // One message: its packet (the first, Hello, when made empty), in the message types' order.
    using Message = std::variant<HelloPacket,
                                 WelcomePacket,
                                 StatePacket,
                                 LeavePacket,
                                 WorldVehiclesPacket,
                                 WorldVehicleRemovedPacket,
                                 AppearancePacket,
                                 PlayerHealthPacket,
                                 SceneEventPacket,
                                 LevelChangePacket,
                                 SpawnPacket,
                                 GameTimePacket,
                                 JoinPacket,
                                 WeatherPacket,
                                 PlayerNamePacket,
                                 PlayerLivesPacket,
                                 AdminCommandPacket,
                                 RadarSettingsPacket,
                                 CaravanStatePacket,
                                 CaravanLeaderPacket,
                                 ChatMessagePacket,
                                 TakeChestsPacket,
                                 TakeChestsResultPacket,
                                 OwnInventoryPacket,
                                 InventoryChangePacket,
                                 InventoryChangeResultPacket,
                                 TownRequestPacket,
                                 TownRequestAckPacket,
                                 TownDealPacket,
                                 TownDealResultPacket,
                                 GameTimeRequestPacket,
                                 PhysicsMovesPacket,
                                 GunReloadRequestPacket,
                                 GunReloadResultPacket,
                                 DialogPacket,
                                 PlayerRewardPacket,
                                 VoteCastPacket,
                                 VoteStatePacket,
                                 CinematicSkipPacket,
                                 TradeWindowOpenPacket,
                                 TradeWindowMovePacket,
                                 TradeWindowCancelPacket,
                                 TradeWindowDealPacket,
                                 OwnInventoryAppliedPacket,
                                 HostRoleCommandPacket,
                                 ServerStatsPacket,
                                 MessageBoxQuestionPacket,
                                 MessageBoxAnswerPacket,
                                 VoiceFramePacket,
                                 QuestChangePacket,
                                 WorldVehicleDestroyedPacket,
                                 PlayerActivityPacket,
                                 JoinRefusedPacket,
                                 PrototypeNamesPacket,
                                 AfkPlayersPacket,
                                 LocationExitWaitPacket,
                                 NavPointPacket,
                                 MapCellsPacket,
                                 StaticAutoGunAimsPacket,
                                 ShotsPacket,
                                 ShotResultsPacket,
                                 GetUnstuckRequestPacket,
                                 GetUnstuckResultPacket,
                                 SceneProgressPacket,
                                 TownPricesPacket,
                                 WorldVehicleSpawnPacket,
                                 PersonalTriggerPacket,
                                 MoneyTransferPacket,
                                 MoneyTransferResultPacket,
                                 AdminTruckStatesPacket,
                                 PersonalCutsceneEndPacket,
                                 CinematicCopyEndedPacket>;

    // The message type of the message's packet.
    MessageType GetType(const Message& message);

    std::vector<std::uint8_t> Encode(const Message& message);

    // WorldVehicles datagrams for all these vehicles, each below MaximumDatagramSize.
    std::vector<std::vector<std::uint8_t>> EncodeWorldVehicles(std::uint32_t sequence, std::uint32_t stateTime,
                                                               const std::vector<WorldVehicleSnapshot>& vehicles);

    // PhysicsMoves datagrams for all these moves, each below MaximumDatagramSize.
    std::vector<std::vector<std::uint8_t>> EncodePhysicsMoves(std::uint32_t sequence, std::uint32_t stateTime,
                                                              const std::vector<PhysicsMove>& moves);

    // The host's scene objects as SceneEvent parts (in their order; at least one, the last has
    // objectsComplete), each part's datagram below MaximumDatagramSize. A barricade without its serialized
    // form (none, or above MaximumObjectDataBytes) is left out.
    std::vector<SceneEvent> SplitSceneObjects(const std::vector<SceneObject>& objects);

    // Breakable objects as SceneEvent parts (Breakables; none for none), each part's datagram
    // below MaximumDatagramSize.
    std::vector<SceneEvent> SplitBreakables(const std::vector<SceneBreakable>& breakables);

    // The host's breakable objects when a client's truck spawns: Breakables parts for the changed
    // ones, then PresentBreakables parts (at least one, the last has presentComplete).
    std::vector<SceneEvent> SplitSceneBreakables(const SceneBreakables& breakables);

    // Chests as SceneEvent parts: Chests (none for none) for changes, PresentChests (at least one,
    // the last has presentComplete) for all of the host's when a client's truck spawns. Each
    // part stays below MaximumReliablePartSize (its items are serialized).
    std::vector<SceneEvent> SplitChests(const std::vector<SceneChest>& chests);
    std::vector<SceneEvent> SplitPresentChests(const std::vector<SceneChest>& chests);

    // Town gates as TownGates parts (none for none), at most MaximumTownGates each.
    std::vector<SceneEvent> SplitTownGates(const std::vector<SceneTownGate>& townGates);

    // Turrets as StaticAutoGuns parts (none for none), at most MaximumStaticAutoGuns each.
    std::vector<SceneEvent> SplitStaticAutoGuns(const std::vector<StaticAutoGunState>& turrets);
    // Boss objects as BossObjects parts, damages as BossDamages parts, actions as BossActions parts, progress as
    // BossProgress parts (none for none).
    std::vector<SceneEvent> SplitBossObjects(const std::vector<SceneBossObject>& objects);
    std::vector<SceneEvent> SplitBossDamages(const std::vector<SceneBossDamage>& damages);
    std::vector<SceneEvent> SplitBossActions(const std::vector<SceneBossAction>& actions);
    std::vector<SceneEvent> SplitBossProgress(const std::vector<SceneBossProgress>& progress);
    // Turrets' aims of one update as StaticAutoGunAims messages (none for none), at most
    // MaximumStaticAutoGunAims each, all with that sequence.
    std::vector<StaticAutoGunAimsPacket> SplitStaticAutoGunAims(std::uint32_t sequence,
                                                                const std::vector<StaticAutoGunAim>& aims);

    // Quest states as Quests parts (changes; none for none), PresentQuests parts (all of the
    // host's; none for none) or ShareQuests parts (all of them for a member that joined), at most
    // MaximumSceneQuests each, in their order.
    std::vector<SceneEvent> SplitQuests(const std::vector<SceneQuest>& quests);
    std::vector<SceneEvent> SplitPresentQuests(const std::vector<SceneQuest>& quests);
    std::vector<SceneEvent> SplitShareQuests(const std::vector<SceneQuest>& quests);
    // Spoken counts / story variables as SpokenCounts / StoryVariables parts (none for none), at
    // most MaximumSceneSpokenCounts / MaximumSceneStoryVariables each, in their order.
    std::vector<SceneEvent> SplitSpokenCounts(const std::vector<SceneSpokenCount>& spokenCounts);
    std::vector<SceneEvent> SplitStoryVariables(const std::vector<SceneStoryVariable>& variables);
    // Journal and map records as StoryRecords parts (none for none), at most MaximumSceneStoryRecords each.
    std::vector<SceneEvent> SplitStoryRecords(const std::vector<SceneStoryRecord>& records);
    // A message of this mod with another protocol version: that version. Nothing for a message Decode
    // can read, and for what is not of this mod.
    std::optional<std::uint8_t> FindOtherVersion(std::span<const std::uint8_t> datagram);

    // The towns' jobs as TownJobs parts, at most MaximumSceneTownJobs each: changed ones (none for
    // none), or all of the host's (all: at least one part, each townJobsAll, the last
    // townJobsComplete).
    std::vector<SceneEvent> SplitTownJobs(const std::vector<SceneTownJob>& jobs, bool all);

    // Tolerances as Relations parts, at most MaximumSceneTolerances each; reset: all of the host's,
    // every other pair base (relationsReset on the first part, which exists then even for none);
    // else none for none.
    std::vector<SceneEvent> SplitTolerances(const std::vector<SceneTolerance>& tolerances, bool reset = false,
                                            float base = 0.0f);

    // Towns' articles as TownArticles parts (none for none): one town per part, at most
    // MaximumTownArticles each.
    std::vector<SceneEvent> SplitTownArticles(const std::vector<SceneTownArticles>& towns);
    // One town's storages as TownStorages parts (at least one, complete on the last), as many
    // serialized items in each as fit MaximumReliablePartSize; an item that fits none alone, or has no serialized
    // form or host id, is left out.
    std::vector<SceneEvent> SplitTownStorages(const SceneTownStorages& town);
    // One tick's part losses, debris rests and removed pieces in as few scene events as fit (in that order).
    std::vector<SceneEvent> SplitDebris(const std::vector<ScenePartLoss>& partLosses,
                                        const std::vector<SceneDebrisRest>& debrisRests,
                                        const std::vector<std::int32_t>& debrisRemoved = {},
                                        const std::vector<SceneBreakableDebris>& breakableDebris = {});
    // Vehicles' part damage as VehicleDamages parts (none for none), as many in each as fit a
    // datagram: a vehicle whose parts fit no part alone goes in several (its parts split); a part
    // keeps at most MaximumPartGroups groups.
    std::vector<SceneEvent> SplitVehicleDamages(const std::vector<SceneVehicleDamage>& vehicles);
    // Hits on vehicles' parts as VehicleHits parts (none for none), in their order, as many in each
    // as fit a datagram.
    std::vector<SceneEvent> SplitVehicleHits(const std::vector<SceneVehicleHits>& vehicles);

    // The hash of an object's name in PresentBreakables (32-bit FNV-1a of its bytes).
    std::uint32_t HashObjectName(std::string_view objectName);

    // Returns false for anything that is not a valid message of this protocol version; then failure (when given)
    // says what could not be read: the message type, the datagram's size, where reading stopped and why. A SceneEvent
    // whose own event cannot be read is still a message, of its stream and sequence (SceneEventPacket::unreadable).
    bool Decode(std::span<const std::uint8_t> datagram, Message& message, std::string* failure = nullptr);
}
