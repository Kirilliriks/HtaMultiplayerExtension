// DesyncReport.h - what a system tells SyncInspector at the moment it catches the games differing, so
// the report names where the difference went in, or this game was about to do what the game itself never does and
// was kept from it (an invalid action, which a desync led to). A new kind of report is a class here, made where it is
// caught:
//     if (syncInspector)
//     {
//         syncInspector->ReportDesync(DesyncReport::MoneyDiffers(serverMoney, ownMoney));
//     }

#pragma once

#include "network/WorldVehicleSnapshot.h"

#include <cstdint>
#include <cstdlib>
#include <format>
#include <string>
#include <string_view>
#include <utility>

class DesyncReport
{
public:
    class DamageByUnexistedSource;
    class DamagedVehicleNeverAppeared;
    class PartLossOfUnexistedVehicle;
    class PartGroupCountDiffers;
    class ServerRefused;
    class TownDealPriceDiffers;
    class MoneyDiffers;
    class TrunkNotAsServer;
    class TrunkCountDiffers;
    class TruckObjectNotAsServer;
    class TownStockNotApplied;
    class ShellsDiffer;
    class GunCountDiffers;
    class WorldVehicleNotSpawned;
    class MessageDropped;
    class VehicleWithoutChassis;

    // How the SyncInspector shows a report: a desync (the games differ), or an invalid action (this game was about to
    // do what the game itself never does - one that crashes it - and was kept from it).
    enum class Level
    {
        Desync,
        InvalidAction,
    };

    virtual ~DesyncReport() = default;

    // Reports with the same key are one issue (a burst of hits from one vehicle).
    virtual std::string GetKey() const = 0;
    // What the log and the SyncInspector tab show.
    virtual std::string Describe() const = 0;
    // A vehicle in the host's world is not in this game (an invisible vehicle): the game shows the critical desync
    // notice.
    virtual bool IsCritical() const { return false; }
    virtual Level GetLevel() const { return Level::Desync; }

protected:
    static std::string Name(const SharedVehicleReference& vehicle)
    {
        switch (vehicle.kind)
        {
        case SharedVehicleReference::Kind::Player:
            return std::format("player {}'s truck", vehicle.id);
        case SharedVehicleReference::Kind::World:
            return std::format("world vehicle {}", vehicle.id);
        default:
            return "no vehicle";
        }
    }

    static std::string Key(std::string_view what, const SharedVehicleReference& vehicle)
    {
        return std::format("{} {} {}", what, static_cast<int>(vehicle.kind), vehicle.id);
    }

    static std::string Values(std::string_view what, std::int64_t host, std::int64_t client)
    {
        return std::format("{}: host {} vs client {} = difference {}", what, host, client, std::llabs(host - client));
    }
};

// client: the host says a vehicle hit something, and this game has no such vehicle: an invisible enemy.
class DesyncReport::DamageByUnexistedSource final : public DesyncReport
{
public:
    // source, target: as the host names them; sourceState: SyncInspector::ExplainMissingVehicle
    DamageByUnexistedSource(const SharedVehicleReference& source, const SharedVehicleReference& target,
                            std::string_view slotName, float amount, std::string sourceState)
        : source(source), target(target), slotName(slotName), amount(amount), sourceState(std::move(sourceState))
    {
    }

    std::string GetKey() const override { return Key("damage source", source); }

    std::string Describe() const override
    {
        return std::format("damage by a source not in this game: {} hit {}'s {} for {:.1f}; {}", Name(source),
                           Name(target), slotName, amount, sourceState);
    }

    bool IsCritical() const override { return true; }

private:
    SharedVehicleReference source;
    SharedVehicleReference target;
    std::string slotName;
    float amount = 0.0f;
    std::string sourceState;
};

// client: the host's damage of a vehicle waited for that vehicle until it was given up.
class DesyncReport::DamagedVehicleNeverAppeared final : public DesyncReport
{
public:
    DamagedVehicleNeverAppeared(const SharedVehicleReference& vehicle, double seconds, std::string state)
        : vehicle(vehicle), seconds(seconds), state(std::move(state))
    {
    }

    std::string GetKey() const override { return Key("damaged vehicle", vehicle); }

    std::string Describe() const override
    {
        return std::format("{} took damage on the host and did not appear here within {:.0f} s; its damage is dropped; {}",
                           Name(vehicle), seconds, state);
    }

    bool IsCritical() const override { return true; }

private:
    SharedVehicleReference vehicle;
    double seconds = 0.0;
    std::string state;
};

