// WrappedVehicle.h
//
// A vehicle in the running game, as the game code uses it: one object that combines the
// game's Lua view of the vehicle (LuaVehicle - everything the game's scripts can do) with the
// engine's own vehicle object (EngineVehicle - what the scripts cannot). The game code works
// only with these classes, never with Lua values or engine addresses.
//
// Subclasses: WrappedPlayerVehicle (a player's truck) and WrappedWorldVehicle (any other
// vehicle). Any of them may be a puppet: with a VehiclePuppetController it copies a vehicle of another
// game (driven by the host's packets), without one this game's logic runs it.

#pragma once

#include "objects/EngineVehicle.h"
#include "multiplayer/objects/WrappedTeam.h"
#include "lua/LuaVehicle.h"
#include "math/MathTypes.h"
#include "network/VehicleAppearance.h"
#include "network/VehicleSnapshot.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class VehiclePuppetController;

class WrappedVehicle
{
public:
    // created instead when the wanted prototype cannot be (or its name cannot be read)
    static constexpr std::string_view FallbackPrototypeName = "Ural01";

    WrappedVehicle();
    explicit WrappedVehicle(LuaVehicle luaVehicle);
    WrappedVehicle(WrappedVehicle&& other) noexcept;
    WrappedVehicle& operator=(WrappedVehicle&& other) noexcept;
    virtual ~WrappedVehicle();

    // Holds a vehicle (it may still have been removed by the game since).
    bool IsValid() const { return luaVehicle.IsValid(); }

    // Its object id in this game, read once (-1: unknown).
    int GetObjectId() const;

    // The vehicle still exists in this game (no Lua call: safe after the game deleted it).
    bool Exists() const;

    // ---- the town's interface (EngineVehicle) ------------------------------------------------
    // A truck for sale: it lies in a workshop's repository of trucks, not in the world.
    bool IsForSale() const;
    // A truck the interface made for a window (a workshop's truck on show, an object view's); the
    // window deletes it.
    bool IsForUI() const;
    // Either: it serves the town's interface - no world vehicle (a client keeps it, the host
    // does not share it). False when it is gone.
    bool IsUISupportObject() const;

    // ---- puppet -----------------------------------------------------------------------------
    // From now on it copies a vehicle of another game, starting at the snapshot (see
    // VehiclePuppetController), immortal. logName: how the log names it.
    void MakePuppet(const VehicleSnapshot& state, std::string logName, bool writeDiagnostics);

    bool IsPuppet() const { return puppetController != nullptr; }

    // What drives it as a puppet; null when this game's logic runs it.
    VehiclePuppetController* GetPuppetController() const { return puppetController.get(); }

    // A puppet no more: what drives it lets go (VehiclePuppetController::Release) and this game's logic
    // runs it again (custom control and custom weapons control off, mortal), where it is - a
    // puppet the game keeps as an ordinary vehicle (a traded truck the town took). Nothing for one
    // that is no puppet.
    void StopPuppet();

    // ---- the same as LuaVehicle (see LuaGameObject / LuaVehicle) ----------------------------
    bool GetPosition(Vector3& position) const { return luaVehicle.GetPosition(position); }
    bool SetPosition(const Vector3& position) const { return luaVehicle.SetPosition(position); }
    bool SetPositionOnGround(const Vector3& position) const { return luaVehicle.SetPositionOnGround(position); }
    bool GetRotation(Quaternion& rotation) const { return luaVehicle.GetRotation(rotation); }
    bool SetRotation(const Quaternion& rotation) const { return luaVehicle.SetRotation(rotation); }
    bool GetDirection(Vector3& direction) const { return luaVehicle.GetDirection(direction); }
    bool GetLinearVelocity(Vector3& velocity) const { return luaVehicle.GetLinearVelocity(velocity); }
    bool SetLinearVelocity(const Vector3& velocity) const { return luaVehicle.SetLinearVelocity(velocity); }
    bool GetAngularVelocity(Vector3& velocity) const { return luaVehicle.GetAngularVelocity(velocity); }
    bool SetAngularVelocity(const Vector3& velocity) const { return luaVehicle.SetAngularVelocity(velocity); }
    bool GetId(int& objectId) const { return luaVehicle.GetId(objectId); }
    bool GetPrototypeName(std::string& prototypeName) const { return luaVehicle.GetPrototypeName(prototypeName); }
    bool GetName(std::string& objectName) const { return luaVehicle.GetName(objectName); }
    bool GetBelong(int& belong) const { return luaVehicle.GetBelong(belong); }
    bool SetImmortalMode(bool immortal) const { return luaVehicle.SetImmortalMode(immortal); }
    // (with its team when the mod made that for it, see LuaGame::CreateVehicle; a puppet is
    // released first, see VehiclePuppetController::Release)
    bool Remove() const;

