// WrappedVehicle.cpp

#include "multiplayer/objects/WrappedVehicle.h"

#include "multiplayer/objects/VehiclePuppetController.h"
#include "objects/EngineClass.h"
#include "objects/EngineObject.h"
#include "objects/EngineVehicle.h"
#include "network/ObjectXmlCodec.h"
#include "data/VehiclePrototypes.h"
#include "logging/Log.h"
#include "network/packets/PacketBase.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
    // a shot this recent counts as firing, so a short tap is not missed
    constexpr float RecentShotSeconds = 0.1f;

    // Engine gun classes that are gadgets, not weapons (they also derive from "Gun"): the turbo pushes only its own
    // truck, whose moves the copies follow. A mine pusher (and an oil, nails or smoke pusher) is a weapon: the
    // copies drop what it drops.
    bool IsGadget(const EngineGun* gun)
    {
        return gun->IsKindOf(EngineClasses::TurboAccelerationPusher);
    }

    // Why a required read just failed: the Lua error, or a result that is not what was asked.
    std::string DescribeFailedRead(std::string_view what)
    {
        return std::string(what) + ": " +
               (LuaScript::LastCallSucceeded() ? std::string("the game's answer cannot be read")
                                               : LuaScript::GetLastError());
    }
}

WrappedVehicle::WrappedVehicle() = default;
WrappedVehicle::WrappedVehicle(LuaVehicle luaVehicle) : luaVehicle(std::move(luaVehicle)) {}
WrappedVehicle::WrappedVehicle(WrappedVehicle&& other) noexcept = default;
WrappedVehicle& WrappedVehicle::operator=(WrappedVehicle&& other) noexcept = default;
WrappedVehicle::~WrappedVehicle() = default;

int WrappedVehicle::GetObjectId() const
{
    if (!objectIdLookedUp)
    {
        objectIdLookedUp = true;
        if (!GetId(objectId))
        {
            objectId = -1;
        }
    }
    return objectId;
}

bool WrappedVehicle::Exists() const
{
    const int id = GetObjectId();
    return id >= 0 && EngineObject::Find(id) != nullptr;
}

EngineVehicle* WrappedVehicle::GetEngineVehicle() const
{
    return EngineVehicle::Find(GetObjectId());
}

bool WrappedVehicle::IsForSale() const
{
    const EngineVehicle* const engineVehicle = GetEngineVehicle();
    return engineVehicle != nullptr && engineVehicle->IsForSale();
}

bool WrappedVehicle::IsForUI() const
{
    const EngineVehicle* const engineVehicle = GetEngineVehicle();
    return engineVehicle != nullptr && engineVehicle->IsForUI();
}

bool WrappedVehicle::IsUISupportObject() const
{
    const EngineVehicle* const engineVehicle = GetEngineVehicle();
    return engineVehicle != nullptr && engineVehicle->IsUISupportObject();
}

void WrappedVehicle::MakePuppet(const VehicleSnapshot& state, std::string logName, bool writeDiagnostics)
{
    puppetController = std::make_unique<VehiclePuppetController>(WrappedVehicle(luaVehicle), state.prototypeName,
                                                          std::move(logName), writeDiagnostics);
    puppetController->TakeControl(state);
    // once: a puppet taken over again later (after a town's drive) keeps what its game set (the
    // host's puppets take its damage, a ghost's none)
    luaVehicle.SetImmortalMode(true);
}

void WrappedVehicle::StopPuppet()
{
    if (puppetController == nullptr)
    {
        return;
    }
    puppetController->Release();
    puppetController.reset();
    if (Exists())  // (a deleted object's Lua methods make the game assert)
    {
        luaVehicle.SetCustomControlWeapons(false);
        luaVehicle.SetCustomControlEnabled(false);
        luaVehicle.SetImmortalMode(false);
    }
}