// client: the host says a vehicle lost a part, and this game has no such vehicle.
class DesyncReport::PartLossOfUnexistedVehicle final : public DesyncReport
{
public:
    PartLossOfUnexistedVehicle(const SharedVehicleReference& vehicle, std::string loss, std::string state)
        : vehicle(vehicle), loss(std::move(loss)), state(std::move(state))
    {
    }

    std::string GetKey() const override { return Key("part loss", vehicle); }

    std::string Describe() const override
    {
        return std::format("{} lost its {} on the host, and it is not in this game; {}", Name(vehicle), loss, state);
    }

    bool IsCritical() const override { return true; }

private:
    SharedVehicleReference vehicle;
    std::string loss;
    std::string state;
};

// client: a part of the host's vehicle has another number of damage groups here: another model.
class DesyncReport::PartGroupCountDiffers final : public DesyncReport
{
public:
    PartGroupCountDiffers(int vehicleId, std::string_view slotName, std::int64_t host, std::int64_t client)
        : vehicleId(vehicleId), slotName(slotName), host(host), client(client)
    {
    }

    std::string GetKey() const override { return std::format("part groups {} {}", vehicleId, slotName); }

    std::string Describe() const override
    {
        return Values(std::format("damage groups of vehicle {}'s {}", vehicleId, slotName), host, client);
    }

private:
    int vehicleId = -1;
    std::string slotName;
    std::int64_t host = 0;
    std::int64_t client = 0;
};

// client: its game let the player do something the host's game refused. The host's log has the reason.
class DesyncReport::ServerRefused final : public DesyncReport
{
public:
    explicit ServerRefused(std::string what) : what(std::move(what)) {}

    std::string GetKey() const override { return "refused " + what; }
    std::string Describe() const override { return "the host refused " + what; }

private:
    std::string what;
};

// client: the host's game priced a deal of this player otherwise than this game did.
class DesyncReport::TownDealPriceDiffers final : public DesyncReport
{
public:
    TownDealPriceDiffers(std::string_view kind, std::string_view townName, std::int64_t host, std::int64_t client)
        : kind(kind), townName(townName), host(host), client(client)
    {
    }

    std::string GetKey() const override { return std::format("deal price {} {}", kind, townName); }

    std::string Describe() const override
    {
        return Values(std::format("price of this truck's {} in '{}'", kind, townName), host, client);
    }

private:
    std::string kind;
    std::string townName;
    std::int64_t host = 0;
    std::int64_t client = 0;
};

// client: a deal's result gives the host's money, and this game has another amount after the same deal.
class DesyncReport::MoneyDiffers final : public DesyncReport
{
public:
    MoneyDiffers(std::int64_t host, std::int64_t client) : host(host), client(client) {}

    std::string GetKey() const override { return "money"; }
    std::string Describe() const override { return Values("money", host, client); }

private:
    std::int64_t host = 0;
    std::int64_t client = 0;
};

// client: what the host gave the trunk could not all be done here.
class DesyncReport::TrunkNotAsServer final : public DesyncReport
{
public:
    explicit TrunkNotAsServer(std::string what) : what(std::move(what)) {}

    std::string GetKey() const override { return "trunk " + what; }
    std::string Describe() const override { return "the trunk is not as the host gave it: " + what; }

private:
    std::string what;
};

// host: a client's request (a sale, its inventory window's moves, a purchase) named an object of its truck the host's
// puppet does not have so (none of the host's objects is it, or that one is elsewhere or of another kind): the
// client's truck is not the host's; refused (a purchase: done), it gets the host's trunk again.
class DesyncReport::TruckObjectNotAsServer final : public DesyncReport
{
public:
    TruckObjectNotAsServer(std::uint8_t playerId, std::string what) : playerId(playerId), what(std::move(what)) {}

    std::string GetKey() const override { return std::format("truck object {}", playerId); }
    std::string Describe() const override
    {
        return std::format("player {}'s truck on the host does not have an object as its game named it: {}", playerId,
                           what);
    }

private:
    std::uint8_t playerId = 0;
    std::string what;
};

// client: with nothing on its way, the host's trunk of this player holds another number of items. The
// count finds any kind's drift, but not a swap of one kind for another. Its log has the host's list.
class DesyncReport::TrunkCountDiffers final : public DesyncReport
{
public:
    TrunkCountDiffers(std::string_view after, std::int64_t host, std::int64_t client, std::string ownItems)
        : after(after), host(host), client(client), ownItems(std::move(ownItems))
    {
    }