    // Destroys it as a hit would (made mortal, health 0): it explodes. A vehicle has to die with
    // an existing damage source - the game's death handling hands it to scripts as an object
    // (assertion scriptContext.cpp:68 otherwise) - so damageSourceObjectId (-1: unknown) is taken
    // when it exists, else what damaged it last, else itself. deathKind says what is left (the
    // host's vehicle's); without it its own, which for a vehicle no hit killed is Removed (no
    // wreck). Returns which damage source it was (for the log).
    std::string Destroy(int damageSourceObjectId,
                        std::optional<EngineVehicle::DeathKind> deathKind = std::nullopt) const;

    // The team it belongs to; not valid when it has none (or its parent is not a team).
    WrappedTeam GetTeam() const;

    // The game's Lua object (for the other game object wrappers, e.g. team:AddChild).
    const LuaGameObject& GetLuaObject() const { return luaVehicle; }

    // its trunk (vehicle:CanPlaceItemsToRepository / AddItemsToRepository - what does not fit
    // goes into a chest on the ground: check first - / RemoveItemsFromRepository)
    bool CanPlaceItems(std::string_view prototypeName, int amount, bool& fits) const
    {
        return luaVehicle.CanPlaceItems(prototypeName, amount, fits);
    }
    bool AddItems(std::string_view prototypeName, int amount, bool& placed) const
    {
        return luaVehicle.AddItems(prototypeName, amount, placed);
    }
    bool RemoveItems(std::string_view prototypeName, int amount, bool& removed) const
    {
        return luaVehicle.RemoveItems(prototypeName, amount, removed);
    }

    bool GetThrottle(float& throttle) const { return luaVehicle.GetThrottle(throttle); }
    bool SetThrottle(float throttle) const { return luaVehicle.SetThrottle(throttle); }
    bool GetSteer(float& steer) const { return luaVehicle.GetSteer(steer); }
    bool SetSteer(float steer) const { return luaVehicle.SetSteer(steer); }
    bool SetCustomControlEnabled(bool enabled) const { return luaVehicle.SetCustomControlEnabled(enabled); }
    // Stops it at once where it is: no throttle, no steering, no motion (it may still fall).
    bool StopInPlace() const
    {
        const bool throttle = SetThrottle(0.0f);
        const bool steer = SetSteer(0.0f);
        const bool moving = SetLinearVelocity({});
        const bool turning = SetAngularVelocity({});
        return throttle && steer && moving && turning;
    }
    bool SetCustomControlWeapons(bool enabled) const { return luaVehicle.SetCustomControlWeapons(enabled); }
    bool SetCustomControlWeaponsTarget(const Vector3& target) const
    {
        return luaVehicle.SetCustomControlWeaponsTarget(target);
    }
    bool TakeOffAllGuns() const { return luaVehicle.TakeOffAllGuns(); }
    bool GetPartPrototypeName(std::string_view slotName, std::string& prototypeName) const
    {
        return luaVehicle.GetPartPrototypeName(slotName, prototypeName);
    }
    bool SetNewPart(std::string_view slotName, std::string_view prototypeName) const
    {
        return luaVehicle.SetNewPart(slotName, prototypeName);
    }
    bool RemovePart(std::string_view slotName) const { return luaVehicle.RemovePart(slotName); }
    bool AddModifier(std::string_view propertyName, std::string_view modification) const
    {
        return luaVehicle.AddModifier(propertyName, modification);
    }
    bool SetBelong(int belong) const { return luaVehicle.SetBelong(belong); }
    bool SetHealth(float health) const { return luaVehicle.SetHealth(health); }
    bool ReduceHealth(float damage) const { return luaVehicle.ReduceHealth(damage); }
    bool GetSkin(int& skin) const { return luaVehicle.GetSkin(skin); }
    bool SetSkin(int skin) const { return luaVehicle.SetSkin(skin); }

