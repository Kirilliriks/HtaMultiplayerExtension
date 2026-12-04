// WorldVehiclesListener.h
//
// What the engine does with world vehicles, for WorldVehiclesManager:
//  - VehicleSpawnedEvent / VehicleRemovedEvent: the vehicles the engine created and deleted,
//    collected for TakeEvents (once a tick); one created and deleted again in between is not
//    reported. Vehicles the mod creates itself (puppets, copies) are created inside an
//    OwnCreationScope and are not reported, nor the interface's window vehicles (a workshop's
//    truck on show, an object view's): no world vehicles, and the window crashes when one is
//    deleted under it.
//  - ObjectRepositoryChangedEvent: a vehicle put into a repository (a workshop's trucks for sale
//    lie in one) leaves the world - reported as removed; one taken out of
//    it is back in the world - reported as created, unless the mod takes it out inside an
//    OwnCreationScope (a truck deal that makes it a puppet): then it is the mod's own.
//  - ObjectCreatingEvent: while BlockVehicleCreation is on (a connected client), a script's
//    vehicles are refused, the caravan manager spawns nothing (WandererSpawnEvent), the settlements
//    spawn no trucks (SettlementVehicleSpawnEvent: a convoy job's caravan, a lair's) and the
//    infection zones do not run (InfectionZoneUpdateEvent: they neither follow the player nor send
//    their gangs; the host's gangs come as world vehicles); the
//    vehicles a host's script created may still be created by the same script here (ScriptScope,
//    see SceneListener).
//  - GunTargetEvent: where the engine aims each gun (only a player's truck keeps its aim point;
//    the host reads the aim of its AI vehicles from here).

#pragma once

#include "listeners/EngineListener.h"
#include "math/MathTypes.h"

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

class WorldVehiclesListener : public EngineListener
{
public:
    // A vehicle the engine was about to create and was not allowed to (see BlockVehicleCreation).
    struct BlockedVehicle
    {
        std::string objectName;
        int prototypeId = -1;
        int belong = 0;
    };

    // A vehicle a trigger's script created (host), or may create although creation is blocked
    // (client: the host's script created it too).
    struct ScriptVehicle
    {
        std::string objectName;
        int prototypeId = -1;

        bool operator==(const ScriptVehicle&) const = default;
    };

    struct Events
    {
        std::vector<int> created;  // object ids of vehicles that still exist
        std::vector<int> removed;  // object ids
        std::set<int> reparented;  // the vehicles that became a part of another object: of another team, or of none
        // of the removed, those dead as they went (Obj::SetDead): a death that breaks every part off deletes the
        // vehicle the frame after (death kind Removed), before a state of it dead is sent
        struct Death
        {
            int damageSourceObjectId = -1;
            std::uint8_t kind = 0;  // EngineVehicle::DeathKind
        };
        std::map<int, Death> deaths;
        std::vector<BlockedVehicle> blocked;
        unsigned skippedWandererSpawns = 0;  // caravans / vagabonds the caravan manager did not spawn
        unsigned skippedSettlementSpawns = 0;  // trucks the settlements did not spawn
    };

    // While one of these exists, objects the engine creates are the mod's own: not reported.
    // (Per thread: the mod creates its objects on the game thread.)
    class OwnCreationScope
    {
    public:
        OwnCreationScope() { ++ownCreationDepth; }
        ~OwnCreationScope() { --ownCreationDepth; }
        OwnCreationScope(const OwnCreationScope&) = delete;
        OwnCreationScope& operator=(const OwnCreationScope&) = delete;
    };

    // While one of these exists (a trigger's script runs, see SceneListener), the vehicles the
    // script creates are noted (TakeCreated), and the allowed ones are created even while
    // BlockVehicleCreation is on (each one once) - or, when one of that name is here already
    // (SetExistingScriptVehicles), the script gets that one instead (TakeReused). Per thread,
    // innermost first.
    class ScriptScope
    {
    public:
        explicit ScriptScope(std::vector<std::string> allowedVehicles);
        ~ScriptScope();
        ScriptScope(const ScriptScope&) = delete;
        ScriptScope& operator=(const ScriptScope&) = delete;