bool WrappedVehicle::Remove() const
{
    if (puppetController != nullptr)
    {
        puppetController->Release();
    }
    // (a deleted object's Lua methods make the game assert)
    return Exists() && luaVehicle.RemoveWithOwnTeam();
}

WrappedTeam WrappedVehicle::GetTeam() const
{
    LuaGameObject parent;
    if (!luaVehicle.GetParent(parent))
    {
        return WrappedTeam();
    }
    return WrappedTeam::FromObject(std::move(parent));
}

bool WrappedVehicle::GetHealth(float& health) const
{
    const EngineVehicle* const vehicle = GetEngineVehicle();
    const std::optional<float> vehicleHealth = vehicle != nullptr ? vehicle->GetHealth() : std::nullopt;
    if (!vehicleHealth)
    {
        return false;
    }
    health = *vehicleHealth;
    return true;
}

std::optional<float> WrappedVehicle::GetBrake() const
{
    const EngineVehicle* const vehicle = GetEngineVehicle();
    return vehicle != nullptr ? std::optional<float>(vehicle->GetBrake()) : std::nullopt;
}

std::vector<EngineGun*> WrappedVehicle::GetWeapons() const
{
    const EngineVehicle* const vehicle = GetEngineVehicle();
    if (vehicle == nullptr)
    {
        return {};
    }
    std::vector<EngineGun*> weapons = vehicle->GetGuns();
    std::erase_if(weapons, &IsGadget);
    return weapons;
}

TruckSupplies WrappedVehicle::ReadSupplies() const
{
    TruckSupplies supplies;
    const EngineVehicle* const vehicle = GetEngineVehicle();
    supplies.fuel = vehicle != nullptr ? vehicle->GetFuel().value_or(-1.0f) : -1.0f;
    for (const EngineGun* const gun : GetWeapons())
    {
        const bool recharging = gun->IsRecharging();
        supplies.weaponsAmmunition.push_back({gun->GetShellsInCharge(), gun->GetShellsInPool(), recharging,
                                              recharging ? gun->GetRechargedSeconds() : 0.0f});
    }
    return supplies;
}

bool WrappedVehicle::ApplySupplies(const TruckSupplies& supplies) const
{
    if (EngineVehicle* const vehicle = GetEngineVehicle(); vehicle != nullptr && supplies.fuel >= 0.0f)
    {
        vehicle->SetFuel(supplies.fuel);
    }
    if (supplies.weaponsAmmunition.empty())
    {
        return true;
    }
    const std::vector<EngineGun*> weapons = GetWeapons();
    if (weapons.size() != supplies.weaponsAmmunition.size())
    {
        return false;
    }
    for (std::size_t index = 0; index < weapons.size(); ++index)
    {
        weapons[index]->SetShellsInPool(supplies.weaponsAmmunition[index].shellsInPool);
        weapons[index]->SetShellsInCharge(supplies.weaponsAmmunition[index].shellsInCharge);
    }
    return true;
}

std::optional<std::uint16_t> WrappedVehicle::GetFiringWeapons() const
{
    if (GetEngineVehicle() == nullptr)
    {
        return std::nullopt;
    }
    const std::vector<EngineGun*> weapons = GetWeapons();
    std::uint16_t firing = 0;
    for (std::size_t index = 0; index < weapons.size() && index < 16; ++index)
    {
        if (weapons[index]->IsFiring() || weapons[index]->GetSecondsSinceLastShot() < RecentShotSeconds)
        {
            firing |= static_cast<std::uint16_t>(1u << index);
        }
    }
    return firing;
}

bool WrappedVehicle::ReadAppearance(VehicleAppearance& appearance) const
{
    appearance = VehicleAppearance();
    if (!IsValid())
    {
        return false;
    }
    if (!GetSkin(appearance.skin))
    {
        appearance.skin = -1;
    }
    for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
    {
        std::string prototypeName;
        if (!GetPartPrototypeName(slotName, prototypeName))
        {
            return false;  // the vehicle is gone
        }
        if (!prototypeName.empty())
        {
            appearance.parts.push_back({slotName, prototypeName});
        }
    }
    return true;
}

