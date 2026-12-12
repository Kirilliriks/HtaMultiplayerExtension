// SessionTest.cpp - offline test of NetworkProtocol + the sessions (ServerSession, ClientSession): one host and three
// clients over an in-memory network (no game, no sockets) that delivers as GameNetworkingSockets
// does: reliable messages once and in order, unreliable ones may be lost; and the co-op save's file.
// Built and run by the CMake target run-session-test (its output in session-test.log), which
// deploy_test_field_debug.bat runs too.
#include "debug/DesyncReport.h"
#include "server/ExitZone.h"
#include "debug/SyncInspector.h"
#include "client/debug/ClientSyncInspector.h"
#include "objects/EngineCharacters.h"
#include "multiplayer/Caravan.h"
#include "multiplayer/CoopSave.h"
#include "multiplayer/InventoryCheck.h"
#include "multiplayer/StoryBook.h"
#include "multiplayer/StoryManager.h"
#include "server/TownDealCheck.h"
#include "server/PersonalTriggerContexts.h"
#include "server/CutsceneTime.h"
#include "server/RocketLock.h"
#include "multiplayer/Votes.h"
#include "client/ClientSession.h"
#include "server/ServerSession.h"
#include "network/ObjectXmlCodec.h"
#include "network/TruckMoveCheck.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <deque>
#include <format>
#include <iostream>
#include <map>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>

namespace
{
    // a scene event's fields, as the kind it must be
    template <class Event>
    const Event& As(const SceneEvent& sceneEvent)
    {
        return std::get<Event>(sceneEvent);
    }
    template <class Event>
    Event& As(SceneEvent& sceneEvent)
    {
        return std::get<Event>(sceneEvent);
    }
    const std::vector<SceneChest>& ChestsOf(const SceneEvent& sceneEvent)
    {
        const auto* const present = std::get_if<SceneEvents::PresentChests>(&sceneEvent);
        return present != nullptr ? present->chests : std::get<SceneEvents::Chests>(sceneEvent).chests;
    }
    // the quests of a kind of them; null: another kind
    const std::vector<SceneQuest>* QuestsOf(const SceneEvent& sceneEvent)
    {
        return std::visit([](const auto& event) -> const std::vector<SceneQuest>*
                          {
                              if constexpr (requires { event.quests; })
                              {
                                  return &event.quests;
                              }
                              else
                              {
                                  return nullptr;
                              }
                          }, sceneEvent);
    }

    // The datagram as a packet of that type: false when it does not decode, or is another message, or is a scene event
    // its client cannot read (and skips).
    template <class Packet>
    bool DecodePacket(std::span<const std::uint8_t> datagram, Packet& packet)
    {
        NetworkProtocol::Message message;
        if (!NetworkProtocol::Decode(datagram, message) || !std::holds_alternative<Packet>(message))
        {
            return false;
        }
        packet = std::get<Packet>(std::move(message));
        if constexpr (std::is_same_v<Packet, NetworkProtocol::SceneEventPacket>)
        {
            return packet.unreadable.empty();
        }
        return true;
    }

    // A forged message: the bytes of the first float of that value written in it replaced by another value's (no
    // writer writes what its reader refuses). False when the value is not in it.
    bool ForgeFloat(std::vector<std::uint8_t>& datagram, float written, float forged)
    {
        const auto writtenBytes = std::bit_cast<std::array<std::uint8_t, 4>>(written);
        const auto place = std::ranges::search(datagram, writtenBytes);
        if (place.empty())
        {
            return false;
        }
        const auto forgedBytes = std::bit_cast<std::array<std::uint8_t, 4>>(forged);
        std::ranges::copy(forgedBytes, place.begin());
        return true;
    }

    struct Datagram
    {
        NetworkAddress source;
        std::vector<std::uint8_t> bytes;
    };

    std::map<NetworkAddress, std::deque<Datagram>> network;  // inbox per address
    // an address whose messages do not get through for now: its unreliable ones are lost, its
    // reliable ones wait (the transport sends them again) and arrive, in order, once it is back
    std::map<NetworkAddress, bool> offline;
    std::map<NetworkAddress, std::deque<std::pair<NetworkAddress, Datagram>>> held;  // by sender
    // what each address's transport reports as ended (a peer that closed it or timed out)
    std::map<NetworkAddress, std::deque<NetworkTransport::Closed>> closedConnections;

    class MemoryTransport final : public NetworkTransport
    {
    public:
        explicit MemoryTransport(NetworkAddress address) : address(address) {}
        bool Connect(const NetworkAddress&) override { return true; }
        void Disconnect(const NetworkAddress& peer) override
        {
            closedConnections[peer].push_back({address, true});
            // as GnsTransport: what the peer sent and was not received yet is dropped
            std::erase_if(network[address], [&peer](const Datagram& datagram) { return datagram.source == peer; });
        }
        bool Send(const NetworkAddress& destination, std::span<const std::uint8_t> message, Delivery delivery) override
        {
            Flush();
            Datagram datagram{address, std::vector<std::uint8_t>(message.begin(), message.end())};
            if (!offline[address])
            {
                network[destination].push_back(std::move(datagram));
            }
            else if (delivery == Delivery::Reliable)
            {
                held[address].push_back({destination, std::move(datagram)});
            }
            return true;
        }
        bool Receive(NetworkAddress& source, std::vector<std::uint8_t>& data) override
        {
            Flush();
            auto& inbox = network[address];
            if (inbox.empty())
            {
                return false;
            }
            source = inbox.front().source;
            data = inbox.front().bytes;
            inbox.pop_front();
            return true;
        }
        bool TakeClosed(Closed& closed) override
        {
            auto& ended = closedConnections[address];
            if (ended.empty())
            {
                return false;
            }
            closed = ended.front();
            ended.pop_front();
            return true;
        }
        std::optional<double> GetPing(const NetworkAddress&) const override { return 0.0; }  // no delay here
        NetworkAddress address;

    private:
        void Flush()
        {
            if (offline[address])
            {
                return;
            }
            for (auto& [destination, datagram] : held[address])
            {
                network[destination].push_back(std::move(datagram));
            }
            held[address].clear();
        }
    };

    int failures = 0;
    void Check(bool condition, std::string_view description)
    {
        std::cout << (condition ? "PASS " : "FAIL ") << description << '\n';
        if (!condition)
        {
            ++failures;
        }
    }

    // What a session's handlers got, taken as the session's own queues were (Listen installs them).
    struct Inbox
    {
        std::vector<ChatLine> chat;
        std::vector<NetworkProtocol::AdminCommand> adminCommands;
        std::vector<PlayerId> joinedClients;
        std::vector<RemovedPlayer> removedPlayers;
        std::vector<LeaderChangeRequest> leaderRequests;
        std::optional<CaravanState> caravan;
        std::optional<std::int64_t> gameTime;
        std::optional<RadarSettings> radar;
        std::vector<GunReloadAnswer> gunReloadAnswers;
        std::vector<std::int32_t> rewards;
        std::vector<DialogAnswer> dialogAnswers;
        std::vector<NetworkProtocol::MoneyTransferResultPacket> moneyTransferResults;
        std::vector<NetworkProtocol::MoneyTransferResultPacket> moneyTransfers;  // host: the done ones (done true)

        std::vector<DialogAnswer> TakeDialogAnswers() { return std::exchange(dialogAnswers, {}); }
        std::vector<NetworkProtocol::MoneyTransferResultPacket> TakeMoneyTransferResults()
        {
            return std::exchange(moneyTransferResults, {});
        }
        std::vector<std::int32_t> TakeRewards() { return std::exchange(rewards, {}); }

        std::vector<GunReloadAnswer> TakeGunReloadAnswers() { return std::exchange(gunReloadAnswers, {}); }
        std::vector<ChatLine> TakeChatMessages() { return std::exchange(chat, {}); }
        std::vector<NetworkProtocol::AdminCommand> TakeAdminCommands() { return std::exchange(adminCommands, {}); }
        std::vector<PlayerId> TakeJoinedClients() { return std::exchange(joinedClients, {}); }
        std::vector<RemovedPlayer> TakeRemovedPlayers() { return std::exchange(removedPlayers, {}); }
        std::vector<LeaderChangeRequest> TakeLeaderChangeRequests() { return std::exchange(leaderRequests, {}); }
        std::optional<CaravanState> TakeServerCaravan() { return std::exchange(caravan, std::nullopt); }
        std::optional<std::int64_t> TakeServerGameTime() { return std::exchange(gameTime, std::nullopt); }
        std::optional<RadarSettings> TakeServerRadar() { return std::exchange(radar, std::nullopt); }
    };
    std::map<const Session*, Inbox> inboxes;

    Inbox& ListenShared(Session& session)
    {
        Inbox& inbox = inboxes[&session];
        session.SetChatHandler([&inbox](const ChatLine& line) { inbox.chat.push_back(line); });
        session.SetAdminCommandHandler([&inbox](const NetworkProtocol::AdminCommand& command)
                                       { inbox.adminCommands.push_back(command); });
        return inbox;
    }

    void Listen(ServerSession& session)
    {
        Inbox& inbox = ListenShared(session);
        session.SetClientJoinedHandler([&inbox](PlayerId playerId) { inbox.joinedClients.push_back(playerId); });
        session.SetPlayerRemovedHandler([&inbox](const RemovedPlayer& removed) { inbox.removedPlayers.push_back(removed); });
        session.SetLeaderChangeHandler([&inbox](const LeaderChangeRequest& request) { inbox.leaderRequests.push_back(request); });
        session.SetMoneyTransferredHandler([&inbox](PlayerId from, PlayerId to, std::int32_t amount)
                                           { inbox.moneyTransfers.push_back({from, to, amount, true}); });
    }

    void Listen(ClientSession& session)
    {
        Inbox& inbox = ListenShared(session);
        session.SetServerCaravanHandler([&inbox](const CaravanState& caravan) { inbox.caravan = caravan; });
        session.SetServerGameTimeHandler([&inbox](std::int64_t gameTime) { inbox.gameTime = gameTime; });
        session.SetServerRadarHandler([&inbox](const RadarSettings& radar) { inbox.radar = radar; });
        session.SetGunReloadAnswerHandler([&inbox](const GunReloadAnswer& answer) { inbox.gunReloadAnswers.push_back(answer); });
        session.SetRewardHandler([&inbox](std::int32_t money) { inbox.rewards.push_back(money); });
        session.SetDialogAnswerHandler([&inbox](const DialogAnswer& answer) { inbox.dialogAnswers.push_back(answer); });
        session.SetMoneyTransferResultHandler([&inbox](const NetworkProtocol::MoneyTransferResultPacket& result)
                                              { inbox.moneyTransferResults.push_back(result); });
    }

    Inbox& InboxOf(const Session& session)
    {
        return inboxes.at(&session);
    }

    VehicleSnapshot MakeVehicle(float x)
    {
        VehicleSnapshot vehicle;
        vehicle.position = {x, 1.0f, 2.0f};
        vehicle.rotation = {0.0f, 0.5f, 0.0f, 0.8660254f};
        vehicle.throttle = 0.75f;
        vehicle.steer = -0.25f;
        vehicle.brake = 1.0f;
        vehicle.aimPoint = {12.5f, 3.0f, -40.0f};
        vehicle.hasAimPoint = true;
        vehicle.firingWeapons = 0b101;
        vehicle.prototypeName = "Ural01";
        return vehicle;
    }
}