    // ---- from the engine object -------------------------------------------------------------
    // The engine's vehicle object, found again by its id on every call (a pointer must not be
    // kept across ticks, see EngineObject); null when it is gone.
    EngineVehicle* GetEngineVehicle() const;

    // Its health (EngineVehicle::GetHealth); false when the engine object is not found or it has
    // no chassis.
    bool GetHealth(float& health) const;

    // The game's brake, 0 .. 1 (no Lua getter); nothing when the engine object is not found.
    std::optional<float> GetBrake() const;

    // Its weapons (GetWeapons) shooting or fired within the last RecentShotSeconds, bit i for
    // weapon i (a world vehicle's, whose guns the AI fires); nothing when the engine object is not
    // found.
    std::optional<std::uint16_t> GetFiringWeapons() const;

    // Its weapons: the guns without gadgets (nitro, mines); empty when the engine object is
    // not found.
    std::vector<EngineGun*> GetWeapons() const;

    // Its fuel (-1: no chassis, or the engine object is not found) and its weapons' shells (by
    // GetWeapons index), as a snapshot has them.
    TruckSupplies ReadSupplies() const;
    // Sets them (what is not known is left as it is); false when its guns are not as many as the
    // shells given (an appearance not applied yet), and then only the fuel is set.
    bool ApplySupplies(const TruckSupplies& supplies) const;

    // ---- snapshot ---------------------------------------------------------------------------
    // Everything the network sends about this vehicle. False when the vehicle cannot be read
    // (failure says which step failed and why); optional values the game does not give stay 0.
    virtual bool ReadSnapshot(VehicleSnapshot& snapshot, std::string& failure) const;

    // Its skin and the part in every slot the game's data knows (VehiclePrototypes). False
    // when the vehicle cannot be read.
    bool ReadAppearance(VehicleAppearance& appearance) const;

    // Rebuilds it to that appearance: body parts first (a new cabin or basket brings its own
    // default guns), then the other parts, then the skin. The chassis is never replaced (that
    // crashes the engine under a running vehicle; same prototype = same chassis). Problems are
    // logged with logName. Returns how many things it changed.
    unsigned ApplyAppearance(const VehicleAppearance& appearance, std::string_view logName) const;

    // The setting extra-skins (every mode): the workshops' skins above CommonSkinCount may be bought.
    static void SetExtraSkins(bool enabled) { extraSkins = enabled; }
    // A workshop's skin this game may sell: one of its skin window's (EngineVehicle::GetSkinCount),
    // above CommonSkinCount only with extra-skins. A skin deal is made only with one both the
    // client's and the host's game may sell. (A vehicle wears more skins than the window offers -
    // the levels' vehicles of the game's own data skin 8 - so this is no limit of what it shows.)
    static bool CanBuySkin(int skin);
    // The appearance's serialized guns and gadgets (VehicleAppearance::Part::serialized, their affixes)
    // not built of them yet (built: by slot, the serialized part that slot's part was built of; the
    // caller keeps it): each loaded (EngineObject::LoadXml) and put on its slot in place of what is
    // there (EngineVehicle::SetSlotPart); a slot whose part is not serialized keeps what it has.
    // How many were. After ApplyAppearance, which gives each slot its prototype.
    unsigned ApplySerializedParts(const VehicleAppearance& appearance,
                                  std::map<std::string, std::vector<std::uint8_t>>& built, std::string_view logName) const;

protected:
    LuaVehicle luaVehicle;

private:
    std::unique_ptr<VehiclePuppetController> puppetController;
    mutable bool objectIdLookedUp = false;
    mutable int objectId = -1;  // read once through Lua
    static inline bool extraSkins = true;
};