unsigned WrappedVehicle::ApplyAppearance(const VehicleAppearance& appearance, std::string_view logName) const
{
    VehicleAppearance current;
    if (!ReadAppearance(current))
    {
        return 0;
    }
    if (current == appearance)
    {
        return 0;
    }
    const auto partIn = [](const VehicleAppearance& source, std::string_view slotName) {
        const auto part = std::ranges::find(source.parts, slotName, &VehicleAppearance::Part::slotName);
        return part != source.parts.end() ? part->prototypeName : std::string();
    };
    const auto isBodySlot = [](std::string_view slotName) {
        return std::ranges::find(VehiclePrototypes::BodySlotNames, slotName) != VehiclePrototypes::BodySlotNames.end();
    };

    // body parts first (a new cabin or basket brings its own default guns), then the rest
    unsigned changes = 0;
    for (const bool bodyParts : {true, false})
    {
        if (!bodyParts && changes > 0 && !ReadAppearance(current))
        {
            return changes;
        }
        for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
        {
            if (isBodySlot(slotName) != bodyParts)
            {
                continue;
            }
            const std::string wanted = partIn(appearance, slotName);
            const std::string present = partIn(current, slotName);
            if (wanted == present)
            {
                continue;
            }
            if (slotName == VehiclePrototypes::ChassisSlot)
            {
                // the wheels belong to the chassis: replacing it under a running vehicle crashes
                // the engine's wheel update; same prototype = same chassis anyway
                Log::Write("{}: chassis differs ('{}' here, '{}' there); not replaced", logName, present, wanted);
                continue;
            }
            const bool done = wanted.empty() ? RemovePart(slotName) : SetNewPart(slotName, wanted);
            if (!done)
            {
                Log::Write("{}: cannot set part {} to '{}': {}", logName, slotName, wanted, LuaScript::GetLastError());
            }
            ++changes;
        }
    }
    // a new part has the game's default skin until the vehicle's skin is set again (Vehicle::SetSkin dresses
    // every part): set again after any part change, as the game's own exchange keeps the truck's skin
    const int skin = appearance.skin >= 0 ? appearance.skin : current.skin;
    if (skin >= 0 && (skin != current.skin || changes > 0))
    {
        SetSkin(skin);
        changes += skin != current.skin ? 1 : 0;
    }
    return changes;
}

bool WrappedVehicle::CanBuySkin(int skin)
{
    const int count = EngineVehicle::GetSkinCount();
    return skin >= 0 && skin < (count > 0 ? count : NetworkProtocol::CommonSkinCount) &&
           (extraSkins || skin < NetworkProtocol::CommonSkinCount);
}

bool WrappedVehicle::ReadSnapshot(VehicleSnapshot& snapshot, std::string& failure) const
{
    if (!IsValid())
    {
        failure = luaVehicle.GetLuaValue().IsNil() ? "no vehicle (nil)" : "not a vehicle object";
        return false;
    }
    if (!GetPosition(snapshot.position))
    {
        failure = DescribeFailedRead("position");
        return false;
    }
    if (!GetRotation(snapshot.rotation))
    {
        failure = DescribeFailedRead("rotation");
        return false;
    }
    failure.clear();

    // The rest is optional: keep zero when the game cannot tell.
    snapshot.linearVelocity = Vector3();
    snapshot.angularVelocity = Vector3();
    GetLinearVelocity(snapshot.linearVelocity);
    GetAngularVelocity(snapshot.angularVelocity);
    GetHealth(snapshot.health);
    TruckSupplies supplies = ReadSupplies();
    snapshot.fuel = supplies.fuel;
    snapshot.weaponsAmmunition = std::move(supplies.weaponsAmmunition);
    snapshot.headlights = false;
    snapshot.horn = false;
    if (const EngineVehicle* const vehicle = GetEngineVehicle())
    {
        snapshot.headlights = vehicle->AreHeadlightsOn();
        snapshot.horn = vehicle->IsHornSounding();
    }
    GetThrottle(snapshot.throttle);
    GetSteer(snapshot.steer);
    snapshot.brake = GetBrake().value_or(0.0f);
    snapshot.aimPoint = Vector3();
    snapshot.hasAimPoint = false;
    snapshot.firingWeapons = GetFiringWeapons().value_or(0);
    if (!GetPrototypeName(snapshot.prototypeName))
    {
        snapshot.prototypeName = FallbackPrototypeName;
    }
    return true;
}