        std::vector<ScriptVehicle> TakeCreated() { return std::move(created); }
        std::vector<ScriptVehicle> TakeReused() { return std::move(reused); }

    private:
        friend class WorldVehiclesListener;

        ScriptScope* outer = nullptr;
        std::vector<std::string> allowed;     // by name: the builds' prototype indices differ
        std::vector<ScriptVehicle> creating;  // asked for, CreateNewObject not finished yet
        std::vector<ScriptVehicle> created;
        std::vector<ScriptVehicle> reused;
    };

    // Registers the events. False when one of them is not available (logged).
    bool Start();

    // While on, this game creates no world vehicles of its own: a script's CreateNewObject of a
    // vehicle returns -1 ("not created", which scripts check) unless it is the mod's own, of
    // allowedBelong (the player's side: the player's own truck) or allowed by the ScriptScope of
    // the trigger script running (the host's script made it too), and the caravan manager spawns
    // nothing. A client sets this while it is connected: its world vehicles come only from the host.
    static void BlockVehicleCreation(bool block, int allowedBelong);

    // Client (game thread): the vehicles here already (object name -> object id: the copies of
    // the host's vehicles). An allowed script vehicle of one of these names is not created again:
    // the script's CreateNewObject returns the existing one, so there is one vehicle, not two.
    static void SetExistingScriptVehicles(std::map<std::string, int> objectIdsByName);

    // Once a tick (game thread): what happened since the last call.
    static Events TakeEvents();

    // The points the guns (object id) were aimed at since the last call, the last one of each.
    static std::map<int, Vector3> TakeGunTargets();

    // A level was loaded: the game deleted the old level's objects while unloading it (their
    // VehicleRemoved events came then and are reported).
    static void Forget();

private:
    EventResult OnObjectCreating(ObjectCreatingEvent& event);
    void OnObjectCreated(const ObjectCreatedEvent& event);
    void OnVehicleSpawned(const VehicleSpawnedEvent& event);
    void OnVehicleRemoved(const VehicleRemovedEvent& event);
    void OnObjectRepositoryChanged(const ObjectRepositoryChangedEvent& event);
    void OnObjectParentChanged(const ObjectParentChangedEvent& event);
    EventResult OnWandererSpawn(const WandererSpawnEvent& event);
    EventResult OnSettlementVehicleSpawn(const SettlementVehicleSpawnEvent& event);
    EventResult OnInfectionZoneUpdate(const InfectionZoneUpdateEvent& event);
    void OnGunTarget(const GunTargetEvent& event);

    static bool TakeAllowedScriptVehicle(const std::string& objectName);
    static int TakeExistingScriptVehicle(const ScriptVehicle& vehicle);

    static inline thread_local int ownCreationDepth = 0;
    static inline thread_local ScriptScope* scriptScope = nullptr;  // the innermost one
    static inline std::atomic<bool> blockingVehicleCreation = false;
    static inline std::atomic<int> allowedBelong = 0;
    static inline std::atomic<unsigned> skippedWandererSpawns = 0;
    static inline std::atomic<unsigned> skippedSettlementSpawns = 0;
    static inline std::map<std::string, int> existingScriptVehicles;  // game thread

    static inline std::mutex mutex;  // everything below: the engine may create objects on another thread
    static Events events;
    static inline std::set<int> ownObjectIds;  // created inside an OwnCreationScope (this level)
    static inline std::set<int> interfaceObjectIds;  // the interface's window vehicles (this level)

    static inline std::mutex gunTargetsMutex;  // the engine may aim on another thread
    static inline std::map<int, Vector3> gunTargets;
};