    std::string GetKey() const override { return "trunk count"; }

    std::string Describe() const override
    {
        return Values(std::format("items in the trunk after {}", after), host, client) + "; this game's: " + ownItems;
    }

private:
    std::string after;
    std::int64_t host = 0;
    std::int64_t client = 0;
    std::string ownItems;
};

// client: the player has stopped firing, and a gun's shells (charge and pool) are not the host's count.
class DesyncReport::ShellsDiffer final : public DesyncReport
{
public:
    ShellsDiffer(std::string_view gun, std::int64_t host, std::int64_t client) : gun(gun), host(host), client(client) {}

    std::string GetKey() const override { return "shells " + gun; }
    std::string Describe() const override { return Values("shells of " + gun, host, client); }

private:
    std::string gun;
    std::int64_t host = 0;
    std::int64_t client = 0;
};

// client: the truck's guns stayed another number than the host's puppet's, longer than an appearance
// takes to arrive: its fuel and shells do not follow the host's meanwhile.
class DesyncReport::GunCountDiffers final : public DesyncReport
{
public:
    GunCountDiffers(std::int64_t host, std::int64_t client) : host(host), client(client) {}

    std::string GetKey() const override { return "gun count"; }
    std::string Describe() const override { return Values("guns on this truck", host, client); }

private:
    std::int64_t host = 0;
    std::int64_t client = 0;
};

// client: a town's stock or storage from the host could not all be applied here.
class DesyncReport::TownStockNotApplied final : public DesyncReport
{
public:
    TownStockNotApplied(std::string_view townName, std::string what) : townName(townName), what(std::move(what)) {}

    std::string GetKey() const override { return std::format("town stock {} {}", townName, what); }
    std::string Describe() const override { return std::format("the host's town '{}': {}", townName, what); }

private:
    std::string townName;
    std::string what;
};

// client: the host's states or look of a world vehicle came and its spawn did not: it is in the host's world and has no
// copy here - an invisible vehicle, before it hits anybody.
class DesyncReport::WorldVehicleNotSpawned final : public DesyncReport
{
public:
    WorldVehicleNotSpawned(std::int32_t objectId, double seconds) : objectId(objectId), seconds(seconds) {}

    std::string GetKey() const override { return std::format("world vehicle not spawned {}", objectId); }
    std::string Describe() const override
    {
        return std::format("world vehicle {}: its states or look came {:.0f} s ago and no spawn of it; it has no copy here",
                           objectId, seconds);
    }

    bool IsCritical() const override { return true; }

private:
    std::int32_t objectId = -1;
    double seconds = 0.0;
};

// A message of this protocol from another game could not be read and was dropped (Session):
// what it carried did not reach this game.
class DesyncReport::MessageDropped final : public DesyncReport
{
public:
    MessageDropped(std::string sender, std::string failure) : sender(std::move(sender)), failure(std::move(failure)) {}

    std::string GetKey() const override { return std::format("dropped {} {}", sender, failure.substr(0, failure.find(" ("))); }
    std::string Describe() const override
    {
        return std::format("a message from {} could not be read and was dropped: {}", sender, failure);
    }

private:
    std::string sender;
    std::string failure;
};

// A vehicle that has lost its CHASSIS part but still has parts a hit can strike was about to have its health or fuel
// changed: the game reads the chassis for that without checking it is there, and never makes such a vehicle itself
// (its death blows the chassis off last). EngineProtocol dropped the change (VehicleModifierDroppedEvent).
class DesyncReport::VehicleWithoutChassis final : public DesyncReport
{
public:
    // objectId: this game's; vehicle: as the other games know it (none: this game's own only)
    VehicleWithoutChassis(int objectId, const SharedVehicleReference& vehicle, std::string_view modifier)
        : objectId(objectId), vehicle(vehicle), modifier(modifier)
    {
    }

    std::string GetKey() const override { return std::format("vehicle without chassis {}", objectId); }
    std::string Describe() const override
    {
        return std::format("vehicle {} ({}) has no CHASSIS part but other parts: its '{}' change dropped, the game would "
                           "crash on it",
                           objectId, vehicle.kind == SharedVehicleReference::Kind::None ? "not shared" : Name(vehicle),
                           modifier);
    }

    Level GetLevel() const override { return Level::InvalidAction; }

private:
    int objectId = -1;
    SharedVehicleReference vehicle;
    std::string modifier;
};