std::string WrappedVehicle::Destroy(int damageSourceObjectId, std::optional<EngineVehicle::DeathKind> deathKind) const
{
    std::string damageSource = "unknown";
    if (EngineVehicle* const engineVehicle = GetEngineVehicle())
    {
        const auto exists = [](int objectId) { return objectId >= 0 && EngineObject::Find(objectId) != nullptr; };
        int sourceObjectId = damageSourceObjectId;
        damageSource = std::format("object {} (as on the host)", sourceObjectId);
        if (!exists(sourceObjectId))
        {
            sourceObjectId = engineVehicle->GetLastDamageSource();
            damageSource = std::format("object {} (its last one here)", sourceObjectId);

            if (!exists(sourceObjectId))
            {
                sourceObjectId = engineVehicle->GetId();
                damageSource = "itself";
            }
        }
        engineVehicle->SetLastDamageSource(sourceObjectId);
        if (deathKind)
        {
            engineVehicle->SetDeathKind(*deathKind);
            // The host decided this death: the part this game's last hit struck must not be the one the
            // wreck's death takes off. A copy loses parts only as the host's (DebrisManager), so that
            // part would stay on, neither taken off nor burnt; the host's own loss comes by itself.
            engineVehicle->ForgetKillingHitPart();
        }
    }
    SetImmortalMode(false);
    SetHealth(0.0f);
    return damageSource;
}

unsigned WrappedVehicle::ApplySerializedParts(const VehicleAppearance& appearance,
                                              std::map<std::string, std::vector<std::uint8_t>>& built,
                                              std::string_view logName) const
{
    // a slot whose part is not serialized keeps what the prototype gave it
    std::erase_if(built, [&appearance](const auto& entry)
                  { return std::ranges::none_of(appearance.parts, [&entry](const VehicleAppearance::Part& part)
                                                { return part.slotName == entry.first && !part.serialized.empty(); }); });
    EngineVehicle* const engineVehicle = GetEngineVehicle();
    unsigned changes = 0;
    for (const VehicleAppearance::Part& part : appearance.parts)
    {
        const auto done = built.find(part.slotName);
        if (part.serialized.empty() || engineVehicle == nullptr || (done != built.end() && done->second == part.serialized))
        {
            continue;
        }
        const std::optional<std::string> text = ObjectXmlCodec::Decode(part.serialized);
        const int partId = text ? EngineObject::LoadXml(*text) : -1;
        const EngineObject* const object = partId >= 0 ? EngineObject::Find(partId) : nullptr;
        if (object == nullptr)
        {
            Log::Write("{}: {} on {}: its serialized part cannot be loaded; the prototype's stays", logName, part.prototypeName,
                       part.slotName);
            continue;
        }
        RemovePart(part.slotName);
        if (!engineVehicle->SetSlotPart(part.slotName, *object))
        {
            // the loaded gun is on no truck: the game removes it as its scripts remove an object
            const bool removed = LuaGame::GetObjectById(partId).Remove();
            Log::Write("{}: {} on {}: the slot did not take object {} it was loaded as ({}); the prototype's instead",
                       logName, part.prototypeName, part.slotName, partId, removed ? "removed" : "NOT removed");
            SetNewPart(part.slotName, part.prototypeName);
            continue;
        }
        built[part.slotName] = part.serialized;
        ++changes;
    }
    return changes;
}