int main()
{
    // every line is out before the next check: a crash keeps the log up to the check that caused it
    std::cout << std::unitbuf;
    // SyncInspector: reports, the minute's count, what is no desync
    {
        ClientSession idleSession;
        ClientSyncInspector inspector(idleSession);
        inspector.Update(0.0);
        const SharedVehicleReference enemy{SharedVehicleReference::Kind::World, 1283195};
        const SharedVehicleReference truck{SharedVehicleReference::Kind::Player, 1};
        const std::optional<std::string> state = inspector.ExplainMissingVehicle(enemy);
        Check(state == "the host sent no spawn of it", "a vehicle the host never sent is explained so");
        Check(!inspector.ExplainMissingVehicle(SharedVehicleReference{}), "a hit that names no source is no desync");

        const auto countDesyncLines = [&inspector]()
        {
            return std::ranges::count_if(inspector.GetLines(), [](const SyncInspector::Line& line)
                                         { return line.kind == SyncInspector::Line::Kind::Desync; });
        };
        const auto before = countDesyncLines();
        inspector.ReportDesync(DesyncReport::DamageByUnexistedSource(enemy, truck, "CABIN", 5.0f, *state));
        inspector.ReportDesync(DesyncReport::DamageByUnexistedSource(enemy, truck, "CHASSIS", 5.0f, *state));
        Check(countDesyncLines() == before + 1 &&
                  inspector.GetLines().back().text.find("world vehicle 1283195 hit player 1's truck's CABIN") != std::string::npos,
              "one vehicle's burst of hits is one issue, named by its source");
        inspector.ReportDesync(DesyncReport::MoneyDiffers(100, 90));
        Check(inspector.GetLines().back().text == "money: host 100 vs client 90 = difference 10", "the money's difference in words");
        inspector.ReportDesync(DesyncReport::TownDealPriceDiffers("Item", "TheTown", -40, -50));
        Check(inspector.GetLines().back().text == "price of this truck's Item in 'TheTown': host -40 vs client -50 = difference 10",
              "a deal's price difference in words");
        inspector.ReportDesync(DesyncReport::TrunkCountDiffers("a trade", 7, 6, "'scrap' 6"));
        Check(inspector.GetLines().back().text == "items in the trunk after a trade: host 7 vs client 6 = difference 1; this game's: 'scrap' 6",
              "a trunk's count difference in words");
        inspector.Update(59.0);
        const std::size_t lineCount = inspector.GetLines().size();
        inspector.Update(61.0);
        Check(inspector.GetLines().size() == lineCount + 1 && inspector.GetLines().back().kind == SyncInspector::Line::Kind::Info &&
                  inspector.GetLines().back().text == "4 desync issue(s) in the last minute",
              "once a minute: how many desync issues that minute had");
        inspector.ReportDesync(DesyncReport::MoneyDiffers(100, 90));
        Check(countDesyncLines() == before + 5, "the next minute the same issue counts again");
        inspector.Update(122.0);
        Check(inspector.GetLines().back().text == "1 desync issue(s) in the last minute", "each minute counts its own");
    }

    // a level's exit: measured from its edge
    {
        const ExitZone exit{Vector3{100.0f, 0.0f, 0.0f}, 40.0f};
        Check(exit.GetDistance(Vector3{100.0f, 0.0f, 0.0f}) == 0.0f && exit.GetDistance(Vector3{130.0f, 0.0f, 0.0f}) == 0.0f,
              "inside an exit's sphere the distance to it is 0");
        Check(exit.GetDistance(Vector3{200.0f, 0.0f, 0.0f}) == 60.0f, "outside it the distance counts from its edge, not its centre");
    }
    // a vote its system ends as lost, whatever the choices so far (a player left the exit)
    {
        Votes votes;
        const std::vector<PlayerId> members{1, 2};
        votes.SetMembers(members);
        VoteResult told = VoteResult::Open;
        const std::uint32_t id = votes.Start("reason", {}, VoteThreshold::All, 1, [&told](std::uint32_t, VoteResult result) { told = result; });
        Check(votes.IsOpen(id) && votes.Fail(id) && !votes.IsOpen(id) && !votes.Fail(id), "a system fails an open vote, once");
        for (Votes::Finished& finished : votes.TakeFinished())
        {
            finished.handler(finished.voteId, finished.result);
        }
        Check(told == VoteResult::Failed, "its handler gets the failure");
        Check(!votes.Cast(id, 2, VoteChoice::Agree), "a failed vote takes no more choices");
    }
    // a message of another protocol version is told apart from what is not ours
    {
        std::vector<std::uint8_t> datagram = NetworkProtocol::Encode(NetworkProtocol::LocationExitWaitPacket{});
        Check(!NetworkProtocol::FindOtherVersion(datagram), "a message of this version is no other version");
        datagram[sizeof(std::uint32_t)] = static_cast<std::uint8_t>(NetworkProtocol::Version - 1);
        NetworkProtocol::Message dropped;
        Check(!NetworkProtocol::Decode(datagram, dropped) &&
                  NetworkProtocol::FindOtherVersion(datagram) == static_cast<std::uint8_t>(NetworkProtocol::Version - 1),
              "a message of another version is not read, and its version is known");
        datagram[0] ^= 0xFF;
        Check(!NetworkProtocol::FindOtherVersion(datagram), "what is not of this mod has no version");
        Check(!NetworkProtocol::FindOtherVersion(std::vector<std::uint8_t>{1, 2}), "nor has a too short message");
    }
    // SyncInspector: the truck's supplies in words
    {
        ClientSession idleSession;
        ClientSyncInspector inspector(idleSession);
        inspector.ReportDesync(DesyncReport::ShellsDiffer("hornet01", 90, 87));
        Check(inspector.GetLines().back().text == "shells of hornet01: host 90 vs client 87 = difference 3", "a gun's shells in words");
        inspector.ReportDesync(DesyncReport::GunCountDiffers(3, 2));
        Check(inspector.GetLines().back().text == "guns on this truck: host 3 vs client 2 = difference 1", "the guns' count in words");
        inspector.ReportDesync(DesyncReport::VehicleWithoutChassis(42, {SharedVehicleReference::Kind::World, 7}, "hp"));
        Check(inspector.GetLines().back().kind == SyncInspector::Line::Kind::InvalidAction &&
                  inspector.GetLines().back().text ==
                      "vehicle 42 (world vehicle 7) has no CHASSIS part but other parts: its 'hp' change dropped, the game would crash on it",
              "a vehicle without its chassis is an invalid action, in words");
    }

    // a vote that leaves members out (a cutscene skip: the members without a truck do not vote)
    {
        Votes votes;
        const std::vector<PlayerId> members{0, 1, 2};
        votes.SetMembers(members);
        const std::uint32_t id = votes.Start("ep_mp_VoteSkipCinematic", {}, VoteThreshold::Half, 0, {}, {2});
        Check(id != 0 && votes.IsOpen(id), "a vote of 2 voters is open after the first agrees");
        Check(!votes.Cast(id, 2, VoteChoice::Agree), "a member the vote leaves out cannot vote in it");
        Check(votes.Describe(2).empty() && votes.Describe(1).size() == 1, "a member left out does not see the vote");
        Check(votes.Cast(id, 1, VoteChoice::Agree) && !votes.IsOpen(id), "the voters alone decide it");
        const std::vector<Votes::Finished> finished = votes.TakeFinished();
        Check(finished.size() == 1 && finished.front().result == VoteResult::Passed, "it passed");
        Check(votes.Start("ep_mp_VoteSkipCinematic", {}, VoteThreshold::Half, 0, {}, {0, 1, 2}) == 0,
              "no vote starts when no member votes");
        const std::uint32_t waiting = votes.Start("ep_mp_VoteSkipCinematic", {}, VoteThreshold::Half, 0, {}, {});
        Check(votes.LeaveOut(waiting, 2) && votes.IsOpen(waiting), "a member left out of an open vote: 1 of 2 agree, still open");
        Check(!votes.LeaveOut(waiting, 2) && !votes.Cast(waiting, 2, VoteChoice::Agree), "a member left out votes no more");
        Check(votes.LeaveOut(waiting, 1) && !votes.IsOpen(waiting), "the starter alone decides once the others are left out");
        const std::vector<Votes::Finished> decided = votes.TakeFinished();
        Check(decided.size() == 1 && decided.front().result == VoteResult::Passed, "left out, the others' agreement passes it");
    }

    // protocol round trip
    {
        NetworkProtocol::StatePacket message;
        message.playerId = 7;
        message.sequence = 123456;
        message.vehicle = MakeVehicle(42.5f);
        const auto bytes = NetworkProtocol::Encode(message);
        NetworkProtocol::StatePacket decoded;
        Check(DecodePacket(bytes, decoded) && decoded.playerId == 7 &&
                  decoded.sequence == 123456 && decoded.vehicle.position.x == 42.5f &&
                  decoded.vehicle.steer == -0.25f && decoded.vehicle.brake == 1.0f &&
                  decoded.vehicle.aimPoint.z == -40.0f && decoded.vehicle.hasAimPoint && decoded.vehicle.firingWeapons == 0b101 &&
                  decoded.vehicle.prototypeName == "Ural01",
              "State message survives encode/decode");
        Check(!DecodePacket(std::span(bytes).first(bytes.size() - 3), decoded),
              "truncated message is rejected");
        std::cout << std::format("     State message size: {} bytes\n", bytes.size());

        NetworkProtocol::SpawnPacket spawn;
        NetworkProtocol::SpawnPacket spawnBack;
        spawn.playerId = 3;
        spawn.camera = CameraAngles{1.25f, -0.3f, true};
        Check(DecodePacket(NetworkProtocol::Encode(spawn), spawnBack) && spawnBack.camera == spawn.camera,
              "Spawn message keeps the player's camera");
        spawn.life = 4;
        Check(DecodePacket(NetworkProtocol::Encode(spawn), spawnBack) && spawnBack.life == 4,
              "Spawn message keeps the truck's life");
        spawn.townName = "TheTown";
        Check(DecodePacket(NetworkProtocol::Encode(spawn), spawnBack) && spawnBack.townName == "TheTown",
              "Spawn message keeps the town the truck starts in");

        NetworkProtocol::PlayerLivesPacket lives;
        NetworkProtocol::PlayerLivesPacket livesBack;
        lives.sequence = 9;
        lives.caravanDestroyed = true;
        lives.destroyedPlayers = {{0, 2, {SharedVehicleReference::Kind::World, 1017}, 2},
                                  {3, 1, {SharedVehicleReference::Kind::Player, 2}}};
        Check(DecodePacket(NetworkProtocol::Encode(lives), livesBack) && livesBack.sequence == 9 &&
                  livesBack.caravanDestroyed && livesBack.destroyedPlayers == lives.destroyedPlayers,
              "PlayerLives message survives encode/decode");

        spawn.money = 4321;
        Check(DecodePacket(NetworkProtocol::Encode(spawn), spawnBack) && spawnBack.money == 4321,
              "Spawn message keeps the player's money");

        NetworkProtocol::PlayerHealthPacket health;
        NetworkProtocol::PlayerHealthPacket healthBack;
        health.playerId = 2;
        health.sequence = 77;
        health.health = 512.0f;
        health.healing = 30.0f;
        health.fuel = 41.5f;
        health.weaponsAmmunition = {{4, 120}, {0, 0, true, 1.5f}, {1, 9}};
        Check(DecodePacket(NetworkProtocol::Encode(health), healthBack) && healthBack.health == 512.0f &&
                  healthBack.healing == 30.0f && healthBack.fuel == 41.5f &&
                  healthBack.weaponsAmmunition.size() == 3 && healthBack.weaponsAmmunition[0].shellsInPool == 120 &&
                  healthBack.weaponsAmmunition[2].shellsInCharge == 1 && healthBack.weaponsAmmunition[1].recharging &&
                  healthBack.weaponsAmmunition[1].rechargedSeconds == 1.5f && !healthBack.weaponsAmmunition[0].recharging,
              "PlayerHealth message keeps the truck's fuel, shells and recharging");

        NetworkProtocol::WelcomePacket welcome;
        NetworkProtocol::WelcomePacket welcomeBack;
        welcome.playerId = 2;
        welcome.admin = true;
        Check(DecodePacket(NetworkProtocol::Encode(welcome), welcomeBack) && welcomeBack.admin,
              "Welcome message keeps the admin flag");

        NetworkProtocol::AdminCommandPacket command;
        NetworkProtocol::AdminCommandPacket commandBack;
        command.adminCommand = {7, 2, NetworkProtocol::AdminAction::Teleport, {SharedVehicleReference::Kind::Player, 3},
                                {1.5f, 2.0f, -3.0f}, 0.0f};
        Check(DecodePacket(NetworkProtocol::Encode(command), commandBack) && commandBack.adminCommand.number == 7 &&
                  commandBack.adminCommand.adminPlayerId == 2 && commandBack.adminCommand.GetTargetPlayerId() == 3 &&
                  commandBack.adminCommand.action == NetworkProtocol::AdminAction::Teleport &&
                  commandBack.adminCommand.position.z == -3.0f,
              "AdminCommand message survives encode/decode");
        command.adminCommand = {8, 2, NetworkProtocol::AdminAction::SetBotBehaviour,
                                {SharedVehicleReference::Kind::World, 12345}, {}, 0.0f, 0,
                                NetworkProtocol::BotBehaviour::OriginalAI};
        Check(DecodePacket(NetworkProtocol::Encode(command), commandBack) &&
                  commandBack.adminCommand.action == NetworkProtocol::AdminAction::SetBotBehaviour &&
                  commandBack.adminCommand.target.id == 12345 &&
                  commandBack.adminCommand.behaviour == NetworkProtocol::BotBehaviour::OriginalAI,
              "AdminCommand keeps a bot action's bot and behaviour");
        command.adminCommand = {9, 2, NetworkProtocol::AdminAction::SetPart, {SharedVehicleReference::Kind::Player, 3},
                                {}, 0.0f, 0, NetworkProtocol::BotBehaviour::NoMove, "hornet01", "SMALL_GUN_0"};
        Check(DecodePacket(NetworkProtocol::Encode(command), commandBack) &&
                  commandBack.adminCommand.action == NetworkProtocol::AdminAction::SetPart &&
                  commandBack.adminCommand.prototypeName == "hornet01" && commandBack.adminCommand.slotName == "SMALL_GUN_0",
              "AdminCommand keeps a truck change's prototype and slot names");
        command.adminCommand = {10, 2, NetworkProtocol::AdminAction::Ban, {SharedVehicleReference::Kind::Player, 3}};
        Check(DecodePacket(NetworkProtocol::Encode(command), commandBack) &&
                  commandBack.adminCommand.action == NetworkProtocol::AdminAction::Ban &&
                  commandBack.adminCommand.GetTargetPlayerId() == 3,
              "AdminCommand keeps the last action (Ban)");
        NetworkProtocol::JoinRefusedPacket refused;
        NetworkProtocol::JoinRefusedPacket refusedBack;
        refused.reason = NetworkProtocol::JoinRefusal::Full;
        Check(DecodePacket(NetworkProtocol::Encode(refused), refusedBack) &&
                  refusedBack.reason == NetworkProtocol::JoinRefusal::Full,
              "JoinRefused keeps its reason (the last one, Full)");

        // the rocket lock the host follows from a client's aim (steps of 1/8 s, a hold of 1 s, gaps up to 0.3 s)
        RocketLock lock;
        for (int step = 0; step < 7; ++step)
        {
            lock.Update(5, 0.125, 1.0, 0.3);
        }
        Check(lock.locked == -1, "a rocket lock needs its whole hold");
        lock.Update(-1, 0.125, 1.0, 0.3);  // one State without the aim on it
        lock.Update(5, 0.125, 1.0, 0.3);
        Check(lock.locked == 5, "a short gap in the aim keeps the hold");
        for (int step = 0; step < 4; ++step)
        {
            lock.Update(7, 0.125, 1.0, 0.3);
        }
        for (int step = 0; step < 3; ++step)
        {
            lock.Update(-1, 0.125, 1.0, 0.3);
        }
        for (int step = 0; step < 4; ++step)
        {
            lock.Update(7, 0.125, 1.0, 0.3);
        }
        Check(lock.locked == 5, "a long gap ends the hold: the lock before stays");
        for (int step = 0; step < 4; ++step)
        {
            lock.Update(7, 0.125, 1.0, 0.3);
        }
        Check(lock.locked == 7, "another vehicle held long enough becomes the lock");

        // a client's truck places the host takes (20 m/s allowed: 40 m at most saved up)
        TruckMoveCheck move;
        const std::optional<Vector3> noCopy;
        Check(move.Take({0, 50.0f, 0}, 0.0, 20.0f, noCopy), "the first place of a truck is taken");
        bool driven = true;
        for (int step = 1; step <= 10; ++step)
        {
            driven = move.Take({static_cast<float>(step), 0, 0}, step * 0.1, 20.0f, noCopy) && driven;
        }
        Check(driven, "a truck within its allowed speed is taken (a fall is not counted)");
        Check(!move.Take({10, 100.0f, 0}, 1.05, 20.0f, noCopy), "a climb farther than its speed allows is refused");
        Check(!move.Take({100, 0, 0}, 1.1, 20.0f, noCopy), "a jump farther than its speed allows is refused");
        Check(move.Take({100, 0, 0}, 1.2, 20.0f, Vector3(95, 0, 0)), "a place near the host's copy is taken");
        Check(move.Take({139, 0, 0}, 4.0, 20.0f, noCopy), "a long pause lets the burst of its late States pass");
        Check(!move.Take({145, 0, 0}, 4.1, 20.0f, noCopy), "the burst is at most BurstSeconds of the speed");
        move.Send({500, 0, 500}, 4.2);
        Check(move.Take({505, 0, 500}, 4.5, 20.0f, noCopy), "a place the host sent the truck to is taken");
        Check(!move.Take({900, 0, 0}, 4.6, 0.0f, noCopy), "a speed not known moves the truck nowhere by itself");

        NetworkProtocol::HelloPacket hello;
        NetworkProtocol::HelloPacket helloBack;
        hello.playerName = "Friend";
        hello.respawn = true;
        hello.characterModel = "r1_woman";
        hello.characterSkin = 2;
        hello.characterCfg = 2812;
        Check(DecodePacket(NetworkProtocol::Encode(hello), helloBack) && helloBack.respawn,
              "Hello message keeps the respawn request");
        Check(helloBack.characterModel == "r1_woman" && helloBack.characterSkin == 2 && helloBack.characterCfg == 2812,
              "Hello message keeps the profile's character");
        NetworkProtocol::PlayerNamePacket playerName;
        NetworkProtocol::PlayerNamePacket playerNameBack;
        playerName.playerId = 3;
        playerName.playerName = "Friend";
        playerName.characterModel = "r3_man";
        playerName.characterSkin = 1;
        playerName.characterCfg = 2812;
        Check(DecodePacket(NetworkProtocol::Encode(playerName), playerNameBack) && playerNameBack.characterModel == "r3_man" &&
                  playerNameBack.characterSkin == 1 && playerNameBack.characterCfg == 2812,
              "PlayerName message keeps the player's character");
        bool charactersValid = true;
        for (const char* const model : EngineCharacterModels::All)
        {
            int previous = -1;
            bool plainFirst = false;
            for (const EngineCharacterDesign& design : EngineCharacterModels::Designs)
            {
                if (std::string_view(model) == design.model)
                {
                    plainFirst = plainFirst || (previous == -1 && design.cfg == 0);
                    charactersValid = charactersValid && design.cfg > previous && design.cfg <= 65535;
                    previous = design.cfg;
                }
            }
            charactersValid = charactersValid && plainFirst;
        }
        for (const EngineCharacterDesign& design : EngineCharacterModels::Designs)
        {
            charactersValid = charactersValid && std::ranges::find(EngineCharacterModels::All, std::string_view(design.model)) != EngineCharacterModels::All.end();
        }
        Check(charactersValid, "every model starts at its plain form, its pre-designed looks rise and fit the messages");

        SceneEvents::TownPlayers townPlayers;
        townPlayers.townWaits = {{1, "TheTown"}, {3, "Bridge"}};
        NetworkProtocol::SceneEventPacket townPlayersEvent;
        NetworkProtocol::SceneEventPacket townPlayersEventBack;
        townPlayersEvent.sceneEvent = townPlayers;
        Check(DecodePacket(NetworkProtocol::Encode(townPlayersEvent), townPlayersEventBack) &&
                  townPlayersEventBack.sceneEvent == SceneEvent(townPlayers),
              "SceneEvent TownPlayers survives encode/decode");

        // the host's boss objects (the longest names, a removal, an exploded load), their damage and their parts'
        // actions, split into parts that fit
        std::vector<SceneBossObject> bossObjects(13);
        for (std::size_t index = 0; index < bossObjects.size(); ++index)
        {
            bossObjects[index].serverObjectId = 7000 + static_cast<std::int32_t>(index);
            bossObjects[index].objectName = std::string(NetworkProtocol::MaximumObjectNameLength, 'n');
            bossObjects[index].prototypeName = std::string(NetworkProtocol::MaximumPrototypeNameLength, 'p');
            bossObjects[index].belong = 1001;
            bossObjects[index].position = {1.5f, -2.0f, static_cast<float>(index)};
            bossObjects[index].rotation = {0.0f, 0.6f, 0.0f, 0.8f};
        }
        bossObjects[3] = {7003, true};
        bossObjects[4] = {7004, true, true};
        std::vector<SceneBossDamage> bossDamages(17);
        for (std::size_t index = 0; index < bossDamages.size(); ++index)
        {
            bossDamages[index].serverObjectId = 7000 + static_cast<std::int32_t>(index);
            bossDamages[index].amount = 12.5f;
            bossDamages[index].type = 2;
            bossDamages[index].partName = std::string(NetworkProtocol::MaximumObjectNameLength, 's');
            bossDamages[index].hit = {1, 2, 3, 4, 5, 6, 7, 8, static_cast<float>(index)};
            bossDamages[index].decal = 3;
        }
        std::vector<SceneBossAction> bossActions(25);
        for (std::size_t index = 0; index < bossActions.size(); ++index)
        {
            bossActions[index] = {7000 + static_cast<std::int32_t>(index),
                                  std::string(NetworkProtocol::MaximumObjectNameLength, 'a'), -1 - static_cast<int>(index),
                                  index % 2 == 0};
        }
        std::vector<SceneEvent> bossParts = NetworkProtocol::SplitBossObjects(bossObjects);
        const std::vector<SceneEvent> bossDamageParts = NetworkProtocol::SplitBossDamages(bossDamages);
        bossParts.insert(bossParts.end(), bossDamageParts.begin(), bossDamageParts.end());
        const std::vector<SceneEvent> bossActionParts = NetworkProtocol::SplitBossActions(bossActions);
        bossParts.insert(bossParts.end(), bossActionParts.begin(), bossActionParts.end());
        std::vector<SceneBossProgress> bossProgress(20);
        for (std::size_t index = 0; index < bossProgress.size(); ++index)
        {
            bossProgress[index] = {7000 + static_cast<std::int32_t>(index), static_cast<std::int32_t>(index) - 1, 2, index % 3 == 0};
        }
        const std::vector<SceneEvent> bossProgressParts = NetworkProtocol::SplitBossProgress(bossProgress);
        bossParts.insert(bossParts.end(), bossProgressParts.begin(), bossProgressParts.end());
        bossParts.emplace_back(SceneEvents::BossArmHold{7001, 1759203});
        bossParts.emplace_back(SceneEvents::BossArmHold{7001, -1});
        std::vector<SceneBossProgress> bossProgressBack;
        std::vector<SceneBossObject> bossObjectsBack;
        std::vector<SceneBossDamage> bossDamagesBack;
        std::vector<SceneBossAction> bossActionsBack;
        bool bossPartsFit = true;
        for (const SceneEvent& part : bossParts)
        {
            NetworkProtocol::SceneEventPacket bossEvent;
            NetworkProtocol::SceneEventPacket bossEventBack;
            bossEvent.sceneEvent = part;
            const std::vector<std::uint8_t> encoded = NetworkProtocol::Encode(bossEvent);
            bossPartsFit = bossPartsFit && encoded.size() <= NetworkProtocol::MaximumDatagramSize &&
                           DecodePacket(encoded, bossEventBack) && bossEventBack.sceneEvent == part;
            if (const auto* const objects = std::get_if<SceneEvents::BossObjects>(&bossEventBack.sceneEvent))
            {
                bossObjectsBack.insert(bossObjectsBack.end(), objects->objects.begin(), objects->objects.end());
            }
            if (const auto* const damages = std::get_if<SceneEvents::BossDamages>(&bossEventBack.sceneEvent))
            {
                bossDamagesBack.insert(bossDamagesBack.end(), damages->damages.begin(), damages->damages.end());
            }
            if (const auto* const actions = std::get_if<SceneEvents::BossActions>(&bossEventBack.sceneEvent))
            {
                bossActionsBack.insert(bossActionsBack.end(), actions->actions.begin(), actions->actions.end());
            }
            if (const auto* const progress = std::get_if<SceneEvents::BossProgress>(&bossEventBack.sceneEvent))
            {
                bossProgressBack.insert(bossProgressBack.end(), progress->progress.begin(), progress->progress.end());
            }
        }
        Check(bossPartsFit && bossParts.size() == 3 + 3 + 3 + 2 + 2 && bossObjectsBack == bossObjects &&
                  bossDamagesBack == bossDamages && bossActionsBack == bossActions && bossProgressBack == bossProgress,
              "SceneEvents BossObjects, BossDamages, BossActions, BossProgress and BossArmHold: their parts fit a datagram "
              "and survive encode/decode");

        // the host's turrets: one destroyed by a world vehicle, one of a barricade
        std::vector<StaticAutoGunState> turrets(30);
        for (std::size_t index = 0; index < turrets.size(); ++index)
        {
            turrets[index].key = "staticAutoGun07_" + std::to_string(index);
            turrets[index].health = 100.0f - static_cast<float>(index);
        }
        turrets[1].health = 0.0f;
        turrets[1].destroyed = true;
        turrets[1].damageSource = {SharedVehicleReference::Kind::World, 5123};
        turrets[2].key = std::string(NetworkProtocol::MaximumObjectNameLength, 'b') + "/turret";
        const std::vector<SceneEvent> turretParts = NetworkProtocol::SplitStaticAutoGuns(turrets);
        std::vector<StaticAutoGunState> turretsBack;
        bool turretPartsFit = true;
        for (const SceneEvent& part : turretParts)
        {
            NetworkProtocol::SceneEventPacket turretEvent;
            NetworkProtocol::SceneEventPacket turretEventBack;
            turretEvent.sceneEvent = part;
            const std::vector<std::uint8_t> encoded = NetworkProtocol::Encode(turretEvent);
            turretPartsFit = turretPartsFit && encoded.size() <= NetworkProtocol::MaximumDatagramSize &&
                             DecodePacket(encoded, turretEventBack) && turretEventBack.sceneEvent == part;
            turretsBack.insert(turretsBack.end(), As<SceneEvents::StaticAutoGuns>(turretEventBack.sceneEvent).staticAutoGuns.begin(),
                               As<SceneEvents::StaticAutoGuns>(turretEventBack.sceneEvent).staticAutoGuns.end());
        }
        Check(turretParts.size() == 3 && turretPartsFit && turretsBack == turrets,
              "SceneEvent StaticAutoGuns: 30 turrets in 3 parts, each a datagram, survive encode/decode");

        // their guns' aims in one update: every part a datagram, all with the update's sequence
        std::vector<StaticAutoGunAim> aims(20);
        for (std::size_t index = 0; index < aims.size(); ++index)
        {
            aims[index].key = std::string(NetworkProtocol::MaximumObjectNameLength, 'a') + "/turret" + std::to_string(index);
            aims[index].point = {1000.5f + static_cast<float>(index), 290.25f, -2900.75f};
        }
        const std::vector<NetworkProtocol::StaticAutoGunAimsPacket> aimParts = NetworkProtocol::SplitStaticAutoGunAims(77, aims);
        std::vector<StaticAutoGunAim> aimsBack;
        bool aimPartsFit = true;
        for (const NetworkProtocol::StaticAutoGunAimsPacket& part : aimParts)
        {
            NetworkProtocol::StaticAutoGunAimsPacket partBack;
            const std::vector<std::uint8_t> encoded = NetworkProtocol::Encode(part);
            aimPartsFit = aimPartsFit && encoded.size() <= NetworkProtocol::MaximumDatagramSize &&
                          DecodePacket(encoded, partBack) && partBack.sequence == 77 && partBack.aims.size() == part.aims.size();
            aimsBack.insert(aimsBack.end(), partBack.aims.begin(), partBack.aims.end());
        }
        const bool aimsSame = std::ranges::equal(aimsBack, aims, [](const StaticAutoGunAim& left, const StaticAutoGunAim& right)
        {
            return left.key == right.key && left.point.x == right.point.x && left.point.y == right.point.y &&
                   left.point.z == right.point.z;
        });
        Check(aimParts.size() == 2 && aimPartsFit && aimsSame,
              "StaticAutoGunAims: 20 aims in 2 datagrams survive encode/decode with their update's sequence");

        SceneEvents::PlayerControls controls;
        controls.playersWithoutControl = {{0, 1}, {2, 4 | 2}};
        NetworkProtocol::SceneEventPacket controlsEvent;
        NetworkProtocol::SceneEventPacket controlsEventBack;
        controlsEvent.sceneEvent = controls;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) && controlsEventBack.sceneEvent == SceneEvent(controls),
              "PlayerControls scene event survives encode/decode");
        controls.playersWithoutControl.clear();
        controlsEvent.sceneEvent = controls;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) && controlsEventBack.sceneEvent == SceneEvent(controls),
              "an empty PlayerControls scene event (every player controls its truck) survives encode/decode");
        SceneEvents::TownTrucks townTrucks;
        townTrucks.hiddenTrucks = {1, 3};
        controlsEvent.sceneEvent = townTrucks;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) && controlsEventBack.sceneEvent == SceneEvent(townTrucks),
              "TownTrucks scene event survives encode/decode");
        SceneEvents::TownGhosts townGhosts;
        townGhosts.hiddenTrucks = {0, 2};
        controlsEvent.sceneEvent = townGhosts;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) && controlsEventBack.sceneEvent == SceneEvent(townGhosts),
              "TownGhosts scene event survives encode/decode");
        SceneEvents::TownQueue townQueue;
        townQueue.townWaits = {{1, "TheTown", false, false}, {3, "TheTown", true, false}};
        controlsEvent.sceneEvent = townQueue;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) && controlsEventBack.sceneEvent == SceneEvent(townQueue),
              "TownQueue scene event survives encode/decode");
        SceneEvents::TownTurn townTurn;
        townTurn.townWaits = {{2, "TheTown", true, true}};
        controlsEvent.sceneEvent = townTurn;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) && controlsEventBack.sceneEvent == SceneEvent(townTurn),
              "TownTurn scene event survives encode/decode");
        SceneEvents::TownSkip townSkip;
        townSkip.townWaits = {{1, "TheTown", false, true}};
        controlsEvent.sceneEvent = townSkip;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) && controlsEventBack.sceneEvent == SceneEvent(townSkip),
              "TownSkip scene event survives encode/decode");
        SceneEvents::ChatNotice chatNotice;
        chatNotice.notice = {"ep_mp_ChatDestroyed", {"Client"}, {SharedVehicleReference::Kind::World, 4711}};
        controlsEvent.sceneEvent = chatNotice;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) && controlsEventBack.sceneEvent == SceneEvent(chatNotice),
              "ChatNotice scene event survives encode/decode");
        SceneEvents::PrivateNotice privateNotice;
        privateNotice.notice = {"ep_mp_MoneyReceived", {"Giver", "1500"}, {}};
        controlsEvent.sceneEvent = privateNotice;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) &&
                  controlsEventBack.sceneEvent == SceneEvent(privateNotice),
              "PrivateNotice scene event survives encode/decode");
        SceneEvents::TownLeaveQuestions leaveQuestions;
        leaveQuestions.levelName = "r1m3";
        leaveQuestions.townNames = {"Pesht"};
        controlsEvent.sceneEvent = leaveQuestions;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) &&
                  controlsEventBack.sceneEvent == SceneEvent(leaveQuestions),
              "TownLeaveQuestions scene event survives encode/decode");
        SceneEvents::TownEject townEject;
        townEject.townWaits.push_back({2, "TheBase", true, true});
        controlsEvent.sceneEvent = townEject;
        Check(DecodePacket(NetworkProtocol::Encode(controlsEvent), controlsEventBack) &&
                  controlsEventBack.sceneEvent == SceneEvent(townEject),
              "TownEject scene event survives encode/decode");
    }

    const NetworkAddress serverAddress{0x7F000001, 27015};
    MemoryTransport serverTransport(serverAddress);
    ServerSession host;
    Listen(host);
    host.SetLocalPlayerName("Hoster");
    host.SetHostRoleKey("0123456789abcdef");  // Friend0 hosted the co-op
    host.Start(4, serverTransport, [](const std::string& message) { std::cout << "     host: " << message << '\n'; });
    host.SetAllPlayersAdmins(true);  // [coop] all-player-admins

    const int clientCount = 3;
    std::vector<MemoryTransport> clientTransports;
    for (int index = 0; index < clientCount; ++index)
    {
        clientTransports.emplace_back(NetworkAddress{0x7F000001, static_cast<std::uint16_t>(50000 + index)});
    }
    std::vector<ClientSession> clients(clientCount);
    for (ClientSession& client : clients)
    {
        Listen(client);
    }
    for (int index = 0; index < clientCount; ++index)
    {
        clients[index].SetLocalPlayerName(std::format("Friend{}", index));
        clients[index].SetHostRoleKey(index == 0 ? "0123456789abcdef" : "");
        clients[index].Start(serverAddress, clientTransports[index],
                                   [index](const std::string& message) { std::cout << std::format("     client {}: {}\n", index, message); });
    }

    // joining: a client loads the host's level only once the host lets it in (Join)
    double now = 0.0;
    const auto updateAll = [&](const std::vector<ClientSession*>& sessions, int ticks) {
        for (int tick = 0; tick < ticks; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            for (ClientSession* session : sessions)
            {
                session->Update(now, nullptr);
            }
        }
    };
    // the host lets every waiting client in; they load its level, get a place and play
    std::map<const ClientSession*, CameraAngles> spawnCameras;  // as each client's Spawn had it
    const auto bringIn = [&](const std::vector<ClientSession*>& sessions) {
        updateAll(sessions, 3);
        for (const WaitingPlayer& player : host.GetPlayersWaitingToJoin())
        {
            host.AdmitPlayer(player.playerId);
        }
        updateAll(sessions, 3);
        for (ClientSession* session : sessions)
        {
            if (const std::optional<std::string> level = session->TakeLevelToLoad())
            {
                session->SetLocalLevel(*level);
                session->SetLocalReady();
            }
        }
        updateAll(sessions, 3);
        for (const WaitingPlayer& player : host.GetPlayersWaitingForPlace())
        {
            SpawnOrder spawn;
            spawn.position = {10.0f * player.playerId, 0.0f, 0.0f};
            spawn.prototypeName = "Ural01";
            spawn.camera = CameraAngles{0.5f * player.playerId, -0.1f, true};
            host.SendSpawn(player.playerId, spawn);
        }
        updateAll(sessions, 3);
        for (ClientSession* session : sessions)
        {
            if (const std::optional<SpawnOrder> spawn = session->GetSpawn())
            {
                spawnCameras[session] = spawn->camera;
                session->SetSpawned();
            }
        }
    };
    const std::vector<ClientSession*> everyone{&clients[0], &clients[1], &clients[2]};
    updateAll(everyone, 3);
    host.SetLevel("r1m1");
    updateAll(everyone, 5);
    Check(host.GetPlayersWaitingToJoin().size() == 3 && host.GetPlayersWaitingForPlace().empty(),
          std::format("host: 3 clients wait to be let in, none for a place ({} waiting)",
                      host.GetPlayersWaitingToJoin().size()));
    Check(clients[1].GetJoinStep() == ClientSession::JoinStep::WaitingToJoin &&
              !clients[1].TakeLevelToLoad(),
          "a client waits for joining and loads nothing yet");
    {
        host.SetLevelHeld(true);  // a dedicated server's lobby: the Join says so
        host.AdmitPlayer(clients[0].GetLocalPlayerId());
        host.SetLevelHeld(false);
        offline[serverAddress] = true;  // the Join waits in the transport while the host is cut off
        host.Update(now, nullptr);
        offline[serverAddress] = false;
        std::optional<std::string> levelToLoad;
        for (int tick = 0; tick < 30 && !levelToLoad; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            for (ClientSession* session : everyone)
            {
                session->Update(now, nullptr);
            }
            levelToLoad = clients[0].TakeLevelToLoad();
        }
        Check(levelToLoad == "r1m1" && !clients[0].TakeLevelToLoad(), "the let-in client loads the host's level once");
        Check(clients[0].IsAdmittedLevelHeld() && !clients[1].IsAdmittedLevelHeld(),
              "a client let into a held level (the lobby) knows it from its Join");
        Check(!clients[1].TakeLevelToLoad() &&
                  clients[1].GetJoinStep() == ClientSession::JoinStep::WaitingToJoin,
              "the other clients still wait for joining");
        // loading the level: client 0's game stands still for 30 s (no Update), the others go on
        for (int tick = 0; tick < 600; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            clients[1].Update(now, nullptr);
            clients[2].Update(now, nullptr);
        }
        clients[0].SetLocalLevel("r1m1");
        clients[0].SetLocalReady();
        updateAll(everyone, 5);
        Check(clients[0].IsConnected() && clients[0].GetJoinStep() == ClientSession::JoinStep::WaitingForPlace,
              "after a 30 s level load the client still has the host (its own stall does not count)");
        const auto waitingForPlace = host.GetPlayersWaitingForPlace();
        Check(waitingForPlace.size() == 1 && waitingForPlace[0].playerId == clients[0].GetLocalPlayerId() &&
                  host.GetPlayersWaitingToJoin().size() == 2,
              "host: the let-in client waits for a place, the other two still to be let in");
    }
    bringIn(everyone);
    Check(clients[0].GetJoinStep() == ClientSession::JoinStep::Playing &&
              clients[2].GetJoinStep() == ClientSession::JoinStep::Playing,
          "every client got a place and plays");

    // 2 seconds at 20 ticks per second; everyone has a truck
    for (int tick = 0; tick < 40; ++tick, now += 0.05)
    {
        host.Update(now, nullptr);  // the host is no player: no truck of its own
        for (int index = 0; index < clientCount; ++index)
        {
            VehicleSnapshot vehicle = MakeVehicle(200.0f + 100.0f * index + tick);
            clients[index].SetLocalCamera(CameraAngles{0.25f * index, 0.1f, true});
            clients[index].Update(now, &vehicle);
        }
    }
    Check(spawnCameras[&clients[1]] == CameraAngles{0.5f * clients[1].GetLocalPlayerId(), -0.1f, true},
          "a client gets the camera of its place (Spawn)");
    Check(host.GetRemotePlayers().at(clients[2].GetLocalPlayerId()).camera == CameraAngles{0.5f, 0.1f, true},
          "host keeps each client's camera (State)");

    Check(host.GetRemotePlayers().size() == 3, "host sees all 3 clients");
    bool idsDistinct = clients[0].GetLocalPlayerId() != clients[1].GetLocalPlayerId() &&
                       clients[1].GetLocalPlayerId() != clients[2].GetLocalPlayerId() &&
                       clients[0].GetLocalPlayerId() >= 1 && clients[2].GetLocalPlayerId() <= 3;
    Check(idsDistinct, "clients got distinct ids 1..3");
    for (int index = 0; index < clientCount; ++index)
    {
        const auto& players = clients[index].GetRemotePlayers();
        const std::string text =
            std::format("client {} sees the 2 other clients and no host truck ({} players)", index, players.size());
        Check(players.size() == 2 && players.count(0) == 0 && players.count(clients[index].GetLocalPlayerId()) == 0,
              text);
    }
    const RemotePlayer& client0SeenByClient2 = clients[2].GetRemotePlayers().at(clients[0].GetLocalPlayerId());
    Check(std::fabs(client0SeenByClient2.vehicle.position.x - 239.0f) < 2.5f, "client 2 gets client 0's truck via host relay");
    Check(host.GetPlayerName(clients[0].GetLocalPlayerId()) == "Friend0" && host.GetPlayerName(0).empty(),
          "host knows the clients' names; it has none (no player)");
    Check(clients[2].GetPlayerName(0).empty() && clients[2].GetPlayerName(clients[0].GetLocalPlayerId()) == "Friend0" &&
              clients[2].GetPlayerName(clients[2].GetLocalPlayerId()) == "Friend2",
          std::format("client 2 knows the other clients' names and no host's ('{}', '{}')", clients[2].GetPlayerName(0),
                      clients[2].GetPlayerName(clients[0].GetLocalPlayerId())));

    // client 1 quits properly
    clients[1].Stop();
    Check(!clients[1].IsConnected(), "a client that left is connected to nothing (its game alone: the game's own pause)");
    for (int tick = 0; tick < 5; ++tick, now += 0.05)
    {
        host.Update(now, nullptr);
        clients[0].Update(now, nullptr);
        clients[2].Update(now, nullptr);
    }
    Check(host.GetRemotePlayers().size() == 2, "host removed the client that left");
    {
        const std::vector<RemovedPlayer> removed = InboxOf(host).TakeRemovedPlayers();
        Check(removed.size() == 1 && removed[0].playerId == clients[1].GetLocalPlayerId() && removed[0].name == "Friend1" &&
                  removed[0].player.hasVehicle && removed[0].leave == RemovedPlayer::Leave::Quit &&
                  InboxOf(host).TakeRemovedPlayers().empty(),
              "host hands out the player that left once, with its name, last truck (co-op save) and its quit");
    }
    Check(clients[0].GetRemotePlayers().count(clients[1].GetLocalPlayerId()) == 0, "others removed it too");

    // client 2 disappears without a word (crash): the host's transport times its connection out
    offline[clientTransports[2].address] = true;
    closedConnections[serverAddress].push_back({clientTransports[2].address, false});
    for (int tick = 0; tick < 5; ++tick, now += 0.05)
    {
        host.Update(now, nullptr);
        clients[0].Update(now, nullptr);
    }
    Check(host.GetRemotePlayers().size() == 0 || host.GetRemotePlayers().count(clients[2].GetLocalPlayerId()) == 0,
          "host removed the client whose connection timed out");
    {
        const std::vector<RemovedPlayer> removed = InboxOf(host).TakeRemovedPlayers();
        Check(removed.size() == 1 && removed[0].playerId == clients[2].GetLocalPlayerId() &&
                  removed[0].leave == RemovedPlayer::Leave::LostConnection,
              "host hands out the player whose connection timed out as a lost connection (the emergency autosave's)");
    }
    Check(clients[0].IsConnected(), "remaining client still connected");

    // the host's scene objects (what its level's scripts created): a client gets them when its
    // truck spawns, as its first scene events
    std::vector<SceneObject> serverSceneObjects;
    for (int index = 0; index < 30; ++index)
    {
        SceneObject object;
        object.kind = index % 3 == 0 ? SceneObject::Kind::SgNode : SceneObject::Kind::Dummy;
        object.objectName = std::format("hs{:02}_with_a_long_name_for_the_datagram_size", index);
        object.prototypeName = index % 3 == 0 ? "SgNodeObject" : "someDummyObject";
        object.modelName = index % 3 == 0 ? "ET_PS_HOUSE_MED_FIRE" : std::format("house{}", index % 4);
        object.position = {3355.214f + index, 368.0f, 3322.013f};
        object.rotation = {0.0f, -0.9998f, 0.0f, -0.0196f};
        object.scale = index % 3 == 0 ? 2.5f : 1.0f;
        object.skin = 1;
        serverSceneObjects.push_back(object);
    }
    {
        const std::vector<SceneEvent> parts = NetworkProtocol::SplitSceneObjects(serverSceneObjects);
        bool allSmall = true;
        bool roundTrip = true;
        std::size_t objectCount = 0;
        for (std::size_t index = 0; index < parts.size(); ++index)
        {
            NetworkProtocol::SceneEventPacket message;
            message.sceneEvent = parts[index];
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            allSmall = allSmall && bytes.size() <= NetworkProtocol::MaximumDatagramSize;
            NetworkProtocol::SceneEventPacket decoded;
            roundTrip = roundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == parts[index] &&
                        As<SceneEvents::Objects>(decoded.sceneEvent).objectsComplete == (index + 1 == parts.size());
            objectCount += As<SceneEvents::Objects>(parts[index]).objects.size();
        }
        Check(parts.size() > 1 && allSmall && roundTrip && objectCount == serverSceneObjects.size(),
              std::format("30 scene objects split into {} SceneEvent parts below {} bytes, the last one complete",
                          parts.size(), NetworkProtocol::MaximumDatagramSize));
        const std::vector<SceneEvent> none = NetworkProtocol::SplitSceneObjects({});
        Check(none.size() == 1 && As<SceneEvents::Objects>(none[0]).objects.empty() && As<SceneEvents::Objects>(none[0]).objectsComplete,
              "no scene objects: one complete, empty part");
    }
    SceneBreakables serverBreakables;
    for (int index = 0; index < 600; ++index)
    {
        const std::string name = std::format("wood_fence_with_a_long_name_{:05}", 12000 + index);
        serverBreakables.present.push_back(NetworkProtocol::HashObjectName(name));
        if (index % 2 == 0)
        {
            serverBreakables.changed.push_back(
                {name, index % 4 == 0 ? SceneBreakable::State::Loose : SceneBreakable::State::Destroyed});
        }
    }
    {
        Check(NetworkProtocol::HashObjectName("a") == 0xE40C292Cu && NetworkProtocol::HashObjectName("") == 0x811C9DC5u,
              "object name hash is 32-bit FNV-1a");
        const std::vector<SceneEvent> parts = NetworkProtocol::SplitSceneBreakables(serverBreakables);
        bool allSmall = true;
        bool roundTrip = true;
        bool ordered = true;  // the changed ones first, then the present ones, the last one complete
        bool presentSeen = false;
        SceneBreakables received;
        for (std::size_t index = 0; index < parts.size(); ++index)
        {
            NetworkProtocol::SceneEventPacket message;
            message.sceneEvent = parts[index];
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            allSmall = allSmall && bytes.size() <= NetworkProtocol::MaximumDatagramSize;
            NetworkProtocol::SceneEventPacket decoded;
            roundTrip = roundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == parts[index];
            const bool present = std::holds_alternative<SceneEvents::PresentBreakables>(parts[index]);
            ordered = ordered && (present || (std::holds_alternative<SceneEvents::Breakables>(parts[index]) && !presentSeen)) &&
                      (!present || As<SceneEvents::PresentBreakables>(parts[index]).presentComplete == (index + 1 == parts.size()));
            presentSeen = presentSeen || present;
            if (const auto* const changes = std::get_if<SceneEvents::Breakables>(&parts[index]))
            {
                received.changed.insert(received.changed.end(), changes->breakables.begin(), changes->breakables.end());
            }
            else
            {
                const auto& names = As<SceneEvents::PresentBreakables>(parts[index]);
                received.present.insert(received.present.end(), names.presentBreakables.begin(), names.presentBreakables.end());
            }
        }
        Check(parts.size() > 3 && allSmall && roundTrip && ordered && received.changed == serverBreakables.changed &&
                  received.present == serverBreakables.present,
              std::format("600 breakable objects (300 broken) split into {} SceneEvent parts below {} bytes, "
                          "changes first, the last one complete",
                          parts.size(), NetworkProtocol::MaximumDatagramSize));
        const std::vector<SceneEvent> none = NetworkProtocol::SplitSceneBreakables({});
        Check(none.size() == 1 && std::holds_alternative<SceneEvents::PresentBreakables>(none[0]) &&
                  As<SceneEvents::PresentBreakables>(none[0]).presentBreakables.empty() && As<SceneEvents::PresentBreakables>(none[0]).presentComplete,
              "no breakable objects: one complete, empty part");
        Check(NetworkProtocol::SplitBreakables({}).empty(), "no breakable changes: no scene event");
    }
    {
        // loot chests: changes and all of the host's, each part below the datagram size
        std::vector<SceneChest> chests;
        for (int index = 0; index < 40; ++index)
        {
            SceneChest chest;
            chest.serverObjectId = 0x40000 + index;
            chest.removed = index % 7 == 3;
            if (!chest.removed)
            {
                chest.prototypeName = index % 2 == 0 ? "vanishingChest" : "someChest";
                chest.objectName = index % 2 == 0 ? "" : std::format("ItemsChest{}", 100 + index);
                chest.position = {3355.2f + index, 368.5f, 3322.0f};
                chest.rotation = {0.0f, 0.7071f, 0.0f, 0.7071f};
                chest.velocity = index % 3 == 0 ? Vector3{0.5f, 6.0f, -0.25f} : Vector3{};
                chest.moveSequence = static_cast<std::uint32_t>(index * 7);
                for (std::size_t item = 0; item < static_cast<std::size_t>(index % 13); ++item)
                {
                    chest.items.push_back({std::format("item_prototype_with_a_long_name_{:02}", item),
                                           std::vector<std::uint8_t>(item % 2 == 0 ? 300 + item * 10 : 0,
                                                                     static_cast<std::uint8_t>(item)),
                                           static_cast<std::int32_t>(0x50000 + index * 16 + item)});
                }
            }
            chests.push_back(chest);
        }
        std::vector<SceneChest> big(1, chests[1]);
        big[0].items.assign(20, {std::string(NetworkProtocol::MaximumPrototypeNameLength, 'x'),
                                 std::vector<std::uint8_t>(NetworkProtocol::MaximumSerializedPartBytes, 7), 0x7FFFFFFF});
        for (const bool present : {false, true})
        {
            const std::vector<SceneEvent> parts =
                present ? NetworkProtocol::SplitPresentChests(chests) : NetworkProtocol::SplitChests(chests);
            bool allSmall = true;
            bool roundTrip = true;
            std::vector<SceneChest> received;
            for (std::size_t index = 0; index < parts.size(); ++index)
            {
                NetworkProtocol::SceneEventPacket message;
                message.sceneEvent = parts[index];
                const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
                allSmall = allSmall && bytes.size() <= NetworkProtocol::MaximumReliablePartSize;
                NetworkProtocol::SceneEventPacket decoded;
                roundTrip = roundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == parts[index] &&
                            std::holds_alternative<SceneEvents::PresentChests>(decoded.sceneEvent) == present &&
                            (!present || As<SceneEvents::PresentChests>(decoded.sceneEvent).presentComplete == (index + 1 == parts.size()));
                const std::vector<SceneChest>& partChests = ChestsOf(parts[index]);
                received.insert(received.end(), partChests.begin(), partChests.end());
            }
            Check(!parts.empty() && allSmall && roundTrip && received == chests,
                  std::format("40 loot chests with serialized items ({}) split into {} SceneEvent parts below {} bytes",
                              present ? "all of the host's, the last part complete" : "changes", parts.size(),
                              NetworkProtocol::MaximumReliablePartSize));
        }
        const std::vector<SceneEvent> bigParts = NetworkProtocol::SplitChests(big);
        NetworkProtocol::SceneEventPacket bigMessage;
        bigMessage.sceneEvent = bigParts.at(0);
        Check(bigParts.size() == 1 && As<SceneEvents::Chests>(bigParts[0]).chests[0].items.size() == NetworkProtocol::MaximumChestItems &&
                  NetworkProtocol::Encode(bigMessage).size() <= NetworkProtocol::MaximumReliablePartSize,
              "a chest with too many items: the first ones are sent, below the reliable part size");
        const std::vector<SceneEvent> none = NetworkProtocol::SplitPresentChests({});
        Check(none.size() == 1 && As<SceneEvents::PresentChests>(none[0]).chests.empty() && As<SceneEvents::PresentChests>(none[0]).presentComplete &&
                  NetworkProtocol::SplitChests({}).empty(),
              "no loot chests: no change, and one complete, empty part of all the host's");
    }
    host.AddSceneSource("scene objects", [&serverSceneObjects](PlayerId) { return NetworkProtocol::SplitSceneObjects(serverSceneObjects); });
    host.AddSceneSource("breakable objects", [&serverBreakables](PlayerId) { return NetworkProtocol::SplitSceneBreakables(serverBreakables); });
    std::vector<SceneQuest> hostQuests;
    for (int index = 0; index < 30; ++index)
    {
        SceneQuest& quest = hostQuests.emplace_back();
        quest.questName = std::format("quest{:02}", index);
        quest.canBeGiven = index % 2 == 0;
        quest.taken = index % 3 == 0;
        quest.completeStatus = static_cast<SceneQuest::CompleteStatus>(index % 3);
        quest.takeTime = quest.taken ? 1000000LL * index : 0;
    }
    PlayerId questsAskedFor = NetworkProtocol::UnassignedPlayerId;
    host.AddSceneSource("quest states",
        [&hostQuests, &questsAskedFor](PlayerId playerId)
        {
            questsAskedFor = playerId;  // a player that joined the caravan: shared, for its quest log
            return NetworkProtocol::SplitShareQuests(hostQuests);
        });
    std::vector<SceneEvent> hostStory{SceneEvents::QuestItems{{"q_Disk1", "q_Medallion"}}};
    for (const SceneEvent& part : NetworkProtocol::SplitSpokenCounts({{"BarmanBazar", 2}, {"Lisa", 1}}))
    {
        hostStory.push_back(part);
    }
    for (const SceneEvent& part : NetworkProtocol::SplitStoryVariables(
             {{"Gonka", SceneStoryVariable::Type::Number, 1.0f, ""}, {"PlayerCarName", SceneStoryVariable::Type::Text, 0.0f, "Ural01"}}))
    {
        hostStory.push_back(part);
    }
    for (const SceneEvent& part : NetworkProtocol::SplitStoryRecords(
             {{SceneStoryRecord::Kind::History, "r1_Dialod_With_Lisa_00", "", {}},
              {SceneStoryRecord::Kind::Circle, "r1m2", "", {120.5f, 10.0f, -340.25f, 200.0f}}}))
    {
        hostStory.push_back(part);
    }
    host.AddSceneSource("story", [&hostStory](PlayerId) { return hostStory; });
    const std::vector<SceneEvent> hostRelations =
        NetworkProtocol::SplitTolerances({{1001, 1100, 0.0f}, {1008, 1100, 3.0f}}, true, 1.0f);
    host.AddSceneSource("relations", [&hostRelations](PlayerId) { return hostRelations; });

    // a new client joins later and reuses a free id
    MemoryTransport lateTransport(NetworkAddress{0x7F000001, 50100});
    ClientSession late;
    Listen(late);
    late.SetLocalPlayerName("Latecomer");
    late.Start(serverAddress, lateTransport, [](const std::string& message) { std::cout << "     late: " << message << '\n'; });
    bringIn({&late, &clients[0]});
    for (int tick = 0; tick < 10; ++tick, now += 0.05)
    {
        host.Update(now, nullptr);
        clients[0].Update(now, nullptr);
        VehicleSnapshot vehicle = MakeVehicle(5.0f);
        late.Update(now, &vehicle);  // its first State: the host counts it as joined
    }
    {
        // a nickname another player plays with, in another case: refused, and the first player stays
        MemoryTransport sameNameTransport(NetworkAddress{0x7F000001, 50150});
        const std::size_t clientsBeforeSameName = host.GetClientCount();
        ClientSession sameName;
        Listen(sameName);
        sameName.SetLocalPlayerName("LATECOMER");
        sameName.Start(serverAddress, sameNameTransport, [](const std::string& message) { std::cout << "     same name: " << message << '\n'; });
        for (int tick = 0; tick < 40; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            clients[0].Update(now, nullptr);
            VehicleSnapshot vehicle = MakeVehicle(5.0f);
            late.Update(now, &vehicle);
            sameName.Update(now, nullptr);
        }
        Check(sameName.GetJoinRefusal() == NetworkProtocol::JoinRefusal::NicknameTaken && sameName.HasLostServer(), "a nickname already playing, in any case, is refused");
        Check(sameName.GetLocalPlayerId() == NetworkProtocol::UnassignedPlayerId && host.GetClientCount() == clientsBeforeSameName,
              "... before it is a client: no player id, nothing the others hear of");
        Check(host.GetPlayerName(late.GetLocalPlayerId()) == "Latecomer" && !late.HasLostServer() && !late.GetJoinRefusal(),
              "the player who has that nickname stays");
    }
    {
        // an address without a client: only a Hello makes one (what a client the host removed had sent before does not)
        const NetworkAddress strangerAddress{0x7F000001, 50160};
        const std::size_t clientsBefore = host.GetClientCount();
        network[serverAddress].push_back({strangerAddress, NetworkProtocol::Encode(NetworkProtocol::PlayerActivityPacket{})});
        host.Update(now, nullptr);
        Check(host.GetClientCount() == clientsBefore, "a message of an unknown address that is no Hello makes no client");
        // a Hello's name is the host's to cut and clean: a client's game may send any bytes
        NetworkProtocol::HelloPacket hello;
        hello.playerName = "Bad%Na@me|WithMoreThanFifteenCharacters";
        network[serverAddress].push_back({strangerAddress, NetworkProtocol::Encode(hello)});
        host.Update(now, nullptr);
        const std::vector<PlayerId> playerIds = host.GetPlayerIds();
        Check(host.GetClientCount() == clientsBefore + 1 &&
                  std::ranges::any_of(playerIds, [&host](PlayerId playerId) { return host.GetPlayerName(playerId) == "BadNameWithM"; }),
              "a Hello's name is cut to 15 characters and cleaned by the host");
        network[serverAddress].push_back({strangerAddress, NetworkProtocol::Encode(NetworkProtocol::LeavePacket{})});
        host.Update(now, nullptr);
        Check(host.GetClientCount() == clientsBefore, "... and its Leave removes that client");
    }
    Check(late.GetLocalPlayerId() != NetworkProtocol::UnassignedPlayerId && late.GetRemotePlayers().count(0) == 0,
          "late client got an id, was let in (no host truck to see)");
    Check(late.GetPlayerName(0).empty() && late.GetPlayerName(clients[0].GetLocalPlayerId()) == "Friend0" &&
              clients[0].GetPlayerName(late.GetLocalPlayerId()) == "Latecomer",
          "a truck that spawns later: it gets the others' names and they get its name");
    {
        int names = 0;  // acknowledged: not sent again
        for (int tick = 0; tick < 60; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            for (const NetworkAddress& address : {clientTransports[0].address, lateTransport.address})
            {
                for (const Datagram& datagram : network[address])
                {
                    names += datagram.bytes.size() > 5 &&
                             datagram.bytes[5] == static_cast<std::uint8_t>(NetworkProtocol::MessageType::PlayerName);
                }
            }
            clients[0].Update(now, nullptr);
            VehicleSnapshot vehicle = MakeVehicle(5.0f);
            late.Update(now, &vehicle);
        }
        Check(names == 0, std::format("acknowledged names are not sent again ({} sent in 3 s)", names));
    }
    {
        const std::vector<PlayerId> joined = InboxOf(host).TakeJoinedClients();
        Check(!joined.empty() && joined.back() == late.GetLocalPlayerId() && InboxOf(host).TakeJoinedClients().empty(),
              "host reports the joined client once");
    }
    {
        host.ClearSceneSources();
        std::vector<SceneEvent> receivedStory;
        std::vector<SceneEvent> receivedRelations;
        bool relationsLast = true;  // after the story
        bool storyLast = true;  // after the quests
        std::vector<SceneObject> received;
        SceneBreakables receivedBreakables;
        std::vector<SceneQuest> receivedQuests;
        bool questsLast = true;  // after the breakable objects, all of them as present ones
        bool complete = false;
        bool presentComplete = false;
        bool ordered = true;  // the scene objects, then the breakable objects
        for (const SceneEvent& sceneEvent : late.TakeSceneEvents())
        {
            if (std::holds_alternative<SceneEvents::Relations>(sceneEvent))
            {
                relationsLast = relationsLast && receivedStory.size() == hostStory.size();
                receivedRelations.push_back(sceneEvent);
                continue;
            }
            if (std::holds_alternative<SceneEvents::QuestItems>(sceneEvent) || std::holds_alternative<SceneEvents::SpokenCounts>(sceneEvent) ||
                std::holds_alternative<SceneEvents::StoryVariables>(sceneEvent) || std::holds_alternative<SceneEvents::StoryRecords>(sceneEvent))
            {
                storyLast = storyLast && receivedQuests.size() == hostQuests.size() && receivedRelations.empty();
                receivedStory.push_back(sceneEvent);
                continue;
            }
            if (const std::vector<SceneQuest>* const partQuests = QuestsOf(sceneEvent))
            {
                questsLast = questsLast && receivedStory.empty() && presentComplete &&
                             std::holds_alternative<SceneEvents::ShareQuests>(sceneEvent) &&
                             partQuests->size() <= NetworkProtocol::MaximumSceneQuests;
                receivedQuests.insert(receivedQuests.end(), partQuests->begin(), partQuests->end());
                continue;
            }
            if (const auto* const objects = std::get_if<SceneEvents::Objects>(&sceneEvent))
            {
                ordered = ordered && !presentComplete && !complete;
                received.insert(received.end(), objects->objects.begin(), objects->objects.end());
                complete = objects->objectsComplete;
            }
            else if (const auto* const changes = std::get_if<SceneEvents::Breakables>(&sceneEvent))
            {
                ordered = ordered && !presentComplete && complete;
                receivedBreakables.changed.insert(receivedBreakables.changed.end(), changes->breakables.begin(), changes->breakables.end());
            }
            else if (const auto* const names = std::get_if<SceneEvents::PresentBreakables>(&sceneEvent))
            {
                ordered = ordered && !presentComplete && complete;
                receivedBreakables.present.insert(receivedBreakables.present.end(), names->presentBreakables.begin(), names->presentBreakables.end());
                presentComplete = names->presentComplete;
            }
            else
            {
                ordered = false;
            }
        }
        Check(ordered && complete && received == serverSceneObjects,
              std::format("the spawned client got the host's {} scene objects, complete, first in its scene events",
                          received.size()));
        Check(ordered && presentComplete && receivedBreakables.changed == serverBreakables.changed &&
                  receivedBreakables.present == serverBreakables.present,
              std::format("then the host's {} breakable objects ({} not standing), complete",
                          receivedBreakables.present.size(), receivedBreakables.changed.size()));
        Check(questsLast && receivedQuests == hostQuests && questsAskedFor == late.GetLocalPlayerId(),
              std::format("then the host's {} quest states, the parts made for that player (a share), in parts",
                          receivedQuests.size()));
        Check(storyLast && receivedStory == hostStory,
              std::format("then the rest of the host's story ({} parts: quest items, spoken counts, variables, records)",
                          receivedStory.size()));
        Check(relationsLast && receivedRelations == hostRelations && As<SceneEvents::Relations>(receivedRelations.front()).relationsReset,
              "then the host's sides' relationships, every other pair at their base");
        Check(clients[0].TakeSceneEvents().empty(), "a client already playing does not get them again");
    }
    {
        // a scene event for one playing client only
        const std::vector<SceneEvent> parts = NetworkProtocol::SplitShareQuests({hostQuests.at(3)});
        const bool sent = host.SendSceneEventTo(late.GetLocalPlayerId(), parts.at(0));
        const bool unknownRefused = !host.SendSceneEventTo(77, parts.at(0));
        std::vector<SceneEvent> first;
        std::vector<SceneEvent> second;
        for (int tick = 0; tick < 20; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            clients[0].Update(now, nullptr);
            VehicleSnapshot vehicle = MakeVehicle(5.0f);
            late.Update(now, &vehicle);
            for (SceneEvent& sceneEvent : clients[0].TakeSceneEvents())
            {
                first.push_back(std::move(sceneEvent));
            }
            for (SceneEvent& sceneEvent : late.TakeSceneEvents())
            {
                second.push_back(std::move(sceneEvent));
            }
        }
        Check(sent && unknownRefused && first.empty() && second.size() == 1 && second[0] == parts[0],
              "a scene event for one player reaches only that playing client, once; no client: not sent");
    }
    {
        // a fence the host's game broke reaches every playing client once
        const std::vector<SceneEvent> parts = NetworkProtocol::SplitBreakables(
            {{"wood_fence12770", SceneBreakable::State::Destroyed}, {"elka11295", SceneBreakable::State::Removed}});
        host.SendSceneEvent(parts.at(0));
        std::vector<SceneEvent> first;
        std::vector<SceneEvent> second;
        for (int tick = 0; tick < 20; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            clients[0].Update(now, nullptr);
            VehicleSnapshot vehicle = MakeVehicle(5.0f);
            late.Update(now, &vehicle);
            for (SceneEvent& sceneEvent : clients[0].TakeSceneEvents())
            {
                first.push_back(std::move(sceneEvent));
            }
            for (SceneEvent& sceneEvent : late.TakeSceneEvents())
            {
                second.push_back(std::move(sceneEvent));
            }
        }
        Check(parts.size() == 1 && first.size() == 1 && second.size() == 1 && first[0] == parts[0] && second[0] == parts[0],
              "the host's breakable changes reach every playing client once");
    }

    // world vehicles: the host sends 40 (several datagrams), then removes one
    {
        std::vector<WorldVehicleSnapshot> worldVehicles;
        for (int index = 0; index < 40; ++index)
        {
            WorldVehicleSnapshot worldVehicle;
            worldVehicle.objectId = 1000 + index;
            worldVehicle.objectName = std::format("BanditTruck{:02}", index);
            worldVehicle.belong = 1001;
            worldVehicle.team = {std::format("BanditTeam{}", index / 4), "team"};
            worldVehicle.lastDamageSource = {SharedVehicleReference::Kind::Player, index % 3};
            worldVehicle.deathKind = static_cast<std::uint8_t>(index % 3);
            worldVehicle.vehicle = MakeVehicle(static_cast<float>(index));
            worldVehicles.push_back(worldVehicle);
        }
        const auto datagrams = NetworkProtocol::EncodeWorldVehicles(1, 123456, worldVehicles);
        bool allSmall = true;
        bool timed = true;  // each part carries the host's time
        for (const auto& datagram : datagrams)
        {
            allSmall = allSmall && datagram.size() <= NetworkProtocol::MaximumDatagramSize;
            NetworkProtocol::WorldVehiclesPacket decoded;
            timed = timed && DecodePacket(datagram, decoded) && decoded.stateTime == 123456;
        }
        Check(datagrams.size() > 1 && allSmall && timed,
              std::format("40 world vehicles split into {} datagrams of at most {} bytes, each with the host's time",
                          datagrams.size(), NetworkProtocol::MaximumDatagramSize));
        // a NaN goes as 0; a state its decoder refuses (forged) drops its whole datagram: the failure names the vehicle
        // and why
        {
            std::vector<WorldVehicleSnapshot> broken{worldVehicles[0], worldVehicles[1]};
            broken[1].vehicle.linearVelocity.x = std::numeric_limits<float>::quiet_NaN();
            auto brokenDatagrams = NetworkProtocol::EncodeWorldVehicles(2, 123456, broken);
            NetworkProtocol::WorldVehiclesPacket sanitized;
            Check(brokenDatagrams.size() == 1 && DecodePacket(brokenDatagrams[0], sanitized) &&
                      sanitized.worldVehicles.size() == 2 && sanitized.worldVehicles[1].vehicle.linearVelocity.x == 0.0f,
                  "a world vehicle's NaN speed is sent as 0");
            broken[1].vehicle.linearVelocity.x = 12345.5f;  // a value to find in the bytes
            brokenDatagrams = NetworkProtocol::EncodeWorldVehicles(2, 123456, broken);
            const bool forged = brokenDatagrams.size() == 1 &&
                                ForgeFloat(brokenDatagrams[0], 12345.5f, std::numeric_limits<float>::quiet_NaN());
            NetworkProtocol::Message dropped;
            std::string failure;
            const bool decoded = !forged || NetworkProtocol::Decode(brokenDatagrams[0], dropped, &failure);
            Check(!decoded && failure.find("world vehicle 2 of 2 (object 1001)") != std::string::npos &&
                      failure.find("no finite number") != std::string::npos,
                  std::format("a forged NaN speed drops its datagram, and the failure says so: '{}'", failure));
        }
        host.SendWorldVehicles(worldVehicles);
        host.SendWorldVehicleDestroyed(worldVehicles[3].objectId, {SharedVehicleReference::Kind::Player, 1}, 1);
        for (int tick = 0; tick < 2; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
        }
        const auto& received = late.GetWorldVehicles();
        Check(received.size() == 40 && received.at(1017).snapshot.objectName == "BanditTruck17" &&
                  received.at(1017).snapshot.belong == 1001 && received.at(1017).snapshot.vehicle.position.x == 17.0f &&
                  received.at(1017).snapshot.team == VehicleTeam{"BanditTeam4", "team"} &&
                  received.at(1017).snapshot.lastDamageSource ==
                      SharedVehicleReference{SharedVehicleReference::Kind::Player, 2} &&
                  received.at(1017).snapshot.deathKind == 2 && received.at(1015).snapshot.deathKind == 0,
              "client got all 40 world vehicles with name, side, team, damage source, death kind and position");
        worldVehicles[3].vehicle.health = 50.0f;
        host.SendWorldVehicles(worldVehicles);  // later snapshots, from before the death (alive)
        for (int tick = 0; tick < 2; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
        }
        const WorldVehicleSnapshot& dead = late.GetWorldVehicles().at(worldVehicles[3].objectId).snapshot;
        Check(dead.vehicle.health <= 0.0f && dead.deathKind == 1 &&
                  dead.lastDamageSource == SharedVehicleReference{SharedVehicleReference::Kind::Player, 1},
              "a world vehicle's death arrives reliably and stays (a later snapshot from before it does not revive it)");
        Check(!late.GetWorldVehicles().at(1017).spawned, "a world vehicle's states alone are no spawn (no copy from them)");
        {
            // its spawn (reliable) brings its state and look: the copy is made from it
            WorldVehicleSnapshot spawn = worldVehicles[1];
            spawn.objectId = 1200;
            VehicleAppearance spawnLooks;
            spawnLooks.skin = 4;
            host.SendWorldVehicleSpawn(spawn, spawnLooks);
            for (int tick = 0; tick < 2; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                late.Update(now, nullptr);
            }
            const auto found = late.GetWorldVehicles().find(1200);
            Check(found != late.GetWorldVehicles().end() && found->second.spawned &&
                      found->second.snapshot.objectName == "BanditTruck01" && found->second.firstStateTime >= 0.0 &&
                      found->second.appearance.skin == 4 && found->second.appearanceVersion == 1,
                  "a world vehicle's spawn arrives with its state and look");
        }
        {
            // a new vehicle's appearance before its first snapshot: the snapshot is taken, alive
            VehicleAppearance looks;
            looks.skin = 3;
            host.SendWorldVehicleAppearance(1100, looks);
            for (int tick = 0; tick < 2; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                late.Update(now, nullptr);
            }
            WorldVehicleSnapshot newcomer = worldVehicles[0];
            newcomer.objectId = 1100;
            newcomer.vehicle.health = 80.0f;
            host.SendWorldVehicles({newcomer});
            for (int tick = 0; tick < 2; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                late.Update(now, nullptr);
            }
            const auto found = late.GetWorldVehicles().find(1100);
            Check(found != late.GetWorldVehicles().end() && found->second.snapshot.vehicle.health == 80.0f &&
                      !found->second.destroyed && found->second.appearanceVersion > 0,
                  "a world vehicle whose appearance came before its first snapshot is taken alive");
        }
        host.SendWorldVehicleRemoved(1005);
        // a death that deletes the vehicle: its death and its removal in one tick
        host.SendWorldVehicleDestroyed(1100, {SharedVehicleReference::Kind::Player, 2}, 1);
        host.SendWorldVehicleRemoved(1100);
        for (int tick = 0; tick < 2; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
        }
        const std::vector<RemovedWorldVehicle> removed = late.TakeRemovedWorldVehicles();
        Check(removed.size() == 2 && removed[0].objectId == 1005 && late.GetWorldVehicles().count(1005) == 0,
              "client got the removal");
        Check(removed.size() == 2 && removed[1].objectId == 1100 && removed[1].death && removed[1].death->deathKind == 1 &&
                  removed[1].death->lastDamageSource.id == 2 && late.GetWorldVehicles().count(1100) == 0,
              "a death and a removal in one tick: the removal carries the death");
        host.SendWorldVehicles({worldVehicles[5]});  // a state of 1005 read before its removal, arriving after it
        for (int tick = 0; tick < 2; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
        }
        Check(late.GetWorldVehicles().count(1005) == 0, "a state arriving after a world vehicle's removal brings it not back");
        const ClientSyncInspector lateInspector(late);
        Check(!lateInspector.ExplainMissingVehicle({SharedVehicleReference::Kind::World, 1005}),
              "a hit by a world vehicle the host removed before the client took it is no desync");
    }

    // physics moves: the host's chests' moves of one update (several datagrams), to every playing
    // client at once, numbered
    {
        std::vector<PhysicsMove> moves;
        for (int index = 0; index < 50; ++index)
        {
            moves.push_back({PhysicsMove::Kind::Chest, 2000 + index, {3355.0f + index, 368.5f, 3322.0f},
                             {0.0f, 0.7071f, 0.0f, 0.7071f}, {0.5f, 6.0f - index, -0.25f}, {0.0f, 1.5f, 0.0f},
                             index % 10 != 9});
        }
        const auto datagrams = NetworkProtocol::EncodePhysicsMoves(3, 0, moves);
        bool allSmall = true;
        bool roundTrip = true;
        std::size_t decodedCount = 0;
        for (const auto& datagram : datagrams)
        {
            allSmall = allSmall && datagram.size() <= NetworkProtocol::MaximumDatagramSize;
            NetworkProtocol::PhysicsMovesPacket decoded;
            roundTrip = roundTrip && DecodePacket(datagram, decoded) && decoded.sequence == 3;
            for (const PhysicsMove& move : decoded.physicsMoves)
            {
                const PhysicsMove& sent = moves[decodedCount++];
                roundTrip = roundTrip && move.serverObjectId == sent.serverObjectId && move.position.x == sent.position.x &&
                            move.rotation.w == sent.rotation.w && move.linearVelocity.y == sent.linearVelocity.y &&
                            move.angularVelocity.y == sent.angularVelocity.y && move.moving == sent.moving;
            }
        }
        Check(datagrams.size() > 1 && allSmall && roundTrip && decodedCount == moves.size(),
              std::format("50 physics moves split into {} datagrams of at most {} bytes, decoded as sent",
                          datagrams.size(), NetworkProtocol::MaximumDatagramSize));
        const std::uint32_t first = host.SendPhysicsMoves(moves);
        const std::uint32_t second = host.SendPhysicsMoves({moves[9]});
        for (int tick = 0; tick < 2; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
        }
        const std::vector<ReceivedPhysicsMove> received = late.TakePhysicsMoves(PhysicsMove::Kind::Chest);
        Check(first != 0 && second == first + 1 && received.size() == 51 && received[17].sequence == first &&
                  received[17].move.serverObjectId == 2017 && !received[9].move.moving && received.back().sequence == second &&
                  late.TakePhysicsMoves(PhysicsMove::Kind::Chest).empty(),
              "client got the host's physics moves once, with their sequence");
        Check(host.SendPhysicsMoves({}) == 0, "no moves: nothing sent");

        // the debris' moves come in the same stream, taken by kind
        PhysicsMove wheel = moves[3];
        wheel.kind = PhysicsMove::Kind::Debris;
        wheel.serverObjectId = 3100;
        const std::uint32_t mixed = host.SendPhysicsMoves({moves[4], wheel});
        for (int tick = 0; tick < 2; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
        }
        const std::vector<ReceivedPhysicsMove> debrisMoves = late.TakePhysicsMoves(PhysicsMove::Kind::Debris);
        const std::vector<ReceivedPhysicsMove> chestMoves = late.TakePhysicsMoves(PhysicsMove::Kind::Chest);
        Check(debrisMoves.size() == 1 && debrisMoves[0].move.serverObjectId == 3100 &&
                  debrisMoves[0].move.kind == PhysicsMove::Kind::Debris && debrisMoves[0].sequence == mixed &&
                  chestMoves.size() == 1 && chestMoves[0].move.serverObjectId == 2004,
              "a debris move and a chest move in one datagram: each taken by its kind");

        // a boss arm's turn, the newest kind, passes the kind check and keeps its direction
        PhysicsMove arm{PhysicsMove::Kind::BossArm, 344, {0.6f, 0.0f, -0.8f}, {}, {}, {}, true};
        host.SendPhysicsMoves({arm});
        for (int tick = 0; tick < 2; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
        }
        const std::vector<ReceivedPhysicsMove> armMoves = late.TakePhysicsMoves(PhysicsMove::Kind::BossArm);
        Check(armMoves.size() == 1 && armMoves[0].move.serverObjectId == 344 && armMoves[0].move.position.x == 0.6f &&
                  armMoves[0].move.position.z == -0.8f,
              "a boss arm's turn comes as a physics move of its kind");
    }

    // debris: one tick's part losses (a wheel, a gun's splinters) and rests, split into scene
    // events that fit a datagram, decoded as sent
    {
        std::vector<ScenePartLoss> losses;
        for (int index = 0; index < 40; ++index)
        {
            ScenePartLoss& loss = losses.emplace_back();
            loss.vehicle = {index % 2 == 0 ? SharedVehicleReference::Kind::World : SharedVehicleReference::Kind::Player,
                            index % 2 == 0 ? 1000 + index : index % 4};
            loss.kind = index % 5 == 4 ? ScenePartLoss::Kind::BlownOff : ScenePartLoss::Kind::BrokenOff;
            loss.slotName = index % 3 == 0 ? "" : std::string(NetworkProtocol::MaximumSlotNameLength, 'G');
            loss.wheelIndex = index % 3 == 0 ? index % 6 : -1;
            loss.force = 0.25f * static_cast<float>(index);
            for (std::size_t piece = 0; piece < static_cast<std::size_t>(index) % (NetworkProtocol::MaximumLossDebris + 1);
                 ++piece)
            {
                loss.debrisIds.push_back(5000 + index * 10 + static_cast<int>(piece));
            }
        }
        std::vector<SceneDebrisRest> rests;
        for (int index = 0; index < 60; ++index)
        {
            rests.push_back({6000 + index, {3355.2f + index, 368.5f, 3322.0f}, {0.0f, 0.7071f, 0.0f, 0.7071f},
                             static_cast<std::uint32_t>(index * 3)});
        }
        std::vector<std::int32_t> removedPieces;
        for (int index = 0; index < 300; ++index)
        {
            removedPieces.push_back(8000 + index);
        }
        const std::vector<SceneEvent> parts = NetworkProtocol::SplitDebris(losses, rests, removedPieces);
        std::vector<std::int32_t> receivedRemoved;
        bool allSmall = true;
        bool roundTrip = true;
        std::vector<ScenePartLoss> receivedLosses;
        std::vector<SceneDebrisRest> receivedRests;
        for (const SceneEvent& part : parts)
        {
            NetworkProtocol::SceneEventPacket message;
            message.sceneEvent = part;
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            allSmall = allSmall && bytes.size() <= NetworkProtocol::MaximumDatagramSize;
            NetworkProtocol::SceneEventPacket decoded;
            roundTrip = roundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == part &&
                        std::holds_alternative<SceneEvents::Debris>(decoded.sceneEvent);
            receivedLosses.insert(receivedLosses.end(), As<SceneEvents::Debris>(part).partLosses.begin(), As<SceneEvents::Debris>(part).partLosses.end());
            receivedRests.insert(receivedRests.end(), As<SceneEvents::Debris>(part).debrisRests.begin(), As<SceneEvents::Debris>(part).debrisRests.end());
            receivedRemoved.insert(receivedRemoved.end(), As<SceneEvents::Debris>(part).debrisRemoved.begin(),
                                   As<SceneEvents::Debris>(part).debrisRemoved.end());
        }
        Check(parts.size() > 1 && allSmall && roundTrip && receivedLosses == losses && receivedRests == rests &&
                  receivedRemoved == removedPieces,
              std::format("40 part losses, 60 debris rests and 300 removed pieces split into {} SceneEvent parts below {} bytes",
                          parts.size(), NetworkProtocol::MaximumDatagramSize));
        ScenePartLoss many = losses[1];
        many.debrisIds.assign(20, 7000);
        const std::vector<SceneEvent> manyParts = NetworkProtocol::SplitDebris({many}, {});
        Check(manyParts.size() == 1 && As<SceneEvents::Debris>(manyParts[0]).partLosses[0].debrisIds.size() == NetworkProtocol::MaximumLossDebris,
              "a loss with too many pieces: the first ones are sent");
        Check(NetworkProtocol::SplitDebris({}, {}).empty(), "no losses, no rests: no scene event");
        std::vector<SceneBreakableDebris> broken;
        for (int index = 0; index < 30; ++index)
        {
            SceneBreakableDebris& debris = broken.emplace_back();
            debris.objectName = index % 2 == 0 ? std::format("wood_fence{}", 12000 + index)
                                               : std::string(NetworkProtocol::MaximumObjectNameLength, 'F');
            for (std::size_t piece = 0; piece < static_cast<std::size_t>(index) % (NetworkProtocol::MaximumBreakableDebris + 1);
                 ++piece)
            {
                debris.debrisIds.push_back(9000 + index * 40 + static_cast<int>(piece));
            }
        }
        const std::vector<SceneEvent> brokenParts = NetworkProtocol::SplitDebris({}, {}, {}, broken);
        std::vector<SceneBreakableDebris> receivedBroken;
        bool brokenSmall = true;
        bool brokenRoundTrip = true;
        for (const SceneEvent& part : brokenParts)
        {
            NetworkProtocol::SceneEventPacket message;
            message.sceneEvent = part;
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            brokenSmall = brokenSmall && bytes.size() <= NetworkProtocol::MaximumDatagramSize;
            NetworkProtocol::SceneEventPacket decoded;
            brokenRoundTrip = brokenRoundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == part;
            receivedBroken.insert(receivedBroken.end(), As<SceneEvents::Debris>(part).breakableDebris.begin(),
                                  As<SceneEvents::Debris>(part).breakableDebris.end());
        }
        Check(brokenParts.size() > 1 && brokenSmall && brokenRoundTrip && receivedBroken == broken,
              std::format("30 broken breakable objects' pieces split into {} SceneEvent parts, decoded as sent",
                          brokenParts.size()));
        SceneBreakableDebris tooMany{"lamppost22764", std::vector<std::int32_t>(40, 9100)};
        const std::vector<SceneEvent> tooManyParts = NetworkProtocol::SplitDebris({}, {}, {}, {tooMany});
        Check(tooManyParts.size() == 1 &&
                  As<SceneEvents::Debris>(tooManyParts[0]).breakableDebris[0].debrisIds.size() ==
                      NetworkProtocol::MaximumBreakableDebris,
              "a broken object with too many pieces: the first ones are sent");
    }

    // part damage: the host's vehicles' parts (health, groups), split into scene events that fit a
    // datagram - a vehicle with many parts across several - decoded as sent
    {
        std::vector<SceneVehicleDamage> vehicles;
        for (int index = 0; index < 12; ++index)
        {
            SceneVehicleDamage& vehicle = vehicles.emplace_back();
            vehicle.vehicle = {index % 3 == 0 ? SharedVehicleReference::Kind::Player : SharedVehicleReference::Kind::World,
                               index % 3 == 0 ? index % 4 : 2000 + index};
            for (int partIndex = 0; partIndex < 1 + index; ++partIndex)
            {
                ScenePartDamage& part = vehicle.parts.emplace_back();
                part.slotName = partIndex == 0 ? "CHASSIS" : std::string(NetworkProtocol::MaximumSlotNameLength, 'G');
                part.health = partIndex == 0 ? -1.0f : 10.0f * static_cast<float>(partIndex);
                part.repaired = (index + partIndex) % 4 == 0;
                for (std::size_t group = 0; group < static_cast<std::size_t>(partIndex) % (NetworkProtocol::MaximumPartGroups + 1);
                     ++group)
                {
                    part.groups.push_back({5.0f * static_cast<float>(group), static_cast<std::uint8_t>(group % 3)});
                }
            }
        }
        const std::vector<SceneEvent> parts = NetworkProtocol::SplitVehicleDamages(vehicles);
        bool allSmall = true;
        bool roundTrip = true;
        std::map<std::pair<int, std::int32_t>, std::vector<ScenePartDamage>> received;
        for (const SceneEvent& part : parts)
        {
            NetworkProtocol::SceneEventPacket message;
            message.sceneEvent = part;
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            allSmall = allSmall && bytes.size() <= NetworkProtocol::MaximumDatagramSize;
            NetworkProtocol::SceneEventPacket decoded;
            roundTrip = roundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == part &&
                        std::holds_alternative<SceneEvents::VehicleDamages>(decoded.sceneEvent);
            for (const SceneVehicleDamage& vehicle : As<SceneEvents::VehicleDamages>(part).vehicleDamages)
            {
                std::vector<ScenePartDamage>& vehicleParts =
                    received[{static_cast<int>(vehicle.vehicle.kind), vehicle.vehicle.id}];
                vehicleParts.insert(vehicleParts.end(), vehicle.parts.begin(), vehicle.parts.end());
            }
        }
        bool allParts = received.size() == vehicles.size();
        for (const SceneVehicleDamage& vehicle : vehicles)
        {
            allParts = allParts && received[{static_cast<int>(vehicle.vehicle.kind), vehicle.vehicle.id}] == vehicle.parts;
        }
        Check(parts.size() > 1 && allSmall && roundTrip && allParts,
              std::format("the part damage of 12 vehicles split into {} SceneEvent parts below {} bytes",
                          parts.size(), NetworkProtocol::MaximumDatagramSize));
        // a vehicle with only shot wheels has no part to make its entry: it is still sent
        SceneVehicleDamage wheelsOnly;
        wheelsOnly.vehicle = {SharedVehicleReference::Kind::World, 77};
        wheelsOnly.brokenWheels = 0b1010;
        const std::vector<SceneEvent> wheelParts = NetworkProtocol::SplitVehicleDamages({wheelsOnly});
        NetworkProtocol::SceneEventPacket wheelsMessage;
        wheelsMessage.sceneEvent = wheelParts.empty() ? SceneEvent() : wheelParts[0];
        NetworkProtocol::SceneEventPacket wheelsDecoded;
        Check(wheelParts.size() == 1 && DecodePacket(NetworkProtocol::Encode(wheelsMessage), wheelsDecoded) &&
                  As<SceneEvents::VehicleDamages>(wheelsDecoded.sceneEvent).vehicleDamages.size() == 1 && As<SceneEvents::VehicleDamages>(wheelsDecoded.sceneEvent).vehicleDamages[0] == wheelsOnly,
              "a vehicle's shot wheels alone go in a SceneEvent and decode as sent");
        SceneVehicleDamage many = vehicles[1];
        many.parts[0].groups.assign(40, {1.0f, 1});
        const std::vector<SceneEvent> manyParts = NetworkProtocol::SplitVehicleDamages({many});
        Check(manyParts.size() == 1 &&
                  As<SceneEvents::VehicleDamages>(manyParts[0]).vehicleDamages[0].parts[0].groups.size() == NetworkProtocol::MaximumPartGroups,
              "a part with too many groups: the first ones are sent");
        Check(NetworkProtocol::SplitVehicleDamages({}).empty(), "no damage: no scene event");
    }

    // part hits: the host's hits on vehicle parts (hit vectors, damage, decal, source), split into
    // scene events that fit a datagram, decoded as sent and in their order
    {
        std::vector<SceneVehicleHits> vehicles;
        for (int index = 0; index < 9; ++index)
        {
            SceneVehicleHits& vehicle = vehicles.emplace_back();
            vehicle.vehicle = {index % 2 == 0 ? SharedVehicleReference::Kind::Player : SharedVehicleReference::Kind::World,
                               index % 2 == 0 ? index : 3000 + index};
            for (int hitIndex = 0; hitIndex < 4 + index * 5; ++hitIndex)
            {
                ScenePartHit& hit = vehicle.hits.emplace_back();
                hit.slotName = hitIndex % 3 == 0 ? "CHASSIS" : std::string(NetworkProtocol::MaximumSlotNameLength, 'C');
                hit.source = hitIndex % 4 == 0 ? SharedVehicleReference()
                                               : SharedVehicleReference{SharedVehicleReference::Kind::World, 77 + hitIndex};
                for (std::size_t value = 0; value < hit.hit.size(); ++value)
                {
                    hit.hit[value] = static_cast<float>(value) * 0.5f - static_cast<float>(hitIndex);
                }
                hit.amount = hitIndex % 5 == 0 ? 0.0f : 3.25f * static_cast<float>(hitIndex);
                hit.decal = hitIndex % 7;
            }
        }
        const std::vector<SceneEvent> parts = NetworkProtocol::SplitVehicleHits(vehicles);
        bool allSmall = true;
        bool roundTrip = true;
        std::map<std::pair<int, std::int32_t>, std::vector<ScenePartHit>> received;
        for (const SceneEvent& part : parts)
        {
            NetworkProtocol::SceneEventPacket message;
            message.sceneEvent = part;
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            allSmall = allSmall && bytes.size() <= NetworkProtocol::MaximumDatagramSize;
            NetworkProtocol::SceneEventPacket decoded;
            roundTrip = roundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == part &&
                        std::holds_alternative<SceneEvents::VehicleHits>(decoded.sceneEvent);
            for (const SceneVehicleHits& vehicle : As<SceneEvents::VehicleHits>(part).vehicleHits)
            {
                std::vector<ScenePartHit>& vehicleHits = received[{static_cast<int>(vehicle.vehicle.kind), vehicle.vehicle.id}];
                vehicleHits.insert(vehicleHits.end(), vehicle.hits.begin(), vehicle.hits.end());
            }
        }
        bool allHits = received.size() == vehicles.size();
        for (const SceneVehicleHits& vehicle : vehicles)
        {
            allHits = allHits && received[{static_cast<int>(vehicle.vehicle.kind), vehicle.vehicle.id}] == vehicle.hits;
        }
        Check(parts.size() > 1 && allSmall && roundTrip && allHits,
              std::format("the hits on 9 vehicles split into {} SceneEvent parts below {} bytes", parts.size(),
                          NetworkProtocol::MaximumDatagramSize));
        Check(NetworkProtocol::SplitVehicleHits({}).empty(), "no hits: no scene event");
    }

    // quests: the host's quest states (changes, or all of them), split into scene events that fit
    // a datagram, decoded as sent; a story's quest book notes what changed
    {
        std::vector<SceneQuest> quests;
        for (int index = 0; index < 40; ++index)
        {
            SceneQuest& quest = quests.emplace_back();
            quest.questName = index % 4 == 0 ? std::string(NetworkProtocol::MaximumQuestNameLength, 'q')
                                             : std::format("q_town{}", index);
            quest.canBeGiven = index % 2 == 1;
            quest.taken = index % 5 != 0;
            quest.completeStatus = static_cast<SceneQuest::CompleteStatus>(index % 3);
            quest.takeTime = quest.taken ? 0x123456789LL + index : 0;
        }
        const auto checkParts = [&quests](const std::vector<SceneEvent>& parts, std::size_t kind, const char* what)
        {
            bool allSmall = true;
            bool roundTrip = true;
            std::vector<SceneQuest> received;
            for (const SceneEvent& part : parts)
            {
                NetworkProtocol::SceneEventPacket message;
                message.sceneEvent = part;
                const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
                const std::vector<SceneQuest>& partQuests = *QuestsOf(part);
                allSmall = allSmall && bytes.size() <= NetworkProtocol::MaximumDatagramSize &&
                           partQuests.size() <= NetworkProtocol::MaximumSceneQuests;
                NetworkProtocol::SceneEventPacket decoded;
                roundTrip = roundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == part &&
                            decoded.sceneEvent.index() == kind;
                received.insert(received.end(), partQuests.begin(), partQuests.end());
            }
            Check(parts.size() == 3 && allSmall && roundTrip && received == quests,
                  std::format("40 quest states ({}) split into {} SceneEvent parts below {} bytes", what, parts.size(),
                              NetworkProtocol::MaximumDatagramSize));
        };
        checkParts(NetworkProtocol::SplitQuests(quests), SceneEvent(SceneEvents::Quests{}).index(), "changes");
        checkParts(NetworkProtocol::SplitPresentQuests(quests), SceneEvent(SceneEvents::PresentQuests{}).index(), "all");
        checkParts(NetworkProtocol::SplitShareQuests(quests), SceneEvent(SceneEvents::ShareQuests{}).index(), "a share");
        Check(NetworkProtocol::SplitQuests({}).empty() && NetworkProtocol::SplitPresentQuests({}).empty(),
              "no quests: no scene event");
        {
            NetworkProtocol::SceneEventPacket message;
            message.sceneEvent = NetworkProtocol::SplitQuests({quests[1]}).at(0);
            std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            const std::size_t statusAt = bytes.size() - 9;  // flags, status, take time (8)
            bytes[statusAt] = 3;
            NetworkProtocol::SceneEventPacket decoded;
            Check(!DecodePacket(bytes, decoded), "a quest state with an unknown complete status is refused");
        }

        StoryBook book;
        Check(book.Set(quests[1]) && book.Set(quests[2]) && !book.Set(quests[1]) && book.GetCount() == 2,
              "a quest book takes new quests, not the same state again");
        SceneQuest failed = quests[1];  // (complete before)
        failed.completeStatus = SceneQuest::CompleteStatus::Failed;
        Check(book.Set(failed) && book.Find(quests[1].questName) != nullptr &&
                  book.Find(quests[1].questName)->completeStatus == SceneQuest::CompleteStatus::Failed &&
                  book.Find("nothing") == nullptr,
              "a changed state replaces the quest's");
        SceneQuest open = quests[3];  // taken, not complete
        open.completeStatus = SceneQuest::CompleteStatus::NotComplete;
        book.Set(open);
        Check(book.CountOpen() == 1 && book.GetAll().size() == 3, "open quests: taken, neither complete nor failed");
        // the rest of the story: quest items (the whole list), spoken counts, variables
        {
            SceneEvents::QuestItems items;
            for (std::size_t index = 0; index < NetworkProtocol::MaximumQuestItems; ++index)
            {
                items.questItems.push_back(index % 2 == 0 ? std::string(NetworkProtocol::MaximumPrototypeNameLength, 'i')
                                                          : std::format("q_item{}", index));
            }
            std::vector<SceneSpokenCount> spokenCounts;
            for (int index = 0; index < 30; ++index)
            {
                spokenCounts.push_back({index % 3 == 0 ? std::string(NetworkProtocol::MaximumObjectNameLength, 'n')
                                                       : std::format("Npc{}", index),
                                        index * 7 - 20});
            }
            std::vector<SceneStoryVariable> variables;
            for (int index = 0; index < 20; ++index)
            {
                SceneStoryVariable& variable = variables.emplace_back();
                variable.name = index % 4 == 0 ? std::string(NetworkProtocol::MaximumStoryTextLength, 'v')
                                               : std::format("var{}", index);
                variable.type = index % 2 == 0 ? SceneStoryVariable::Type::Text : SceneStoryVariable::Type::Number;
                variable.number = variable.type == SceneStoryVariable::Type::Number ? 0.5f * static_cast<float>(index) : 0.0f;
                variable.text = variable.type == SceneStoryVariable::Type::Text
                                    ? std::string(NetworkProtocol::MaximumStoryTextLength, 't')
                                    : std::string();
            }
            std::vector<SceneEvent> parts{items};
            const std::vector<SceneEvent> spokenParts = NetworkProtocol::SplitSpokenCounts(spokenCounts);
            const std::vector<SceneEvent> variableParts = NetworkProtocol::SplitStoryVariables(variables);
            parts.insert(parts.end(), spokenParts.begin(), spokenParts.end());
            parts.insert(parts.end(), variableParts.begin(), variableParts.end());
            bool allSmall = true;
            bool roundTrip = true;
            std::vector<SceneSpokenCount> receivedSpoken;
            std::vector<SceneStoryVariable> receivedVariables;
            for (const SceneEvent& part : parts)
            {
                NetworkProtocol::SceneEventPacket message;
                message.sceneEvent = part;
                const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
                allSmall = allSmall && bytes.size() <= NetworkProtocol::MaximumDatagramSize;
                NetworkProtocol::SceneEventPacket decoded;
                roundTrip = roundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == part;
                if (const auto* const spoken = std::get_if<SceneEvents::SpokenCounts>(&part))
                {
                    receivedSpoken.insert(receivedSpoken.end(), spoken->spokenCounts.begin(), spoken->spokenCounts.end());
                }
                else if (const auto* const storyVariables = std::get_if<SceneEvents::StoryVariables>(&part))
                {
                    receivedVariables.insert(receivedVariables.end(), storyVariables->storyVariables.begin(), storyVariables->storyVariables.end());
                }
            }
            Check(allSmall && roundTrip && spokenParts.size() == 3 && variableParts.size() == 3 &&
                      receivedSpoken == spokenCounts && receivedVariables == variables,
                  std::format("16 quest items, 30 spoken counts and 20 story variables in {} SceneEvent parts below {} bytes",
                              parts.size(), NetworkProtocol::MaximumDatagramSize));
            Check(NetworkProtocol::SplitSpokenCounts({}).empty() && NetworkProtocol::SplitStoryVariables({}).empty() &&
                      NetworkProtocol::SplitStoryRecords({}).empty(),
                  "no spoken counts, variables or records: no scene event");
        }
        {
            std::vector<SceneStoryRecord> records;
            const std::string longText(NetworkProtocol::MaximumStoryTextLength, 'x');
            for (int index = 0; index < 20; ++index)
            {
                SceneStoryRecord& record = records.emplace_back();
                record.kind = static_cast<SceneStoryRecord::Kind>(index % 5);
                record.text = longText.substr(0, longText.size() - static_cast<std::size_t>(index));
                if (record.kind == SceneStoryRecord::Kind::Book)
                {
                    record.bookText = longText;
                }
                if (record.kind == SceneStoryRecord::Kind::Circle || record.kind == SceneStoryRecord::Kind::Rect)
                {
                    record.values = {1.5f * static_cast<float>(index), -2.0f, 3.25f, 400.0f};
                }
            }
            const std::vector<SceneEvent> parts = NetworkProtocol::SplitStoryRecords(records);
            bool allSmall = true;
            bool roundTrip = true;
            std::vector<SceneStoryRecord> received;
            for (const SceneEvent& part : parts)
            {
                NetworkProtocol::SceneEventPacket message;
                message.sceneEvent = part;
                const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
                allSmall = allSmall && bytes.size() <= NetworkProtocol::MaximumDatagramSize;
                NetworkProtocol::SceneEventPacket decoded;
                roundTrip = roundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == part;
                received.insert(received.end(), As<SceneEvents::StoryRecords>(part).storyRecords.begin(), As<SceneEvents::StoryRecords>(part).storyRecords.end());
            }
            Check(allSmall && roundTrip && parts.size() == 3 && received == records,
                  std::format("20 journal and map records of the longest texts in {} SceneEvent parts below {} bytes",
                              parts.size(), NetworkProtocol::MaximumDatagramSize));
        }
        {
            // the host's whole journal as its game saves it (a save's GUI node), compressed
            std::string histories = "<GUI>\n\t<History VScrollPos=\"0.000\">\n\t\t<Records>\n";
            for (int index = 0; index < 200; ++index)
            {
                histories += std::format("\t\t\t<Record TextId=\"r1_History_{:02}\">\n\t\t\t\t<Time GAIParam_Type=\"AIPARAM_ID_LIST\" "
                                         "GAIParam_Value=\"{} 0 10 9 2234\" />\n\t\t\t</Record>\n",
                                         index, index % 24);
            }
            histories += "\t\t</Records>\n\t</History>\n</GUI>\n";
            const std::string books = "<GUI>\n\t<BooksWnd CurBook=\"r1_book_the_mask\">\n\t\t<Books>\n\t\t\t<Book "
                                      "NameId=\"r1_book_the_mask\" TextId=\"r1_book_the_mask_diz\" />\n\t\t</Books>\n\t</BooksWnd>\n</GUI>\n";
            NetworkProtocol::SceneEventPacket message;
            auto& journal = message.sceneEvent.emplace<SceneEvents::Journal>();
            journal.histories = ObjectXmlCodec::Encode(histories);
            journal.books = ObjectXmlCodec::Encode(books);
            NetworkProtocol::SceneEventPacket decoded;
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            const bool roundTrip = DecodePacket(bytes, decoded) && decoded.sceneEvent == message.sceneEvent;
            const SceneEvents::Journal& back = As<SceneEvents::Journal>(decoded.sceneEvent);
            Check(roundTrip && ObjectXmlCodec::Decode(back.histories) == histories && ObjectXmlCodec::Decode(back.books) == books,
                  std::format("a journal of 200 histories and a book survives encode/decode ({} bytes of {} as text)", bytes.size(),
                              histories.size() + books.size()));

            journal.histories.assign(NetworkProtocol::MaximumJournalBytes, 7);
            journal.books.assign(NetworkProtocol::MaximumJournalBytes + 1, 7);
            const bool limits = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                As<SceneEvents::Journal>(decoded.sceneEvent).histories == journal.histories &&
                                As<SceneEvents::Journal>(decoded.sceneEvent).books.empty();
            Check(limits, "a journal list at the limit is carried, one over it is sent empty (the client keeps its own)");
        }
        {
            std::vector<SceneTolerance> tolerances;
            for (int index = 0; index < 300; ++index)
            {
                tolerances.push_back({static_cast<std::int16_t>(1000 + index % 201), static_cast<std::int16_t>(1200 - index / 201),
                                      0.25f * static_cast<float>(index % 13)});
            }
            const std::vector<SceneEvent> parts = NetworkProtocol::SplitTolerances(tolerances, true, 0.5f);
            bool allSmall = true;
            bool roundTrip = true;
            std::vector<SceneTolerance> received;
            for (const SceneEvent& part : parts)
            {
                NetworkProtocol::SceneEventPacket message;
                message.sceneEvent = part;
                const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
                allSmall = allSmall && bytes.size() <= NetworkProtocol::MaximumDatagramSize;
                NetworkProtocol::SceneEventPacket decoded;
                roundTrip = roundTrip && DecodePacket(bytes, decoded) && decoded.sceneEvent == part;
                received.insert(received.end(), As<SceneEvents::Relations>(part).tolerances.begin(), As<SceneEvents::Relations>(part).tolerances.end());
            }
            Check(allSmall && roundTrip && parts.size() == 3 && received == tolerances && As<SceneEvents::Relations>(parts[0]).relationsReset &&
                      As<SceneEvents::Relations>(parts[0]).relationsBase == 0.5f && !As<SceneEvents::Relations>(parts[1]).relationsReset && !As<SceneEvents::Relations>(parts[2]).relationsReset,
                  std::format("300 sides' tolerances in {} SceneEvent parts below {} bytes, the first resetting the rest",
                              parts.size(), NetworkProtocol::MaximumDatagramSize));
            const std::vector<SceneEvent> none = NetworkProtocol::SplitTolerances({}, true, 1.0f);
            Check(NetworkProtocol::SplitTolerances({}).empty() && none.size() == 1 && As<SceneEvents::Relations>(none[0]).relationsReset &&
                      As<SceneEvents::Relations>(none[0]).tolerances.empty(),
                  "no changed tolerance: no part; all of them at their base: one resetting part");
        }
        {
            // a member's talk: its start, lines and end to the others
            NetworkProtocol::SceneEventPacket message;
            message.sceneEvent.emplace<SceneEvents::DialogLine>();
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine = {SceneDialogLine::Action::Line, 2, "Botanik", "Botanik_hellodlg0"};
            NetworkProtocol::SceneEventPacket decoded;
            const bool lineRoundTrip = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                       decoded.sceneEvent == message.sceneEvent;
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine = {SceneDialogLine::Action::End, 0, "Barman", ""};
            const bool endRoundTrip = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                      decoded.sceneEvent == message.sceneEvent;
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine = {SceneDialogLine::Action::Hover, 2, "Botanik", "Botanik_quest_take", 3};
            const bool hoverRoundTrip = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                        decoded.sceneEvent == message.sceneEvent;
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine = {SceneDialogLine::Action::Hover, 2, "Botanik", "", -1};
            const bool noHoverRoundTrip = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                          As<SceneEvents::DialogLine>(decoded.sceneEvent).dialogLine.replyIndex == -1;
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine = {SceneDialogLine::Action::Line, 2, "Botanik", ""};
            const bool noReplyRefused = !DecodePacket(NetworkProtocol::Encode(message), decoded);
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine = {SceneDialogLine::Action::Start, 2, "", ""};
            const bool noNpcRefused = !DecodePacket(NetworkProtocol::Encode(message), decoded);
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine = {SceneDialogLine::Action::Start, 2, "Botanik", ""};
            std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            bytes[4 + 1 + 1 + 4 + 4] = 0xFF;  // magic, version, type, stream, sequence, then the kind
            const bool otherKindRefused = !DecodePacket(bytes, decoded);
            // the host's content: the npc's line, the replies offered, the job list's lines
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine = {SceneDialogLine::Action::Start, 2, "Barman"};
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine.jobTalk = true;
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine.npcLine = "Dynamic00";
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine.replies = {"EndDlg2", "Dlg_pl_000020"};
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine.jobLines = {{4711, "Dynamic00_Destroy01"}};
            const bool contentRoundTrip = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                          decoded.sceneEvent == message.sceneEvent;
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine.npcLine.clear();
            const bool noFirstLineRefused = !DecodePacket(NetworkProtocol::Encode(message), decoded);
            As<SceneEvents::DialogLine>(message.sceneEvent).dialogLine = {SceneDialogLine::Action::Line, 2, "Barman", "Dynamic00_Destroy01"};
            const bool noAnswerRoundTrip = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                           decoded.sceneEvent == message.sceneEvent;
            Check(contentRoundTrip && noFirstLineRefused && noAnswerRoundTrip,
                  "SceneEvent DialogLine carries the host's content (the npc's line, replies, job lines); a start "
                  "without the npc's first line is refused, a pick without an answer is not");
            Check(lineRoundTrip && endRoundTrip && noReplyRefused && noNpcRefused && otherKindRefused,
                  "SceneEvent DialogLine survives encode/decode; a line without its reply, a talk without its npc "
                  "or a kind this protocol leaves out is refused");
            Check(hoverRoundTrip && noHoverRoundTrip,
                  "SceneEvent DialogLine Hover survives encode/decode with the line's index, also none (-1)");
        }
        {
            // the host's town jobs: made, changed, all of them at a spawn
            SceneTownJob reach;
            reach.serverQuestId = 4711;
            reach.type = 3;
            reach.reward = 1500;
            reach.hirerName = "TheTown";
            reach.targetName = "OtherTown";
            SceneTownJob destroy;
            destroy.serverQuestId = 4712;
            destroy.type = 4;
            destroy.status = 1;
            destroy.reward = 3000;
            destroy.hirerName = "TheTown";
            destroy.targetVehicle = {SharedVehicleReference::Kind::World, 812};
            destroy.takerId = 2;
            destroy.huntTime = 42.5f;
            SceneTownJob hunt;
            hunt.serverQuestId = 4713;
            hunt.type = 4;
            hunt.hirerName = "TheTown";
            hunt.targetPlayerTruck = true;
            NetworkProtocol::SceneEventPacket message;
            message.sceneEvent.emplace<SceneEvents::TownJobs>();
            As<SceneEvents::TownJobs>(message.sceneEvent).townJobs = {reach, destroy, hunt};
            NetworkProtocol::SceneEventPacket decoded;
            const bool changedRoundTrip = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                          decoded.sceneEvent == message.sceneEvent;
            As<SceneEvents::TownJobs>(message.sceneEvent).townJobsAll = true;
            As<SceneEvents::TownJobs>(message.sceneEvent).townJobsComplete = true;
            const bool allRoundTrip = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                      decoded.sceneEvent == message.sceneEvent;
            As<SceneEvents::TownJobs>(message.sceneEvent).townJobs[0].status = 5;
            const bool badStatusRefused = !DecodePacket(NetworkProtocol::Encode(message), decoded);
            Check(changedRoundTrip && allRoundTrip && badStatusRefused,
                  "SceneEvent TownJobs survives encode/decode (a town, a vehicle or the player truck as the target, a hunt's time); an "
                  "unknown status is refused");

            std::vector<SceneTownJob> jobs(20, destroy);
            for (SceneTownJob& job : jobs)
            {
                job.hirerName.assign(NetworkProtocol::MaximumObjectNameLength, 'h');
                job.targetName.assign(NetworkProtocol::MaximumObjectNameLength, 't');
            }
            const std::vector<SceneEvent> parts = NetworkProtocol::SplitTownJobs(jobs, true);
            bool partsFit = parts.size() == (jobs.size() + NetworkProtocol::MaximumSceneTownJobs - 1) /
                                                NetworkProtocol::MaximumSceneTownJobs;
            std::size_t count = 0;
            for (std::size_t index = 0; index < parts.size(); ++index)
            {
                message.sceneEvent = parts[index];
                partsFit = partsFit && NetworkProtocol::Encode(message).size() <= NetworkProtocol::MaximumDatagramSize &&
                           As<SceneEvents::TownJobs>(parts[index]).townJobsAll && As<SceneEvents::TownJobs>(parts[index]).townJobsComplete == (index + 1 == parts.size());
                count += As<SceneEvents::TownJobs>(parts[index]).townJobs.size();
            }
            const std::vector<SceneEvent> none = NetworkProtocol::SplitTownJobs({}, true);
            Check(partsFit && count == jobs.size() && NetworkProtocol::SplitTownJobs({}, false).empty() &&
                      none.size() == 1 && As<SceneEvents::TownJobs>(none[0]).townJobsAll && As<SceneEvents::TownJobs>(none[0]).townJobsComplete,
                  std::format("20 town jobs in {} SceneEvent parts below {} bytes, the last completing them; no job: "
                              "one completing part for all, none for the changed",
                              parts.size(), NetworkProtocol::MaximumDatagramSize));
        }
        {
            // the host's script asked the travel prompt: the clients' script gets its answers
            NetworkProtocol::SceneEventPacket message;
            As<SceneEvents::Script>(message.sceneEvent).triggerName = "triggerExitToMap11";
            As<SceneEvents::Script>(message.sceneEvent).vehicles = {"FirstB_vehicle_0"};
            As<SceneEvents::Script>(message.sceneEvent).messageBoxAnswers = {1, 2, -1};
            As<SceneEvents::Script>(message.sceneEvent).personalRun = true;
            NetworkProtocol::SceneEventPacket decoded;
            const bool answersRoundTrip = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                          decoded.sceneEvent == message.sceneEvent;
            As<SceneEvents::Script>(message.sceneEvent).messageBoxAnswers.assign(NetworkProtocol::MaximumMessageBoxAnswers + 3, 1);
            const bool capped = DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                                As<SceneEvents::Script>(decoded.sceneEvent).messageBoxAnswers.size() == NetworkProtocol::MaximumMessageBoxAnswers;
            Check(answersRoundTrip && capped,
                  "SceneEvent Script's message box answers (1, 2, -1) and its personal run survive encode/decode; at most "
                  "16 answers are sent");
        }
        {
            const SceneStoryRecord history{SceneStoryRecord::Kind::History, "r2_Before_Axel_00", "", {}};
            const SceneStoryRecord rect{SceneStoryRecord::Kind::Rect, "r2m1", "", {0.0f, 0.0f, 100.0f, 50.0f}};
            StoryBook records;
            Check(records.AddRecord(history) && !records.AddRecord(history) && records.HasRecord(history) &&
                      records.AddRecord(rect) && records.GetRecords().size() == 2 && records.GetRecords()[1] == rect,
                  "a story book's records: in their order, an equal one kept once");
            for (std::size_t index = records.GetRecords().size(); index < StoryBook::MaximumRecords; ++index)
            {
                records.AddRecord({SceneStoryRecord::Kind::KnownLevel, "level" + std::to_string(index), "", {}});
            }
            Check(records.GetRecords().size() == StoryBook::MaximumRecords &&
                      !records.AddRecord({SceneStoryRecord::Kind::KnownLevel, "one too many", "", {}}),
                  "a full story book keeps no more records");
            records.Clear();
            Check(records.GetRecords().empty(), "a cleared story book has no records");
        }
        Check(book.SetQuestItems({"q_Disk1"}) && !book.SetQuestItems({"q_Disk1"}) &&
                  book.SetQuestItems({"q_Disk1", "q_Disk1"}) && book.GetQuestItems().size() == 2,
              "a story book's quest items: the whole list, a second of a kind counts");
        Check(book.GetSpokenCount("Lisa") == 0 && book.SetSpokenCount({"Lisa", 1}) && !book.SetSpokenCount({"Lisa", 1}) &&
                  book.GetSpokenCount("Lisa") == 1 && book.GetSpokenCounts().size() == 1,
              "a story book's spoken counts: 0 until set, a change noted once");
        const SceneStoryVariable gonka{"Gonka", SceneStoryVariable::Type::Number, 1.0f, ""};
        Check(book.SetVariable(gonka) && !book.SetVariable(gonka) && book.FindVariable("Gonka") != nullptr &&
                  book.FindVariable("Gonka")->number == 1.0f && book.FindVariable("Strahovka") == nullptr,
              "a story book's variables: by name, a change noted once");
        StoryManager stories;
        Caravan& booked = stories.AddCaravan(1100);
        booked.Found(NetworkProtocol::ServerPlayerId);
        booked.GetBook().Set(open);
        booked.GetBook().SetVariable(gonka);
        const StoryBook* const bookedBook = &booked.GetBook();
        Check(bookedBook->GetCount() == 1, "a caravan's story book keeps its quests");
        stories.Disband();
        Check(stories.GetCaravans().empty() && stories.FindStory(NetworkProtocol::ServerPlayerId) == nullptr,
              "disbanded: no caravan, no story");
    }

    // appearance: the host decides every truck - a client's own truck's appearance comes from
    // the host (and goes to the others), a client's reports are not taken; a world vehicle's
    // reaches the client; the health the host decides reaches the client
    {
        VehicleAppearance appearance;
        appearance.skin = 2;
        appearance.parts = {{"CABIN", "cabinBug01"}, {"CABIN_SMALL_GUN", "hornet01"}};
        for (int tick = 0; tick < 3; ++tick, now += 0.05)
        {
            VehicleSnapshot vehicle = MakeVehicle(5.0f);
            late.Update(now, &vehicle);
            host.Update(now, nullptr);
        }
        host.SharePuppetAppearance(late.GetLocalPlayerId(), appearance);  // its puppet's, as the host has it
        host.SendWorldVehicleAppearance(1017, appearance);
        host.SetPlayerHealth(late.GetLocalPlayerId(), 700.0f, 0.0f, {80.0f, {{3, 10}}});
        host.SetPlayerHealth(late.GetLocalPlayerId(), 737.0f, 25.0f, {64.5f, {{2, 10}, {0, 40}}});
        for (int tick = 0; tick < 2; ++tick, now += 0.05)
        {
            VehicleSnapshot vehicle = MakeVehicle(5.0f);
            host.Update(now, nullptr);
            late.Update(now, &vehicle);
        }
        const RemotePlayer& lateOnServer = host.GetRemotePlayers().at(late.GetLocalPlayerId());
        Check(lateOnServer.appearanceVersion == 0 && lateOnServer.puppetAppearance == appearance,
              "the host takes no appearance from the client: its truck's is the host's");
        const unsigned ownVersion = late.GetOwnAppearanceVersion();  // (its spawn's came first)
        Check(late.GetOwnAppearance() != nullptr && *late.GetOwnAppearance() == appearance && ownVersion > 0,
              "the client gets its own truck's appearance from the host (skin, 2 parts)");
        const RemoteWorldVehicle& worldOnClient = late.GetWorldVehicles().at(1017);
        Check(worldOnClient.appearanceVersion == 1 && worldOnClient.appearance.parts[1].prototypeName == "hornet01",
              "client got the world vehicle's appearance");
        host.SharePuppetAppearance(late.GetLocalPlayerId(), appearance);  // the same again: no new version
        for (int tick = 0; tick < 2; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
        }
        Check(late.GetOwnAppearanceVersion() == ownVersion, "an unchanged appearance does not count as a change");
        {
            // the truck's type, fuel and shells are the host's record (its spawn's, its puppet's),
            // whatever the client's States say
            VehicleSnapshot vehicle = MakeVehicle(5.0f);
            vehicle.prototypeName = "Belaz01";
            vehicle.fuel = 999.0f;
            vehicle.weaponsAmmunition = {{99, 999}, {99, 999}};
            for (int tick = 0; tick < 2; ++tick, now += 0.05)
            {
                late.Update(now, &vehicle);
                host.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
            Check(host.GetRemotePlayers().at(late.GetLocalPlayerId()).vehicle.prototypeName == "Ural01" &&
                      clients[0].GetRemotePlayers().at(late.GetLocalPlayerId()).vehicle.prototypeName == "Ural01",
                  "a client's truck type is the host's, not what its States say");
            const VehicleSnapshot& relayedOnClient = clients[0].GetRemotePlayers().at(late.GetLocalPlayerId()).vehicle;
            const VehicleSnapshot& storedOnServer = host.GetRemotePlayers().at(late.GetLocalPlayerId()).vehicle;
            Check(relayedOnClient.fuel == 64.5f && relayedOnClient.weaponsAmmunition.size() == 2 &&
                      relayedOnClient.weaponsAmmunition[1].shellsInPool == 40 && storedOnServer.fuel == 64.5f &&
                      storedOnServer.weaponsAmmunition[0].shellsInCharge == 2,
                  "a client's fuel and shells are the host's count, not what its States say");
            host.SetPlayerTruck(late.GetLocalPlayerId(), "Belaz01", appearance);  // a truck trade the host checked
            for (int tick = 0; tick < 2; ++tick, now += 0.05)
            {
                late.Update(now, &vehicle);
                host.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
            Check(host.GetRemotePlayers().at(late.GetLocalPlayerId()).vehicle.prototypeName == "Belaz01" &&
                      clients[0].GetRemotePlayers().at(late.GetLocalPlayerId()).vehicle.prototypeName == "Belaz01",
                  "a truck trade the host checked changes it");
        }
        {
            auto countAppearances = [](const NetworkAddress& address) {
                std::size_t count = 0;
                for (const Datagram& datagram : network[address])
                {
                    NetworkProtocol::Message message;
                    count += NetworkProtocol::Decode(datagram.bytes, message) &&
                             NetworkProtocol::GetType(message) == NetworkProtocol::MessageType::Appearance;
                }
                return count;
            };
            // the host's puppet of that client's truck has it (VehiclesManager shares it)
            auto runAppearances = [&](int ticks, const VehicleAppearance& worldAppearance) {
                std::size_t sent = 0;
                for (int tick = 0; tick < ticks; ++tick, now += 0.05)
                {
                    VehicleSnapshot vehicle = MakeVehicle(5.0f);
                    host.Update(now, nullptr);
                    host.SendWorldVehicleAppearance(1017, worldAppearance);  // read again every tick
                    host.SharePuppetAppearance(late.GetLocalPlayerId(), appearance);
                    sent += countAppearances(lateTransport.address) + countAppearances(serverAddress);
                    late.Update(now, &vehicle);
                    clients[0].Update(now, nullptr);
                }
                return sent;
            };
            runAppearances(5, appearance);  // the other client's datagrams waiting since
            Check(clients[0].GetRemotePlayers().count(late.GetLocalPlayerId()) == 1 &&
                      clients[0].GetRemotePlayers().at(late.GetLocalPlayerId()).appearance == appearance,
                  "the host sends its puppet's appearance of the client's truck to the other client");
            Check(runAppearances(60, appearance) == 0, "acknowledged, unchanged appearances are not sent again (3 s)");
            VehicleAppearance changed = appearance;
            changed.skin = 5;
            offline[serverAddress] = true;  // the host's datagrams are lost for a while
            runAppearances(10, changed);
            offline[serverAddress] = false;
            runAppearances(10, changed);
            Check(late.GetWorldVehicles().at(1017).appearance.skin == 5 && late.GetWorldVehicles().at(1017).appearanceVersion == 2,
                  "a changed world vehicle appearance lost on the way is sent again until it arrives");
            runAppearances(10, appearance);  // back as it was, for the checks below
        }
        {
            // a truck that spawns now gets the appearances known: the other clients' trucks, the world vehicles; and
            // every world vehicle spawned, where it is now
            WorldVehicleSnapshot spawned;
            spawned.objectId = 1300;
            spawned.objectName = "Wanderer";
            spawned.vehicle = MakeVehicle(1.0f);
            host.SendWorldVehicleSpawn(spawned, appearance);
            spawned.vehicle = MakeVehicle(30.0f);
            host.SendWorldVehicles({spawned});
            MemoryTransport freshTransport(NetworkAddress{0x7F000001, 50200});
            ClientSession fresh;
            fresh.SetLocalPlayerName("Fresh");
            fresh.Start(serverAddress, freshTransport, [](const std::string&) {});
            bringIn({&fresh, &late, &clients[0]});
            for (int tick = 0; tick < 10; ++tick, now += 0.05)
            {
                VehicleSnapshot vehicle = MakeVehicle(9.0f);
                host.Update(now, nullptr);
                fresh.Update(now, &vehicle);
                vehicle = MakeVehicle(5.0f);
                late.Update(now, &vehicle);
                clients[0].Update(now, nullptr);
            }
            Check(fresh.GetWorldVehicles().count(1017) == 1 && fresh.GetWorldVehicles().at(1017).appearance == appearance &&
                      fresh.GetRemotePlayers().count(late.GetLocalPlayerId()) == 1 &&
                      fresh.GetRemotePlayers().at(late.GetLocalPlayerId()).appearance == appearance,
                  "a truck that spawns later gets the known appearances (another client's truck, a world vehicle)");
            const auto freshSpawned = fresh.GetWorldVehicles().find(1300);
            Check(freshSpawned != fresh.GetWorldVehicles().end() && freshSpawned->second.spawned &&
                      freshSpawned->second.appearance == appearance &&
                      freshSpawned->second.snapshot.vehicle.position.x == MakeVehicle(30.0f).position.x,
                  "a client that comes into the level later gets every world vehicle's spawn, with its last state");
            fresh.Stop();
            for (int tick = 0; tick < 3; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
            InboxOf(host).TakeRemovedPlayers();
        }
        const std::optional<ServerHealthReport>& report = late.GetServerHealthReport();
        Check(report && report->health == 737.0f && report->healing == 25.0f && report->fuel == 64.5f &&
                  report->weaponsAmmunition.size() == 2 && report->weaponsAmmunition[0].shellsInCharge == 2 &&
                  report->weaponsAmmunition[1].shellsInPool == 40,
              "client got the newest health, fuel and shells");
        {
            // PlayerHealth only on a change (the fuel by FuelStep), again until acknowledged
            const PlayerId lateId = late.GetLocalPlayerId();
            auto countHealth = [&]() {
                std::size_t count = 0;
                for (const Datagram& datagram : network[lateTransport.address])
                {
                    NetworkProtocol::Message message;
                    count += NetworkProtocol::Decode(datagram.bytes, message) &&
                             NetworkProtocol::GetType(message) == NetworkProtocol::MessageType::PlayerHealth;
                }
                return count;
            };
            std::size_t sent = 0;
            auto run = [&](int ticks) {
                for (int tick = 0; tick < ticks; ++tick, now += 0.05)
                {
                    host.Update(now, nullptr);
                    sent += countHealth();
                    late.Update(now, nullptr);
                }
            };
            host.SetPlayerHealth(lateId, 600.0f, 25.0f, {50.0f, {{1, 5}}});
            run(10);
            Check(sent == 1 && late.GetServerHealthReport()->health == 600.0f && late.GetServerHealthReport()->fuel == 50.0f,
                  "a changed truck health goes once (acknowledged)");
            sent = 0;
            const unsigned version = late.GetServerHealthVersion();
            for (int tick = 0; tick < 10; ++tick)
            {
                host.SetPlayerHealth(lateId, 600.0f, 25.0f, {50.0f - 0.05f * static_cast<float>(tick), {{1, 5}}});
                run(1);
            }
            Check(sent == 0 && late.GetServerHealthVersion() == version, "nothing is sent while nothing changes (fuel below FuelStep)");
            offline[serverAddress] = true;
            host.SetPlayerHealth(lateId, 590.0f, 25.0f, {49.0f, {{0, 5}}});
            host.Update(now, nullptr);  // lost
            offline[serverAddress] = false;
            late.Update(now, nullptr);
            const bool notYet = late.GetServerHealthReport()->health == 600.0f;
            run(10);
            Check(notYet && late.GetServerHealthReport()->health == 590.0f &&
                      late.GetServerHealthReport()->weaponsAmmunition[0].shellsInCharge == 0 && sent == 1,
                  "a lost one is sent again until acknowledged");
            sent = 0;
            host.SetPlayerHealth(lateId, 590.0f, 25.0f, {48.6f, {{0, 5}}}, 7);  // the fuel moved less than FuelStep
            run(1);
            const bool fuelMoving = sent == 1;  // ... sent for its shot only
            sent = 0;
            host.SetPlayerHealth(lateId, 590.0f, 25.0f, {48.3f, {{0, 5}}}, 7);
            run(1);
            const bool stillMoving = sent == 0;
            host.SetPlayerHealth(lateId, 590.0f, 25.0f, {48.3f, {{0, 5}}}, 7);  // it stands
            run(3);
            Check(fuelMoving && stillMoving && sent == 1 && late.GetServerHealthReport()->fuel == 48.3f &&
                      late.GetServerHealthReport()->lastShot == 7,
                  "a fuel that stands goes exactly (a refuel's price), with the last shot the shells have");
        }
        {
            // the new messages survive encode/decode
            NetworkProtocol::AfkPlayersPacket afkList{7, {2, 3}, true};
            NetworkProtocol::AfkPlayersPacket afkListBack;
            NetworkProtocol::PlayerActivityPacket activityBack;
            Check(DecodePacket(NetworkProtocol::Encode(NetworkProtocol::PlayerActivityPacket{}), activityBack) &&
                      DecodePacket(NetworkProtocol::Encode(afkList), afkListBack) && afkListBack.sequence == 7 &&
                      afkListBack.afkPlayerIds == afkList.afkPlayerIds && afkListBack.protectedTrucks,
                  "PlayerActivity and AfkPlayers survive encode/decode");
            const NetworkProtocol::AdminTruckStatesPacket truckStates{4, {1, 3}, {2}};
            NetworkProtocol::AdminTruckStatesPacket truckStatesBack;
            Check(DecodePacket(NetworkProtocol::Encode(truckStates), truckStatesBack) && truckStatesBack == truckStates,
                  "AdminTruckStates survives encode/decode");
            // messages read at once: only the newest unreliable ones of each sender and stream
            const NetworkAddress a{0x0A000001, 1};
            const NetworkAddress b{0x0A000002, 1};
            std::vector<std::pair<NetworkAddress, NetworkProtocol::Message>> read;
            for (std::uint32_t sequence = 1; sequence <= 3; ++sequence)
            {
                NetworkProtocol::StatePacket state;
                state.playerId = 2;
                state.sequence = sequence;
                read.emplace_back(a, state);
                NetworkProtocol::WorldVehiclesPacket world;
                world.sequence = 10 + sequence / 2;  // 10, 11, 11: the last tick in two parts
                read.emplace_back(a, world);
            }
            NetworkProtocol::StatePacket otherState;
            otherState.playerId = 2;
            otherState.sequence = 1;
            read.emplace_back(b, otherState);  // another sender's
            read.emplace_back(a, NetworkProtocol::OwnInventoryPacket{});  // reliable
            for (std::uint32_t frame = 0; frame < 15; ++frame)
            {
                NetworkProtocol::VoiceFramePacket voice;
                voice.playerId = 3;
                voice.sequence = frame;
                read.emplace_back(a, voice);
            }
            const std::vector<bool> stale = Session::FindStaleMessages(read);
            const std::size_t kept = static_cast<std::size_t>(std::ranges::count(stale, false));
            Check(stale.size() == read.size() && stale[0] && stale[1] && stale[2] && !stale[3] && !stale[4] && !stale[5] &&
                      !stale[6] && !stale[7] && stale[8] && !stale[8 + 5] && kept == 1 + 2 + 1 + 1 + 10,
                  std::format("a stall's messages keep the newest State, WorldVehicles tick and 10 voice frames of each sender, "
                              "every reliable one ({} of {} kept)", kept, read.size()));

            // AFK: no activity for afkSeconds, every game told; back with the next activity
            const PlayerId lateId = late.GetLocalPlayerId();
            std::vector<Session*> games{&host, &late};
            for (ClientSession& client : clients)
            {
                games.push_back(&client);
            }
            const auto runAll = [&](double seconds) {
                for (const double end = now + seconds; now < end; now += 0.05)
                {
                    for (Session* game : games)
                    {
                        game->Update(now, nullptr);
                    }
                }
            };
            host.SetAfkSettings(2.0, 0.0, true);
            late.ReportActivity(now);
            runAll(1.0);
            Check(!host.IsPlayerAfk(lateId), "a player is not AFK before afkSeconds without activity");
            runAll(2.0);
            Check(host.IsPlayerAfk(lateId) && late.IsPlayerAfk(lateId) && clients[0].IsPlayerAfk(lateId) &&
                      late.AreAfkTrucksProtected(),
                  "a player without activity for afkSeconds is AFK, every game is told (its truck protected)");
            late.ReportActivity(now);  // (at once while AFK)
            runAll(0.5);
            Check(!host.IsPlayerAfk(lateId) && !late.IsPlayerAfk(lateId) && !clients[0].IsPlayerAfk(lateId),
                  "an AFK player's next activity brings it back in every game");
            host.SetAfkSettings(15.0 * 60.0, 0.0, false);
            late.ReportActivity(now);  // the others back too
            for (ClientSession& client : clients)
            {
                client.ReportActivity(now);
            }
            runAll(0.5);
            Check(host.GetAfkPlayers().empty(), "every player back");
        }
    }

    // scene events: must arrive, in order, each once - also when datagrams are lost
    {
        auto makeEvent = [](int index) {
            SceneEvent sceneEvent;
            As<SceneEvents::Script>(sceneEvent).triggerName = std::format("ZASADA_{}", index);
            if (index == 2)
            {
                As<SceneEvents::Script>(sceneEvent).vehicles = {"FirstB_vehicle_0", "FirstB_vehicle_1"};
            }
            return sceneEvent;
        };
        {
            NetworkProtocol::SceneEventPacket message;
            message.stream = 77;
            message.sequence = 5;
            message.sceneEvent = makeEvent(2);
            NetworkProtocol::SceneEventPacket decoded;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) && decoded.stream == 77 &&
                      decoded.sequence == 5 && decoded.sceneEvent == makeEvent(2),
                  "SceneEvent message survives encode/decode");
        }
        offline[serverAddress] = true;  // the first one is lost on the way
        host.SendSceneEvent(makeEvent(1));
        host.Update(now, nullptr);
        offline[serverAddress] = false;
        now += 0.05;
        host.SendSceneEvent(makeEvent(2));
        host.SendSceneEvent(makeEvent(3));
        offline[lateTransport.address] = true;  // and the client's acknowledgements too, for a while
        std::vector<SceneEvent> received;
        std::size_t receivedByOtherClient = 0;
        for (int tick = 0; tick < 20; ++tick, now += 0.05)
        {
            if (tick == 10)
            {
                offline[lateTransport.address] = false;
            }
            host.Update(now, nullptr);
            late.Update(now, nullptr);
            clients[0].Update(now, nullptr);
            for (SceneEvent& sceneEvent : late.TakeSceneEvents())
            {
                received.push_back(std::move(sceneEvent));
            }
            receivedByOtherClient += clients[0].TakeSceneEvents().size();
        }
        Check(received.size() == 3 && received[0] == makeEvent(1) && received[1] == makeEvent(2) &&
                  received[2] == makeEvent(3),
              std::format("client got the 3 scene events in order, each once, despite losses ({} received)",
                          received.size()));
        Check(receivedByOtherClient == 3, "every connected client gets them");
        std::size_t datagramsAfterAcknowledged = 0;
        for (int tick = 0; tick < 10; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            datagramsAfterAcknowledged += network[lateTransport.address].size();
            late.Update(now, nullptr);
            clients[0].Update(now, nullptr);
        }
        Check(late.TakeSceneEvents().empty(), "nothing is delivered twice");

        // a scene event the client cannot read (its kind changed on the way) takes its turn and is skipped: the ones
        // after it arrive
        host.SendSceneEvent(makeEvent(5));
        for (Datagram& datagram : network[lateTransport.address])
        {
            NetworkProtocol::SceneEventPacket sent;
            if (DecodePacket(datagram.bytes, sent) && sent.sceneEvent == makeEvent(5))
            {
                datagram.bytes[4 + 1 + 1 + 4 + 4] = 0xFF;  // magic, version, type, stream, sequence, then the kind
            }
        }
        host.SendSceneEvent(makeEvent(6));
        for (int tick = 0; tick < 4; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
            clients[0].Update(now, nullptr);
        }
        const std::vector<SceneEvent> afterSkipped = late.TakeSceneEvents();
        Check(afterSkipped.size() == 1 && afterSkipped[0] == makeEvent(6) && clients[0].TakeSceneEvents().size() == 2,
              "a scene event the client cannot read is skipped, the ones after it arrive");

        // a skip press made before the client's game heard of the cutscene's end is about that cutscene
        int skipPresses = 0;
        host.SetCinematicSkipHandler([&skipPresses](PlayerId) { ++skipPresses; });
        host.SendSceneEvent(SceneEvents::CinematicSkipped{});
        Check(late.RequestCinematicSkip(), "a client's skip press goes out");
        host.Update(now, nullptr);
        Check(skipPresses == 0, "a skip press from before the cutscene's end does not count");
        now += 0.05;
        late.Update(now, nullptr);
        clients[0].Update(now, nullptr);
        late.TakeSceneEvents();
        clients[0].TakeSceneEvents();
        Check(late.RequestCinematicSkip(), "a client's next skip press goes out");
        host.Update(now, nullptr);
        Check(skipPresses == 1, "a skip press from after the cutscene's end counts");
        host.SetCinematicSkipHandler({});

        // the way from the host stalls: its scene events do not reach the client, whose reports still arrive
        std::vector<std::pair<PlayerId, bool>> behindChanges;
        host.SetBehindHandler([&behindChanges](PlayerId playerId, bool behind) { behindChanges.emplace_back(playerId, behind); });
        const PlayerId lateId = late.GetLocalPlayerId();
        offline[serverAddress] = true;
        host.SendSceneEvent(makeEvent(4));
        for (int tick = 0; tick < 60; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
            clients[0].Update(now, nullptr);
        }
        Check(host.IsPlayerBehind(lateId), "a client the host's scene events do not reach is behind");
        offline[serverAddress] = false;
        for (int tick = 0; tick < 40; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
            clients[0].Update(now, nullptr);
        }
        late.TakeSceneEvents();
        clients[0].TakeSceneEvents();
        Check(!host.IsPlayerBehind(lateId), "it catches up once they arrive and it reports them");
        Check(std::ranges::count(behindChanges, std::make_pair(lateId, true)) == 1 &&
                  std::ranges::count(behindChanges, std::make_pair(lateId, false)) == 1,
              "the host is told once that it fell behind and once that it caught up");
        host.SetBehindHandler({});
        Check(datagramsAfterAcknowledged <= 10, "acknowledged scene events are not sent again (only keep-alives)");
    }

    // game time: every second, the newest; weather: only when it changes, again until acknowledged
    {
        {
            NetworkProtocol::GameTimePacket message;
            message.sequence = 9;
            message.gameTime = 0x123456789ABLL;
            NetworkProtocol::GameTimePacket decoded;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) && decoded.sequence == 9 &&
                      decoded.gameTime == 0x123456789ABLL,
                  "GameTime message survives encode/decode");
            NetworkProtocol::GameTimeRequestPacket request;
            request.sequence = 9;
            request.playerId = 3;
            NetworkProtocol::GameTimeRequestPacket requestBack;
            Check(DecodePacket(NetworkProtocol::Encode(request), requestBack) && requestBack.sequence == 9 &&
                      requestBack.playerId == 3,
                  "GameTimeRequest message survives encode/decode");
            NetworkProtocol::WeatherPacket weather;
            weather.sequence = 9;
            weather.weather = 4;
            weather.dayTime = 3;
            NetworkProtocol::WeatherPacket weatherBack;
            Check(DecodePacket(NetworkProtocol::Encode(weather), weatherBack) && weatherBack.sequence == 9 &&
                      weatherBack.weather == 4 && weatherBack.dayTime == 3,
                  "Weather message survives encode/decode");
            weather.dayTime = -1;
            Check(DecodePacket(NetworkProtocol::Encode(weather), weatherBack) && weatherBack.dayTime == -1,
                  "Weather message without a part of the day survives encode/decode");
        }
        auto countMessages = [](const NetworkAddress& address, NetworkProtocol::MessageType type) {
            std::size_t count = 0;
            for (const Datagram& datagram : network[address])
            {
                NetworkProtocol::Message message;
                if (NetworkProtocol::Decode(datagram.bytes, message) && NetworkProtocol::GetType(message) == type)
                {
                    ++count;
                }
            }
            return count;
        };
        auto countWeathers = [&](const NetworkAddress& address) {
            return countMessages(address, NetworkProtocol::MessageType::Weather);
        };
        auto runWeather = [&](std::int32_t weather, int ticks, std::int32_t dayTime = 1) {
            std::size_t weathers = 0;
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                host.SetWeather(weather, dayTime);
                weathers += countWeathers(lateTransport.address);
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
            return weathers;
        };
        host.SendGameTime(0x123456789ABLL, now);
        late.Update(now, nullptr);
        const std::optional<std::int64_t> gameTime = InboxOf(late).TakeServerGameTime();
        Check(gameTime && *gameTime == 0x123456789ABLL && !InboxOf(late).TakeServerGameTime(), "client got the host's game time once");
        {
            // the host's clock: 1 s of game time a tick, then a jump of an hour, then paused 2 s
            std::int64_t serverClock = 0x123456789ABLL;
            auto runGameTime = [&](int ticks, std::int64_t step) {
                std::size_t sent = 0;
                for (int tick = 0; tick < ticks; ++tick, now += 0.05)
                {
                    host.Update(now, nullptr);
                    serverClock += step;
                    host.SendGameTime(serverClock, now);
                    sent += countMessages(lateTransport.address, NetworkProtocol::MessageType::GameTime);
                    late.Update(now, nullptr);
                    clients[0].Update(now, nullptr);
                }
                return sent;
            };
            Check(runGameTime(40, 1000) == 0 && !InboxOf(late).TakeServerGameTime(),
                  "a running game time that was acknowledged is not sent again");
            serverClock += 3600 * 1000;
            offline[lateTransport.address] = true;  // the client is cut off for a while
            const std::size_t sentWhileLost = runGameTime(10, 1000);
            offline[lateTransport.address] = false;
            runGameTime(5, 1000);
            const std::optional<std::int64_t> jumped = InboxOf(late).TakeServerGameTime();
            Check(sentWhileLost == 1 && jumped && *jumped > 0x123456789ABLL + 3600 * 1000,
                  std::format("a jump of the host's clock is sent once ({} times)", sentWhileLost));
            Check(runGameTime(20, 1000) == 0, "after it nothing more");
            runGameTime(40, 0);  // paused 2 s
            Check(runGameTime(3, 1000) == 1 && InboxOf(late).TakeServerGameTime(), "the host's clock running again after a pause is sent once");

            // the host's game tells of its clock's jumps (GameTimeChangedEvent): only those are sent
            host.SetGameTimeChangesReported(true);
            InboxOf(clients[0]).TakeServerGameTime();
            serverClock += 3600 * 1000;
            runGameTime(40, 0);  // paused 2 s
            Check(runGameTime(20, 1000) == 0 && !InboxOf(late).TakeServerGameTime(),
                  "with the jumps reported, what the host sees of its clock is not sent");
            host.ReportGameTimeChange(serverClock);
            Check(runGameTime(20, 1000) == 1 && InboxOf(late).TakeServerGameTime() && InboxOf(clients[0]).TakeServerGameTime(),
                  "a reported jump of the host's clock is sent once to every client");

            // a client's own clock jumped (its cinematic): it asks once, the host's game time arrives
            late.RequestGameTime();
            const std::int64_t askedAt = serverClock;
            std::size_t requests = countMessages(serverAddress, NetworkProtocol::MessageType::GameTimeRequest);
            offline[serverAddress] = true;  // the host is cut off for a while: its answer waits
            for (int tick = 0; tick < 20; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                serverClock += 1000;
                host.SendGameTime(serverClock, now);
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
                requests += countMessages(serverAddress, NetworkProtocol::MessageType::GameTimeRequest);
            }
            offline[serverAddress] = false;
            const std::size_t answers = runGameTime(10, 1000);
            const std::optional<std::int64_t> answered = InboxOf(late).TakeServerGameTime();
            Check(requests == 1 && answers >= 1 && answered && *answered >= askedAt,
                  std::format("a client's request is sent once, the host's game time of then arrives ({} times)", requests));
            requests = 0;
            for (int tick = 0; tick < 20; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                serverClock += 1000;
                host.SendGameTime(serverClock, now);
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
                requests += countMessages(serverAddress, NetworkProtocol::MessageType::GameTimeRequest);
            }
            Check(requests == 0 && !InboxOf(late).TakeServerGameTime(), "after the answer neither asks nor sends again");
            host.SetGameTimeChangesReported(false);
        }

        offline[lateTransport.address] = true;  // the client is cut off for a while
        const std::size_t sentWhileLost = runWeather(3, 10);
        offline[lateTransport.address] = false;
        runWeather(3, 5);
        Check(late.GetServerWeather() == 3 && clients[0].GetServerWeather() == 3 && sentWhileLost == 1,
              std::format("every client got the host's weather, sent once ({} times)", sentWhileLost));
        Check(runWeather(3, 20) == 0, "an unchanged weather is not sent again");
        Check(runWeather(5, 20) == 1 && late.GetServerWeather() == 5, "a changed weather is sent once");
        Check(runWeather(5, 20, 3) == 1 && late.GetServerWeather() == 5 && late.GetServerDayTime() == 3 &&
                  clients[0].GetServerDayTime() == 3,
              "a changed part of the day is sent once, with the weather");
    }

    // ping, admins and money
    {
        const PlayerId lateId = late.GetLocalPlayerId();
        const PlayerId otherId = clients[0].GetLocalPlayerId();
        const auto run = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                VehicleSnapshot lateVehicle = MakeVehicle(300.0f);
                lateVehicle.health = 400.0f;
                late.Update(now, &lateVehicle);
                VehicleSnapshot vehicle = MakeVehicle(200.0f);
                vehicle.health = 300.0f;
                clients[0].Update(now, &vehicle);
            }
        };
        run(25);
        Check(!host.IsSyncInspectorEnabled() && !late.IsSyncInspectorEnabled(), "the sync inspector is off unless the server enables it");
        {
            int present = -1;
            int total = -1;
            late.SetLocationExitWaitHandler([&present, &total](std::uint8_t newPresent, std::uint8_t newTotal)
                                            {
                                                present = newPresent;
                                                total = newTotal;
                                            });
            host.SendLocationExitWait(lateId, 2, 3);
            run(3);
            Check(present == 2 && total == 3, "a player at a level's exit hears how many are there");
            host.SendLocationExitWait(lateId, 0, 0);
            run(3);
            Check(total == 0, "and that it waits no more");
            late.SetLocationExitWaitHandler(nullptr);
        }
        Check(host.GetPing(lateId) && late.GetPing(NetworkProtocol::ServerPlayerId) && !late.GetPing(otherId),
              "the host knows each client's ping, a client the host's");
        Check(!host.IsLocalAdmin() && late.IsLocalAdmin() && clients[0].IsLocalAdmin(),
              "with all-player-admins every client is an admin (Welcome); the host is no player, no admin");
        Check(host.GetHostRolePlayerId() == otherId && clients[0].IsLocalHostRole() && !late.IsLocalHostRole(),
              "the client that hosted the co-op (its key) has the host role (Welcome)");

        NetworkProtocol::AdminCommand setMoney;
        setMoney.target = {SharedVehicleReference::Kind::Player, otherId};
        setMoney.action = NetworkProtocol::AdminAction::SetMoney;
        setMoney.amount = 777.0f;
        late.SendAdminCommand(setMoney);
        offline[serverAddress] = true;  // the host's acknowledgement and its first forward are lost
        run(2);
        offline[serverAddress] = false;
        run(20);
        std::vector<NetworkProtocol::AdminCommand> done = InboxOf(clients[0]).TakeAdminCommands();
        Check(host.GetPlayerMoney(otherId) == 777, "an admin's Set money is the host's record too");
        Check(done.size() == 1 && done[0].adminPlayerId == lateId && done[0].amount == 777.0f &&
                  InboxOf(late).TakeAdminCommands().empty() && InboxOf(host).TakeAdminCommands().empty(),
              "an admin client's command reaches the client it is for once, through the host");

        NetworkProtocol::AdminCommand invincible;
        invincible.target = {SharedVehicleReference::Kind::Player, otherId};
        invincible.action = NetworkProtocol::AdminAction::SetInvincible;
        invincible.amount = 1.0f;
        NetworkProtocol::AdminCommand noCollision;
        noCollision.target = {SharedVehicleReference::Kind::Player, lateId};
        noCollision.action = NetworkProtocol::AdminAction::SetNoCollision;
        noCollision.amount = 1.0f;
        late.SendAdminCommand(invincible);
        late.SendAdminCommand(noCollision);
        run(10);
        Check(host.IsPlayerInvincible(otherId) && late.IsPlayerInvincible(otherId) && clients[0].IsPlayerInvincible(otherId) &&
                  !clients[0].IsPlayerInvincible(lateId) && host.HasPlayerNoCollision(lateId) &&
                  clients[0].HasPlayerNoCollision(lateId) && !late.HasPlayerNoCollision(otherId) &&
                  InboxOf(host).TakeAdminCommands().empty() && InboxOf(clients[0]).TakeAdminCommands().empty() &&
                  InboxOf(late).TakeAdminCommands().empty(),
              "an admin's invincibility and no collision are kept by the host and told to every game (no command runs)");
        invincible.amount = 0.0f;
        noCollision.amount = 0.0f;
        late.SendAdminCommand(invincible);
        late.SendAdminCommand(noCollision);
        run(10);
        Check(host.GetInvinciblePlayers().empty() && late.GetInvinciblePlayers().empty() &&
                  clients[0].GetNoCollisionPlayers().empty() && host.GetNoCollisionPlayers().empty(),
              "... and disabled in every game again");

        NetworkProtocol::AdminCommand repair;
        repair.target = {SharedVehicleReference::Kind::Player, otherId};
        repair.action = NetworkProtocol::AdminAction::Repair;
        repair.amount = 100.0f;
        late.SendAdminCommand(repair);
        NetworkProtocol::AdminCommand teleport;
        teleport.target = {SharedVehicleReference::Kind::Player, lateId};
        teleport.action = NetworkProtocol::AdminAction::Teleport;
        teleport.position = {5.0f, 0.0f, 5.0f};
        late.SendAdminCommand(teleport);
        Check(InboxOf(late).TakeAdminCommands().empty(),
              "an admin's teleport of its own truck goes to the host first (it keeps where the truck may be)");
        run(10);
        done = InboxOf(host).TakeAdminCommands();
        Check(done.size() == 1 && done[0].action == NetworkProtocol::AdminAction::Repair && done[0].GetTargetPlayerId() == otherId &&
                  InboxOf(clients[0]).TakeAdminCommands().empty(),
              "a repair of a client's truck is done by the host (its puppet)");
        done = InboxOf(late).TakeAdminCommands();
        Check(done.size() == 1 && done[0].adminPlayerId == lateId && done[0].position.x == 5.0f,
              "... and comes back from it, to be done in its own game");

        teleport.target = {SharedVehicleReference::Kind::Player, lateId};
        Check(host.SendAdminCommand(teleport), "the server sends its own moves (a building on a truck, a stuck ghost)");
        run(10);
        done = InboxOf(late).TakeAdminCommands();
        Check(done.size() == 1 && done[0].adminPlayerId == NetworkProtocol::ServerPlayerId && done[0].position.x == 5.0f,
              "... the server's teleport of a client's truck reaches that client (the server is no player)");
        clients[0].SendAdminCommand(teleport);
        run(10);
        done = InboxOf(late).TakeAdminCommands();
        Check(done.size() == 1 && done[0].adminPlayerId == otherId && done[0].position.x == 5.0f,
              "an admin's teleport of another client's truck reaches that client");

        NetworkProtocol::AdminCommand spawnBot;
        spawnBot.target = {SharedVehicleReference::Kind::Player, lateId};
        spawnBot.action = NetworkProtocol::AdminAction::SpawnBot;
        spawnBot.position = {1.0f, 2.0f, 3.0f};
        late.SendAdminCommand(spawnBot);
        run(10);
        done = InboxOf(host).TakeAdminCommands();
        Check(done.size() == 1 && done[0].action == NetworkProtocol::AdminAction::SpawnBot &&
                  done[0].adminPlayerId == lateId && InboxOf(late).TakeAdminCommands().empty(),
              "an admin client's bot command reaches the host");

        host.SetAllPlayersAdmins(false);
        late.SendAdminCommand(setMoney);  // it still thinks it is one
        run(10);
        Check(InboxOf(clients[0]).TakeAdminCommands().empty(), "the host refuses a command from a player who is not an admin");
        repair.target = {SharedVehicleReference::Kind::Player, lateId};
        clients[0].SendAdminCommand(repair);
        run(10);
        Check(InboxOf(host).TakeAdminCommands().size() == 1, "the player with the host role stays an admin");
        host.SetAllPlayersAdmins(true);

        host.SetPlayerMoney(lateId, 1234);
        host.AddPlayerMoney(lateId, 100);
        Check(host.GetPlayerMoney(lateId) == 1334, "a level script's money counts in the host's record");
        host.AddPlayerMoney(lateId, -5000);
        Check(host.GetPlayerMoney(lateId) == 0, "the host's record of a player's money stays at 0 or more");
        host.SetPlayerMoney(lateId, 50);
        const NetworkProtocol::MessageType noClientReport = static_cast<NetworkProtocol::MessageType>(28);
        std::vector<std::uint8_t> oldReport = NetworkProtocol::Encode(NetworkProtocol::CinematicSkipPacket{});
        oldReport[5] = static_cast<std::uint8_t>(noClientReport);
        NetworkProtocol::Message oldMessage;
        Check(!NetworkProtocol::Decode(oldReport, oldMessage), "a client's money report (28) is no message");

        // the host gives a client its truck's trunk (co-op save, a new truck): the trunk is the
        // host's, the client only puts it into its truck
        {
            NetworkProtocol::OwnInventoryAppliedPacket message;
            message.sequence = 3;
            NetworkProtocol::OwnInventoryAppliedPacket decoded;
            std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            Check(DecodePacket(bytes, decoded) && decoded.sequence == 3, "OwnInventoryApplied survives encode/decode");
            NetworkProtocol::OwnInventoryAppliedPacket paired;
            paired.sequence = 4;
            for (std::int32_t index = 0; index < static_cast<std::int32_t>(NetworkProtocol::MaximumTrunkObjects); ++index)
            {
                paired.objects.push_back({0x7FFFF000 + index, 0x10000 + index});
            }
            Check(DecodePacket(NetworkProtocol::Encode(paired), decoded) && decoded.objects == paired.objects,
                  "OwnInventoryApplied with a pair for each of the most trunk objects survives encode/decode");
            paired.objects[0].objectId = -1;
            Check(!DecodePacket(NetworkProtocol::Encode(paired), decoded), "an OwnInventoryApplied pair below 0 is not valid");
            NetworkProtocol::Message anyMessage;
            bytes[5] = 74;  // a message type number no message uses
            Check(!NetworkProtocol::Decode(bytes, anyMessage),
                  "the Ack (74) is no message: the transport's reliable messages");
            NetworkProtocol::OwnInventoryPacket inventory;
            inventory.sequence = 3;
            inventory.inventory = {{7, 2}, {8, 1}};
            inventory.objects = {{8, std::vector<std::uint8_t>(220, 5), 0x7FFFFFFF, -1, 3, 1},
                                 {9, std::vector<std::uint8_t>(30, 6), 12, 1}};
            NetworkProtocol::OwnInventoryPacket inventoryBack;
            bytes = NetworkProtocol::Encode(inventory);
            Check(DecodePacket(bytes, inventoryBack) && inventoryBack.inventory == inventory.inventory &&
                      inventoryBack.objects == inventory.objects,
                  "OwnInventory survives encode/decode, its item objects and gadgets serialized with their host ids and "
                  "trunk cells");
            inventory.objects.push_back({9, std::vector<std::uint8_t>(NetworkProtocol::MaximumSerializedPartBytes + 1, 1), 4});
            Check(DecodePacket(NetworkProtocol::Encode(inventory), inventoryBack) && inventoryBack.objects.size() == 3 &&
                      inventoryBack.objects[2].objectId == 4 && inventoryBack.objects[2].serialized.empty(),
                  "an OwnInventory's item object serialized above the limit is still named, without its state");
            bytes[5] = 40;  // a message type number no message uses
            Check(!NetworkProtocol::Decode(bytes, anyMessage), "the client's trunk report (40) is no longer a message");
        }
        const std::vector<NetworkProtocol::InventoryItem> saved{{30, 5}, {31, 1}};
        host.GiveInventory(lateId, saved, {});
        Check(host.IsGivingInventory(lateId), "a given inventory is pending until the client has it");
        offline[serverAddress] = true;  // the first is lost
        run(2);
        offline[serverAddress] = false;
        run(10);
        Check(late.GetOwnInventory() && *late.GetOwnInventory() == saved && host.IsGivingInventory(lateId),
              "the client gets the host's inventory (sent again while unacknowledged)");
        late.AcknowledgeOwnInventory();  // its truck has it now
        offline[lateTransport.address] = true;  // the acknowledgement is lost
        run(2);
        offline[lateTransport.address] = false;
        run(10);
        Check(!late.GetOwnInventory() && !host.IsGivingInventory(lateId), "acknowledged again for the resend");
        std::size_t givenResends = 0;
        for (int tick = 0; tick < 20; ++tick, now += 0.05)
        {
            for (const Datagram& datagram : network[lateTransport.address])
            {
                NetworkProtocol::Message message;
                givenResends += NetworkProtocol::Decode(datagram.bytes, message) &&
                                NetworkProtocol::GetType(message) == NetworkProtocol::MessageType::OwnInventory;
            }
            host.Update(now, nullptr);
            late.Update(now, nullptr);
            clients[0].Update(now, nullptr);
        }
        Check(givenResends == 0, "an acknowledged inventory is not sent again");

        // the inventory window's work: the host checks it and answers each once
        {
            NetworkProtocol::InventoryChangePacket message;
            message.sequence = 2;
            for (std::int32_t index = 0; index < static_cast<std::int32_t>(NetworkProtocol::MaximumReplacedChests); ++index)
            {
                message.inventoryChange.chestIds.push_back(5000 + index);
            }
            for (std::int32_t index = 0; index < static_cast<std::int32_t>(NetworkProtocol::MaximumChangedKinds); ++index)
            {
                message.inventoryChange.trunk.push_back({300 + index, index % 2 == 0 ? 1 + index : -1 - index});
            }
            message.inventoryChange.slots.assign(NetworkProtocol::MaximumChangedSlots,
                                                 {std::string(NetworkProtocol::MaximumObjectNameLength, 's'),
                                                  std::string(NetworkProtocol::MaximumPrototypeNameLength, 'p')});
            message.inventoryChange.slots[1].prototypeName.clear();  // emptied
            message.inventoryChange.windowOpen = true;
            for (std::int32_t index = 0; index < static_cast<std::int32_t>(NetworkProtocol::MaximumTrunkObjects); ++index)
            {
                message.inventoryChange.trunkIn.push_back({0x20000 + index, index % 2 == 0 ? 0x30000 + index : -1});
                message.inventoryChange.trunkOut.push_back({0x40000 + index, -1});
            }
            for (std::size_t index = 0; index < NetworkProtocol::MaximumChangedSlots; ++index)
            {
                message.inventoryChange.slotsTakenOff.push_back({0x50000 + static_cast<std::int32_t>(index), -1});
                message.inventoryChange.slotsPutOn.push_back(index == 1 ? NetworkProtocol::WindowObject{}
                                                                        : NetworkProtocol::WindowObject{0x60000, 0x70000});
            }
            for (std::int32_t index = 0; index < static_cast<std::int32_t>(NetworkProtocol::MaximumTrunkObjects); ++index)
            {
                message.inventoryChange.trunkCells.push_back(
                    {0x20000 + index, index % NetworkProtocol::MaximumTrunkCell, index == 0 ? -1 : index / 16});
            }
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            NetworkProtocol::InventoryChangePacket decoded;
            Check(bytes.size() <= NetworkProtocol::MaximumReliablePartSize && DecodePacket(bytes, decoded) &&
                      decoded.sequence == 2 && decoded.inventoryChange == message.inventoryChange,
                  "the largest InventoryChange, naming each object it moved and every trunk item's cell, survives "
                  "encode/decode");
            NetworkProtocol::InventoryChangePacket outOfGrid = message;
            outOfGrid.inventoryChange.trunkCells[3].column = NetworkProtocol::MaximumTrunkCell + 1;
            Check(!DecodePacket(NetworkProtocol::Encode(outOfGrid), decoded),
                  "an InventoryChange with a trunk cell beyond any trunk's grid is not valid");
            NetworkProtocol::InventoryChangePacket unpaired = message;
            unpaired.inventoryChange.slotsPutOn.pop_back();
            Check(!DecodePacket(NetworkProtocol::Encode(unpaired), decoded),
                  "an InventoryChange without a taken-off and a put-on object for each slot is not valid");
            message.inventoryChange.trunk = {{5, 0}};
            Check(!DecodePacket(NetworkProtocol::Encode(message), decoded),
                  "an InventoryChange with a kind changed by 0 is not valid");
            NetworkProtocol::InventoryChangeResultPacket result;
            result.sequence = 2;
            result.inventoryChangeResult = {false, {{"CABIN_SMALL_GUN", "hornet01"}, {"CABIN_BIG_GUN", ""}}, 7};
            NetworkProtocol::InventoryChangeResultPacket resultBack;
            Check(DecodePacket(NetworkProtocol::Encode(result), resultBack) &&
                      resultBack.inventoryChangeResult == result.inventoryChangeResult,
                  "InventoryChangeResult survives encode/decode");
        }
        NetworkProtocol::InventoryChange first;
        first.chestIds = {71};
        first.trunk = {{12, 2}};
        NetworkProtocol::InventoryChange second;
        second.trunk = {{12, -1}};
        second.windowOpen = true;
        Check(late.RequestInventoryChange(first) && late.RequestInventoryChange(second) && late.HasPendingInventoryChanges(),
              "a client queues its inventory windows");
        run(10);
        std::vector<InventoryChangeRequest> windows = host.TakeInventoryChanges();
        Check(windows.size() == 1 && windows[0].playerId == lateId && windows[0].change == first,
              "the host gets the first window only (one at a time)");
        offline[serverAddress] = true;  // the result waits in the transport until the host is back
        if (!windows.empty())
        {
            host.AnswerInventoryChange(windows[0], {true, {}});
        }
        run(2);
        offline[serverAddress] = false;
        run(10);
        std::vector<NetworkProtocol::InventoryChangeResult> results = late.TakeInventoryChangeResults();
        windows = host.TakeInventoryChanges();
        Check(results.size() == 1 && results[0].accepted && windows.size() == 1 && windows[0].change == second,
              "the result reaches the client once; then the next window goes");
        if (!windows.empty())
        {
            host.AnswerInventoryChange(windows[0], {false, {{"CABIN_SMALL_GUN", "hornet01"}}});
        }
        run(10);
        results = late.TakeInventoryChangeResults();
        Check(results.size() == 1 && !results[0].accepted && results[0].slots.size() == 1 &&
                  !late.HasPendingInventoryChanges() && host.TakeInventoryChanges().empty(),
              "a refusal reaches the client with the host's slots; nothing waits after");

        // town deals: the host checks each workshop service and answers it once
        {
            NetworkProtocol::TownDealPacket message;
            message.sequence = 4;
            message.townDeal.kind = NetworkProtocol::TownDealKind::Recharge;
            message.townDeal.townName = std::string(NetworkProtocol::MaximumObjectNameLength, 't');
            message.townDeal.price = 12345;
            for (std::size_t index = 0; index < NetworkProtocol::MaximumTownDealAmounts; ++index)
            {
                message.townDeal.amounts.push_back({std::string(NetworkProtocol::MaximumSlotNameLength, 's'),
                                                    static_cast<std::int32_t>(index % NetworkProtocol::MaximumWeapons),
                                                    1.5f + static_cast<float>(index)});
            }
            message.townDeal.amounts.back().weaponIndex = -1;
            message.townDeal.storageObjectIds.assign(NetworkProtocol::MaximumDealStorageObjects, 0x7FFFFFFF);
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            NetworkProtocol::TownDealPacket decoded;
            Check(bytes.size() <= NetworkProtocol::MaximumDatagramSize && DecodePacket(bytes, decoded) &&
                      decoded.sequence == 4 && decoded.townDeal == message.townDeal,
                  "the largest TownDeal survives encode/decode below the datagram size");
            NetworkProtocol::TownDealPacket invalid = message;
            invalid.townDeal.townName.clear();
            Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded), "a TownDeal without a town is not valid");
            invalid = message;
            invalid.townDeal.storageObjectIds[0] = -1;
            Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded),
                  "a TownDeal storage object id below 0 is not valid");
            invalid = message;
            invalid.townDeal.soldObjectIds = {5};
            Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded),
                  "a TownDeal other than an Item names no sold objects");
            invalid = message;
            invalid.townDeal.amounts[0].amount = 0.0f;
            Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded), "a TownDeal amount of 0 is not valid");
            invalid = message;
            invalid.townDeal.amounts[0].amount = std::nanf("");
            Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded), "a TownDeal amount NaN is not valid");
            invalid = message;
            invalid.townDeal.amounts.push_back({"CHASSIS", -1, 1.0f});
            Check(DecodePacket(NetworkProtocol::Encode(invalid), decoded) &&
                      decoded.townDeal.amounts.size() == NetworkProtocol::MaximumTownDealAmounts,
                  "a TownDeal with too many amounts is sent with the most it can have");
            NetworkProtocol::TownDealPacket skin;
            skin.sequence = 5;
            skin.townDeal = {NetworkProtocol::TownDealKind::Skin, "town_a", 10, {{"", -1, 1.0f}}, 7};
            Check(DecodePacket(NetworkProtocol::Encode(skin), decoded) && decoded.townDeal == skin.townDeal,
                  "a skin TownDeal survives encode/decode");
            invalid = skin;
            invalid.townDeal.skin = -1;
            Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded), "a skin TownDeal without a skin is not valid");
            NetworkProtocol::TownDealPacket gun;
            gun.sequence = 7;
            gun.townDeal = {NetworkProtocol::TownDealKind::Gun, "town_a", -45, {{"CABIN_SMALL_GUN", -1, 0.25f, 1500, -1}}};
            Check(DecodePacket(NetworkProtocol::Encode(gun), decoded) && decoded.townDeal == gun.townDeal,
                  "a gun TownDeal survives encode/decode (sold in its condition)");
            NetworkProtocol::TownDealPacket items;
            items.sequence = 8;
            items.townDeal = {NetworkProtocol::TownDealKind::Item, "town_a", -30, {}};
            for (std::int32_t index = 0; index < static_cast<std::int32_t>(NetworkProtocol::MaximumTownDealAmounts); ++index)
            {
                items.townDeal.amounts.push_back({"", index, 0.5f, 700, -1});
                items.townDeal.soldObjectIds.push_back(0x7FFFFF00 + index);
            }
            items.townDeal.storageObjectIds.assign(NetworkProtocol::MaximumDealStorageObjects, 0x7FFFFFFF);
            const std::vector<std::uint8_t> itemBytes = NetworkProtocol::Encode(items);
            Check(itemBytes.size() <= NetworkProtocol::MaximumDatagramSize && DecodePacket(itemBytes, decoded) &&
                      decoded.townDeal == items.townDeal,
                  "the largest Item TownDeal survives encode/decode below the datagram size (each item numbered, past "
                  "the weapons' numbers, each sold object named)");
            NetworkProtocol::TownDealPacket bought = items;
            bought.townDeal.boughtObjectIds = std::exchange(bought.townDeal.soldObjectIds, {});
            Check(DecodePacket(NetworkProtocol::Encode(bought), decoded) && decoded.townDeal == bought.townDeal,
                  "an Item TownDeal naming its bought objects survives encode/decode");
            NetworkProtocol::TownDealPacket invalidItems = items;
            invalidItems.townDeal.soldObjectIds[0] = -1;
            Check(!DecodePacket(NetworkProtocol::Encode(invalidItems), decoded),
                  "an Item TownDeal's sold object id below 0 is not valid");
            invalidItems = items;
            invalidItems.townDeal.amounts[0].slotName = "CHASSIS";
            Check(!DecodePacket(NetworkProtocol::Encode(invalidItems), decoded), "an Item TownDeal's amount names no slot");
            invalid = gun;
            invalid.townDeal.amounts[0].soldPrototypeId = -2;
            Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded), "a prototype id below -1 is not valid");
            for (const NetworkProtocol::TownDealKind windowKind :
                 {NetworkProtocol::TownDealKind::Cabin, NetworkProtocol::TownDealKind::Basket,
                  NetworkProtocol::TownDealKind::Truck})
            {
                invalid = gun;
                invalid.townDeal.kind = windowKind;
                Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded),
                      "an exchange window's kind is not valid in a TownDeal (its steps have their own messages)");
            }
            invalid = gun;
            invalid.townDeal.amounts[0].weaponIndex = static_cast<std::int32_t>(NetworkProtocol::MaximumWeapons);
            Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded),
                  "a weapon number past the weapons is not valid in a Gun deal");
            invalid = gun;
            invalid.townDeal.kind = NetworkProtocol::TownDealKind::WindowOpen;
            Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded), "a TownDeal kind after Item is not valid");
            invalid = message;
            invalid.townDeal.skin = 3;
            Check(!DecodePacket(NetworkProtocol::Encode(invalid), decoded),
                  "a skin in another TownDeal is not valid");
            // the exchange window's steps
            NetworkProtocol::TradeWindowOpenPacket open;
            NetworkProtocol::TradeWindowOpenPacket openInvalid;
            NetworkProtocol::TradeWindowOpenPacket openBack;
            open.sequence = 10;
            open.townDeal.kind = NetworkProtocol::TownDealKind::WindowOpen;
            open.townDeal.windowKind = NetworkProtocol::TownDealKind::Basket;
            open.townDeal.townName = "town_a";
            open.townDeal.windowPrototypeId = 1300;
            open.townDeal.storageObjectIds = {4321};
            Check(DecodePacket(NetworkProtocol::Encode(open), openBack) &&
                      openBack.sequence == 10 &&
                      openBack.townDeal == open.townDeal,
                  "TradeWindowOpen survives encode/decode (the host's part named)");
            openInvalid = open;
            openInvalid.townDeal.storageObjectIds.clear();
            Check(DecodePacket(NetworkProtocol::Encode(openInvalid), openBack) && openBack.townDeal == openInvalid.townDeal,
                  "TradeWindowOpen without the host's object (not known) is valid");
            openInvalid = open;
            openInvalid.townDeal.windowKind = NetworkProtocol::TownDealKind::Gun;
            Check(!DecodePacket(NetworkProtocol::Encode(openInvalid), openBack),
                  "TradeWindowOpen of a kind other than Cabin, Basket or Truck is not valid");
            openInvalid = open;
            openInvalid.townDeal.townName.clear();
            Check(!DecodePacket(NetworkProtocol::Encode(openInvalid), openBack), "TradeWindowOpen without a town is not valid");
            openInvalid = open;
            openInvalid.townDeal.windowPrototypeId = -1;
            Check(!DecodePacket(NetworkProtocol::Encode(openInvalid), openBack),
                  "TradeWindowOpen without the part's prototype is not valid");

            NetworkProtocol::TradeWindowMovePacket move;
            NetworkProtocol::TradeWindowMovePacket moveInvalid;
            NetworkProtocol::TradeWindowMovePacket moveBack;
            move.sequence = 11;
            move.townDeal.kind = NetworkProtocol::TownDealKind::WindowMove;
            using Side = NetworkProtocol::TradeWindowSide;
            move.townDeal.moves = {{Side::Player, "BASKET_GUN", 1400, Side::Workshop, "BASKET_GUN", 61},
                                   {Side::Player, "", 700, Side::Workshop, "", 62},
                                   {Side::Workshop, "BASKET_GUN", 1500, Side::Player, "", 63}};
            while (move.townDeal.moves.size() < NetworkProtocol::MaximumTradeWindowMoves)
            {
                move.townDeal.moves.push_back({Side::Player, std::string(NetworkProtocol::MaximumSlotNameLength, 's'),
                                               0x7FFFFFFF, Side::Workshop,
                                               std::string(NetworkProtocol::MaximumSlotNameLength, 't'), 0x7FFFFFFF});
            }
            const std::vector<std::uint8_t> moveBytes = NetworkProtocol::Encode(move);
            Check(moveBytes.size() <= NetworkProtocol::MaximumDatagramSize && DecodePacket(moveBytes, moveBack) &&
                      moveBack.townDeal == move.townDeal,
                  "the largest TradeWindowMove survives encode/decode below the datagram size");
            moveInvalid = move;
            moveInvalid.townDeal.moves.clear();
            Check(!DecodePacket(NetworkProtocol::Encode(moveInvalid), moveBack), "a TradeWindowMove without moves is not valid");
            moveInvalid = move;
            moveInvalid.townDeal.moves[1].objectId = -1;
            Check(!DecodePacket(NetworkProtocol::Encode(moveInvalid), moveBack),
                  "a TradeWindowMove that names no object is not valid");
            moveInvalid = move;
            moveInvalid.townDeal.moves[1].toSide = Side::Player;
            Check(!DecodePacket(NetworkProtocol::Encode(moveInvalid), moveBack),
                  "a TradeWindowMove onto the place it comes from is not valid");
            moveInvalid = move;
            moveInvalid.townDeal.moves[0].prototypeId = -1;
            Check(!DecodePacket(NetworkProtocol::Encode(moveInvalid), moveBack),
                  "a TradeWindowMove without the prototype moved is not valid");

            NetworkProtocol::TradeWindowCancelPacket cancel;
            NetworkProtocol::TradeWindowCancelPacket cancelInvalid;
            NetworkProtocol::TradeWindowCancelPacket cancelBack;
            cancel.sequence = 12;
            cancel.townDeal.kind = NetworkProtocol::TownDealKind::WindowCancel;
            Check(DecodePacket(NetworkProtocol::Encode(cancel), cancelBack) &&
                      cancelBack.sequence == 12 &&
                      cancelBack.townDeal == cancel.townDeal,
                  "TradeWindowCancel survives encode/decode");

            NetworkProtocol::TradeWindowDealPacket deal;
            NetworkProtocol::TradeWindowDealPacket dealInvalid;
            NetworkProtocol::TradeWindowDealPacket dealBack;
            deal.sequence = 13;
            deal.townDeal.kind = NetworkProtocol::TownDealKind::WindowDeal;
            deal.townDeal.windowKind = NetworkProtocol::TownDealKind::Truck;
            deal.townDeal.price = -250;
            deal.townDeal.skin = 3;
            Check(DecodePacket(NetworkProtocol::Encode(deal), dealBack) &&
                      dealBack.townDeal == deal.townDeal,
                  "TradeWindowDeal of a truck survives encode/decode (a negative price, the colour it got)");
            dealInvalid = deal;
            dealInvalid.townDeal.windowKind = NetworkProtocol::TownDealKind::Cabin;
            Check(!DecodePacket(NetworkProtocol::Encode(dealInvalid), dealBack),
                  "a TradeWindowDeal of a cabin with a skin is not valid");
            dealInvalid.townDeal.skin = -1;
            Check(DecodePacket(NetworkProtocol::Encode(dealInvalid), dealBack) && dealBack.townDeal == dealInvalid.townDeal,
                  "a TradeWindowDeal of a cabin survives encode/decode");

            NetworkProtocol::TownDealResultPacket result;
            NetworkProtocol::TownDealResultPacket resultInvalid;
            NetworkProtocol::TownDealResultPacket resultBack;
            result.sequence = 4;
            result.townDealResult = {true, 4321, -40, 7};
            Check(DecodePacket(NetworkProtocol::Encode(result), resultBack) &&
                      resultBack.townDealResult == result.townDealResult,
                  "TownDealResult survives encode/decode");
            result.townDealResult = {false, 5};
            Check(DecodePacket(NetworkProtocol::Encode(result), resultBack) && resultBack.townDealResult == result.townDealResult &&
                      !resultBack.townDealResult.price && resultBack.townDealResult.trunkCount == -1,
                  "a TownDealResult with no price and no trunk count survives encode/decode");
        }
        {
            // the deals as the server's game takes them (its handler)
            std::vector<TownDealRequest> arrivedDeals;
            host.SetTownDealHandler([&arrivedDeals](const TownDealRequest& request) { arrivedDeals.push_back(request); });
            const auto takeDeals = [&arrivedDeals] { return std::exchange(arrivedDeals, {}); };
            NetworkProtocol::TownDeal firstDeal{NetworkProtocol::TownDealKind::Repair, "town_a", 120,
                                                {{"CHASSIS", -1, 60.0f}, {"CABIN", -1, 10.0f}}};
            firstDeal.wholeTruck = true;  // (survives the trip: the deal arrives equal)
            const NetworkProtocol::TownDeal secondDeal{NetworkProtocol::TownDealKind::Refuel, "town_a", 30,
                                                       {{"", -1, 30.0f}}};
            host.SetPlayerMoney(lateId, 1000);
            // (an amount of 0 is one the host's reader refuses: sent, it would keep its number and stall the queue)
            const NetworkProtocol::TownDeal unreadableDeal{NetworkProtocol::TownDealKind::Refuel, "town_a", 30,
                                                           {{"", -1, 0.0f}}};
            Check(!late.RequestTownDeal(unreadableDeal) && !late.HasPendingTownDeals(),
                  "a town deal the protocol does not read is not queued");
            Check(late.RequestTownDeal(firstDeal) && late.RequestTownDeal(secondDeal) && late.HasPendingTownDeals(),
                  "a client queues its town deals");
            run(10);
            std::vector<TownDealRequest> deals = takeDeals();
            Check(deals.size() == 1 && deals[0].playerId == lateId && deals[0].deal == firstDeal,
                  "the host gets the first deal only (one at a time)");
            Check(host.GetPlayerMoney(lateId) == 1000, "a client's money stays the host's while its deals wait");
            offline[serverAddress] = true;  // the result waits in the transport until the host is back
            if (!deals.empty())
            {
                host.SetPlayerMoney(lateId, 880);
                host.AnswerTownDeal(deals[0], {true, 880});
            }
            run(2);
            offline[serverAddress] = false;
            run(10);
            std::vector<NetworkProtocol::TownDealResult> dealResults = late.TakeTownDealResults();
            deals = takeDeals();
            Check(dealResults.size() == 1 && dealResults[0].accepted && dealResults[0].money == 880 &&
                      deals.size() == 1 && deals[0].deal == secondDeal,
                  "the deal's result reaches the client once; then the next deal goes");
            if (!deals.empty())
            {
                host.AnswerTownDeal(deals[0], {false, 880});
            }
            run(10);
            dealResults = late.TakeTownDealResults();
            Check(dealResults.size() == 1 && !dealResults[0].accepted && dealResults[0].money == 880 &&
                      !late.HasPendingTownDeals() && takeDeals().empty(),
                  "a refused deal reaches the client with the money it has; nothing waits after");
            NetworkProtocol::TownDeal openStep;
            openStep.kind = NetworkProtocol::TownDealKind::WindowOpen;
            openStep.windowKind = NetworkProtocol::TownDealKind::Cabin;
            openStep.townName = "town_a";
            openStep.windowPrototypeId = 1200;
            NetworkProtocol::TownDeal moveStep;
            moveStep.kind = NetworkProtocol::TownDealKind::WindowMove;
            moveStep.moves = {{NetworkProtocol::TradeWindowSide::Player, "CABIN_GUN", 1400,
                               NetworkProtocol::TradeWindowSide::Workshop, "CABIN_GUN", 71}};
            Check(late.RequestTownDeal(openStep) && late.RequestTownDeal(moveStep), "a client queues its window's steps");
            run(10);
            deals = takeDeals();
            Check(deals.size() == 1 && deals[0].deal == openStep, "the host gets the window's opening first");
            if (!deals.empty())
            {
                host.AnswerTownDeal(deals[0], {true, 880});
            }
            run(10);
            deals = takeDeals();
            Check(deals.size() == 1 && deals[0].deal == moveStep, "then the window's move, after the opening's result");
            if (!deals.empty())
            {
                host.AnswerTownDeal(deals[0], {true, 880});
            }
            run(10);
            dealResults = late.TakeTownDealResults();
            Check(dealResults.size() == 2 && dealResults[0].accepted && dealResults[1].accepted &&
                      !late.HasPendingTownDeals(),
                  "each window step's result reaches the client");
            Check(host.GetPlayerMoney(lateId) == 880, "the host's record is what its deals' results said");
            host.SetPlayerMoney(lateId, 50);  // as the tests below expect
            host.SetTownDealHandler(nullptr);
        }

        // "take" by chests: the host takes them with the puppet and answers each press once
        {
            NetworkProtocol::TakeChestsResultPacket message;
            message.sequence = 4;
            for (std::int32_t index = 0; index < static_cast<std::int32_t>(NetworkProtocol::MaximumTakenItems); ++index)
            {
                message.takeResult.items.push_back({200 + index, 1 + index});
            }
            message.takeResult.parts.assign(NetworkProtocol::MaximumTakenParts,
                                            {std::string(NetworkProtocol::MaximumObjectNameLength, 's'),
                                             std::string(NetworkProtocol::MaximumPrototypeNameLength, 'p')});
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            NetworkProtocol::TakeChestsResultPacket decoded;
            Check(bytes.size() <= NetworkProtocol::MaximumDatagramSize && DecodePacket(bytes, decoded) &&
                      decoded.sequence == 4 && decoded.takeResult == message.takeResult,
                  "the largest TakeChestsResult survives encode/decode below the datagram size");
            NetworkProtocol::TakeChestsPacket press;
            press.sequence = 5;
            NetworkProtocol::TakeChestsPacket pressBack;
            Check(DecodePacket(NetworkProtocol::Encode(press), pressBack) && pressBack.sequence == 5,
                  "TakeChests survives encode/decode");
        }
        late.RequestTakeChests();
        late.RequestTakeChests();  // pressed again while waiting: dropped
        run(10);
        std::vector<TakeChestsRequest> presses = host.TakeTakeChestsRequests();
        Check(presses.size() == 1 && presses[0].playerId == lateId, "a client's press reaches the host once");
        NetworkProtocol::TakeChestsResult took;
        took.items = {{12, 2}};
        took.parts = {{"CABIN_SMALL_GUN", "hornet01"}};
        offline[serverAddress] = true;  // the answer waits in the transport until the host is back
        host.AnswerTakeChests(presses.at(0), took);
        run(2);
        offline[serverAddress] = false;
        run(10);
        const std::optional<NetworkProtocol::TakeChestsResult> answer = late.TakeTakeChestsResult();
        Check(answer && *answer == took && host.TakeTakeChestsRequests().empty() && !late.TakeTakeChestsResult(),
              "the host's answer reaches the client once, the game takes once");
        late.RequestTakeChests();
        run(10);
        presses = host.TakeTakeChestsRequests();
        NetworkProtocol::TakeChestsResult nothing;
        nothing.openInventory = true;
        if (!presses.empty())
        {
            host.AnswerTakeChests(presses[0], nothing);
        }
        run(10);
        const std::optional<NetworkProtocol::TakeChestsResult> none = late.TakeTakeChestsResult();
        Check(presses.size() == 1 && none && none->openInventory, "nothing taken: the client is told to open its inventory");
    }

    // the radar: every player's radar shows what the host's does (its scripts' upgrades)
    {
        {
            NetworkProtocol::RadarSettingsPacket message;
            message.sequence = 7;
            message.radar = {true, true, false, true, 200.0f};
            NetworkProtocol::RadarSettingsPacket decoded;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) && decoded.sequence == 7 &&
                      decoded.radar == message.radar,
                  "RadarSettings message survives encode/decode");
        }
        const auto runRadar = [&](int ticks) {
            std::size_t sent = 0;
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);  // what it sends, before the clients take it
                for (const NetworkAddress& address : {lateTransport.address, clientTransports[0].address})
                {
                    for (const Datagram& datagram : network[address])
                    {
                        NetworkProtocol::Message message;
                        sent += NetworkProtocol::Decode(datagram.bytes, message) &&
                                NetworkProtocol::GetType(message) == NetworkProtocol::MessageType::RadarSettings;
                    }
                }
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
            return sent;
        };
        const RadarSettings upgraded{true, true, true, true, 200.0f};
        host.SetRadar(upgraded);
        offline[serverAddress] = true;  // the first RadarSettings are lost: sent again
        runRadar(2);
        offline[serverAddress] = false;
        runRadar(10);
        const std::optional<RadarSettings> lateRadar = InboxOf(late).TakeServerRadar();
        const std::optional<RadarSettings> clientRadar = InboxOf(clients[0]).TakeServerRadar();
        Check(lateRadar && *lateRadar == upgraded && clientRadar && *clientRadar == upgraded,
              "every playing client gets the host's radar (sent again while unacknowledged)");
        host.SetRadar(upgraded);
        Check(runRadar(20) == 0 && !InboxOf(late).TakeServerRadar(), "acknowledged, unchanged radar settings are not sent again");
        const RadarSettings reset{true, false, false, false, 100.0f};
        host.SetRadar(reset);
        const std::size_t changes = runRadar(20);
        const std::optional<RadarSettings> lateReset = InboxOf(late).TakeServerRadar();
        Check(changes == 2 && lateReset && *lateReset == reset, "a radar change is sent once to each client");
    }

    // the chat: every player's line reaches every other player, in order, each once
    {
        {
            NetworkProtocol::ChatMessagePacket message;
            message.stream = 77;
            message.sequence = 9;
            message.playerId = 3;
            message.chatText = "hello";
            NetworkProtocol::ChatMessagePacket decoded;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) && decoded.stream == 77 &&
                      decoded.sequence == 9 && decoded.playerId == 3 && decoded.chatText == "hello",
                  "ChatMessage survives encode/decode");
        }
        Check(Session::SanitizeChatText("  @ff00ff00hi|there\x01\n 100%  ") == "ff00ff00hithere 100" &&
                  Session::SanitizeChatText(std::string(300, 'x')).size() ==
                      NetworkProtocol::MaximumChatLength &&
                  Session::SanitizeChatText(" @| ").empty(),
              "chat text loses colour tags, format markers, line breaks, control characters and what is too long");
        const auto runChat = [&](int ticks) {
            std::size_t sent = 0;
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                for (const NetworkAddress& address : {serverAddress, lateTransport.address, clientTransports[0].address})
                {
                    for (const Datagram& datagram : network[address])
                    {
                        NetworkProtocol::Message message;
                        sent += NetworkProtocol::Decode(datagram.bytes, message) &&
                                NetworkProtocol::GetType(message) == NetworkProtocol::MessageType::ChatMessage;
                    }
                }
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
            return sent;
        };
        const PlayerId lateId = late.GetLocalPlayerId();
        Check(late.SendChat("  hello all ") && !late.SendChat(" @ "), "a line is sent, an empty one not");
        offline[lateTransport.address] = true;  // the first ChatMessage is lost: sent again
        runChat(2);
        offline[lateTransport.address] = false;
        runChat(10);
        const std::vector<ChatLine> ownLines = InboxOf(late).TakeChatMessages();
        const std::vector<ChatLine> serverLines = InboxOf(host).TakeChatMessages();
        const std::vector<ChatLine> otherLines = InboxOf(clients[0]).TakeChatMessages();
        Check(ownLines.size() == 1 && ownLines[0].playerId == lateId && ownLines[0].text == "hello all" &&
                  serverLines.size() == 1 && serverLines[0].playerId == lateId && serverLines[0].text == "hello all" &&
                  otherLines.size() == 1 && otherLines[0].playerId == lateId && otherLines[0].text == "hello all",
              "a client's line reaches the host and the other client through it, and its own game");
        clients[0].SendChat("one");
        clients[0].SendChat("two");
        clients[0].SendChat("three");
        offline[serverAddress] = true;  // lost: sent again
        runChat(2);
        offline[serverAddress] = false;
        runChat(10);
        const std::vector<ChatLine> lateLines = InboxOf(late).TakeChatMessages();
        Check(lateLines.size() == 3 && lateLines[0].text == "one" && lateLines[1].text == "two" &&
                  lateLines[2].text == "three" && lateLines[0].playerId == clients[0].GetLocalPlayerId() &&
                  InboxOf(clients[0]).TakeChatMessages().size() == 3 && InboxOf(host).TakeChatMessages().size() == 3,
              "a client's lines reach the others in order, each once (sent again when lost)");
        Check(runChat(20) == 0 && InboxOf(late).TakeChatMessages().empty() && InboxOf(clients[0]).TakeChatMessages().empty(),
              "acknowledged chat lines are not sent again");
        // a client's lines above the host's rate (10 at once, its burst) are dropped there: one client must not flood
        // the others; its own game shows them all
        for (int line = 0; line < 15; ++line)
        {
            clients[0].SendChat(std::format("line {}", line));
        }
        runChat(10);
        const std::vector<ChatLine> floodLines = InboxOf(late).TakeChatMessages();
        Check(floodLines.size() == 10 && floodLines.front().text == "line 0" && floodLines.back().text == "line 9" &&
                  InboxOf(clients[0]).TakeChatMessages().size() == 15 && InboxOf(host).TakeChatMessages().size() == 10,
              std::format("a client's lines above the host's rate are dropped there ({} of 15 relayed)", floodLines.size()));
    }

    // the caravan: the party of the server's players, led by the one with the host role
    {
        {
            NetworkProtocol::CaravanStatePacket message;
            message.sequence = 9;
            message.caravan = {2, 5, {0, 2, 5}};
            NetworkProtocol::CaravanStatePacket decoded;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) && decoded.sequence == 9 &&
                      decoded.caravan == message.caravan,
                  "CaravanState message survives encode/decode");
        }
        {
            Caravan caravan;
            Check(!caravan.Exists() && !caravan.UpdateMembers(std::vector<PlayerId>{0, 1}), "no caravan before it is founded");
            caravan.Found(NetworkProtocol::ServerPlayerId);
            Check(caravan.Exists() && caravan.GetLeader() == 0 && caravan.GetStoryTeller() == 0 &&
                      caravan.GetMembers() == std::vector<PlayerId>{0},
                  "the founder is the only member, leads and tells the story");
            Check(caravan.UpdateMembers(std::vector<PlayerId>{0, 3, 1}) &&
                      caravan.GetMembers() == std::vector<PlayerId>{0, 3, 1} && caravan.GetLeader() == 0,
                  "the server's players join the caravan; the leader stays");
            Check(!caravan.UpdateMembers(std::vector<PlayerId>{1, 0, 3}), "the same players: no change");
            std::vector<std::pair<PlayerId, PlayerId>> added;  // (member, its leader then)
            caravan.SetMemberAddedHandler([&added](StoryWalker& walker, PlayerId playerId)
                                          { added.emplace_back(playerId, static_cast<Caravan&>(walker).GetLeader()); });
            Check(caravan.UpdateMembers(std::vector<PlayerId>{0, 3, 1, 4, 2}) && caravan.UpdateMembers(std::vector<PlayerId>{0, 3, 1}) &&
                      added == std::vector<std::pair<PlayerId, PlayerId>>{{4, 0}, {2, 0}},
                  "each player that joins goes to the member added handler, in its order; leaving ones do not");
            caravan.SetMemberAddedHandler(nullptr);
            Check(caravan.UpdateMembers(std::vector<PlayerId>{0, 1}) && caravan.GetMembers() == std::vector<PlayerId>{0, 1},
                  "a player that left the server leaves the caravan");
            Caravan copy;
            copy.SetState(caravan.GetState());
            Check(copy.GetState() == caravan.GetState(), "a client's copy is the host's caravan");
            copy.SetState({7, 0, {0, 1}});
            Check(!copy.Exists(), "a leader that is no member: no caravan");
            copy.SetState({0, 7, {0, 1}});
            Check(!copy.Exists(), "a story teller that is no member: no caravan");
        }
        {
            Caravan caravan;
            caravan.Found(NetworkProtocol::ServerPlayerId);
            caravan.UpdateMembers(std::vector<PlayerId>{0, 1, 2, 3});
            Check(!caravan.ChooseStoryTeller(0, std::vector<PlayerId>{0, 1, 2, 3}, 5) && caravan.GetStoryTeller() == 0,
                  "the host tells the story while its truck lives");
            Check(caravan.ChooseStoryTeller(0, std::vector<PlayerId>{1, 2, 3}, 5) && caravan.GetStoryTeller() == 3,
                  "the host's truck is destroyed: a living member at random tells it");
            Check(!caravan.ChooseStoryTeller(0, std::vector<PlayerId>{2, 3}, 0) && caravan.GetStoryTeller() == 3,
                  "a living story teller keeps telling it");
            Check(caravan.ChooseStoryTeller(0, std::vector<PlayerId>{1, 2, 9}, 1) && caravan.GetStoryTeller() == 2,
                  "the story teller's truck is destroyed: another living member (not a stranger) takes over");
            Check(!caravan.ChooseStoryTeller(0, std::vector<PlayerId>{}, 1) && caravan.GetStoryTeller() == 2,
                  "nobody lives: the story teller stays");
            Check(caravan.ChooseStoryTeller(0, std::vector<PlayerId>{0, 2}, 1) && caravan.GetStoryTeller() == 0,
                  "the host's truck lives again: the host tells the story again");
            caravan.ChooseStoryTeller(0, std::vector<PlayerId>{3}, 0);
            caravan.UpdateMembers(std::vector<PlayerId>{0, 1});
            Check(caravan.GetStoryTeller() == caravan.GetLeader(), "a story teller that leaves: the leader, until the next choice");
        }
        // the dialogs: one talk at a time per story walker, its starter speaks until it ends (rule C)
        {
            Caravan caravan;
            caravan.Found(NetworkProtocol::ServerPlayerId);
            caravan.UpdateMembers(std::vector<PlayerId>{0, 1, 2});
            Check(caravan.GetSpeaker() == NetworkProtocol::UnassignedPlayerId && caravan.StartDialog(1, "Barman") &&
                      caravan.GetSpeaker() == 1 && caravan.GetSpeakerNpc() == "Barman",
                  "nobody talks: the member who starts a dialog speaks for the caravan");
            Check(!caravan.StartDialog(0, "Mechanic") && !caravan.StartDialog(2, "Barman") && caravan.GetSpeaker() == 1,
                  "another member's dialog waits while one talks (the host's too)");
            Check(caravan.StartDialog(1, "Lisa") && caravan.GetSpeakerNpc() == "Barman",
                  "the speaker's dialog goes on (another npc of it)");
            Check(!caravan.StartDialog(7, "Barman") && !caravan.EndDialog(2) && caravan.GetSpeaker() == 1,
                  "a stranger cannot talk, another member cannot end the speaker's dialog");
            Check(caravan.EndDialog(1) && caravan.GetSpeaker() == NetworkProtocol::UnassignedPlayerId &&
                      caravan.GetSpeakerNpc().empty() && caravan.StartDialog(2, "Barman"),
                  "the dialog ended: the next member may talk");
            caravan.UpdateMembers(std::vector<PlayerId>{0, 1});
            Check(caravan.GetSpeaker() == NetworkProtocol::UnassignedPlayerId && caravan.StartDialog(0, "Barman"),
                  "a speaker that leaves the caravan talks no more");
            caravan.Disband();
            Check(caravan.GetSpeaker() == NetworkProtocol::UnassignedPlayerId, "a disbanded caravan has no speaker");
        }
        // the stories: the caravan's, and the loners' (one player with an own story each)
        {
            Loner loner;
            Check(!loner.Exists() && loner.GetKind() == StoryWalker::Kind::Loner, "no loner before it is founded");
            loner.Found(4);
            Check(loner.Exists() && loner.GetPlayer() == 4 && loner.GetStoryTeller() == 4 &&
                      loner.GetMembers() == std::vector<PlayerId>{4},
                  "a loner is its only member and tells its own story");
            Check(!loner.ChooseStoryTeller(0, std::vector<PlayerId>{0, 1}, 3) && loner.GetStoryTeller() == 4,
                  "a loner's story teller is always its player");

            StoryManager stories;
            std::vector<PlayerId> joined;
            stories.SetMemberAddedHandler([&joined](StoryWalker&, PlayerId playerId) { joined.push_back(playerId); });
            Caravan& first = stories.AddCaravan(1100);
            first.Found(NetworkProtocol::ServerPlayerId);
            Check(stories.UpdateMembers(first, std::vector<PlayerId>{0, 1, 2}) &&
                      first.GetMembers() == std::vector<PlayerId>{0, 1, 2} && stories.FindStory(1) == &first &&
                      stories.FindStory(7) == nullptr,
                  "without loners every player of a caravan follows its story");
            Check(joined == std::vector<PlayerId>{0, 1, 2}, "a caravan the stories made calls their member added handler");
            Caravan& second = stories.AddCaravan(1101);
            second.Found(5);
            Check(stories.GetCaravans().size() == 2 && !stories.UpdateMembers(second, std::vector<PlayerId>{5, 1}) &&
                      second.GetMembers() == std::vector<PlayerId>{5} && stories.FindCaravan(5) == &second &&
                      stories.FindCaravan(1) == &first,
                  "a server's second caravan: a member of the first does not join it");
            Check(first.GetSide() == 1100 && second.GetSide() == 1101, "every caravan is on the side it was made with");
            Check(stories.FoundLoner(2) && !stories.FoundLoner(2), "a player gets one own story");
            Check(first.GetMembers() == std::vector<PlayerId>{0, 1} && stories.FindStory(2) != nullptr &&
                      stories.FindStory(2)->GetKind() == StoryWalker::Kind::Loner &&
                      stories.FindStory(2)->GetSide() == StoryWalker::PlayerSide &&
                      !stories.UpdateMembers(first, std::vector<PlayerId>{0, 1, 2}),
                  "a loner's player leaves its caravan at once and follows its own story");
            Check(stories.RemoveLeftPlayers(std::vector<PlayerId>{0, 5}) && stories.GetLoners().empty() &&
                      stories.FindStory(2) == nullptr && first.GetMembers() == std::vector<PlayerId>{0} &&
                      second.GetMembers() == std::vector<PlayerId>{5},
                  "players that left the server: their loner ends, every caravan loses them");
            stories.Disband();
            Check(stories.GetCaravans().empty() && stories.FindStory(0) == nullptr, "disbanded: no stories");
        }
        const auto runCaravan = [&](int ticks) {
            std::size_t sent = 0;
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);  // what it sends, before the clients take it
                for (const NetworkAddress& address : {lateTransport.address, clientTransports[0].address})
                {
                    for (const Datagram& datagram : network[address])
                    {
                        NetworkProtocol::Message message;
                        sent += NetworkProtocol::Decode(datagram.bytes, message) &&
                                NetworkProtocol::GetType(message) == NetworkProtocol::MessageType::CaravanState;
                    }
                }
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
            return sent;
        };
        Caravan caravan;
        caravan.Found(host.GetHostRolePlayerId());
        caravan.UpdateMembers(host.GetPlayerIds());
        host.SetCaravan(caravan.GetState());
        offline[serverAddress] = true;  // the first CaravanState is lost: sent again
        runCaravan(2);
        offline[serverAddress] = false;
        runCaravan(10);
        const std::optional<CaravanState> lateCaravan = InboxOf(late).TakeServerCaravan();
        const std::optional<CaravanState> clientCaravan = InboxOf(clients[0]).TakeServerCaravan();
        Check(lateCaravan && *lateCaravan == caravan.GetState() && clientCaravan &&
                  *clientCaravan == caravan.GetState() && lateCaravan->leaderId == clients[0].GetLocalPlayerId() &&
                  lateCaravan->memberIds.size() == host.GetPlayerIds().size(),
              "every playing client gets the host's caravan, the host role leading (sent again while unacknowledged)");
        host.SetCaravan(caravan.GetState());
        Check(runCaravan(20) == 0 && !InboxOf(late).TakeServerCaravan(), "an acknowledged, unchanged caravan is not sent again");

        // the leadership: the leader gives it to another member; a client asks the host
        {
            NetworkProtocol::CaravanLeaderPacket message;
            message.sequence = 4;
            message.playerId = 2;
            NetworkProtocol::CaravanLeaderPacket decoded;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) && decoded.sequence == 4 &&
                      decoded.playerId == 2,
                  "CaravanLeader message survives encode/decode");
        }
        const PlayerId lateId = late.GetLocalPlayerId();
        const PlayerId clientId = clients[0].GetLocalPlayerId();
        Check(!caravan.HandOverLeadership(lateId, clientId), "a member that does not lead cannot give the leadership");
        Check(!caravan.HandOverLeadership(clientId, clientId) && !caravan.HandOverLeadership(clientId, 77),
              "the leadership goes only to another member");
        Check(caravan.HandOverLeadership(clientId, lateId) && caravan.GetLeader() == lateId,
              "the leader gives the leadership to another member");
        host.SetCaravan(caravan.GetState());
        runCaravan(10);
        const std::optional<CaravanState> ledByLate = InboxOf(clients[0]).TakeServerCaravan();
        Check(ledByLate && ledByLate->leaderId == lateId, "the clients learn the new leader");
        caravan.ChooseStoryTeller(lateId, std::vector<PlayerId>{clientId}, 0);
        host.SetCaravan(caravan.GetState());
        runCaravan(10);
        const std::optional<CaravanState> toldByClient = InboxOf(late).TakeServerCaravan();
        Check(toldByClient && toldByClient->storyTellerId == clientId, "the clients learn the new story teller");
        caravan.ChooseStoryTeller(lateId, std::vector<PlayerId>{lateId}, 0);
        host.SetCaravan(caravan.GetState());
        runCaravan(10);
        InboxOf(late).TakeServerCaravan();
        InboxOf(clients[0]).TakeServerCaravan();
        late.RequestLeaderChange(clientId);
        offline[lateTransport.address] = true;  // the first request is lost: sent again
        runCaravan(2);
        offline[lateTransport.address] = false;
        runCaravan(10);
        const std::vector<LeaderChangeRequest> requests = InboxOf(host).TakeLeaderChangeRequests();
        Check(requests.size() == 1 && requests[0].fromPlayerId == lateId && requests[0].toPlayerId == clientId,
              "a client's leadership request reaches the host once (sent again while unacknowledged)");
        runCaravan(20);
        Check(InboxOf(host).TakeLeaderChangeRequests().empty(), "an acknowledged request is not sent again");
        Check(caravan.HandOverLeadership(requests[0].fromPlayerId, requests[0].toPlayerId) &&
                  caravan.GetLeader() == clientId,
              "the host's caravan takes the client's request");
        caravan.UpdateMembers(std::vector<PlayerId>{lateId});
        Check(caravan.GetLeader() == lateId, "a leader that leaves the server: the first member left leads");
    }

    // the towns' shops are the host's: their articles (stock, price factors) in parts, one town each
    {
        std::vector<SceneTownArticles> towns(2);
        towns[0].townName = std::string(NetworkProtocol::MaximumObjectNameLength, 't');
        for (int index = 0; index < 60; ++index)
        {
            towns[0].articles.push_back({1000 + index, index - 3, 1.0f + index * 0.01f, 0.9f, 1.25f});
        }
        towns[1].townName = "TheGloohoe";
        towns[1].articles.push_back({7, 12, 0.95f, 1.0f, 1.0f});
        const std::vector<SceneEvent> parts = NetworkProtocol::SplitTownArticles(towns);
        bool allDecoded = parts.size() == 3 && As<SceneEvents::TownArticles>(parts[0]).townArticles.articles.size() == NetworkProtocol::MaximumTownArticles &&
                          As<SceneEvents::TownArticles>(parts[1]).townArticles.townName == towns[0].townName &&
                          As<SceneEvents::TownArticles>(parts[2]).townArticles.townName == "TheGloohoe";
        std::vector<SceneTownArticle> decodedFirst;
        for (const SceneEvent& part : parts)
        {
            NetworkProtocol::SceneEventPacket message;
            message.stream = 9;
            message.sequence = 5;
            message.sceneEvent = part;
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            NetworkProtocol::SceneEventPacket decoded;
            allDecoded = allDecoded && bytes.size() <= NetworkProtocol::MaximumDatagramSize &&
                         DecodePacket(bytes, decoded) &&
                         std::holds_alternative<SceneEvents::TownArticles>(decoded.sceneEvent) && decoded.sceneEvent == part;
            if (As<SceneEvents::TownArticles>(decoded.sceneEvent).townArticles.townName == towns[0].townName)
            {
                decodedFirst.insert(decodedFirst.end(), As<SceneEvents::TownArticles>(decoded.sceneEvent).townArticles.articles.begin(),
                                    As<SceneEvents::TownArticles>(decoded.sceneEvent).townArticles.articles.end());
            }
        }
        Check(allDecoded && decodedFirst == towns[0].articles,
              "town articles survive encode/decode in parts below the datagram size, one town per part");
        Check(NetworkProtocol::SplitTownArticles({}).empty() &&
                  NetworkProtocol::SplitTownArticles({SceneTownArticles{"TheTown", {}}}).empty(),
              "no town articles: no scene event");
    }

    // the towns' storages are the host's: one town's whole storages in parts, complete on the last
    {
        SceneTownStorages town;
        town.townName = std::string(NetworkProtocol::MaximumObjectNameLength, 's');
        for (int index = 0; index < 40; ++index)
        {
            SceneStorageItem& item = town.items.emplace_back();
            item.serverObjectId = 5000 + index;
            item.storageKind = static_cast<std::uint8_t>(index % NetworkProtocol::StorageKindCount);
            item.column = static_cast<std::int16_t>(index % 7);
            item.row = index % 5 == 0 ? -1 : static_cast<std::int16_t>(index / 7);
            // a serialized truck is some kilobytes, an item a few hundred bytes
            item.objectData.assign(item.storageKind == 2 ? 6000 : 300 + index, static_cast<std::uint8_t>(index));
        }
        const std::vector<SceneEvent> parts = NetworkProtocol::SplitTownStorages(town);
        bool allDecoded = parts.size() > 1 && As<SceneEvents::TownStorages>(parts.back()).townStorages.complete;  // 40 items: more than one part
        std::vector<SceneStorageItem> decodedItems;
        for (std::size_t index = 0; index < parts.size(); ++index)
        {
            NetworkProtocol::SceneEventPacket message;
            message.stream = 9;
            message.sequence = 6;
            message.sceneEvent = parts[index];
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            NetworkProtocol::SceneEventPacket decoded;
            allDecoded = allDecoded && bytes.size() <= NetworkProtocol::MaximumReliablePartSize &&
                         DecodePacket(bytes, decoded) &&
                         std::holds_alternative<SceneEvents::TownStorages>(decoded.sceneEvent) && decoded.sceneEvent == parts[index] &&
                         As<SceneEvents::TownStorages>(decoded.sceneEvent).townStorages.townName == town.townName &&
                         As<SceneEvents::TownStorages>(decoded.sceneEvent).townStorages.complete == (index + 1 == parts.size());
            decodedItems.insert(decodedItems.end(), As<SceneEvents::TownStorages>(decoded.sceneEvent).townStorages.items.begin(),
                                As<SceneEvents::TownStorages>(decoded.sceneEvent).townStorages.items.end());
        }
        Check(allDecoded && decodedItems == town.items,
              "a town's serialized storage items survive encode/decode in parts below the reliable part size, complete on the last");
        const std::vector<SceneEvent> empty = NetworkProtocol::SplitTownStorages(SceneTownStorages{"TheTown", {}, false});
        Check(empty.size() == 1 && As<SceneEvents::TownStorages>(empty[0]).townStorages.items.empty() && As<SceneEvents::TownStorages>(empty[0]).townStorages.complete,
              "empty storages: one complete part (the client empties its own)");
    }

    // the towns' gates are the host's: a client's truck asks to enter, the host answers
    {
        {
            std::vector<SceneTownGate> gates;
            for (int index = 0; index < 20; ++index)
            {
                gates.push_back({std::string(NetworkProtocol::MaximumObjectNameLength, static_cast<char>('a' + index)),
                                 static_cast<SceneTownGate::State>(index % 4)});
            }
            const std::vector<SceneEvent> parts = NetworkProtocol::SplitTownGates(gates);
            bool allDecoded = parts.size() == 2;
            std::vector<SceneTownGate> decodedGates;
            for (const SceneEvent& part : parts)
            {
                NetworkProtocol::SceneEventPacket message;
                message.stream = 9;
                message.sequence = 4;
                message.sceneEvent = part;
                const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
                NetworkProtocol::SceneEventPacket decoded;
                allDecoded = allDecoded && bytes.size() <= NetworkProtocol::MaximumDatagramSize &&
                             DecodePacket(bytes, decoded) &&
                             std::holds_alternative<SceneEvents::TownGates>(decoded.sceneEvent) && decoded.sceneEvent == part;
                decodedGates.insert(decodedGates.end(), As<SceneEvents::TownGates>(decoded.sceneEvent).townGates.begin(),
                                    As<SceneEvents::TownGates>(decoded.sceneEvent).townGates.end());
            }
            Check(allDecoded && decodedGates == gates,
                  "town gates survive encode/decode in parts below the datagram size");
            Check(NetworkProtocol::SplitTownGates({}).empty(), "no town gates: no scene event");

            NetworkProtocol::TownRequestPacket message;
            message.sequence = 7;
            message.townRequest = {"TheTown", NetworkProtocol::TownAction::Passed};
            NetworkProtocol::TownRequestPacket decoded;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                      decoded.sequence == 7 &&
                      decoded.townRequest == message.townRequest,
                  "TownRequest survives encode/decode");
            bool everyAction = true;
            for (const NetworkProtocol::TownAction action :
                 {NetworkProtocol::TownAction::Enter, NetworkProtocol::TownAction::Inside,
                  NetworkProtocol::TownAction::Leave, NetworkProtocol::TownAction::Passed,
                  NetworkProtocol::TownAction::AskLeave, NetworkProtocol::TownAction::CancelWait,
                  NetworkProtocol::TownAction::SkipPassage, NetworkProtocol::TownAction::LeftByScript,
                  NetworkProtocol::TownAction::LeaveQuick, NetworkProtocol::TownAction::DriveCutsceneEnded,
                  NetworkProtocol::TownAction::DriveCutsceneSkipped})
            {
                message.townRequest.action = action;
                everyAction = everyAction && DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                              decoded.townRequest == message.townRequest;
            }
            // the action's byte: where Leave and Passed differ
            message.townRequest.action = NetworkProtocol::TownAction::Leave;
            std::vector<std::uint8_t> unknownAction = NetworkProtocol::Encode(message);
            message.townRequest.action = NetworkProtocol::TownAction::Passed;
            const std::vector<std::uint8_t> passed = NetworkProtocol::Encode(message);
            for (std::size_t index = 0; index < unknownAction.size() && index < passed.size(); ++index)
            {
                if (unknownAction[index] != passed[index])
                {
                    unknownAction[index] = 11;  // one past DriveCutsceneSkipped
                }
            }
            Check(everyAction && !DecodePacket(unknownAction, decoded),
                  "TownRequest's Enter, Inside, Leave, Passed, AskLeave, CancelWait, SkipPassage, LeftByScript, "
                  "LeaveQuick, DriveCutsceneEnded and DriveCutsceneSkipped survive encode/decode; another action is "
                  "refused");
            message.townRequest.townName.clear();
            Check(!DecodePacket(NetworkProtocol::Encode(message), decoded),
                  "a TownRequest without a town is refused");
            NetworkProtocol::TownRequestAckPacket answer;
            answer.sequence = 7;
            answer.allowed = true;
            NetworkProtocol::TownRequestAckPacket answerBack;
            Check(DecodePacket(NetworkProtocol::Encode(answer), answerBack) && answerBack.sequence == 7 &&
                      answerBack.allowed && !answerBack.queued,
                  "TownRequestAck survives encode/decode");
            answer.allowed = false;
            answer.queued = true;
            Check(DecodePacket(NetworkProtocol::Encode(answer), answerBack) && !answerBack.allowed && answerBack.queued,
                  "a queued TownRequestAck survives encode/decode");
        }
        // the host's game answers each request when it takes it (here: Enter yes, Passed no)
        unsigned answered = 0;
        const auto runTowns = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                for (const ReceivedTownRequest& received : host.TakeTownRequests())
                {
                    ++answered;
                    host.AnswerTownRequest(received.playerId, received.sequence,
                                           received.request.action == NetworkProtocol::TownAction::Enter);
                }
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
        };
        Check(late.RequestTown({"TheTown", NetworkProtocol::TownAction::Enter}) &&
                  late.RequestTown({"TheTown", NetworkProtocol::TownAction::Passed}),
              "a client asks the host to enter a town");
        offline[lateTransport.address] = true;  // the first sending is lost: sent again
        runTowns(2);
        offline[lateTransport.address] = false;
        runTowns(20);
        const std::vector<TownAnswer> answers = late.TakeTownAnswers();
        Check(answered == 2 && answers.size() == 2 && answers[0].request.townName == "TheTown" &&
                  answers[0].request.action == NetworkProtocol::TownAction::Enter && answers[0].allowed &&
                  answers[1].request.action == NetworkProtocol::TownAction::Passed && !answers[1].allowed,
              "a client's town requests are answered in order, each once (asked again while unanswered)");
        Check(clients[0].TakeTownAnswers().empty(), "only the asking client gets the answer");

        // the answer is lost: the client asks again and gets the same answer, the host's game is not asked again
        late.RequestTown({"TheGloohoe", NetworkProtocol::TownAction::Enter});
        runTowns(1);
        network[lateTransport.address].clear();  // the answer (and anything else) is lost
        runTowns(20);
        const std::vector<TownAnswer> again = late.TakeTownAnswers();
        Check(answered == 3 && again.size() == 1 && again[0].request.townName == "TheGloohoe" && again[0].allowed,
              "a lost answer: the request again gets the same answer, the host's game decides once");

        // a queued answer frees the client's requests: the next one (CancelWait) goes at once
        late.RequestTown({"TheTown", NetworkProtocol::TownAction::AskLeave});
        late.RequestTown({"TheTown", NetworkProtocol::TownAction::CancelWait});
        std::vector<ReceivedTownRequest> taken;
        for (int tick = 0; tick < 20; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            for (const ReceivedTownRequest& received : host.TakeTownRequests())
            {
                taken.push_back(received);
                const bool queue = received.request.action == NetworkProtocol::TownAction::AskLeave;
                host.AnswerTownRequest(received.playerId, received.sequence, !queue, queue);
            }
            late.Update(now, nullptr);
        }
        const std::vector<TownAnswer> queuedAnswers = late.TakeTownAnswers();
        Check(taken.size() == 2 && queuedAnswers.size() == 2 && queuedAnswers[0].queued && !queuedAnswers[0].allowed &&
                  queuedAnswers[1].request.action == NetworkProtocol::TownAction::CancelWait && queuedAnswers[1].allowed,
              "a request answered queued lets the next one through");

        // a client's gun reloads: the host's game reloads the puppet's guns (here: weapon 2 cannot)
        {
            NetworkProtocol::GunReloadRequestPacket message;
            message.sequence = 9;
            message.weapons = 0b101;
            NetworkProtocol::GunReloadRequestPacket decoded;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                      decoded.sequence == 9 &&
                      decoded.weapons == 0b101,
                  "GunReloadRequest survives encode/decode");
            message.weapons = 0;
            const bool noWeaponsRefused = !DecodePacket(NetworkProtocol::Encode(message), decoded);
            message.weapons = 1u << NetworkProtocol::MaximumWeapons;
            Check(noWeaponsRefused && !DecodePacket(NetworkProtocol::Encode(message), decoded),
                  "a GunReloadRequest without guns, or with a gun past MaximumWeapons, is refused");
            NetworkProtocol::GunReloadResultPacket reloadResult;
            reloadResult.sequence = 9;
            NetworkProtocol::GunReloadResultPacket reloadResultBack;
            Check(DecodePacket(NetworkProtocol::Encode(reloadResult), reloadResultBack) && reloadResultBack.sequence == 9 &&
                      reloadResultBack.weapons == 0,
                  "GunReloadResult survives encode/decode (nothing refused)");
        }
        unsigned reloadsAnswered = 0;
        host.SetGunReloadHandler([&](const ReceivedGunReload& received) {
            ++reloadsAnswered;
            host.AnswerGunReload(received.playerId, received.sequence, received.weapons & 0b100);
        });
        const auto runReloads = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
        };
        Check(late.RequestGunReload(0b101) && late.RequestGunReload(0b010) && !late.RequestGunReload(0),
              "a client asks the host to reload its guns (some guns, never none)");
        offline[lateTransport.address] = true;  // the first sending is lost: sent again
        runReloads(2);
        offline[lateTransport.address] = false;
        runReloads(20);
        const std::vector<GunReloadAnswer> reloadAnswers = InboxOf(late).TakeGunReloadAnswers();
        Check(reloadsAnswered == 2 && reloadAnswers.size() == 2 && reloadAnswers[0].weapons == 0b101 &&
                  reloadAnswers[0].refusedWeapons == 0b100 && reloadAnswers[1].weapons == 0b010 &&
                  reloadAnswers[1].refusedWeapons == 0,
              "a client's reloads are answered in order, each once (asked again while unanswered)");
        Check(InboxOf(clients[0]).TakeGunReloadAnswers().empty(), "only the reloading client gets the answer");
        late.RequestGunReload(0b100);
        runReloads(1);
        network[lateTransport.address].clear();  // the answer (and anything else) is lost
        runReloads(20);
        const std::vector<GunReloadAnswer> reloadAgain = InboxOf(late).TakeGunReloadAnswers();
        Check(reloadsAnswered == 3 && reloadAgain.size() == 1 && reloadAgain[0].refusedWeapons == 0b100,
              "a lost reload answer: the request again gets the same answer, the host's game decides once");

        // a client's talk with an npc: the host decides (one talk at a time per caravan)
        {
            NetworkProtocol::DialogPacket message;
            message.sequence = 4;
            message.dialog = {NetworkProtocol::DialogAction::Start, "Barman"};
            NetworkProtocol::DialogPacket decoded;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                      decoded.sequence == 4 &&
                      decoded.dialog == message.dialog,
                  "Dialog Start survives encode/decode");
            message.dialog = {NetworkProtocol::DialogAction::Refused, "", "", 3};
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                      decoded.dialog == message.dialog,
                  "Dialog Refused (who talks) survives encode/decode");
            message.dialog = {NetworkProtocol::DialogAction::Reply, "Barman", "barman_quest_take"};
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                      decoded.dialog == message.dialog && decoded.dialog.IsRequest(),
                  "Dialog Reply (the npc and the reply's name) survives encode/decode");
            message.dialog = {NetworkProtocol::DialogAction::Replied, "Barman", "barman_quest_take"};
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                      decoded.dialog == message.dialog && !decoded.dialog.IsRequest(),
                  "Dialog Replied survives encode/decode, as an answer");
            message.dialog = {NetworkProtocol::DialogAction::Hover, "Barman", "barman_quest_take"};
            message.dialog.replyIndex = 2;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                      decoded.dialog == message.dialog && decoded.dialog.IsRequest(),
                  "Dialog Hover (the reply line and its index) survives encode/decode, as a request");
            message.dialog = {NetworkProtocol::DialogAction::Hovered, "Barman"};
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) &&
                      decoded.dialog == message.dialog && !decoded.dialog.IsRequest(),
                  "Dialog Hovered survives encode/decode, as an answer");
            message.dialog = {NetworkProtocol::DialogAction::Reply, "Barman", ""};
            const bool noReplyRefused = !DecodePacket(NetworkProtocol::Encode(message), decoded);
            message.dialog = {NetworkProtocol::DialogAction::Start, ""};
            const bool noNpcRefused = !DecodePacket(NetworkProtocol::Encode(message), decoded);
            message.dialog = {NetworkProtocol::DialogAction::Ended, ""};
            std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
            bytes[4 + 1 + 1 + 4] = 9;  // magic, version, type, sequence, then the action
            Check(noNpcRefused && noReplyRefused && !DecodePacket(bytes, decoded),
                  "a Dialog Start without an npc, a Reply without a reply, or an unknown action, is refused");
        }
        Caravan talks;
        talks.Found(NetworkProtocol::ServerPlayerId);
        talks.UpdateMembers(std::vector<PlayerId>{NetworkProtocol::ServerPlayerId, late.GetLocalPlayerId(),
                                                  clients[0].GetLocalPlayerId()});
        unsigned locksAnswered = 0;
        std::vector<int> hoverIndices;  // the Hover requests the host got, their line indices
        host.SetDialogRequestHandler([&](const ReceivedDialogRequest& received) {
            ++locksAnswered;
            NetworkProtocol::Dialog answer{NetworkProtocol::DialogAction::Ended};
            if (received.request.action == NetworkProtocol::DialogAction::Start)
            {
                answer.action = talks.StartDialog(received.playerId, received.request.npcName)
                                    ? NetworkProtocol::DialogAction::Granted
                                    : NetworkProtocol::DialogAction::Refused;
                answer.speakerId = talks.GetSpeaker();
            }
            else if (received.request.action == NetworkProtocol::DialogAction::Hover)
            {
                hoverIndices.push_back(received.request.replyIndex);
                answer.action = NetworkProtocol::DialogAction::Hovered;
            }
            else if (received.request.action == NetworkProtocol::DialogAction::Reply)
            {
                // the host runs its own copy of the reply only for the one who talks
                answer = received.request;
                answer.action = talks.GetSpeaker() == received.playerId ? NetworkProtocol::DialogAction::Replied
                                                                         : NetworkProtocol::DialogAction::Refused;
                answer.speakerId = talks.GetSpeaker();
            }
            else
            {
                talks.EndDialog(received.playerId);
            }
            host.AnswerDialog(received.playerId, received.sequence, answer);
        });
        const auto runLocks = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
        };
        Check(late.RequestDialog({NetworkProtocol::DialogAction::Start, "Barman"}),
              "a client asks the host to talk with an npc");
        offline[lateTransport.address] = true;  // the first sending is lost: sent again
        runLocks(2);
        offline[lateTransport.address] = false;
        runLocks(20);
        clients[0].RequestDialog({NetworkProtocol::DialogAction::Start, "Mechanic"});
        runLocks(20);
        const std::vector<DialogAnswer> lateLocks = InboxOf(late).TakeDialogAnswers();
        const std::vector<DialogAnswer> otherLocks = InboxOf(clients[0]).TakeDialogAnswers();
        Check(locksAnswered == 2 && lateLocks.size() == 1 && lateLocks[0].request.npcName == "Barman" &&
                  lateLocks[0].answer.action == NetworkProtocol::DialogAction::Granted &&
                  lateLocks[0].answer.speakerId == late.GetLocalPlayerId(),
              "a client's talk is granted while nobody talks (asked again while unanswered)");
        Check(otherLocks.size() == 1 && otherLocks[0].request.npcName == "Mechanic" &&
                  otherLocks[0].answer.action == NetworkProtocol::DialogAction::Refused &&
                  otherLocks[0].answer.speakerId == late.GetLocalPlayerId(),
              "another client's talk is refused while one talks, with who talks");
        late.RequestDialog({NetworkProtocol::DialogAction::Reply, "Barman", "barman_hello"});
        late.RequestDialog({NetworkProtocol::DialogAction::Reply, "Barman", "barman_quest_take"});
        clients[0].RequestDialog({NetworkProtocol::DialogAction::Reply, "Mechanic", "mechanic_repair"});
        runLocks(20);
        const std::vector<DialogAnswer> replies = InboxOf(late).TakeDialogAnswers();
        const std::vector<DialogAnswer> otherReplies = InboxOf(clients[0]).TakeDialogAnswers();
        Check(locksAnswered == 5 && replies.size() == 2 && replies[0].answer.replyName == "barman_hello" &&
                  replies[1].answer.replyName == "barman_quest_take" &&
                  replies[1].answer.action == NetworkProtocol::DialogAction::Replied,
              "the speaker's replies reach the host in order, each answered once");
        Check(otherReplies.size() == 1 && otherReplies[0].answer.action == NetworkProtocol::DialogAction::Refused,
              "a reply of a member who does not talk is refused");
        for (int index = 0; index < 3; ++index)  // the mouse over three lines in one tick
        {
            NetworkProtocol::Dialog hover{NetworkProtocol::DialogAction::Hover, "Barman", "barman_hello"};
            hover.replyIndex = static_cast<std::int8_t>(index);
            late.RequestDialog(hover);
        }
        runLocks(20);
        InboxOf(late).TakeDialogAnswers();
        Check(locksAnswered == 7 && hoverIndices == std::vector<int>{0, 2},
              "a Hover waiting behind the one on its way is replaced by a newer one: the host gets the first and "
              "the last");
        late.RequestDialog({NetworkProtocol::DialogAction::End, "Barman"});
        runLocks(1);
        network[lateTransport.address].clear();  // the answer (and anything else) is lost
        runLocks(20);
        const std::vector<DialogAnswer> ended = InboxOf(late).TakeDialogAnswers();
        Check(locksAnswered == 8 && ended.size() == 1 &&
                  ended[0].answer.action == NetworkProtocol::DialogAction::Ended &&
                  talks.GetSpeaker() == NetworkProtocol::UnassignedPlayerId,
              "a client's talk ends on the host (a lost answer: the same one again, the host decides once)");
    }

    // story rewards: the host gives each member its copy of the money, in order, each once
    {
        host.GiveReward(late.GetLocalPlayerId(), 500);
        host.GiveReward(late.GetLocalPlayerId(), -120);
        host.GiveReward(late.GetLocalPlayerId(), 0);  // nothing
        host.GiveReward(late.GetLocalPlayerId(), 75);
        Check(host.GetPlayerMoney(late.GetLocalPlayerId()) == 505, "a reward counts in the host's record as it is given");
        std::vector<std::int32_t> rewards;
        const auto runRewards = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
                const std::vector<std::int32_t> taken = InboxOf(late).TakeRewards();
                rewards.insert(rewards.end(), taken.begin(), taken.end());
            }
        };
        offline[lateTransport.address] = true;  // its acknowledgements are lost: the rewards come again
        runRewards(3);
        offline[lateTransport.address] = false;
        runRewards(4);
        network[serverTransport.address].clear();  // an acknowledgement lost: the same reward again, taken once
        runRewards(30);
        Check(rewards == std::vector<std::int32_t>{500, -120, 75} && InboxOf(clients[0]).TakeRewards().empty(),
              "a client takes the host's rewards in order, each once (lost sendings and acknowledgements)");
    }

    // money transfers: a client gives some of its money to another player; the host checks its record
    {
        const PlayerId giverId = late.GetLocalPlayerId();
        const PlayerId receiverId = clients[0].GetLocalPlayerId();
        const std::optional<std::int32_t> receiverMoney = host.GetPlayerMoney(receiverId);
        const auto runTransfers = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                late.Update(now, nullptr);
                clients[0].Update(now, nullptr);
            }
        };
        Check(!late.RequestMoneyTransfer(giverId, 10) && !late.RequestMoneyTransfer(receiverId, 0),
              "a transfer to oneself or of nothing is not sent");
        Check(late.RequestMoneyTransfer(receiverId, 200), "a client asks the host to transfer its money");
        runTransfers(10);
        Check(host.GetPlayerMoney(giverId) == 305 &&
                  (!receiverMoney || host.GetPlayerMoney(receiverId) == *receiverMoney + 200),
              "a transfer moves the money in the host's records");
        Check(InboxOf(late).TakeRewards() == std::vector<std::int32_t>{-200}, "the giver pays the transfer as a reward");
        const NetworkProtocol::MoneyTransferResultPacket done{giverId, receiverId, 200, true};
        Check(InboxOf(late).TakeMoneyTransferResults() == std::vector{done} &&
                  InboxOf(clients[0]).TakeMoneyTransferResults().empty() &&
                  std::exchange(InboxOf(host).moneyTransfers, {}) == std::vector{done},
              "the giver hears of a done transfer, the host's mode gets it (the receiver's private line)");
        late.RequestMoneyTransfer(receiverId, 1000);
        runTransfers(10);
        const NetworkProtocol::MoneyTransferResultPacket refused{giverId, receiverId, 1000, false};
        Check(host.GetPlayerMoney(giverId) == 305 && InboxOf(late).TakeRewards().empty() &&
                  InboxOf(late).TakeMoneyTransferResults() == std::vector{refused} &&
                  InboxOf(clients[0]).TakeMoneyTransferResults().empty() && InboxOf(host).moneyTransfers.empty(),
              "a transfer of more than the giver has is refused to the giver alone, no money moves");
        InboxOf(clients[0]).TakeRewards();
        // the records as they were for what follows
        host.SetPlayerMoney(giverId, 505);
        if (receiverMoney)
        {
            host.SetPlayerMoney(receiverId, *receiverMoney);
        }
    }

    // trucks' lives: the host decides who is destroyed; a destroyed player asks for a new truck
    {
        const PlayerId lateId = late.GetLocalPlayerId();
        const auto runLives = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                host.Update(now, nullptr);
                VehicleSnapshot lateVehicle = MakeVehicle(300.0f);
                lateVehicle.health = 400.0f;
                late.Update(now, &lateVehicle);
                VehicleSnapshot vehicle = MakeVehicle(200.0f);
                vehicle.health = 300.0f;
                clients[0].Update(now, &vehicle);
            }
        };
        runLives(5);
        host.SetPlayerDestroyed(lateId, {SharedVehicleReference::Kind::World, 1017});
        offline[serverAddress] = true;  // the first PlayerLives is lost: it is sent again
        runLives(1);
        offline[serverAddress] = false;
        runLives(10);
        Check(late.IsLocalPlayerDestroyed() && clients[0].IsPlayerDestroyed(lateId) &&
                  clients[0].GetDestroyedPlayers().size() == 1 &&
                  clients[0].GetDestroyedPlayers()[0].damageSource.id == 1017,
              "every client knows a destroyed truck, with what destroyed it");
        Check(host.GetRemotePlayers().count(lateId) == 0 && clients[0].GetRemotePlayers().count(lateId) == 0,
              "a destroyed player's truck is not driven (it sends no states)");
        Check(!host.IsCaravanDestroyed() && !late.IsCaravanDestroyed(), "a teammate lives: the caravan is not destroyed");
        // the lives go on counting when a player id is given again (stale news never match a new player)
        const std::uint32_t destroyedLife = late.GetDestroyedPlayers().empty() ? 0 : late.GetDestroyedPlayers()[0].life;

        late.RequestRespawn();
        offline[lateTransport.address] = true;  // the request is lost: the next Hello asks again
        runLives(1);
        offline[lateTransport.address] = false;
        runLives(30);
        const std::vector<WaitingPlayer> respawning = host.GetPlayersWaitingForPlace();
        Check(respawning.size() == 1 && respawning[0].playerId == lateId && respawning[0].respawn,
              "a destroyed client that asks for a new truck waits in the spawn queue");
        SpawnOrder place;
        place.position = {50.0f, 0.0f, 0.0f};
        place.prototypeName = "Ural01";
        const RadarSettings savedRadar{true, true, false, false, 150.0f};  // from a loaded save: no script
        host.SetRadarSource([&]() { return std::optional<RadarSettings>(savedRadar); });
        host.SendSpawn(lateId, place);
        Check(host.GetPlayersWaitingForPlace().empty(), "the spawn queue is empty once the place is sent");
        runLives(3);
        const std::optional<SpawnOrder> respawn = late.GetSpawn();
        Check(respawn && respawn->life == destroyedLife + 1,
              "the client gets its new truck (its next life)");
        Check(respawn && respawn->money == 505, "the new truck's Spawn has the money the host keeps for the player");
        late.SetSpawned();
        Check(!late.IsLocalPlayerDestroyed(), "the client's new truck is not the destroyed one");
        runLives(10);
        Check(!host.IsPlayerDestroyed(lateId) && !clients[0].IsPlayerDestroyed(lateId) &&
                  clients[0].GetRemotePlayers().count(lateId) == 1,
              "the new truck's states make it a living player again for everyone");
        const std::optional<RadarSettings> respawnRadar = InboxOf(late).TakeServerRadar();
        Check(respawnRadar && *respawnRadar == savedRadar, "a spawning truck gets the host's radar as it is now");
        host.SetRadarSource({});

        // an admin's truck change: a living truck's next one comes in a Spawn too, taken while it plays
        SpawnOrder change;
        change.position = {60.0f, 0.0f, 0.0f};
        change.prototypeName = "Bug01";
        change.serializedTruck = "<Object Prototype=\"Bug01\"/>";
        Check(!host.SendTruckChange(NetworkProtocol::ServerPlayerId, change), "no truck change for a player without a truck");
        Check(host.SendTruckChange(lateId, change), "the host sends a living player's new truck");
        runLives(3);
        const std::optional<SpawnOrder> changed = late.GetSpawn();
        Check(changed && respawn && changed->life == respawn->life + 1 && changed->serializedTruck == change.serializedTruck &&
                  late.HasSpawn(),
              "a playing client gets its new truck (its next life)");
        late.SetSpawned();
        Check(!late.HasSpawn() && !late.IsLocalPlayerDestroyed(), "the new truck taken, the client plays on");

        // the host is no player: no truck to destroy, none in the spawn queue
        host.SetPlayerDestroyed(NetworkProtocol::ServerPlayerId, {});
        runLives(10);
        Check(!host.IsLocalPlayerDestroyed() && !clients[0].IsPlayerDestroyed(NetworkProtocol::ServerPlayerId) &&
                  host.GetPlayersWaitingForPlace().empty(),
              "the host has no truck: nothing of it destroyed, it waits for none");

        // every truck destroyed: the caravan is destroyed until the next level
        host.SetPlayerDestroyed(lateId, {});
        runLives(5);
        Check(!host.IsCaravanDestroyed(), "one client still lives: no caravan destroyed yet");
        host.SetPlayerDestroyed(clients[0].GetLocalPlayerId(), {});
        runLives(10);
        Check(host.IsCaravanDestroyed() && late.IsCaravanDestroyed() && clients[0].IsCaravanDestroyed(),
              "every truck destroyed: everyone knows the caravan is destroyed");
        late.RequestRespawn();
        runLives(10);
        Check(!late.IsRespawnRequested() && host.GetPlayersWaitingForPlace().empty(),
              "nobody respawns once the caravan is destroyed");
    }

    // the host's next level: every client waits to be let in again
    {
        host.SetLevel("r1m2");
        for (int tick = 0; tick < 5; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
            clients[0].Update(now, nullptr);
        }
        Check(late.GetJoinStep() == ClientSession::JoinStep::WaitingToJoin && !late.TakeLevelToLoad() &&
                  host.GetPlayersWaitingToJoin().size() == 2,
              "after the host's next level every client waits to be let in again");
        Check(!host.IsCaravanDestroyed() && host.GetDestroyedPlayers().empty(), "the host's next level forgets the lives");
    }

    // the host quits: its clients know at once that it closed the connection, and are done with it
    {
        Check(host.GetClientCount() >= 2,
              std::format("the host counts its connected players ({})", host.GetClientCount()));
        host.Stop();
        late.Update(now, nullptr);
        clients[0].Update(now, nullptr);
        Check(late.GetJoinStep() == ClientSession::JoinStep::ServerLost && late.HasLostServer() &&
                  late.HasServerClosedConnection() && clients[0].HasServerClosedConnection() &&
                  clients[0].GetRemotePlayers().empty(),
              "a client knows the host closed the connection");
        // the same host starts again: a client that lost it does not join it by itself
        network[serverAddress].clear();
        host.Start(4, serverTransport, [](const std::string& message) { std::cout << "     host: " << message << '\n'; });
        host.SetLevel("r1m2");
        for (int tick = 0; tick < 100; ++tick, now += 0.05)
        {
            host.Update(now, nullptr);
            late.Update(now, nullptr);
            clients[0].Update(now, nullptr);
        }
        Check(host.GetClientCount() == 0 && late.GetJoinStep() == ClientSession::JoinStep::ServerLost &&
                  !late.TakeLevelToLoad() && clients[0].HasLostServer(),
              "a client that lost the host does not connect to it again by itself");
        host.Stop();
    }

    // the host goes silent: its connection stays while the transport keeps it, it is lost when it ends
    {
        network.clear();
        held.clear();
        closedConnections.clear();
        ServerSession quietServer;
        quietServer.Start(4, serverTransport, [](const std::string&) {});
        quietServer.SetLevel("r1m1");
        MemoryTransport quietTransport(NetworkAddress{0x7F000001, 50200});
        ClientSession quietClient;
        quietClient.Start(serverAddress, quietTransport, [](const std::string& message) { std::cout << "     quiet: " << message << '\n'; });
        const auto run = [&](double seconds, bool serverRuns) {
            for (const double end = now + seconds; now < end; now += 0.05)
            {
                if (serverRuns)
                {
                    quietServer.Update(now, nullptr);
                }
                quietClient.Update(now, nullptr);
            }
        };
        run(1.0, true);
        Check(quietClient.GetJoinStep() == ClientSession::JoinStep::WaitingToJoin,
              "a client reaches the quiet host");
        quietServer.SetLevel("r1m2");  // LevelChange at once, then the host loads that level: silent
        run(30.0, false);
        Check(!quietClient.HasLostServer(), "a host silent for 30 s (loading a level) is not lost: its connection lasts");
        // the transport timed it out, and says why the connection never came up
        closedConnections[quietTransport.address].push_back({serverAddress, false, NetworkTransport::Failure::SteamUnavailable});
        run(0.1, false);
        Check(quietClient.GetServerFailure() == NetworkTransport::Failure::SteamUnavailable, "the client knows why it never connected");
        Check(quietClient.HasLostServer() && !quietClient.HasServerClosedConnection() &&
                  quietClient.GetJoinStep() == ClientSession::JoinStep::ServerLost,
              "a host whose connection timed out is lost (crash or network)");
    }

    // prototype ids between two builds: by name, both ways; what only one game has is logged
    {
        std::vector<std::string> logged;
        const auto logTo = [&logged](const std::string& line) { logged.push_back(line); };
        PrototypeRedirectionMap same;
        same.Build({"a", "b"}, {"a", "b"}, logTo);
        Check(!same.IsActive(), "the same prototype list on both sides: no redirection");
        logged.clear();

        PrototypeRedirectionMap map;
        map.Build({"a", "b", "onlyServer", "c", "tank01", "Tank01"}, {"a", "c", "b", "onlyLocal", "Tank01", "tank01"}, logTo);
        const auto anyLine = [&logged](std::string_view text)
        { return std::ranges::any_of(logged, [text](const std::string& line) { return line.find(text) != std::string::npos; }); };
        Check(map.IsActive() && anyLine("'onlyServer'") && anyLine("'onlyLocal'"),
              "lists that differ: a redirection, and what only one game has is logged");

        NetworkProtocol::Message received = NetworkProtocol::OwnInventoryPacket{1, {{1, 5}, {2, 6}, {3, 7}, {4, 8}, {5, 9}}, {{1, {}}, {2, {}}}};
        map.ToLocal(received);
        const auto& inventory = std::get<NetworkProtocol::OwnInventoryPacket>(received);
        Check(inventory.inventory.size() == 4 && inventory.inventory[0].prototypeId == 2 && inventory.inventory[1].prototypeId == 1 &&
                  inventory.inventory[1].amount == 7 && inventory.objects.size() == 1 && inventory.objects[0].prototypeId == 2,
              "a received trunk gets this game's ids; an item this game does not have is dropped");
        Check(inventory.inventory[2].prototypeId == 5 && inventory.inventory[3].prototypeId == 4,
              "names that differ only by case stay different prototypes");

        NetworkProtocol::TradeWindowMovePacket movePacket;
        movePacket.townDeal.moves.resize(2);
        movePacket.townDeal.moves[0].prototypeId = 2;  // this game's b
        movePacket.townDeal.moves[1].prototypeId = 3;  // this game's onlyLocal
        movePacket.townDeal.windowPrototypeId = 1;     // this game's c
        const std::optional<NetworkProtocol::Message> sent = map.ToServer(NetworkProtocol::Message(movePacket));
        const auto* const move = sent ? std::get_if<NetworkProtocol::TradeWindowMovePacket>(&*sent) : nullptr;
        Check(move != nullptr && move->townDeal.moves[0].prototypeId == 1 && move->townDeal.moves[1].prototypeId == 6 &&
                  move->townDeal.windowPrototypeId == 3,
              "a sent move gets the host's ids; what the host does not have gets an id past its list, which it refuses");
        Check(!map.ToServer(NetworkProtocol::Message(NetworkProtocol::JoinRefusedPacket{})).has_value(),
              "a message without prototype ids is sent as it is");

        NetworkProtocol::PrototypeNamesPacket names;
        names.firstId = 7;
        names.complete = true;
        names.names = {"tank01", "Tank01"};
        NetworkProtocol::PrototypeNamesPacket decodedNames;
        Check(DecodePacket(NetworkProtocol::Encode(names), decodedNames) && decodedNames.firstId == 7 && decodedNames.complete &&
                  decodedNames.names == names.names,
              "PrototypeNames survives encode/decode");

        network.clear();
        held.clear();
        closedConnections.clear();
        // a list bigger than one reliable part
        std::vector<std::string> hostList;
        for (int index = 0; index < 3000; ++index)
        {
            hostList.push_back(std::format("prototype_of_the_host_with_a_long_name_{:04}", index));
        }
        std::vector<std::string> clientList = hostList;
        std::swap(clientList[0], clientList[1]);
        ServerSession listServer;
        listServer.SetPrototypeNamesSource([&hostList] { return hostList; });
        listServer.Start(4, serverTransport, [](const std::string&) {});
        listServer.SetLevel("r1m1");
        MemoryTransport enabledTransport(NetworkAddress{0x7F000001, 50300});
        ClientSession enabledClient;
        enabledClient.SetPrototypeNamesSource([&clientList] { return clientList; });
        enabledClient.Start(serverAddress, enabledTransport, [](const std::string&) {});
        MemoryTransport disabledTransport(NetworkAddress{0x7F000001, 50301});
        ClientSession disabledClient;
        disabledClient.SetPrototypeNamesSource([&clientList] { return clientList; });
        disabledClient.SetPrototypeRedirection(false);
        disabledClient.Start(serverAddress, disabledTransport, [](const std::string&) {});
        MemoryTransport sameTransport(NetworkAddress{0x7F000001, 50302});
        ClientSession sameClient;
        sameClient.SetPrototypeNamesSource([&hostList] { return hostList; });
        sameClient.Start(serverAddress, sameTransport, [](const std::string&) {});
        for (const double end = now + 1.0; now < end; now += 0.05)
        {
            listServer.Update(now, nullptr);
            enabledClient.Update(now, nullptr);
            disabledClient.Update(now, nullptr);
            sameClient.Update(now, nullptr);
        }
        Check(enabledClient.IsPrototypeRedirectionActive(), "a client of another build redirects after it joins (the list in several parts)");
        Check(!disabledClient.IsPrototypeRedirectionActive(), "prototype-redirection off: no redirection");
        Check(!sameClient.IsPrototypeRedirectionActive(), "a client with the host's list: no redirection");
    }

    // the host role is the player's that hosted the co-op (its key); it leaving ends the server (no
    // other player gets it)
    {
        network.clear();
        held.clear();
        closedConnections.clear();
        ServerSession roleServer;
        roleServer.SetHostRoleKey("5a5a5a5a5a5a5a5a");
        roleServer.Start(4, serverTransport, [](const std::string&) {});
        roleServer.SetLevel("r1m1");
        MemoryTransport firstTransport(NetworkAddress{0x7F000001, 50300});
        MemoryTransport secondTransport(NetworkAddress{0x7F000001, 50301});
        ClientSession first;
        ClientSession second;
        first.SetHostRoleKey("5a5a5a5a5a5a5a5a");
        first.Start(serverAddress, firstTransport, [](const std::string&) {});
        const auto run = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                roleServer.Update(now, nullptr);
                first.Update(now, nullptr);
                second.Update(now, nullptr);
            }
        };
        run(5);
        second.Start(serverAddress, secondTransport, [](const std::string&) {});
        run(5);
        Check(first.IsLocalHostRole() && first.IsLocalAdmin() && !second.IsLocalHostRole() && !second.IsLocalAdmin() &&
                  roleServer.GetHostRolePlayerId() == first.GetLocalPlayerId(),
              "the client with the server's key has the host role and is an admin; the other neither");
        std::vector<Session::HostRoleCommand> commands;
        roleServer.SetHostRoleCommandHandler([&commands](const Session::HostRoleCommand& command)
                                       { commands.push_back(command); });
        const bool firstSent = first.SendHostRoleCommand({NetworkProtocol::HostRoleCommandKind::Save, "00000004", "At the bar", true});
        const bool secondSent = second.SendHostRoleCommand({NetworkProtocol::HostRoleCommandKind::Load, "00000001"});
        run(5);
        Check(firstSent && !secondSent && commands.size() == 1 &&
                  commands[0].kind == NetworkProtocol::HostRoleCommandKind::Save && commands[0].saveName == "00000004" &&
                  commands[0].saveDescription == "At the bar" && commands[0].quickSave,
              "the host-role player's command (a save) reaches the host whole; a player without the role sends none");
        std::vector<std::pair<PlayerId, std::string>> questChanges;
        roleServer.SetQuestChangeHandler([&questChanges](PlayerId playerId, const std::string& questName, std::uint8_t action)
                                       { questChanges.push_back({playerId, questName + ":" + std::to_string(action)}); });
        const bool notSpawned = second.SendQuestChange("WorkGiver_Quest1", 1);  // (no truck yet: nothing sent)
        run(5);
        Check(!notSpawned && questChanges.empty(), "a client without its truck sends no quest change");
        commands.clear();
        first.SendHostRoleCommand({NetworkProtocol::HostRoleCommandKind::StartAdventure});
        run(5);
        Check(commands.size() == 1 && commands[0].kind == NetworkProtocol::HostRoleCommandKind::StartAdventure,
              "the host-role player's start of the caravan adventure (the lobby's end) reaches the host");
        const PlayerId firstId = first.GetLocalPlayerId();
        roleServer.SendServerStats(42.5f, [firstId](PlayerId playerId) { return playerId == firstId; });
        run(5);
        Check(first.GetServerTicksPerSecond() == 42.5f && second.GetServerTicksPerSecond() < 0.0f,
              "the server's tick rate reaches the admin (the host-role player) only");
        Check(first.IsServerViewExposed() && !second.IsServerViewExposed() &&
                  first.GetPing(second.GetLocalPlayerId()) && first.GetPing(firstId) &&
                  !second.GetPing(firstId),
              "the admin gets every player's ping and may show the server's window; the other player neither");
        std::vector<ClientSession::MessageBoxQuestion> questions;
        second.SetMessageBoxQuestionHandler([&questions](const ClientSession::MessageBoxQuestion& question)
                                            { questions.push_back(question); });
        first.SetMessageBoxQuestionHandler([&questions](const ClientSession::MessageBoxQuestion& question)
                                           { questions.push_back(question); });
        const std::uint32_t question = roleServer.AskMessageBox(second.GetLocalPlayerId(), 8801, true);
        run(5);
        Check(question != 0 && questions.size() == 1 && questions[0].question == question &&
                  questions[0].messageId == 8801 && questions[0].pause && !roleServer.GetMessageBoxAnswer(question),
              "a script's message box reaches the player asked (the story teller) only, no answer yet");
        first.AnswerMessageBox(question, 1);  // not the player asked
        second.AnswerMessageBox(question - 1, 1);  // an older question
        run(5);
        Check(!roleServer.GetMessageBoxAnswer(question), "another player's answer and an older question's are not taken");
        second.AnswerMessageBox(question, 2);
        run(5);
        Check(roleServer.GetMessageBoxAnswer(question) == std::optional<std::int32_t>(2) &&
                  roleServer.AskMessageBox(NetworkProtocol::UnassignedPlayerId, 8801, true) == 0,
              "the story teller's answer reaches the host; nobody to ask: no question");
        std::vector<std::pair<std::uint32_t, std::int32_t>> handled;
        roleServer.SetMessageBoxAnswerHandler([&handled](std::uint32_t asked, std::int32_t answer)
                                            { handled.emplace_back(asked, answer); });
        questions.clear();
        const std::uint32_t firstQuestion = roleServer.AskMessageBox(first.GetLocalPlayerId(), 8805, true);
        const std::uint32_t secondQuestion = roleServer.AskMessageBox(second.GetLocalPlayerId(), 8805, true);
        run(5);
        second.AnswerMessageBox(secondQuestion, 1);
        first.AnswerMessageBox(secondQuestion, 2);  // not its question
        run(5);
        first.AnswerMessageBox(firstQuestion, 2);
        run(5);
        Check(questions.size() == 2 && roleServer.GetMessageBoxAnswer(firstQuestion) == std::optional<std::int32_t>(2) &&
                  roleServer.GetMessageBoxAnswer(secondQuestion) == std::optional<std::int32_t>(1) &&
                  handled == std::vector<std::pair<std::uint32_t, std::int32_t>>{{secondQuestion, 1}, {firstQuestion, 2}},
              "two players' message boxes open at once: each one's answer reaches the host, in their order");
        roleServer.ForgetMessageBox(firstQuestion);
        Check(!roleServer.GetMessageBoxAnswer(firstQuestion), "a forgotten question has no answer");
        roleServer.SetMessageBoxAnswerHandler(nullptr);
        Check(!roleServer.HasHostRoleLeft(), "the server goes on while the host-role player plays");
        first.Stop();
        run(10);
        Check(roleServer.HasHostRoleLeft() && !second.IsLocalHostRole() &&
                  roleServer.GetHostRolePlayerId() == NetworkProtocol::UnassignedPlayerId,
              "its player left: the server is done, the role passes to nobody");
        roleServer.Stop();
    }

    // the host role is the key's player's, not the first to connect's; without a key nobody's
    {
        network.clear();
        held.clear();
        closedConnections.clear();
        ServerSession keyServer;
        keyServer.SetHostRoleKey("1f2e3d4c5b6a7980");
        keyServer.Start(4, serverTransport, [](const std::string&) {});
        keyServer.SetLevel("r1m1");
        MemoryTransport earlyTransport(NetworkAddress{0x7F000001, 50310});
        MemoryTransport starterTransport(NetworkAddress{0x7F000001, 50311});
        ClientSession early;
        ClientSession starter;
        early.SetHostRoleKey("0000000000000000");
        starter.SetHostRoleKey("1f2e3d4c5b6a7980");
        early.Start(serverAddress, earlyTransport, [](const std::string&) {});
        const auto run = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                keyServer.Update(now, nullptr);
                early.Update(now, nullptr);
                starter.Update(now, nullptr);
            }
        };
        run(5);
        Check(!early.IsLocalHostRole() && keyServer.GetHostRolePlayerId() == NetworkProtocol::UnassignedPlayerId,
              "a keyed server: the first client, without its key, gets no host role");
        starter.Start(serverAddress, starterTransport, [](const std::string&) {});
        run(5);
        Check(starter.IsLocalHostRole() && starter.IsLocalAdmin() && !early.IsLocalHostRole() &&
                  keyServer.GetHostRolePlayerId() == starter.GetLocalPlayerId(),
              "... the client with the key gets it, connecting second");
        keyServer.Stop();
        network.clear();
        held.clear();
        closedConnections.clear();
        ServerSession keylessServer;
        keylessServer.Start(4, serverTransport, [](const std::string&) {});
        keylessServer.SetLevel("r1m1");
        ClientSession plain;
        plain.Start(serverAddress, earlyTransport, [](const std::string&) {});
        for (int tick = 0; tick < 5; ++tick, now += 0.05)
        {
            keylessServer.Update(now, nullptr);
            plain.Update(now, nullptr);
        }
        Check(!plain.IsLocalHostRole() && keylessServer.GetHostRolePlayerId() == NetworkProtocol::UnassignedPlayerId,
              "a server without a key: the first client gets no host role");
        keylessServer.Stop();
        network.clear();
        held.clear();
        closedConnections.clear();
        ServerSession fullServer;
        fullServer.Start(2, serverTransport, [](const std::string&) {});
        fullServer.SetLevel("r1m1");
        MemoryTransport firstTransport(NetworkAddress{0x7F000001, 50312});
        MemoryTransport secondTransport(NetworkAddress{0x7F000001, 50313});
        MemoryTransport thirdTransport(NetworkAddress{0x7F000001, 50314});
        ClientSession first;
        ClientSession second;
        ClientSession third;
        first.SetLocalPlayerName("First");
        second.SetLocalPlayerName("Second");
        third.SetLocalPlayerName("Third");
        const auto runFull = [&](int ticks) {
            for (int tick = 0; tick < ticks; ++tick, now += 0.05)
            {
                fullServer.Update(now, nullptr);
                first.Update(now, nullptr);
                second.Update(now, nullptr);
                third.Update(now, nullptr);
            }
        };
        first.Start(serverAddress, firstTransport, [](const std::string&) {});
        second.Start(serverAddress, secondTransport, [](const std::string&) {});
        runFull(5);
        third.Start(serverAddress, thirdTransport, [](const std::string&) {});
        runFull(10);
        Check(third.GetJoinRefusal() == NetworkProtocol::JoinRefusal::Full && third.HasLostServer() &&
                  third.GetLocalPlayerId() == NetworkProtocol::UnassignedPlayerId && fullServer.GetClientCount() == 2 &&
                  !first.HasLostServer() && !second.HasLostServer(),
              "a full server refuses one more client and tells it why (JoinRefused Full); its players stay");
        fullServer.Stop();
    }

    // the host's check of a client's personal trigger: each player's own context, only what could have happened
    {
        using Event = PersonalTriggerContexts::Event;
        using Verdict = PersonalTriggerContexts::Verdict;
        PersonalTriggerContexts contexts;
        const std::string leave = "tr_LeavePesht";
        const std::string drive = "tr_RolikAndPosLeavePesht";
        const std::string end = "tr_RolikAndPosLeavePesht_true";
        Check(contexts.Check(1, leave, true, Event::TownLeave, true, "Pesht", "Pesht") == Verdict::Run &&
                  contexts.Check(2, leave, true, Event::TownLeave, true, "Pesht", "") == Verdict::NotInTown &&
                  contexts.Check(2, leave, true, Event::TownLeave, true, "Pesht", "Bezymyannoe") == Verdict::NotInTown,
              "a town's leave question runs only for a player inside that town");
        Check(contexts.Check(1, end, false, Event::CutsceneMoment, true, "", "") == Verdict::NotActive,
              "a trigger the level keeps deactivated is refused (no run of the player activated it)");
        contexts.SetActive(1, drive, true);
        contexts.SetActive(1, end, true);
        Check(contexts.IsActive(1, drive, false) && !contexts.IsActive(2, drive, false) &&
                  contexts.Check(1, drive, false, Event::ServerRaised, true, "", "") == Verdict::ServerRaised,
              "one player's activation is its own; a time period or a cutscene's end is never a client's to report");
        Check(contexts.Check(1, end, false, Event::CutsceneMoment, true, "", "") == Verdict::NoCutscene,
              "a cutscene's moment without a personal cutscene of the player is refused");
        contexts.StartCutscene(1);
        Check(contexts.Check(1, end, false, Event::Other, true, "", "") == Verdict::Unchecked &&
                  contexts.Check(1, end, false, Event::CutsceneMoment, false, "", "") == Verdict::NotItsEvent &&
                  contexts.Check(1, end, false, Event::CutsceneMoment, true, "", "") == Verdict::Run &&
                  contexts.Check(2, end, true, Event::CutsceneMoment, true, "", "") == Verdict::NoCutscene,
              "a cutscene's moment runs while that player's cutscene plays; unknown events are refused");
        contexts.EndCutscene(1);
        Check(!contexts.IsCutscenePlaying(1) &&
                  contexts.Check(1, end, false, Event::CutsceneMoment, true, "", "") == Verdict::NoCutscene,
              "an ended cutscene has no moments");
        contexts.SetActive(1, end, false);
        contexts.SetActive(2, end, true);
        contexts.ResetAll(end);
        Check(!contexts.IsActive(1, end, false) && !contexts.IsActive(2, end, false) && contexts.IsActive(1, end, true),
              "a deactivation is the player's own; a change by no player's script makes every player's the level's");
        contexts.ForgetPlayer(1);
        Check(!contexts.IsActive(1, drive, false), "a player that left keeps no context");
    }

    // how long a cutscene plays, and a voice's length
    {
        // Pesht's crossing: FlyAround(6, 0, 10, 5, ...) with SetCinematicFadeParams(0, 1), a fade of 1 s
        const double crossing = CutsceneTime::GetSeconds({{5.0f, 0.0f, 1.0f, false}}, {}, 60.0);
        const double withLine = CutsceneTime::GetSeconds({{5.0f, 0.0f, 1.0f, false}}, {{0.25f, 8.0f, 9.5f}}, 60.0);
        const double waiting = CutsceneTime::GetSeconds({{5.0f, 0.0f, 1.0f, true}}, {}, 60.0);
        const double waitingShared = CutsceneTime::GetSeconds({{5.0f, 0.0f, 1.0f, true}}, {}, 0.0);
        // r1m3's ARGUMENDIE lines: records 8, 4, 8, 4, 8 s, voices 7.4, 6.7, 9.5, 1.2, 8.1 s, delays 1, 0.25 x 4
        const double argument = CutsceneTime::GetSeconds(
            {}, {{1.0f, 8.0f, 7.4f}, {0.25f, 4.0f, 6.7f}, {0.25f, 8.0f, 9.5f}, {0.25f, 4.0f, 1.2f}, {0.25f, 8.0f, 8.1f}}, 0.0);
        Check(std::abs(crossing - (4.0 + 2.0)) < 1e-6 && std::abs(withLine - crossing - 9.75) < 1e-6 &&
                  std::abs(waiting - crossing - 60.0) < 1e-6 && std::abs(waitingShared - crossing) < 1e-6 &&
                  std::abs(argument - (2.0 + 8.0 + 6.7 + 9.5 + 4.0 + 8.1)) < 1e-4,
              "a cutscene's length: its items' phases, its lines (the longer of time and voice), a waiting item as asked");
        // an Ogg Vorbis file: its first page the identification header (22050 Hz), its last page's granule 66150
        std::vector<std::uint8_t> ogg(27, 0);
        std::copy_n("OggS", 4, ogg.begin());
        ogg[26] = 1;           // one segment
        ogg.push_back(30);     // ... of the header's 30 bytes
        const std::uint8_t header[16] = {1, 'v', 'o', 'r', 'b', 'i', 's', 0, 0, 0, 0, 1, 0x22, 0x56, 0, 0};
        ogg.insert(ogg.end(), std::begin(header), std::end(header));
        ogg.resize(ogg.size() + 14, 0);
        std::vector<std::uint8_t> last(27, 0);
        std::copy_n("OggS", 4, last.begin());
        last[6] = 0x66;  // 66150 = 0x10266
        last[7] = 0x02;
        last[8] = 0x01;
        ogg.insert(ogg.end(), last.begin(), last.end());
        const std::optional<double> seconds = CutsceneTime::GetOggVorbisSeconds(ogg);
        Check(seconds && std::abs(*seconds - 3.0) < 1e-9 && !CutsceneTime::GetOggVorbisSeconds(std::vector<std::uint8_t>(40, 7)),
              "an Ogg Vorbis voice's length: its samples over its rate; no such file: none");
    }

    // the host's check of an inventory window's work: nothing made up
    {
        const std::map<std::string, std::int32_t> chests{{"potato", 3}, {"hornet01", 1}};
        const std::map<std::string, std::int32_t> trunk{{"fuel", 2}, {"vulcan01", 1}};
        const std::map<std::string, std::string> slots{{"CABIN_SMALL_GUN", "pkt01"}, {"CABIN", "cabin01"}};
        InventoryCheck check = CheckInventoryChange(chests, trunk, slots, {{"potato", 2}, {"fuel", -1}}, {});
        Check(check.valid && check.trunk == std::map<std::string, std::int32_t>{{"fuel", 1}, {"potato", 2}, {"vulcan01", 1}} &&
                  check.ground == std::map<std::string, std::int32_t>{{"fuel", 1}, {"hornet01", 1}, {"potato", 1}},
              "taken from the chests and put down: the trunk and what is left on the ground");
        check = CheckInventoryChange(chests, trunk, slots, {{"pkt01", 1}}, {{"CABIN_SMALL_GUN", "hornet01"}});
        Check(check.valid && check.trunk.at("pkt01") == 1 &&
                  check.ground == std::map<std::string, std::int32_t>{{"potato", 3}},
              "a gun from a chest onto a slot, the slot's gun into the trunk");
        check = CheckInventoryChange(chests, trunk, slots, {{"vulcan01", -1}}, {{"CABIN_SMALL_GUN", "vulcan01"}});
        Check(check.valid && check.ground.at("pkt01") == 1 && !check.trunk.contains("vulcan01"),
              "a gun from the trunk onto a slot, the slot's gun left on the ground");
        Check(!CheckInventoryChange(chests, trunk, slots, {{"potato", 4}}, {}).valid,
              "more taken than the chests had: refused");
        Check(!CheckInventoryChange(chests, trunk, slots, {{"fuel", -3}}, {}).valid,
              "more out of the trunk than it has: refused");
        Check(!CheckInventoryChange(chests, trunk, slots, {}, {{"CABIN_SMALL_GUN", "vulcan01"}}).valid,
              "a gun onto a slot from nowhere: refused");
        Check(!CheckInventoryChange({}, trunk, slots, {{"pkt01", 1}, {"gold", 1}}, {{"CABIN_SMALL_GUN", ""}}).valid,
              "only the slot's gun may go into the trunk: refused");
        Check(CheckInventoryChange({}, trunk, slots, {{"pkt01", 1}}, {{"CABIN_SMALL_GUN", ""}}).valid,
              "a slot's gun into the trunk without chests");
        Check(GadgetSlotIndex(GadgetSlotName(1)) == 1 && !GadgetSlotIndex("CABIN_SMALL_GUN") && !GadgetSlotIndex("GADGET#") &&
                  !GadgetSlotIndex("GADGET#1x") && !GadgetSlotIndex("GADGET#-1"),
              "a cabin's gadget slot has a name of its own, read back to its number");
        const std::map<std::string, std::int32_t> gadgetTrunk{{"add_damage_energy", 2}};
        check = CheckInventoryChange({}, gadgetTrunk, {}, {{"add_damage_energy", -1}}, {{GadgetSlotName(0), "add_damage_energy"}});
        Check(check.valid && check.ground.empty() && check.trunk.at("add_damage_energy") == 1,
              "a gadget from the trunk into a gadget slot: nothing left on the ground");
    }

    // the host's check of a deal in a town
    {
        const auto price = [](const NetworkProtocol::TownDealAmount& amount) -> std::optional<std::int32_t>
        {
            if (amount.slotName == "NONE")
            {
                return std::nullopt;
            }
            if (amount.slotName == "SOLD")
            {
                return -30;  // the player gets money
            }
            return static_cast<std::int32_t>(std::lround(amount.amount * 2.0f));
        };
        const NetworkProtocol::TownDeal deal{NetworkProtocol::TownDealKind::Repair, "town_a", 50,
                                             {{"CHASSIS", -1, 20.0f}, {"CABIN", -1, 5.0f}}};
        TownDealCheck check = CheckTownDeal(deal, 100, price);
        Check(check.valid && check.price == 50 && check.money == 50, "a repair: priced by the host, the money after");
        Check(CheckTownDeal(deal, 50, price).valid && CheckTownDeal(deal, 50, price).money == 0,
              "exactly the money it has: done");
        check = CheckTownDeal(deal, 49, price);
        Check(!check.valid && check.money == 49 && !check.reason.empty(), "too little money: refused, the money kept");

        Check(!CheckTownDeal(deal, std::nullopt, price).valid, "unknown money: refused");
        Check(!CheckTownDeal({NetworkProtocol::TownDealKind::Repair, "town_a", 0, {}}, 100, price).valid,
              "nothing in it: refused");
        Check(!CheckTownDeal({NetworkProtocol::TownDealKind::Repair, "town_a", 0, {{"CABIN", -1, 1.0f}, {"CABIN", -1, 1.0f}}},
                             100, price)
                   .valid,
              "the same part twice: refused");
        Check(CheckTownDeal({NetworkProtocol::TownDealKind::Recharge, "town_a", 0, {{"", 0, 1.0f}, {"", 1, 1.0f}}}, 100,
                            price)
                  .valid,
              "two guns' shells: done");
        Check(!CheckTownDeal({NetworkProtocol::TownDealKind::Repair, "town_a", 0, {{"NONE", -1, 1.0f}}}, 100, price).valid,
              "a part without a price: refused");
        check = CheckTownDeal({NetworkProtocol::TownDealKind::Cabin, "town_a", 0, {{"SOLD", -1, 1.0f, 7, 8}}}, 5, price);
        Check(check.valid && check.price == -30 && check.money == 35, "a trade that pays the player: the money grows");
        check = CheckTownDeal({NetworkProtocol::TownDealKind::Cabin, "town_a", 0,
                               {{"SOLD", -1, 1.0f, 7, 8}, {"CABIN", -1, 20.0f, 3, 4}}},
                              15, price);
        Check(check.valid && check.price == 10 && check.money == 5, "a sale pays for a purchase in the same trade");
        check = CheckTownDeal({NetworkProtocol::TownDealKind::Item, "town_a", 0,
                               {{"", 0, 1.0f, -1, 9}, {"", 1, 1.0f, -1, 9}, {"", 2, 1.0f, -1, 9}}},
                              10, price);
        Check(check.valid && check.price == 6 && check.money == 4, "three items bought: each priced");
        Check(!CheckTownDeal({NetworkProtocol::TownDealKind::Item, "town_a", 0, {{"", 0, 1.0f, -1, 9}, {"", 0, 1.0f, -1, 9}}},
                             10, price)
                   .valid,
              "an item's number twice: refused");
    }

    // a client in the host's level takes the host's world before its truck spawned (the host does not
    // send it again); what is its truck's (the given trunk, rewards) waits for that truck
    {
        const NetworkAddress keepServerAddress{0x7F000001, 27100};
        const NetworkAddress keepClientAddress{0x7F000001, 50100};
        MemoryTransport keepServerTransport(keepServerAddress);
        MemoryTransport keepClientTransport(keepClientAddress);
        ServerSession keepServer;
        ClientSession keepClient;
        Listen(keepClient);
        keepServer.Start(4, keepServerTransport, [](const std::string&) {});
        keepClient.Start(keepServerAddress, keepClientTransport, [](const std::string&) {});
        double clock = 1000.0;
        const auto tick = [&](int ticks) {
            for (int index = 0; index < ticks; ++index, clock += 0.05)
            {
                keepServer.Update(clock, nullptr);
                keepClient.Update(clock, nullptr);
            }
        };
        tick(3);
        keepServer.SetLevel("r1m1");
        tick(3);
        for (const WaitingPlayer& player : keepServer.GetPlayersWaitingToJoin())
        {
            keepServer.AdmitPlayer(player.playerId);
        }
        tick(3);
        if (const std::optional<std::string> level = keepClient.TakeLevelToLoad())
        {
            keepClient.SetLocalLevel(*level);
            keepClient.SetLocalReady();
        }
        tick(3);
        const PlayerId keepId = keepClient.GetLocalPlayerId();
        SceneEvents::PlayerControls controls;
        controls.playersWithoutControl = {{0, 1}};
        keepServer.SendSceneEvent(controls);
        keepServer.SetWeather(3, 1);
        keepServer.GiveReward(keepId, 250);
        keepServer.GiveInventory(keepId, {{7, 2}}, {});
        tick(3);
        std::size_t resends = 0;
        for (int index = 0; index < 20; ++index, clock += 0.05)
        {
            keepServer.Update(clock, nullptr);
            for (const Datagram& datagram : network[keepClientAddress])
            {
                NetworkProtocol::Message message;
                resends += NetworkProtocol::Decode(datagram.bytes, message) &&
                           (NetworkProtocol::GetType(message) == NetworkProtocol::MessageType::SceneEvent ||
                            NetworkProtocol::GetType(message) == NetworkProtocol::MessageType::Weather ||
                            NetworkProtocol::GetType(message) == NetworkProtocol::MessageType::PlayerReward);
            }
            keepClient.Update(clock, nullptr);
        }
        const std::vector<SceneEvent> events = keepClient.TakeSceneEvents();
        Check(keepClient.GetJoinStep() == ClientSession::JoinStep::WaitingForPlace && events.size() == 1 &&
                  events.front() == SceneEvent(controls) && keepClient.GetServerWeather() == 3 && resends == 0,
              std::format("a client without a truck takes the host's world at once, nothing is sent again ({})", resends));
        Check(!keepClient.GetOwnInventory() && InboxOf(keepClient).TakeRewards().empty() && keepServer.IsGivingInventory(keepId),
              "... but its truck's trunk and rewards wait for the truck (the trunk unacknowledged until in it)");
        SpawnOrder place;
        place.prototypeName = "Ural01";
        keepServer.SendSpawn(keepId, place);
        tick(3);
        if (keepClient.GetSpawn())
        {
            keepClient.SetSpawned();
        }
        const std::vector<std::int32_t> rewards = InboxOf(keepClient).TakeRewards();
        Check(keepClient.GetOwnInventory() && keepClient.GetOwnInventory()->size() == 1 &&
                  rewards == std::vector<std::int32_t>{250},
              "once spawned, the truck gets the trunk and the rewards");
        {
            // a state's time is its game's (that clock placed by the quickest delivery): one held up
            // on the way keeps the time it was read
            const VehicleSnapshot moving = MakeVehicle(5.0f);
            keepClient.Update(clock, &moving);
            keepServer.Update(clock, nullptr);
            const double sentAt = clock + 0.05;
            keepClient.Update(sentAt, &moving);
            keepServer.Update(sentAt + 0.2, nullptr);  // 0.2 s on the way
            clock = sentAt + 0.25;
            const auto stored = keepServer.GetRemotePlayers().find(keepId);
            Check(stored != keepServer.GetRemotePlayers().end() && std::abs(stored->second.stateTime - sentAt) < 0.005 &&
                      stored->second.lastStateTime == sentAt + 0.2,
                  "a state 0.2 s late keeps its time of reading (its age does not jump)");
        }
        {
            std::vector<std::string> questChanges;
            keepServer.SetQuestChangeHandler([&questChanges, keepId](PlayerId playerId, const std::string& questName, std::uint8_t action)
                                           { questChanges.push_back(std::format("{} {} {}", playerId == keepId, questName, action)); });
            const bool sent = keepClient.SendQuestChange("WorkGiver_Quest1", 1);
            tick(3);
            Check(sent && questChanges == std::vector<std::string>{"true WorkGiver_Quest1 1"},
                  "a playing client's blocked quest change reaches the host with its player");
            keepServer.SetQuestChangeHandler({});
        }
        keepServer.SetLevel("r1m2");
        tick(3);
        Check(keepClient.GetJoinStep() != ClientSession::JoinStep::Playing && keepClient.GetServerWeather() < 0 &&
                  keepClient.TakeSceneEvents().empty(),
              "the host's next level: the world kept of the level before is gone");
        keepClient.Stop();
        keepServer.Stop();
        // the same client (its game still running) joins a new server: its first truck there is life 1
        // again, as its truck on the server before was
        network.clear();  // (the old host's last messages: not this server's)
        held.clear();
        closedConnections.clear();
        ServerSession newServer;
        newServer.Start(4, keepServerTransport, [](const std::string&) {});
        keepClient.Start(keepServerAddress, keepClientTransport, [](const std::string&) {});
        const auto tickNew = [&](int ticks) {
            for (int index = 0; index < ticks; ++index, clock += 0.05)
            {
                newServer.Update(clock, nullptr);
                keepClient.Update(clock, nullptr);
            }
        };
        tickNew(3);
        newServer.SetLevel("r1m1");
        tickNew(3);
        for (const WaitingPlayer& player : newServer.GetPlayersWaitingToJoin())
        {
            newServer.AdmitPlayer(player.playerId);
        }
        tickNew(3);
        if (const std::optional<std::string> level = keepClient.TakeLevelToLoad())
        {
            keepClient.SetLocalLevel(*level);
            keepClient.SetLocalReady();
        }
        tickNew(3);
        newServer.SendSpawn(keepClient.GetLocalPlayerId(), place);
        tickNew(3);
        const std::optional<SpawnOrder> again = keepClient.GetSpawn();
        Check(again && again->life == 1, "a client from a server before takes a new server's first truck (life 1 again)");
        keepClient.Stop();
        newServer.Stop();
    }

    // the voice chat: a client's frames reach only the players that hear it, each told on which
    // channels - the members of its caravan anywhere, the players within the local voice distance
    {
        {
            NetworkProtocol::VoiceFramePacket message;
            message.playerId = 2;
            message.sequence = 41;
            message.voiceChannels = NetworkProtocol::VoiceChannels::All;
            message.voiceData = {1, 2, 3};
            NetworkProtocol::VoiceFramePacket decoded;
            Check(DecodePacket(NetworkProtocol::Encode(message), decoded) && decoded.playerId == 2 &&
                      decoded.sequence == 41 && decoded.voiceChannels == NetworkProtocol::VoiceChannels::All &&
                      decoded.voiceData == message.voiceData,
                  "VoiceFrame survives encode/decode");
            message.voiceChannels = 4;
            Check(!DecodePacket(NetworkProtocol::Encode(message), decoded), "a VoiceFrame on no known channel is refused");
        }
        const NetworkAddress voiceServerAddress{0x7F000001, 27200};
        MemoryTransport voiceServerTransport(voiceServerAddress);
        ServerSession voiceServer;
        std::deque<MemoryTransport> voiceTransports;
        std::deque<ClientSession> talkers(3);
        std::vector<std::vector<VoiceFrame>> heard(3);
        const float places[3] = {0.0f, 50.0f, 150.0f};  // m along x: the second near the first, the third far
        voiceServer.Start(4, voiceServerTransport, [](const std::string&) {});
        voiceServer.SetVoiceChat(NetworkProtocol::VoiceChatMode::CaravanAndLocal, 100.0f);
        voiceServer.SetSyncInspector(true);
        for (std::size_t index = 0; index < talkers.size(); ++index)
        {
            voiceTransports.emplace_back(NetworkAddress{0x7F000001, static_cast<std::uint16_t>(50200 + index)});
            talkers[index].Start(voiceServerAddress, voiceTransports.back(), [](const std::string&) {});
            talkers[index].SetVoiceFrameHandler([&heard, index](const VoiceFrame& frame) { heard[index].push_back(frame); });
        }
        double clock = 2000.0;
        bool driving = false;
        const auto tick = [&](int ticks) {
            for (int count = 0; count < ticks; ++count, clock += 0.05)
            {
                voiceServer.Update(clock, nullptr);
                for (std::size_t index = 0; index < talkers.size(); ++index)
                {
                    const VehicleSnapshot truck = MakeVehicle(places[index]);
                    talkers[index].Update(clock, driving ? &truck : nullptr);
                }
            }
        };
        tick(3);
        voiceServer.SetLevel("r1m1");
        tick(3);
        for (const WaitingPlayer& player : voiceServer.GetPlayersWaitingToJoin())
        {
            voiceServer.AdmitPlayer(player.playerId);
        }
        tick(3);
        for (ClientSession& talker : talkers)
        {
            if (const std::optional<std::string> level = talker.TakeLevelToLoad())
            {
                talker.SetLocalLevel(*level);
                talker.SetLocalReady();
            }
        }
        tick(3);
        for (ClientSession& talker : talkers)
        {
            SpawnOrder place;
            place.prototypeName = "Ural01";
            voiceServer.SendSpawn(talker.GetLocalPlayerId(), place);
        }
        tick(3);
        for (ClientSession& talker : talkers)
        {
            if (talker.GetSpawn())
            {
                talker.SetSpawned();
            }
        }
        driving = true;
        tick(5);
        Check(talkers[0].GetJoinStep() == ClientSession::JoinStep::Playing &&
                  talkers[2].GetJoinStep() == ClientSession::JoinStep::Playing &&
                  voiceServer.IsSyncInspectorEnabled() && talkers[0].IsSyncInspectorEnabled() &&
                  talkers[0].GetServerVoiceChatMode() == NetworkProtocol::VoiceChatMode::CaravanAndLocal &&
                  talkers[0].GetServerLocalVoiceDistance() == 100.0f,
              "the clients play and know the host's voice chat (Welcome)");
        CaravanState caravan;
        caravan.leaderId = talkers[0].GetLocalPlayerId();
        caravan.storyTellerId = caravan.leaderId;
        caravan.memberIds = {talkers[0].GetLocalPlayerId(), talkers[2].GetLocalPlayerId()};  // the near one is no member
        voiceServer.SetCaravan(caravan);
        tick(3);
        const std::vector<std::uint8_t> packet = {9, 8, 7};
        // what the near and the far player hear of one frame of the first on these channels
        const auto talk = [&](std::uint8_t channels) {
            heard = std::vector<std::vector<VoiceFrame>>(3);
            const bool sent = talkers[0].SendVoiceFrame(channels, packet);
            tick(3);
            const auto heardOn = [&](std::size_t index) {
                return heard[index].size() == 1 && heard[index][0].data == packet &&
                               heard[index][0].playerId == talkers[0].GetLocalPlayerId()
                           ? static_cast<int>(heard[index][0].channels)
                           : (heard[index].empty() ? 0 : -1);
            };
            return std::tuple(sent && heard[0].empty(), heardOn(1), heardOn(2));
        };
        using NetworkProtocol::VoiceChannels::Caravan;
        using NetworkProtocol::VoiceChannels::Local;
        Check(talk(Local) == std::tuple(true, int{Local}, 0), "a local voice reaches the player near, not the one far");
        Check(talk(Caravan) == std::tuple(true, 0, int{Caravan}), "a caravan voice reaches the member far, not the one near");
        Check(talk(NetworkProtocol::VoiceChannels::All) == std::tuple(true, int{Local}, int{Caravan}),
              "both: each hears it on its own channel");
        voiceServer.SetVoiceChat(NetworkProtocol::VoiceChatMode::LocalOnly, 100.0f);
        Check(talk(NetworkProtocol::VoiceChannels::All) == std::tuple(true, int{Local}, 0),
              "the host passes on only the channels its mode allows");
        for (ClientSession& talker : talkers)
        {
            talker.Stop();
        }
        voiceServer.Stop();
    }

    // a game object's save (as EngineObject::SaveXml writes it) in its binary form and back
    {
        const std::string_view truck =
            "<?xml version=\"1.0\" encoding=\"windows-1251\" standalone=\"yes\" ?>\n"
            "<Object\n\tName=\"PlayerCar\"\n\tBelong=\"1100\"\n\tPrototype=\"FighterMenu\"\n"
            "\tPos=\"1323.655 247.025 486.077\"\n\tRot=\"-0.003 0.564 -0.002 0.826\"\n\tSkin=\"4\">\n"
            "\t<Parts>\n\t\t<CHASSIS\n\t\t\tpresent=\"1\"\n\t\t\tBelong=\"1100\"\n\t\t\tPrototype=\"fighterChassis\"\n"
            "\t\t\tFuel=\"449.455\" />\n"
            "\t\t<CABIN present=\"1\" Prototype=\"cab01\" Health=\"0.000\" Odd=\"-0.000\" Lead=\"007\""
            " Name=\"a &quot;b&quot; &amp; c\" />\n\t</Parts>\n\n\t<Repository />\n</Object>\n";
        const std::vector<std::uint8_t> encoded = ObjectXmlCodec::Encode(truck);
        const std::optional<std::string> decoded = ObjectXmlCodec::Decode(encoded);
        Check(!encoded.empty() && encoded.size() < truck.size(),
              std::format("a serialized truck's binary form is smaller ({} of {} bytes)", encoded.size(), truck.size()));
        Check(decoded == truck, "it decodes to exactly the same text");
        std::vector<std::uint8_t> cut = encoded;
        cut.resize(cut.size() - 3);
        Check(!ObjectXmlCodec::Decode(cut), "a cut form is refused");
        Check(ObjectXmlCodec::Encode("").empty() && !ObjectXmlCodec::Decode({}), "no text: no form, no form: no text");

        NetworkProtocol::SpawnPacket spawn;
        spawn.objectData = encoded;
        NetworkProtocol::SpawnPacket spawnBack;
        Check(DecodePacket(NetworkProtocol::Encode(spawn), spawnBack) && spawnBack.objectData == encoded &&
                  ObjectXmlCodec::Decode(spawnBack.objectData) == truck,
              "a Spawn carries the serialized truck");

        // a serialized gun (its affixes) with its slot in an Appearance
        const std::string_view gun = "<?xml version=\"1.0\" encoding=\"windows-1251\" standalone=\"yes\" ?>\n"
                                     "<Object\n\tFlags=\"16\"\n\tBelong=\"1100\"\n\tPrototype=\"specter01\"\n"
                                     "\tPrice=\"656.192\"\n\tAccuracy=\"88.712\"\n\tAffixesWasApplied=\"1\">\n"
                                     "\t<Suffix\n\t\tname=\"with_laser_sight_gun\"\n\t\ttargetResource=\"GUN\" />\n</Object>\n";
        NetworkProtocol::AppearancePacket looks;
        looks.playerId = 2;
        looks.appearance.skin = 3;
        looks.appearance.parts = {{"CABIN", "bugCab02"}, {"CABIN_SMALL_GUN", "specter01", ObjectXmlCodec::Encode(gun)}};
        NetworkProtocol::AppearancePacket looksBack;
        Check(DecodePacket(NetworkProtocol::Encode(looks), looksBack) && looksBack.appearance == looks.appearance &&
                  looksBack.appearance.parts[0].serialized.empty() &&
                  ObjectXmlCodec::Decode(looksBack.appearance.parts[1].serialized) == gun,
              std::format("an Appearance carries a serialized gun ({} bytes)", looks.appearance.parts[1].serialized.size()));
        looks.appearance.parts[1].serialized.assign(NetworkProtocol::MaximumSerializedPartBytes + 1, 0);
        Check(DecodePacket(NetworkProtocol::Encode(looks), looksBack) && looksBack.appearance.parts[1].serialized.empty() &&
                  looksBack.appearance.parts[1].prototypeName == "specter01",
              "a serialized part over the limit is left out, its prototype still sent");
    }

    // ---- every message without a check of its own: its bytes come back the same
    {
        const auto roundTrip = [&]<class Packet>(const Packet& packet, std::string_view name)
        {
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(packet);
            Packet back;
            Check(DecodePacket(bytes, back) && NetworkProtocol::Encode(back) == bytes,
                  std::format("{} survives encode/decode", name));
        };
        NetworkProtocol::CinematicSkipPacket cinematicSkip;
        cinematicSkip.sequence = 3;
        cinematicSkip.seenSceneEvents = 12;
        roundTrip(cinematicSkip, "CinematicSkip");
        NetworkProtocol::PersonalTriggerPacket personalTrigger;
        personalTrigger.triggerName = "tr_LeavePesht";
        personalTrigger.eventId = 71;
        roundTrip(personalTrigger, "PersonalTrigger");
        roundTrip(NetworkProtocol::PersonalCutsceneEndPacket{3, true}, "PersonalCutsceneEnd");
        roundTrip(NetworkProtocol::CinematicCopyEndedPacket{12}, "CinematicCopyEnded");
        roundTrip(NetworkProtocol::MoneyTransferPacket{3, 1500}, "MoneyTransfer");
        roundTrip(NetworkProtocol::MoneyTransferResultPacket{2, 3, 1500, true}, "MoneyTransferResult");
        NetworkProtocol::HostRoleCommandPacket hostRoleCommand;
        hostRoleCommand.hostRoleCommand = NetworkProtocol::HostRoleCommandKind::Load;
        hostRoleCommand.saveName = "00000003";
        hostRoleCommand.saveDescription = "1-2";
        hostRoleCommand.quickSave = true;
        roundTrip(hostRoleCommand, "HostRoleCommand");
        NetworkProtocol::JoinPacket join;
        join.levelName = "r1m1";
        join.levelNumber = 2;
        join.levelHeld = true;
        roundTrip(join, "Join");
        NetworkProtocol::LeavePacket leave;
        leave.playerId = 2;
        roundTrip(leave, "Leave");
        NetworkProtocol::LevelChangePacket levelChange;
        levelChange.levelName = "r1m2";
        levelChange.levelNumber = 4;
        roundTrip(levelChange, "LevelChange");
        NetworkProtocol::MapCellsPacket mapCells;
        mapCells.levelName = "r1m1";
        mapCells.cells = {1, 7, 300};
        roundTrip(mapCells, "MapCells");
        NetworkProtocol::TownPricesPacket townPrices;
        townPrices.levelName = "r1m1";
        townPrices.townName = "TheTown";
        townPrices.prices = {{12, 50.0f, 40.5f}, {30, -3.0f, -2.0f}};
        roundTrip(townPrices, "TownPrices");
        NetworkProtocol::MessageBoxAnswerPacket boxAnswer;
        boxAnswer.sequence = 5;
        boxAnswer.messageBoxAnswer = 1;
        roundTrip(boxAnswer, "MessageBoxAnswer");
        NetworkProtocol::MessageBoxQuestionPacket boxQuestion;
        boxQuestion.sequence = 5;
        boxQuestion.messageBoxId = 44;
        boxQuestion.messageBoxPause = true;
        roundTrip(boxQuestion, "MessageBoxQuestion");
        NetworkProtocol::NavPointPacket navPoint;
        navPoint.levelName = "r1m1";
        navPoint.present = true;
        navPoint.position = Vector3(1.0f, 2.0f, 3.0f);
        navPoint.playerId = 1;
        roundTrip(navPoint, "NavPoint");
        NetworkProtocol::PlayerRewardPacket reward;
        reward.sequence = 2;
        reward.money = -250;
        roundTrip(reward, "PlayerReward");
        NetworkProtocol::QuestChangePacket questChange;
        questChange.questName = "d_Village1_Quest";
        questChange.questAction = 1;
        roundTrip(questChange, "QuestChange");
        NetworkProtocol::ServerStatsPacket serverStats;
        serverStats.ticksPerSecond = 59.5f;
        serverStats.serverViewExposed = true;
        serverStats.playerPings = {{1, 30}, {2, 45}};
        roundTrip(serverStats, "ServerStats");
        NetworkProtocol::ShotResultsPacket shotResults;
        shotResults.lastShot = 9;
        shotResults.serverTime = 1200;
        shotResults.targets.push_back({SharedVehicleReference{SharedVehicleReference::Kind::World, 77}, 12.5f});
        roundTrip(shotResults, "ShotResults");
        roundTrip(NetworkProtocol::GetUnstuckRequestPacket{}, "GetUnstuckRequest");
        NetworkProtocol::GetUnstuckResultPacket getUnstuckResult;
        getUnstuckResult.position = Vector3(1.0f, 2.0f, 3.0f);
        getUnstuckResult.rotation = Quaternion{0.0f, 0.5f, 0.0f, 0.5f};
        NetworkProtocol::Message decodedUnstuck;
        Check(NetworkProtocol::Decode(NetworkProtocol::Encode(getUnstuckResult), decodedUnstuck) &&
                  std::holds_alternative<NetworkProtocol::GetUnstuckResultPacket>(decodedUnstuck) &&
                  std::get<NetworkProtocol::GetUnstuckResultPacket>(decodedUnstuck).position.y == 2.0f &&
                  std::get<NetworkProtocol::GetUnstuckResultPacket>(decodedUnstuck).rotation.w == 0.5f,
              "GetUnstuckResult keeps its place and rotation");
        NetworkProtocol::ShotsPacket shots;
        NetworkProtocol::Shot shot;
        shot.number = 9;
        shot.weapon = 1;
        shot.muzzle = Vector3(1.0f, 2.0f, 3.0f);
        shot.direction = Vector3(0.0f, 0.0f, 1.0f);
        shot.viewTime = 1100;
        shots.shots.push_back(shot);
        shot.number = 10;  // a rocket with its target
        shot.target = {SharedVehicleReference::Kind::World, 77};
        shots.shots.push_back(shot);
        NetworkProtocol::Ram ram;
        ram.viewTime = 1200;
        ram.vehicle = {SharedVehicleReference::Kind::Player, 3};
        ram.slot = "CABIN_SLOT";
        ram.vehicleSlot = "BASKET_SLOT";
        ram.point = Vector3(1.0f, 2.0f, 3.0f);
        ram.normal = Vector3(0.0f, 0.0f, -1.0f);
        ram.velocity = Vector3(0.0f, 0.0f, 20.0f);
        shots.rams.push_back(ram);
        roundTrip(shots, "Shots");
        NetworkProtocol::Message decodedShots;
        Check(NetworkProtocol::Decode(NetworkProtocol::Encode(shots), decodedShots) &&
                  std::holds_alternative<NetworkProtocol::ShotsPacket>(decodedShots) &&
                  std::get<NetworkProtocol::ShotsPacket>(decodedShots).shots.size() == 2 &&
                  std::get<NetworkProtocol::ShotsPacket>(decodedShots).shots[0].target.kind == SharedVehicleReference::Kind::None &&
                  std::get<NetworkProtocol::ShotsPacket>(decodedShots).shots[1].target == shot.target &&
                  std::get<NetworkProtocol::ShotsPacket>(decodedShots).rams.size() == 1 &&
                  std::get<NetworkProtocol::ShotsPacket>(decodedShots).rams[0].vehicle == ram.vehicle &&
                  std::get<NetworkProtocol::ShotsPacket>(decodedShots).rams[0].vehicleSlot == "BASKET_SLOT" &&
                  std::get<NetworkProtocol::ShotsPacket>(decodedShots).rams[0].velocity.z == 20.0f,
              "Shots keep each shot's target and the rams");
        NetworkProtocol::VoteCastPacket voteCast;
        voteCast.sequence = 4;
        voteCast.voteCast = {7, VoteChoice::Agree};
        roundTrip(voteCast, "VoteCast");
        NetworkProtocol::VoteStatePacket voteState;
        voteState.sequence = 6;
        voteState.castSequence = 4;
        SharedVote vote;
        vote.id = 7;
        vote.reasonTextId = "ep_mp_VoteSkipCinematic";
        vote.reasonArguments = {"first"};
        vote.agree = 1;
        vote.voters = 2;
        vote.ownChoice = VoteChoice::Agree;
        voteState.votes.push_back(vote);
        roundTrip(voteState, "VoteState");
        NetworkProtocol::WorldVehicleDestroyedPacket worldDestroyed;
        worldDestroyed.objectId = 77;
        worldDestroyed.damageSource = {SharedVehicleReference::Kind::Player, 2};
        worldDestroyed.deathKind = 1;
        roundTrip(worldDestroyed, "WorldVehicleDestroyed");
        // every value the game's damage type takes (EngineVehicle::DeathKind): its last, a name the game does not know
        worldDestroyed.deathKind = NetworkProtocol::MaximumDeathKind;
        Check(NetworkProtocol::MaximumDeathKind == 4, "the death kinds go up to the game's last damage type (4)");
        roundTrip(worldDestroyed, "WorldVehicleDestroyed with the last death kind");
        NetworkProtocol::WorldVehicleRemovedPacket worldRemoved;
        worldRemoved.objectId = 77;
        roundTrip(worldRemoved, "WorldVehicleRemoved");
        NetworkProtocol::WorldVehicleSpawnPacket worldSpawn;
        worldSpawn.vehicle.objectId = 78;
        worldSpawn.vehicle.objectName = "Wanderer";
        worldSpawn.vehicle.team = {"BanditTeam", "team", 4242};
        worldSpawn.vehicle.vehicle = MakeVehicle(3.0f);
        worldSpawn.appearance.skin = 6;
        worldSpawn.appearance.parts = {{"CABIN", "cabinBug01"}};
        roundTrip(worldSpawn, "WorldVehicleSpawn");
    }

    // ---- a truck's state with a NaN is refused
    {
        NetworkProtocol::StatePacket state;
        state.playerId = 1;
        state.vehicle.position = Vector3(1.0f, 2.0f, 3.0f);
        NetworkProtocol::StatePacket stateBack;
        Check(DecodePacket(NetworkProtocol::Encode(state), stateBack) && stateBack.vehicle.position.y == 2.0f,
              "a truck's state survives encode/decode");
        state.vehicle.linearVelocity.x = std::numeric_limits<float>::quiet_NaN();
        state.vehicle.position.z = std::numeric_limits<float>::infinity();
        Check(DecodePacket(NetworkProtocol::Encode(state), stateBack) && stateBack.vehicle.linearVelocity.x == 0.0f &&
                  stateBack.vehicle.position.z == NetworkProtocol::MaximumVectorComponent,
              "a truck's NaN velocity is sent as 0, an infinite place as far as a place goes");
        state.vehicle.linearVelocity.x = 12345.5f;  // a value to find in the bytes
        std::vector<std::uint8_t> forged = NetworkProtocol::Encode(state);
        NetworkProtocol::Message anyMessage;
        Check(ForgeFloat(forged, 12345.5f, std::numeric_limits<float>::quiet_NaN()) && !NetworkProtocol::Decode(forged, anyMessage),
              "a truck's state with a NaN velocity is refused");
        forged = NetworkProtocol::Encode(state);
        Check(ForgeFloat(forged, 12345.5f, 2.0f * NetworkProtocol::MaximumVectorComponent) && !NetworkProtocol::Decode(forged, anyMessage),
              "a truck's state with a speed beyond any of the game's is refused");
        state.vehicle.linearVelocity.x = 0.0f;
        state.vehicle.position.z = 3.0f;
        state.vehicle.throttle = 7.0f;
        state.vehicle.steer = -3.0f;
        state.vehicle.brake = -1.0f;
        state.healing = 5.0f;
        Check(DecodePacket(NetworkProtocol::Encode(state), stateBack) && stateBack.vehicle.throttle == 1.0f &&
                  stateBack.vehicle.steer == -1.0f && stateBack.vehicle.brake == 0.0f && stateBack.healing == 5.0f,
              "a truck's throttle, steer and brake are read within the game's ranges");
        state.healing = 12345.5f;
        forged = NetworkProtocol::Encode(state);
        Check(ForgeFloat(forged, 12345.5f, -1.0f) && !NetworkProtocol::Decode(forged, anyMessage),
              "a truck's state with healing below 0 is refused");
    }

    // ---- every message: a cut one, or one with a byte changed, is refused or read as a valid message (one that is
    // written and read again), never read beyond its bytes
    {
        std::vector<NetworkProtocol::Message> samples;
        // every message as it is made empty, and a scene event of every kind
        [&samples]<std::size_t... Index>(std::index_sequence<Index...>)
        {
            (samples.emplace_back(std::in_place_index<Index>), ...);
        }(std::make_index_sequence<std::variant_size_v<NetworkProtocol::Message>>());
        [&samples]<std::size_t... Index>(std::index_sequence<Index...>)
        {
            (samples.emplace_back(NetworkProtocol::SceneEventPacket{7, 9, SceneEvent(std::in_place_index<Index>)}), ...);
        }(std::make_index_sequence<std::variant_size_v<SceneEvent>>());
        // and some with lists, strings, floats and blobs to cut
        NetworkProtocol::StatePacket fullState;
        fullState.vehicle = MakeVehicle(3.0f);
        fullState.vehicle.weaponsAmmunition = {{4, 120}, {1, 9}};
        samples.push_back(fullState);
        NetworkProtocol::WorldVehicleSpawnPacket fullSpawn;
        fullSpawn.vehicle.objectId = 1001;
        fullSpawn.vehicle.objectName = "Wanderer";
        fullSpawn.vehicle.vehicle = MakeVehicle(1.0f);
        fullSpawn.appearance.parts = {{"CABIN", "cabinBug01", {1, 2, 3}}};
        samples.push_back(fullSpawn);
        NetworkProtocol::HelloPacket fullHello;
        fullHello.playerName = "Player";
        fullHello.levelName = "r1m1";
        fullHello.characterModel = "Model";
        samples.push_back(fullHello);
        SceneChest chest;
        chest.serverObjectId = 5;
        chest.prototypeName = "chest01";
        chest.items = {{"hornet01", {9, 8, 7}, 6}};
        samples.push_back(NetworkProtocol::SceneEventPacket{7, 10, SceneEvents::Chests{{chest}}});
        SceneEvents::Journal journal;
        journal.histories = {1, 2, 3, 4};
        journal.books = {5, 6};
        samples.push_back(NetworkProtocol::SceneEventPacket{7, 11, journal});
        NetworkProtocol::MapCellsPacket mapCells;
        mapCells.levelName = "r1m1";
        mapCells.cells = {1, 2, 300};
        samples.push_back(mapCells);
        NetworkProtocol::ChatMessagePacket chat;
        chat.chatText = "hello";
        samples.push_back(chat);

        bool allValid = true;
        std::size_t read = 0;
        const auto tryDecode = [&allValid, &read](std::span<const std::uint8_t> bytes)
        {
            NetworkProtocol::Message message;
            if (NetworkProtocol::Decode(bytes, message))
            {
                ++read;
                NetworkProtocol::Message again;
                allValid = allValid && NetworkProtocol::Decode(NetworkProtocol::Encode(message), again) &&
                           NetworkProtocol::GetType(again) == NetworkProtocol::GetType(message);
            }
        };
        for (const NetworkProtocol::Message& sample : samples)
        {
            const std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(sample);
            for (std::size_t length = 0; length < bytes.size(); ++length)
            {
                tryDecode(std::span(bytes).first(length));
            }
            std::vector<std::uint8_t> changed = bytes;
            for (std::size_t index = 0; index < bytes.size(); ++index)
            {
                const std::uint8_t values[] = {0x00, 0x01, 0x7F, 0x80, 0xFF, static_cast<std::uint8_t>(bytes[index] ^ 0x01)};
                for (const std::uint8_t value : values)
                {
                    changed[index] = value;
                    tryDecode(changed);
                }
                changed[index] = bytes[index];
            }
        }
        Check(allValid, std::format("every message cut short or with a byte changed is refused or valid ({} samples, {} read)",
                                    samples.size(), read));
    }

    // ---- a scene event its client cannot read is a message still, of its stream and sequence (the client skips it)
    {
        NetworkProtocol::SceneEventPacket message;
        message.stream = 77;
        message.sequence = 5;
        message.sceneEvent = SceneEvents::CinematicSkipped{};
        std::vector<std::uint8_t> bytes = NetworkProtocol::Encode(message);
        bytes[4 + 1 + 1 + 4 + 4] = 0xFF;  // magic, version, type, stream, sequence, then the kind: one the protocol leaves out
        NetworkProtocol::Message decoded;
        const auto* const packet =
            NetworkProtocol::Decode(bytes, decoded) ? std::get_if<NetworkProtocol::SceneEventPacket>(&decoded) : nullptr;
        Check(packet != nullptr && packet->stream == 77 && packet->sequence == 5 && !packet->unreadable.empty(),
              "a scene event of a kind the protocol leaves out is read as its stream and sequence, its event unreadable");
    }

    // ---- a server list entry's address: an IPv4 address with or without its port, or a Steam ID
    {
        const std::optional<NetworkAddress> ip = NetworkAddress::Parse("192.168.1.20:27015", 27401);
        const std::optional<NetworkAddress> withoutPort = NetworkAddress::Parse("10.0.0.1", 27401);
        Check(ip && !ip->IsSteam() && ip->ipAddress == 0xC0A80114 && ip->port == 27015 && ip->ToString() == "192.168.1.20:27015" &&
                  withoutPort && withoutPort->ipAddress == 0x0A000001 && withoutPort->port == 27401,
              "an IPv4 address, with its port or the default one");
        const std::optional<NetworkAddress> steam = NetworkAddress::Parse("steam:76561197960287930", 27401);
        Check(steam && steam->IsSteam() && steam->steamId == 76561197960287930ull && steam->ipAddress == 0 && steam->port == 0 &&
                  steam->ToString() == "steam:76561197960287930" && NetworkAddress::Parse(steam->ToString(), 1) == steam,
              "a Steam ID of 17 digits, written back as it was");
        Check(!NetworkAddress::Parse("steam:", 1) && !NetworkAddress::Parse("steam:0", 1) &&
                  !NetworkAddress::Parse("steam:7656119796028793x", 1) && !NetworkAddress::Parse("steam:-1", 1) &&
                  !NetworkAddress::Parse("steam:99999999999999999999", 1) && !NetworkAddress::Parse("1.2.3", 1) &&
                  !NetworkAddress::Parse("1.2.3.256", 1) && !NetworkAddress::Parse("1.2.3.4:0", 1) &&
                  !NetworkAddress::Parse("1.2.3.4:65536", 1) && !NetworkAddress::Parse("host.example:27015", 1) &&
                  !NetworkAddress::Parse("", 1),
              "what is no address is refused (no host names, no Steam ID 0, no port 0)");
    }

    {
        NetworkProtocol::AdminCommand setMoney;
        setMoney.amount = 3.0e9f;
        const std::int32_t most = setMoney.GetMoney();
        setMoney.amount = std::numeric_limits<float>::quiet_NaN();
        const std::int32_t none = setMoney.GetMoney();
        setMoney.amount = 100.7f;
        Check(most == NetworkProtocol::MaximumMoney && none == 0 && setMoney.GetMoney() == 100,
              "an admin's money amount stays within what the server counts (no number: 0)");
    }

    // ---- the co-op save: written whole, read back, a file it cannot read kept
    {
        const std::filesystem::path folder = std::filesystem::temp_directory_path() / "multiplayer-extension-session-test";
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        const std::filesystem::path file = folder / "multiplayer-extension.toml";
        SavedPlayer player;
        player.name = "first";
        player.levelName = "r1m1";
        player.position = Vector3(1.0f, 2.0f, 3.0f);
        player.placeKnown = true;
        player.townName = "TheGloohoe";
        player.money = 7;
        CoopSave saved;
        saved.Remember(player);
        // a name of the game's code page (windows-1251: no UTF-8, which the file's strings are)
        const std::string cyrillicName = "\xC8\xE3\xF0\xEE\xEA";
        SavedPlayer cyrillic = player;
        cyrillic.name = cyrillicName;
        cyrillic.money = 9;
        saved.Remember(cyrillic);
        saved.AddExplored(cyrillicName, "r1m1", 5);
        SavedPlayer personal = player;
        personal.name = "personal";
        personal.personal.triggers = {{"tr_RolikAndPosLeavePesht", false}, {"tr_RolikAndPosLeavePesht_true", true}};
        personal.personal.variables = {{"globalEnterToPesht", {false, -1.0f, ""}}, {"note", {true, 0.0f, cyrillicName}}};
        saved.Remember(personal);
        std::filesystem::path written = file;
        written += ".tmp";
        Check(saved.Save(file) && std::filesystem::exists(file) && !std::filesystem::exists(written),
              "the co-op save is written, no second file left");
        CoopSave loaded;
        const SavedPlayer* const back = loaded.Load(file) ? loaded.Find("first", "r1m1") : nullptr;
        Check(back != nullptr && back->money == 7 && back->placeKnown && back->position.z == 3.0f &&
                  back->townName == "TheGloohoe",
              "the co-op save reads back its player");
        const SavedPlayer* const cyrillicBack = loaded.Find(cyrillicName, "r1m1");
        const CoopSave::ExploredLevels* const explored = loaded.FindExplored(cyrillicName);
        Check(cyrillicBack != nullptr && cyrillicBack->money == 9 && explored != nullptr && explored->contains("r1m1"),
              "a player's name that is no UTF-8 (windows-1251) reads back from the co-op save, its explored map too");
        const SavedPlayer* const personalBack = loaded.Find("personal", "r1m1");
        Check(personalBack != nullptr && personalBack->personal == personal.personal,
              "a player's own state of the personal triggers and its variables read back from the co-op save");
        std::ofstream(file) << "[[player]\nname = ";
        std::filesystem::path damaged = file;
        damaged += ".damaged";
        CoopSave unread;
        Check(!unread.Load(file) && std::filesystem::exists(damaged), "a co-op save it cannot read is kept apart");
        std::filesystem::remove_all(folder);
    }

    std::cout << std::format("{} ({} failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
