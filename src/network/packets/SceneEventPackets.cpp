// SceneEventPackets.cpp
//
// The bytes of a scene event (each kind's fields: its Write, then its Read) and the Split functions that cut
// lists of them into parts that fit a message.

#include "network/packets/SceneEventPackets.h"

#include "network/ByteStream.h"
#include "network/NetworkProtocol.h"
#include "network/SizeLimitedParts.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace
{
    using namespace NetworkProtocol;

    // the message header, stream, sequence, kind
    constexpr std::size_t SceneEventHeaderSize = MessageHeaderSize + 4 + 4 + 1;

    // The largest chest: id, removed, names, belong, position, rotation, velocity, move
    // sequence, its items serialized.
    constexpr std::size_t MaximumSceneChestSize = 4 + 1 + (1 + NetworkProtocol::MaximumPrototypeNameLength) +
                                                  (1 + NetworkProtocol::MaximumObjectNameLength) + 4 + 12 + 16 + 12 + 4 + 1 +
                                                  NetworkProtocol::MaximumChestItems *
                                                      (1 + NetworkProtocol::MaximumPrototypeNameLength + 4 + 4 +
                                                       NetworkProtocol::MaximumSerializedPartBytes);

    // the header, chest count, complete
    static_assert(SceneEventHeaderSize + 1 + MaximumSceneChestSize + 1 <= NetworkProtocol::MaximumReliablePartSize);

    // a TownJobs part: the header, flags, count, its jobs (id, type, status, reward, names, vehicle,
    // the player truck flag, taker, hunt time)
    static_assert(SceneEventHeaderSize + 1 + 1 +
                      NetworkProtocol::MaximumSceneTownJobs *
                          (4 + 1 + 1 + 4 + 2 * (1 + NetworkProtocol::MaximumObjectNameLength) + 1 + 4 + 1 + 1 + 4) <=
                  NetworkProtocol::MaximumDatagramSize);

    // the header, the town's name, the count, its articles (id, amount, three factors)
    static_assert(SceneEventHeaderSize + 1 + NetworkProtocol::MaximumObjectNameLength + 1 +
                      NetworkProtocol::MaximumTownArticles * 20 <=
                  NetworkProtocol::MaximumDatagramSize);

    // the header, the level, the count, the largest towns' names
    static_assert(SceneEventHeaderSize + 1 + NetworkProtocol::MaximumLevelNameLength + 1 +
                      NetworkProtocol::MaximumLeaveQuestionTowns * (1 + NetworkProtocol::MaximumObjectNameLength) <=
                  NetworkProtocol::MaximumDatagramSize);

    // the header, the count, the largest town gates (name, state)
    static_assert(SceneEventHeaderSize + 1 +
                      NetworkProtocol::MaximumTownGates * (1 + NetworkProtocol::MaximumObjectNameLength + 1) <=
                  NetworkProtocol::MaximumDatagramSize);

    // the header, the count, the largest turrets (key, health, destroyed, damage source)
    static_assert(SceneEventHeaderSize + 1 +
                      NetworkProtocol::MaximumStaticAutoGuns * (1 + NetworkProtocol::MaximumStaticAutoGunKeyLength + 4 + 1 + 5) <=
                  NetworkProtocol::MaximumDatagramSize);

    // the header, the count, the largest boss objects (id, removed, names, belong, place, rotation)
    static_assert(SceneEventHeaderSize + 1 +
                      NetworkProtocol::MaximumBossObjects * (4 + 1 + 2 * (1 + NetworkProtocol::MaximumObjectNameLength) + 4 + 12 + 16) <=
                  NetworkProtocol::MaximumDatagramSize);
    static_assert(NetworkProtocol::MaximumPrototypeNameLength <= NetworkProtocol::MaximumObjectNameLength);

    // the header, the count, the largest boss damages (id, amount, type, part name, hit, decal)
    static_assert(SceneEventHeaderSize + 1 +
                      NetworkProtocol::MaximumBossDamages * (4 + 4 + 4 + 1 + NetworkProtocol::MaximumObjectNameLength + 36 + 4) <=
                  NetworkProtocol::MaximumDatagramSize);

    // the header, the count, the largest actions (id, part name, action, force)
    static_assert(SceneEventHeaderSize + 1 +
                      NetworkProtocol::MaximumBossActions * (4 + 1 + NetworkProtocol::MaximumObjectNameLength + 4 + 1) <=
                  NetworkProtocol::MaximumDatagramSize);

    // the header, the count, the progress (id, state, exploded loads, dead)
    static_assert(SceneEventHeaderSize + 1 + NetworkProtocol::MaximumBossProgress * 13 <= NetworkProtocol::MaximumDatagramSize);

    // the header, reset, base, the count, the tolerances (sides, tolerance)
    static_assert(SceneEventHeaderSize + 1 + 4 + 1 + NetworkProtocol::MaximumSceneTolerances * 8 <=
                  NetworkProtocol::MaximumDatagramSize);

    static_assert(NetworkProtocol::MaximumSceneTolerances <= 0xFF);

    // the header, the count, the largest quests (name, flags, complete status, take time)
    static_assert(SceneEventHeaderSize + 1 +
                      NetworkProtocol::MaximumSceneQuests * (1 + NetworkProtocol::MaximumQuestNameLength + 1 + 1 + 8) <=
                  NetworkProtocol::MaximumDatagramSize);

    // the header, the count, the largest quest items, spoken counts (name, count), story variables
    // (name, type, text)
    static_assert(SceneEventHeaderSize + 1 +
                      NetworkProtocol::MaximumQuestItems * (1 + NetworkProtocol::MaximumPrototypeNameLength) <=
                  NetworkProtocol::MaximumDatagramSize);

    static_assert(SceneEventHeaderSize + 1 +
                      NetworkProtocol::MaximumSceneSpokenCounts * (1 + NetworkProtocol::MaximumObjectNameLength + 4) <=
                  NetworkProtocol::MaximumDatagramSize);

    static_assert(SceneEventHeaderSize + 1 +
                      NetworkProtocol::MaximumSceneStoryVariables * (1 + NetworkProtocol::MaximumStoryTextLength + 1 + 1 +
                                                                     NetworkProtocol::MaximumStoryTextLength) <=
                  NetworkProtocol::MaximumDatagramSize);

    // the header, the count, the largest records (kind, two texts; or a text and four numbers)
    static_assert(SceneEventHeaderSize + 1 +
                      NetworkProtocol::MaximumSceneStoryRecords * (1 + 2 * (1 + NetworkProtocol::MaximumStoryTextLength)) <=
                  NetworkProtocol::MaximumDatagramSize);

    // The largest part loss: the vehicle, kind, slot, wheel, force, its debris.
    constexpr std::size_t MaximumScenePartLossSize = 1 + 4 + 1 + (1 + NetworkProtocol::MaximumSlotNameLength) + 4 + 4 +
                                                     1 + NetworkProtocol::MaximumLossDebris * 4;

    // a debris rest: id, position, rotation, move sequence
    constexpr std::size_t SceneDebrisRestSize = 4 + 12 + 16 + 4;

    // the largest broken breakable object: its name, its pieces
    constexpr std::size_t MaximumSceneBreakableDebrisSize =
        1 + NetworkProtocol::MaximumObjectNameLength + 1 + NetworkProtocol::MaximumBreakableDebris * 4;

    // the header, the four counts, one loss, one broken object, one rest
    static_assert(SceneEventHeaderSize + 4 + MaximumScenePartLossSize + MaximumSceneBreakableDebrisSize + SceneDebrisRestSize <=
                  NetworkProtocol::MaximumDatagramSize);

    // A vehicle's damage without its parts: the vehicle, the part count.
    constexpr std::size_t SceneVehicleDamageHeaderSize = 1 + 4 + 4 + 1;

    // The largest part damage: the slot, health, repaired, its groups (health, state).
    constexpr std::size_t MaximumScenePartDamageSize =
        (1 + NetworkProtocol::MaximumSlotNameLength) + 4 + 1 + 1 + NetworkProtocol::MaximumPartGroups * (4 + 1);

    // the header, the vehicle count, one vehicle with its largest part
    static_assert(SceneEventHeaderSize + 1 + SceneVehicleDamageHeaderSize + MaximumScenePartDamageSize <=
                  NetworkProtocol::MaximumDatagramSize);

    // A vehicle's hits without them: the vehicle, the hit count.
    constexpr std::size_t SceneVehicleHitsHeaderSize = 1 + 4 + 1;

    // The largest hit: the slot, the source, the hit vectors, amount, decal.
    constexpr std::size_t MaximumScenePartHitSize = (1 + NetworkProtocol::MaximumSlotNameLength) + 1 + 4 + 9 * 4 + 4 + 4;

    // the header, the vehicle count, one vehicle with its largest hit
    static_assert(SceneEventHeaderSize + 1 + SceneVehicleHitsHeaderSize + MaximumScenePartHitSize <=
                  NetworkProtocol::MaximumDatagramSize);

    void WriteSceneStorageItem(ByteWriter& writer, const SceneStorageItem& item)
    {
        writer.WriteUnsigned32(static_cast<std::uint32_t>(item.serverObjectId));
        writer.WriteUnsigned8(item.storageKind);
        writer.WriteUnsigned8(item.column >= 0 && item.column < 0xFF ? static_cast<std::uint8_t>(item.column) : 0xFF);
        writer.WriteUnsigned8(item.row >= 0 && item.row < 0xFF ? static_cast<std::uint8_t>(item.row) : 0xFF);
        writer.WriteBlob(item.objectData, NetworkProtocol::MaximumObjectDataBytes);
    }

    bool ReadSceneStorageItem(ByteReader& reader, SceneStorageItem& item)
    {
        std::uint8_t column = 0;
        std::uint8_t row = 0;
        if (!ReadInteger32(reader, item.serverObjectId) || item.serverObjectId < 0 || !reader.ReadUnsigned8(item.storageKind) ||
            item.storageKind >= NetworkProtocol::StorageKindCount || !reader.ReadUnsigned8(column) ||
            !reader.ReadUnsigned8(row) || !reader.ReadBlob(item.objectData, NetworkProtocol::MaximumObjectDataBytes) || item.objectData.empty())
        {
            return false;
        }
        item.column = column != 0xFF ? column : -1;
        item.row = row != 0xFF ? row : -1;
        return true;
    }

    void WriteSceneObject(ByteWriter& writer, const SceneObject& object)
    {
        writer.WriteUnsigned8(static_cast<std::uint8_t>(object.kind));
        writer.WriteShortString(object.objectName, NetworkProtocol::MaximumObjectNameLength);
        writer.WriteShortString(object.prototypeName, NetworkProtocol::MaximumPrototypeNameLength);
        writer.WriteShortString(object.modelName, NetworkProtocol::MaximumModelNameLength);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(object.belong));
        writer.WriteVector(object.position);
        writer.WriteQuaternion(object.rotation);
        writer.WriteFloat(object.scale);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(object.skin));
        if (object.kind == SceneObject::Kind::Barricade)
        {
            writer.WriteBlob(object.serialized, NetworkProtocol::MaximumObjectDataBytes);
        }
    }

    bool ReadSceneObject(ByteReader& reader, SceneObject& object)
    {
        std::uint8_t kind = 0;
        if (!reader.ReadUnsigned8(kind) || kind > static_cast<std::uint8_t>(SceneObject::Kind::Barricade))
        {
            return false;
        }
        object.kind = static_cast<SceneObject::Kind>(kind);
        return reader.ReadShortString(object.objectName) && reader.ReadShortString(object.prototypeName) &&
               reader.ReadShortString(object.modelName) && ReadInteger32(reader, object.belong) &&
               reader.ReadVector(object.position) && reader.ReadQuaternion(object.rotation) && reader.ReadFloat(object.scale) &&
               ReadInteger32(reader, object.skin) &&
               (object.kind != SceneObject::Kind::Barricade ||
                (reader.ReadBlob(object.serialized, NetworkProtocol::MaximumObjectDataBytes) && !object.serialized.empty()));
    }

    void WriteSceneBreakable(ByteWriter& writer, const SceneBreakable& breakable)
    {
        writer.WriteShortString(breakable.objectName, NetworkProtocol::MaximumObjectNameLength);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(breakable.state));
    }

    void WriteSceneChest(ByteWriter& writer, const SceneChest& chest)
    {
        writer.WriteUnsigned32(static_cast<std::uint32_t>(chest.serverObjectId));
        writer.WriteUnsigned8(chest.removed ? 1 : 0);
        if (chest.removed)
        {
            return;
        }
        writer.WriteShortString(chest.prototypeName, NetworkProtocol::MaximumPrototypeNameLength);
        writer.WriteShortString(chest.objectName, NetworkProtocol::MaximumObjectNameLength);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(chest.belong));
        writer.WriteVector(chest.position);
        writer.WriteQuaternion(chest.rotation);
        writer.WriteVector(chest.velocity);
        writer.WriteUnsigned32(chest.moveSequence);
        const std::size_t count = std::min(chest.items.size(), NetworkProtocol::MaximumChestItems);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SceneChestItem& item = chest.items[index];
            writer.WriteShortString(item.prototypeName, NetworkProtocol::MaximumPrototypeNameLength);
            writer.WriteUnsigned32(static_cast<std::uint32_t>(item.serverObjectId));
            writer.WriteBlob(item.serialized, NetworkProtocol::MaximumSerializedPartBytes);
        }
    }

    void WriteScenePartLoss(ByteWriter& writer, const ScenePartLoss& loss)
    {
        writer.WriteUnsigned8(static_cast<std::uint8_t>(loss.vehicle.kind));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(loss.vehicle.id));
        writer.WriteUnsigned8(static_cast<std::uint8_t>(loss.kind));
        writer.WriteShortString(loss.slotName, NetworkProtocol::MaximumSlotNameLength);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(loss.wheelIndex));
        writer.WriteFloat(loss.force);
        const std::size_t count = std::min(loss.debrisIds.size(), NetworkProtocol::MaximumLossDebris);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(loss.debrisIds[index]));
        }
    }

    void WriteSceneBreakableDebris(ByteWriter& writer, const SceneBreakableDebris& debris)
    {
        writer.WriteShortString(debris.objectName, NetworkProtocol::MaximumObjectNameLength);
        const std::size_t count = std::min(debris.debrisIds.size(), NetworkProtocol::MaximumBreakableDebris);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(debris.debrisIds[index]));
        }
    }

    void WriteSceneDebrisRemoved(ByteWriter& writer, std::int32_t objectId)
    {
        writer.WriteUnsigned32(static_cast<std::uint32_t>(objectId));
    }

    void WriteSceneDebrisRest(ByteWriter& writer, const SceneDebrisRest& rest)
    {
        writer.WriteUnsigned32(static_cast<std::uint32_t>(rest.serverObjectId));
        writer.WriteVector(rest.position);
        writer.WriteQuaternion(rest.rotation);
        writer.WriteUnsigned32(rest.moveSequence);
    }

    void WriteScenePartDamage(ByteWriter& writer, const ScenePartDamage& part)
    {
        writer.WriteShortString(part.slotName, NetworkProtocol::MaximumSlotNameLength);
        writer.WriteFloat(part.health);
        writer.WriteUnsigned8(part.repaired ? 1 : 0);
        const std::size_t count = std::min(part.groups.size(), NetworkProtocol::MaximumPartGroups);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteFloat(part.groups[index].health);
            writer.WriteUnsigned8(part.groups[index].state);
        }
    }

    void WriteSceneVehicleDamage(ByteWriter& writer, const SceneVehicleDamage& vehicle)
    {
        writer.WriteUnsigned8(static_cast<std::uint8_t>(vehicle.vehicle.kind));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(vehicle.vehicle.id));
        writer.WriteUnsigned32(vehicle.brokenWheels);
        const std::size_t count = std::min<std::size_t>(vehicle.parts.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            WriteScenePartDamage(writer, vehicle.parts[index]);
        }
    }

    void WriteScenePartHit(ByteWriter& writer, const ScenePartHit& hit)
    {
        writer.WriteShortString(hit.slotName, NetworkProtocol::MaximumSlotNameLength);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(hit.source.kind));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(hit.source.id));
        for (const float value : hit.hit)
        {
            writer.WriteFloat(value);
        }
        writer.WriteFloat(hit.amount);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(hit.decal));
    }

    void WriteSceneVehicleHits(ByteWriter& writer, const SceneVehicleHits& vehicle)
    {
        writer.WriteUnsigned8(static_cast<std::uint8_t>(vehicle.vehicle.kind));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(vehicle.vehicle.id));
        const std::size_t count = std::min<std::size_t>(vehicle.hits.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            WriteScenePartHit(writer, vehicle.hits[index]);
        }
    }

    void WriteSceneChests(ByteWriter& writer, const std::vector<SceneChest>& chests)
    {
        const std::size_t count = std::min<std::size_t>(chests.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            WriteSceneChest(writer, chests[index]);
        }
    }

    bool ReadSceneChests(ByteReader& reader, std::vector<SceneChest>& chests)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count))
        {
            return false;
        }
        chests.resize(count);
        for (SceneChest& chest : chests)
        {
            if (!ReadInteger32(reader, chest.serverObjectId) || !ReadBoolean(reader, chest.removed))
            {
                return false;
            }
            if (chest.removed)
            {
                continue;
            }
            std::uint8_t itemCount = 0;
            if (!reader.ReadShortString(chest.prototypeName) || !reader.ReadShortString(chest.objectName) ||
                !ReadInteger32(reader, chest.belong) || !reader.ReadVector(chest.position) ||
                !reader.ReadQuaternion(chest.rotation) ||
                !reader.ReadVector(chest.velocity) || !reader.ReadUnsigned32(chest.moveSequence) ||
                !reader.ReadUnsigned8(itemCount) ||
                itemCount > NetworkProtocol::MaximumChestItems)
            {
                return false;
            }
            chest.items.resize(itemCount);
            for (SceneChestItem& item : chest.items)
            {
                if (!reader.ReadShortString(item.prototypeName) || !ReadInteger32(reader, item.serverObjectId) ||
                    item.serverObjectId < 0 || !reader.ReadBlob(item.serialized, NetworkProtocol::MaximumSerializedPartBytes))
                {
                    return false;
                }
            }
        }
        return true;
    }

    // writes the fields of one kind of scene event
    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::Script& sceneEvent)
    {
        writer.WriteShortString(sceneEvent.triggerName, NetworkProtocol::MaximumObjectNameLength);
        const std::size_t count = std::min<std::size_t>(sceneEvent.vehicles.size(), NetworkProtocol::MaximumSceneVehicles);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteShortString(sceneEvent.vehicles[index], NetworkProtocol::MaximumObjectNameLength);
        }
        const std::size_t answers =
            std::min<std::size_t>(sceneEvent.messageBoxAnswers.size(), NetworkProtocol::MaximumMessageBoxAnswers);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(answers));
        for (std::size_t index = 0; index < answers; ++index)
        {
            writer.WriteUnsigned8(static_cast<std::uint8_t>(sceneEvent.messageBoxAnswers[index]));
        }
        writer.WriteUnsigned8(sceneEvent.personalRun ? 1 : 0);
    }

    // reads the fields of one kind of scene event
    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::Script& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadShortString(sceneEvent.triggerName) || !reader.ReadUnsigned8(count) ||
            count > NetworkProtocol::MaximumSceneVehicles)
        {
            return false;
        }
        sceneEvent.vehicles.resize(count);
        for (std::string& vehicle : sceneEvent.vehicles)
        {
            if (!reader.ReadShortString(vehicle))
            {
                return false;
            }
        }
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumMessageBoxAnswers)
        {
            return false;
        }
        sceneEvent.messageBoxAnswers.resize(count);
        for (std::int8_t& answer : sceneEvent.messageBoxAnswers)
        {
            std::uint8_t value = 0;
            if (!reader.ReadUnsigned8(value))
            {
                return false;
            }
            answer = static_cast<std::int8_t>(value);
        }
        return ReadBoolean(reader, sceneEvent.personalRun);
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::Objects& sceneEvent)
    {
        const std::size_t count = std::min<std::size_t>(sceneEvent.objects.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            WriteSceneObject(writer, sceneEvent.objects[index]);
        }
        writer.WriteUnsigned8(sceneEvent.objectsComplete ? 1 : 0);
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::Objects& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count))
        {
            return false;
        }
        sceneEvent.objects.resize(count);
        for (SceneObject& object : sceneEvent.objects)
        {
            if (!ReadSceneObject(reader, object))
            {
                return false;
            }
        }
        return ReadBoolean(reader, sceneEvent.objectsComplete);
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::Breakables& sceneEvent)
    {
        const std::size_t count = std::min<std::size_t>(sceneEvent.breakables.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            WriteSceneBreakable(writer, sceneEvent.breakables[index]);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::Breakables& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count))
        {
            return false;
        }
        sceneEvent.breakables.resize(count);
        for (SceneBreakable& breakable : sceneEvent.breakables)
        {
            std::uint8_t state = 0;
            if (!reader.ReadShortString(breakable.objectName) || !reader.ReadUnsigned8(state) ||
                state > static_cast<std::uint8_t>(SceneBreakable::State::Removed))
            {
                return false;
            }
            breakable.state = static_cast<SceneBreakable::State>(state);
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::PresentBreakables& sceneEvent)
    {
        const std::size_t count = std::min<std::size_t>(sceneEvent.presentBreakables.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned32(sceneEvent.presentBreakables[index]);
        }
        writer.WriteUnsigned8(sceneEvent.presentComplete ? 1 : 0);
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::PresentBreakables& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count))
        {
            return false;
        }
        sceneEvent.presentBreakables.resize(count);
        for (std::uint32_t& hash : sceneEvent.presentBreakables)
        {
            if (!reader.ReadUnsigned32(hash))
            {
                return false;
            }
        }
        return ReadBoolean(reader, sceneEvent.presentComplete);
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::Chests& sceneEvent)
    {
        WriteSceneChests(writer, sceneEvent.chests);
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::Chests& sceneEvent)
    {
        return ReadSceneChests(reader, sceneEvent.chests);
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::PresentChests& sceneEvent)
    {
        WriteSceneChests(writer, sceneEvent.chests);
        writer.WriteUnsigned8(sceneEvent.presentComplete ? 1 : 0);
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::PresentChests& sceneEvent)
    {
        return ReadSceneChests(reader, sceneEvent.chests) && ReadBoolean(reader, sceneEvent.presentComplete);
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::TownGates& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.townGates.size(), NetworkProtocol::MaximumTownGates);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteShortString(sceneEvent.townGates[index].townName, NetworkProtocol::MaximumObjectNameLength);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(sceneEvent.townGates[index].state));
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::TownGates& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumTownGates)
        {
            return false;
        }
        sceneEvent.townGates.resize(count);
        for (SceneTownGate& townGate : sceneEvent.townGates)
        {
            std::uint8_t state = 0;
            if (!reader.ReadShortString(townGate.townName) || !reader.ReadUnsigned8(state) ||
                state > static_cast<std::uint8_t>(SceneTownGate::State::Closing))
            {
                return false;
            }
            townGate.state = static_cast<SceneTownGate::State>(state);
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::TownLeaveQuestions& sceneEvent)
    {
        writer.WriteShortString(sceneEvent.levelName, NetworkProtocol::MaximumLevelNameLength);
        const std::size_t count = std::min(sceneEvent.townNames.size(), NetworkProtocol::MaximumLeaveQuestionTowns);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteShortString(sceneEvent.townNames[index], NetworkProtocol::MaximumObjectNameLength);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::TownLeaveQuestions& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadShortString(sceneEvent.levelName) || !reader.ReadUnsigned8(count) ||
            count > NetworkProtocol::MaximumLeaveQuestionTowns)
        {
            return false;
        }
        sceneEvent.townNames.resize(count);
        for (std::string& townName : sceneEvent.townNames)
        {
            if (!reader.ReadShortString(townName))
            {
                return false;
            }
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::Debris& sceneEvent)
    {
        const std::size_t lossCount = std::min<std::size_t>(sceneEvent.partLosses.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(lossCount));
        for (std::size_t index = 0; index < lossCount; ++index)
        {
            WriteScenePartLoss(writer, sceneEvent.partLosses[index]);
        }
        const std::size_t brokenCount = std::min<std::size_t>(sceneEvent.breakableDebris.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(brokenCount));
        for (std::size_t index = 0; index < brokenCount; ++index)
        {
            WriteSceneBreakableDebris(writer, sceneEvent.breakableDebris[index]);
        }
        const std::size_t restCount = std::min<std::size_t>(sceneEvent.debrisRests.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(restCount));
        for (std::size_t index = 0; index < restCount; ++index)
        {
            WriteSceneDebrisRest(writer, sceneEvent.debrisRests[index]);
        }
        const std::size_t removedCount = std::min<std::size_t>(sceneEvent.debrisRemoved.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(removedCount));
        for (std::size_t index = 0; index < removedCount; ++index)
        {
            WriteSceneDebrisRemoved(writer, sceneEvent.debrisRemoved[index]);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::Debris& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count))
        {
            return false;
        }
        sceneEvent.partLosses.resize(count);
        for (ScenePartLoss& loss : sceneEvent.partLosses)
        {
            std::uint8_t vehicleKind = 0;
            std::uint8_t lossKind = 0;
            std::uint8_t debrisCount = 0;
            if (!reader.ReadUnsigned8(vehicleKind) ||
                vehicleKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
                !ReadInteger32(reader, loss.vehicle.id) || !reader.ReadUnsigned8(lossKind) ||
                lossKind > static_cast<std::uint8_t>(ScenePartLoss::Kind::BlownOff) ||
                !reader.ReadShortString(loss.slotName) || !ReadInteger32(reader, loss.wheelIndex) ||
                !reader.ReadFloat(loss.force) || !reader.ReadUnsigned8(debrisCount) ||
                debrisCount > NetworkProtocol::MaximumLossDebris)
            {
                return false;
            }
            loss.vehicle.kind = static_cast<SharedVehicleReference::Kind>(vehicleKind);
            loss.kind = static_cast<ScenePartLoss::Kind>(lossKind);
            loss.debrisIds.resize(debrisCount);
            for (std::int32_t& debrisId : loss.debrisIds)
            {
                if (!ReadInteger32(reader, debrisId))
                {
                    return false;
                }
            }
        }
        if (!reader.ReadUnsigned8(count))
        {
            return false;
        }
        sceneEvent.breakableDebris.resize(count);
        for (SceneBreakableDebris& debris : sceneEvent.breakableDebris)
        {
            std::uint8_t debrisCount = 0;
            if (!reader.ReadShortString(debris.objectName) || !reader.ReadUnsigned8(debrisCount) ||
                debrisCount > NetworkProtocol::MaximumBreakableDebris)
            {
                return false;
            }
            debris.debrisIds.resize(debrisCount);
            for (std::int32_t& debrisId : debris.debrisIds)
            {
                if (!ReadInteger32(reader, debrisId))
                {
                    return false;
                }
            }
        }
        if (!reader.ReadUnsigned8(count))
        {
            return false;
        }
        sceneEvent.debrisRests.resize(count);
        for (SceneDebrisRest& rest : sceneEvent.debrisRests)
        {
            if (!ReadInteger32(reader, rest.serverObjectId) || !reader.ReadVector(rest.position) ||
                !reader.ReadQuaternion(rest.rotation) ||
                !reader.ReadUnsigned32(rest.moveSequence))
            {
                return false;
            }
        }
        if (!reader.ReadUnsigned8(count))
        {
            return false;
        }
        sceneEvent.debrisRemoved.resize(count);
        for (std::int32_t& objectId : sceneEvent.debrisRemoved)
        {
            if (!ReadInteger32(reader, objectId))
            {
                return false;
            }
        }
        return true;
    }

    template <OneOf<SceneEvents::Quests, SceneEvents::PresentQuests, SceneEvents::ShareQuests> Event>
    void WriteSceneEventFields(ByteWriter& writer, const Event& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.quests.size(), NetworkProtocol::MaximumSceneQuests);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SceneQuest& quest = sceneEvent.quests[index];
            writer.WriteShortString(quest.questName, NetworkProtocol::MaximumQuestNameLength);
            writer.WriteUnsigned8(static_cast<std::uint8_t>((quest.canBeGiven ? 1 : 0) | (quest.taken ? 2 : 0)));
            writer.WriteUnsigned8(static_cast<std::uint8_t>(quest.completeStatus));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(static_cast<std::uint64_t>(quest.takeTime)));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(static_cast<std::uint64_t>(quest.takeTime) >> 32));
        }
    }

    template <OneOf<SceneEvents::Quests, SceneEvents::PresentQuests, SceneEvents::ShareQuests> Event>
    bool ReadSceneEventFields(ByteReader& reader, Event& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumSceneQuests)
        {
            return false;
        }
        sceneEvent.quests.resize(count);
        for (SceneQuest& quest : sceneEvent.quests)
        {
            std::uint8_t flags = 0;
            std::uint8_t completeStatus = 0;
            if (!reader.ReadShortString(quest.questName) || !reader.ReadUnsigned8(flags) || flags > 3 ||
                !reader.ReadUnsigned8(completeStatus) ||
                completeStatus > static_cast<std::uint8_t>(SceneQuest::CompleteStatus::Failed) ||
                !ReadInteger64(reader, quest.takeTime))
            {
                return false;
            }
            quest.canBeGiven = (flags & 1) != 0;
            quest.taken = (flags & 2) != 0;
            quest.completeStatus = static_cast<SceneQuest::CompleteStatus>(completeStatus);
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::QuestItems& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.questItems.size(), NetworkProtocol::MaximumQuestItems);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteShortString(sceneEvent.questItems[index], NetworkProtocol::MaximumPrototypeNameLength);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::QuestItems& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumQuestItems)
        {
            return false;
        }
        sceneEvent.questItems.resize(count);
        for (std::string& prototypeName : sceneEvent.questItems)
        {
            if (!reader.ReadShortString(prototypeName))
            {
                return false;
            }
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::SpokenCounts& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.spokenCounts.size(), NetworkProtocol::MaximumSceneSpokenCounts);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteShortString(sceneEvent.spokenCounts[index].npcName, NetworkProtocol::MaximumObjectNameLength);
            writer.WriteUnsigned32(static_cast<std::uint32_t>(sceneEvent.spokenCounts[index].spokenCount));
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::SpokenCounts& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumSceneSpokenCounts)
        {
            return false;
        }
        sceneEvent.spokenCounts.resize(count);
        for (SceneSpokenCount& spokenCount : sceneEvent.spokenCounts)
        {
            std::uint32_t value = 0;
            if (!reader.ReadShortString(spokenCount.npcName) || !reader.ReadUnsigned32(value))
            {
                return false;
            }
            spokenCount.spokenCount = static_cast<std::int32_t>(value);
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::StoryVariables& sceneEvent)
    {
        const std::size_t count =
            std::min(sceneEvent.storyVariables.size(), NetworkProtocol::MaximumSceneStoryVariables);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SceneStoryVariable& variable = sceneEvent.storyVariables[index];
            writer.WriteShortString(variable.name, NetworkProtocol::MaximumStoryTextLength);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(variable.type));
            if (variable.type == SceneStoryVariable::Type::Text)
            {
                writer.WriteShortString(variable.text, NetworkProtocol::MaximumStoryTextLength);
            }
            else
            {
                writer.WriteFloat(variable.number);
            }
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::StoryVariables& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumSceneStoryVariables)
        {
            return false;
        }
        sceneEvent.storyVariables.resize(count);
        for (SceneStoryVariable& variable : sceneEvent.storyVariables)
        {
            std::uint8_t type = 0;
            if (!reader.ReadShortString(variable.name) || !reader.ReadUnsigned8(type) ||
                type > static_cast<std::uint8_t>(SceneStoryVariable::Type::Text))
            {
                return false;
            }
            variable.type = static_cast<SceneStoryVariable::Type>(type);
            if (variable.type == SceneStoryVariable::Type::Text ? !reader.ReadShortString(variable.text)
                                                                : !reader.ReadFloat(variable.number))
            {
                return false;
            }
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::StoryRecords& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.storyRecords.size(), NetworkProtocol::MaximumSceneStoryRecords);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SceneStoryRecord& record = sceneEvent.storyRecords[index];
            writer.WriteUnsigned8(static_cast<std::uint8_t>(record.kind));
            writer.WriteShortString(record.text, NetworkProtocol::MaximumStoryTextLength);
            if (record.kind == SceneStoryRecord::Kind::Book)
            {
                writer.WriteShortString(record.bookText, NetworkProtocol::MaximumStoryTextLength);
            }
            else if (record.kind == SceneStoryRecord::Kind::Circle || record.kind == SceneStoryRecord::Kind::Rect)
            {
                for (const float value : record.values)
                {
                    writer.WriteFloat(value);
                }
            }
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::StoryRecords& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumSceneStoryRecords)
        {
            return false;
        }
        sceneEvent.storyRecords.resize(count);
        for (SceneStoryRecord& record : sceneEvent.storyRecords)
        {
            std::uint8_t recordKind = 0;
            if (!reader.ReadUnsigned8(recordKind) || recordKind > static_cast<std::uint8_t>(SceneStoryRecord::Kind::Rect) ||
                !reader.ReadShortString(record.text))
            {
                return false;
            }
            record.kind = static_cast<SceneStoryRecord::Kind>(recordKind);
            if (record.kind == SceneStoryRecord::Kind::Book && !reader.ReadShortString(record.bookText))
            {
                return false;
            }
            if (record.kind == SceneStoryRecord::Kind::Circle || record.kind == SceneStoryRecord::Kind::Rect)
            {
                for (float& value : record.values)
                {
                    if (!reader.ReadFloat(value))
                    {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::TownArticles& sceneEvent)
    {
        const std::vector<SceneTownArticle>& articles = sceneEvent.townArticles.articles;
        writer.WriteShortString(sceneEvent.townArticles.townName, NetworkProtocol::MaximumObjectNameLength);
        const std::size_t count = std::min(articles.size(), NetworkProtocol::MaximumTownArticles);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(articles[index].prototypeId));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(articles[index].amount));
            writer.WriteFloat(articles[index].dispersionFactor);
            writer.WriteFloat(articles[index].randomCoefficient);
            writer.WriteFloat(articles[index].externalCoefficient);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::TownArticles& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadShortString(sceneEvent.townArticles.townName) || !reader.ReadUnsigned8(count) ||
            count > NetworkProtocol::MaximumTownArticles)
        {
            return false;
        }
        std::vector<SceneTownArticle>& articles = sceneEvent.townArticles.articles;
        articles.resize(count);
        for (SceneTownArticle& article : articles)
        {
            std::uint32_t prototypeId = 0;
            std::uint32_t amount = 0;
            if (!reader.ReadUnsigned32(prototypeId) || !reader.ReadUnsigned32(amount) ||
                !reader.ReadFloat(article.dispersionFactor) || !reader.ReadFloat(article.randomCoefficient) ||
                !reader.ReadFloat(article.externalCoefficient))
            {
                return false;
            }
            article.prototypeId = static_cast<std::int32_t>(prototypeId);
            article.amount = static_cast<std::int32_t>(amount);
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::TownStorages& sceneEvent)
    {
        const std::vector<SceneStorageItem>& items = sceneEvent.townStorages.items;
        writer.WriteShortString(sceneEvent.townStorages.townName, NetworkProtocol::MaximumObjectNameLength);
        const std::size_t count = std::min<std::size_t>(items.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            WriteSceneStorageItem(writer, items[index]);
        }
        writer.WriteUnsigned8(sceneEvent.townStorages.complete ? 1 : 0);
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::TownStorages& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadShortString(sceneEvent.townStorages.townName) || sceneEvent.townStorages.townName.empty() ||
            !reader.ReadUnsigned8(count))
        {
            return false;
        }
        sceneEvent.townStorages.items.resize(count);
        for (SceneStorageItem& item : sceneEvent.townStorages.items)
        {
            if (!ReadSceneStorageItem(reader, item))
            {
                return false;
            }
        }
        return ReadBoolean(reader, sceneEvent.townStorages.complete);
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::Relations& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.tolerances.size(), NetworkProtocol::MaximumSceneTolerances);
        writer.WriteUnsigned8(sceneEvent.relationsReset ? 1 : 0);
        writer.WriteFloat(sceneEvent.relationsBase);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint16_t>(sceneEvent.tolerances[index].belong1) |
                                   static_cast<std::uint32_t>(static_cast<std::uint16_t>(sceneEvent.tolerances[index].belong2)) << 16);
            writer.WriteFloat(sceneEvent.tolerances[index].tolerance);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::Relations& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!ReadBoolean(reader, sceneEvent.relationsReset) || !reader.ReadFloat(sceneEvent.relationsBase) ||
            !reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumSceneTolerances)
        {
            return false;
        }
        sceneEvent.tolerances.resize(count);
        for (SceneTolerance& tolerance : sceneEvent.tolerances)
        {
            std::uint32_t belongs = 0;
            if (!reader.ReadUnsigned32(belongs) || !reader.ReadFloat(tolerance.tolerance))
            {
                return false;
            }
            tolerance.belong1 = static_cast<std::int16_t>(belongs & 0xFFFF);
            tolerance.belong2 = static_cast<std::int16_t>(belongs >> 16);
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::DialogLine& sceneEvent)
    {
        writer.WriteUnsigned8(static_cast<std::uint8_t>(sceneEvent.dialogLine.action));
        writer.WriteUnsigned8(sceneEvent.dialogLine.speakerId);
        writer.WriteShortString(sceneEvent.dialogLine.npcName, NetworkProtocol::MaximumObjectNameLength);
        writer.WriteShortString(sceneEvent.dialogLine.replyName, NetworkProtocol::MaximumObjectNameLength);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(sceneEvent.dialogLine.replyIndex));
        if (sceneEvent.dialogLine.action == SceneDialogLine::Action::Start ||
            sceneEvent.dialogLine.action == SceneDialogLine::Action::Line)
        {
            const SceneDialogLine& line = sceneEvent.dialogLine;
            writer.WriteUnsigned8(line.jobTalk ? 1 : 0);
            writer.WriteShortString(line.npcLine, NetworkProtocol::MaximumObjectNameLength);
            const std::size_t replies = std::min(line.replies.size(), NetworkProtocol::MaximumDialogReplies);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(replies));
            for (std::size_t index = 0; index < replies; ++index)
            {
                writer.WriteShortString(line.replies[index], NetworkProtocol::MaximumObjectNameLength);
            }
            const std::size_t jobLines = std::min(line.jobLines.size(), NetworkProtocol::MaximumDialogJobLines);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(jobLines));
            for (std::size_t index = 0; index < jobLines; ++index)
            {
                writer.WriteUnsigned32(static_cast<std::uint32_t>(line.jobLines[index].serverQuestId));
                writer.WriteShortString(line.jobLines[index].replyName, NetworkProtocol::MaximumObjectNameLength);
            }
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::DialogLine& sceneEvent)
    {
        SceneDialogLine& line = sceneEvent.dialogLine;
        std::uint8_t action = 0;
        std::uint8_t replyIndex = 0;
        if (!reader.ReadUnsigned8(action) || action > static_cast<std::uint8_t>(SceneDialogLine::Action::Free) ||
            !reader.ReadUnsigned8(line.speakerId) || !reader.ReadShortString(line.npcName) ||
            line.npcName.empty() || line.npcName.size() > NetworkProtocol::MaximumObjectNameLength ||
            !reader.ReadShortString(line.replyName) ||
            line.replyName.size() > NetworkProtocol::MaximumObjectNameLength || !reader.ReadUnsigned8(replyIndex))
        {
            return false;
        }
        line.action = static_cast<SceneDialogLine::Action>(action);
        line.replyIndex = static_cast<std::int8_t>(replyIndex);
        if (line.action != SceneDialogLine::Action::Start && line.action != SceneDialogLine::Action::Line)
        {
            return true;
        }
        std::uint8_t jobTalk = 0;
        std::uint8_t replies = 0;
        if (!reader.ReadUnsigned8(jobTalk) || jobTalk > 1 || !reader.ReadShortString(line.npcLine) ||
            line.npcLine.size() > NetworkProtocol::MaximumObjectNameLength || !reader.ReadUnsigned8(replies) ||
            replies > NetworkProtocol::MaximumDialogReplies)
        {
            return false;
        }
        line.jobTalk = jobTalk != 0;
        line.replies.resize(replies);
        for (std::string& reply : line.replies)
        {
            if (!reader.ReadShortString(reply) || reply.empty() || reply.size() > NetworkProtocol::MaximumObjectNameLength)
            {
                return false;
            }
        }
        std::uint8_t jobLines = 0;
        if (!reader.ReadUnsigned8(jobLines) || jobLines > NetworkProtocol::MaximumDialogJobLines)
        {
            return false;
        }
        line.jobLines.resize(jobLines);
        for (SceneDialogJobLine& jobLine : line.jobLines)
        {
            if (!ReadInteger32(reader, jobLine.serverQuestId) || jobLine.serverQuestId < 0 ||
                !reader.ReadShortString(jobLine.replyName) || jobLine.replyName.empty() ||
                jobLine.replyName.size() > NetworkProtocol::MaximumObjectNameLength)
            {
                return false;
            }
        }
        // a start says the npc's first line; a line is a pick
        return line.action == SceneDialogLine::Action::Start ? !line.npcLine.empty() : !line.replyName.empty();
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::VehicleDamages& sceneEvent)
    {
        const std::size_t count = std::min<std::size_t>(sceneEvent.vehicleDamages.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            WriteSceneVehicleDamage(writer, sceneEvent.vehicleDamages[index]);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::VehicleDamages& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count))
        {
            return false;
        }
        sceneEvent.vehicleDamages.resize(count);
        for (SceneVehicleDamage& vehicle : sceneEvent.vehicleDamages)
        {
            std::uint8_t vehicleKind = 0;
            std::uint8_t partCount = 0;
            if (!reader.ReadUnsigned8(vehicleKind) || vehicleKind == 0 ||
                vehicleKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
                !ReadInteger32(reader, vehicle.vehicle.id) || !reader.ReadUnsigned32(vehicle.brokenWheels) ||
                !reader.ReadUnsigned8(partCount))
            {
                return false;
            }
            vehicle.vehicle.kind = static_cast<SharedVehicleReference::Kind>(vehicleKind);
            vehicle.parts.resize(partCount);
            for (ScenePartDamage& part : vehicle.parts)
            {
                std::uint8_t groupCount = 0;
                if (!reader.ReadShortString(part.slotName) || part.slotName.empty() ||
                    part.slotName.size() > NetworkProtocol::MaximumSlotNameLength || !reader.ReadFloat(part.health) ||
                    !ReadBoolean(reader, part.repaired) || !reader.ReadUnsigned8(groupCount) ||
                    groupCount > NetworkProtocol::MaximumPartGroups)
                {
                    return false;
                }
                part.groups.resize(groupCount);
                for (ScenePartDamage::Group& group : part.groups)
                {
                    if (!reader.ReadFloat(group.health) || !reader.ReadUnsigned8(group.state))
                    {
                        return false;
                    }
                }
            }
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::VehicleHits& sceneEvent)
    {
        const std::size_t count = std::min<std::size_t>(sceneEvent.vehicleHits.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            WriteSceneVehicleHits(writer, sceneEvent.vehicleHits[index]);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::VehicleHits& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count))
        {
            return false;
        }
        sceneEvent.vehicleHits.resize(count);
        for (SceneVehicleHits& vehicle : sceneEvent.vehicleHits)
        {
            std::uint8_t vehicleKind = 0;
            std::uint8_t hitCount = 0;
            if (!reader.ReadUnsigned8(vehicleKind) || vehicleKind == 0 ||
                vehicleKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
                !ReadInteger32(reader, vehicle.vehicle.id) || !reader.ReadUnsigned8(hitCount))
            {
                return false;
            }
            vehicle.vehicle.kind = static_cast<SharedVehicleReference::Kind>(vehicleKind);
            vehicle.hits.resize(hitCount);
            for (ScenePartHit& hit : vehicle.hits)
            {
                std::uint8_t sourceKind = 0;
                if (!reader.ReadShortString(hit.slotName) || hit.slotName.empty() ||
                    hit.slotName.size() > NetworkProtocol::MaximumSlotNameLength || !reader.ReadUnsigned8(sourceKind) ||
                    sourceKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
                    !ReadInteger32(reader, hit.source.id))
                {
                    return false;
                }
                hit.source.kind = static_cast<SharedVehicleReference::Kind>(sourceKind);
                for (float& value : hit.hit)
                {
                    if (!reader.ReadFloat(value))
                    {
                        return false;
                    }
                }
                if (!reader.ReadFloat(hit.amount) || !ReadInteger32(reader, hit.decal))
                {
                    return false;
                }
            }
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::TownJobs& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.townJobs.size(), NetworkProtocol::MaximumSceneTownJobs);
        writer.WriteUnsigned8(static_cast<std::uint8_t>((sceneEvent.townJobsAll ? 1 : 0) |
                                                        (sceneEvent.townJobsComplete ? 2 : 0)));
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SceneTownJob& job = sceneEvent.townJobs[index];
            writer.WriteUnsigned32(static_cast<std::uint32_t>(job.serverQuestId));
            writer.WriteUnsigned8(static_cast<std::uint8_t>(job.type));
            writer.WriteUnsigned8(job.status);
            writer.WriteUnsigned32(static_cast<std::uint32_t>(job.reward));
            writer.WriteShortString(job.hirerName, NetworkProtocol::MaximumObjectNameLength);
            writer.WriteShortString(job.targetName, NetworkProtocol::MaximumObjectNameLength);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(job.targetVehicle.kind));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(job.targetVehicle.id));
            writer.WriteUnsigned8(job.targetPlayerTruck ? 1 : 0);
            writer.WriteUnsigned8(job.takerId);
            writer.WriteFloat(job.huntTime);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::TownJobs& sceneEvent)
    {
        std::uint8_t count = 0;
        std::uint8_t flags = 0;
        if (!reader.ReadUnsigned8(flags) || flags > 3 || !reader.ReadUnsigned8(count) ||
            count > NetworkProtocol::MaximumSceneTownJobs)
        {
            return false;
        }
        sceneEvent.townJobsAll = (flags & 1) != 0;
        sceneEvent.townJobsComplete = (flags & 2) != 0;
        sceneEvent.townJobs.resize(count);
        for (SceneTownJob& job : sceneEvent.townJobs)
        {
            std::uint8_t type = 0;
            std::uint8_t vehicleKind = 0;
            if (!ReadInteger32(reader, job.serverQuestId) || !reader.ReadUnsigned8(type) ||
                !reader.ReadUnsigned8(job.status) || job.status > 4 || !ReadInteger32(reader, job.reward) ||
                !reader.ReadShortString(job.hirerName) || job.hirerName.size() > NetworkProtocol::MaximumObjectNameLength ||
                !reader.ReadShortString(job.targetName) || job.targetName.size() > NetworkProtocol::MaximumObjectNameLength ||
                !reader.ReadUnsigned8(vehicleKind) ||
                vehicleKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
                !ReadInteger32(reader, job.targetVehicle.id) || !ReadBoolean(reader, job.targetPlayerTruck) ||
                !reader.ReadUnsigned8(job.takerId) ||
                !reader.ReadFloat(job.huntTime))
            {
                return false;
            }
            job.type = static_cast<std::int8_t>(type);
            job.targetVehicle.kind = static_cast<SharedVehicleReference::Kind>(vehicleKind);
        }
        return true;
    }

    void WriteSceneEventFields([[maybe_unused]] ByteWriter& writer, const SceneEvents::CinematicSkipped&)
    {
    }

    template <OneOf<SceneEvents::CinematicTrucks, SceneEvents::TownTrucks, SceneEvents::TownGhosts> Event>
    void WriteSceneEventFields(ByteWriter& writer, const Event& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.hiddenTrucks.size(), NetworkProtocol::MaximumCaravanMembers);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned8(sceneEvent.hiddenTrucks[index]);
        }
    }

    template <OneOf<SceneEvents::CinematicTrucks, SceneEvents::TownTrucks, SceneEvents::TownGhosts> Event>
    bool ReadSceneEventFields(ByteReader& reader, Event& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumCaravanMembers)
        {
            return false;
        }
        sceneEvent.hiddenTrucks.resize(count);
        for (std::uint8_t& playerId : sceneEvent.hiddenTrucks)
        {
            if (!reader.ReadUnsigned8(playerId))
            {
                return false;
            }
        }
        return true;
    }

    template <OneOf<SceneEvents::PlayerControls, SceneEvents::SpawnWaits> Event>
    void WriteSceneEventFields(ByteWriter& writer, const Event& sceneEvent)
    {
        const std::size_t count =
            std::min(sceneEvent.playersWithoutControl.size(), NetworkProtocol::MaximumCaravanMembers);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned8(sceneEvent.playersWithoutControl[index].playerId);
            writer.WriteUnsigned8(sceneEvent.playersWithoutControl[index].reasons);
        }
    }

    template <OneOf<SceneEvents::PlayerControls, SceneEvents::SpawnWaits> Event>
    bool ReadSceneEventFields(ByteReader& reader, Event& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumCaravanMembers)
        {
            return false;
        }
        sceneEvent.playersWithoutControl.resize(count);
        for (ScenePlayerControl& control : sceneEvent.playersWithoutControl)
        {
            if (!reader.ReadUnsigned8(control.playerId) || !reader.ReadUnsigned8(control.reasons))
            {
                return false;
            }
        }
        return true;
    }

    template <OneOf<SceneEvents::ChatNotice, SceneEvents::PrivateNotice> Event>
    void WriteSceneEventFields(ByteWriter& writer, const Event& sceneEvent)
    {
        writer.WriteShortString(sceneEvent.notice.textId, NetworkProtocol::MaximumObjectNameLength);
        const std::size_t count = std::min(sceneEvent.notice.names.size(), NetworkProtocol::MaximumNoticeNames);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteShortString(sceneEvent.notice.names[index], NetworkProtocol::MaximumPlayerNameLength);
        }
        writer.WriteUnsigned8(static_cast<std::uint8_t>(sceneEvent.notice.by.kind));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(sceneEvent.notice.by.id));
    }

    template <OneOf<SceneEvents::ChatNotice, SceneEvents::PrivateNotice> Event>
    bool ReadSceneEventFields(ByteReader& reader, Event& sceneEvent)
    {
        std::uint8_t count = 0;
        std::uint8_t byKind = 0;
        std::uint32_t byId = 0;
        if (!reader.ReadShortString(sceneEvent.notice.textId) || sceneEvent.notice.textId.empty() ||
            !reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumNoticeNames)
        {
            return false;
        }
        sceneEvent.notice.names.resize(count);
        for (std::string& name : sceneEvent.notice.names)
        {
            if (!reader.ReadShortString(name))
            {
                return false;
            }
        }
        if (!reader.ReadUnsigned8(byKind) || byKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
            !reader.ReadUnsigned32(byId))
        {
            return false;
        }
        sceneEvent.notice.by = {static_cast<SharedVehicleReference::Kind>(byKind), static_cast<std::int32_t>(byId)};
        return true;
    }

    template <OneOf<SceneEvents::TownQueue, SceneEvents::TownTurn, SceneEvents::TownSkip, SceneEvents::TownPlayers,
                    SceneEvents::TownEject> Event>
    void WriteSceneEventFields(ByteWriter& writer, const Event& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.townWaits.size(), NetworkProtocol::MaximumCaravanMembers);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SceneTownWait& wait = sceneEvent.townWaits[index];
            writer.WriteUnsigned8(wait.playerId);
            writer.WriteShortString(wait.townName, NetworkProtocol::MaximumObjectNameLength);
            writer.WriteUnsigned8(static_cast<std::uint8_t>((wait.leaving ? 1 : 0) | (wait.allowed ? 2 : 0)));
        }
    }

    template <OneOf<SceneEvents::TownQueue, SceneEvents::TownTurn, SceneEvents::TownSkip, SceneEvents::TownPlayers,
                    SceneEvents::TownEject> Event>
    bool ReadSceneEventFields(ByteReader& reader, Event& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumCaravanMembers)
        {
            return false;
        }
        sceneEvent.townWaits.resize(count);
        for (SceneTownWait& wait : sceneEvent.townWaits)
        {
            std::uint8_t flags = 0;
            if (!reader.ReadUnsigned8(wait.playerId) || !reader.ReadShortString(wait.townName) ||
                wait.townName.empty() || !reader.ReadUnsigned8(flags) || flags > 3)
            {
                return false;
            }
            wait.leaving = (flags & 1) != 0;
            wait.allowed = (flags & 2) != 0;
        }
        return true;
    }

    // each list: its size (32 bits; 0 when larger than MaximumJournalBytes), then its bytes
    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::Journal& sceneEvent)
    {
        for (const std::vector<std::uint8_t>* const list : {&sceneEvent.histories, &sceneEvent.books})
        {
            writer.WriteBlob(*list, NetworkProtocol::MaximumJournalBytes);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::Journal& sceneEvent)
    {
        return reader.ReadBlob(sceneEvent.histories, NetworkProtocol::MaximumJournalBytes) &&
               reader.ReadBlob(sceneEvent.books, NetworkProtocol::MaximumJournalBytes);
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::BossObjects& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.objects.size(), NetworkProtocol::MaximumBossObjects);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SceneBossObject& object = sceneEvent.objects[index];
            writer.WriteUnsigned32(static_cast<std::uint32_t>(object.serverObjectId));
            writer.WriteUnsigned8(object.removed ? (object.exploded ? 2 : 1) : 0);  // 2: removed as it exploded
            writer.WriteShortString(object.objectName, NetworkProtocol::MaximumObjectNameLength);
            writer.WriteShortString(object.prototypeName, NetworkProtocol::MaximumPrototypeNameLength);
            writer.WriteUnsigned32(static_cast<std::uint32_t>(object.belong));
            writer.WriteVector(object.position);
            writer.WriteQuaternion(object.rotation);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::BossObjects& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumBossObjects)
        {
            return false;
        }
        sceneEvent.objects.resize(count);
        for (SceneBossObject& object : sceneEvent.objects)
        {
            std::uint8_t removed = 0;
            if (!ReadInteger32(reader, object.serverObjectId) || !reader.ReadUnsigned8(removed) || removed > 2 ||
                !reader.ReadShortString(object.objectName) || object.objectName.size() > NetworkProtocol::MaximumObjectNameLength ||
                !reader.ReadShortString(object.prototypeName) ||
                object.prototypeName.size() > NetworkProtocol::MaximumPrototypeNameLength ||
                !ReadInteger32(reader, object.belong) || !reader.ReadVector(object.position) ||
                !reader.ReadQuaternion(object.rotation))
            {
                return false;
            }
            object.removed = removed != 0;
            object.exploded = removed == 2;
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::BossDamages& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.damages.size(), NetworkProtocol::MaximumBossDamages);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SceneBossDamage& damage = sceneEvent.damages[index];
            writer.WriteUnsigned32(static_cast<std::uint32_t>(damage.serverObjectId));
            writer.WriteFloat(damage.amount);
            writer.WriteUnsigned32(static_cast<std::uint32_t>(damage.type));
            writer.WriteShortString(damage.partName, NetworkProtocol::MaximumObjectNameLength);
            for (const float value : damage.hit)
            {
                writer.WriteFloat(value);
            }
            writer.WriteUnsigned32(static_cast<std::uint32_t>(damage.decal));
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::BossDamages& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumBossDamages)
        {
            return false;
        }
        sceneEvent.damages.resize(count);
        for (SceneBossDamage& damage : sceneEvent.damages)
        {
            if (!ReadInteger32(reader, damage.serverObjectId) || !reader.ReadFloat(damage.amount) ||
                !ReadInteger32(reader, damage.type) || !reader.ReadShortString(damage.partName) ||
                damage.partName.size() > NetworkProtocol::MaximumObjectNameLength)
            {
                return false;
            }
            for (float& value : damage.hit)
            {
                if (!reader.ReadFloat(value))
                {
                    return false;
                }
            }
            if (!ReadInteger32(reader, damage.decal))
            {
                return false;
            }
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::BossActions& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.actions.size(), NetworkProtocol::MaximumBossActions);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SceneBossAction& action = sceneEvent.actions[index];
            writer.WriteUnsigned32(static_cast<std::uint32_t>(action.serverObjectId));
            writer.WriteShortString(action.partName, NetworkProtocol::MaximumObjectNameLength);
            writer.WriteUnsigned32(static_cast<std::uint32_t>(action.action));
            writer.WriteUnsigned8(action.force ? 1 : 0);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::BossActions& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumBossActions)
        {
            return false;
        }
        sceneEvent.actions.resize(count);
        for (SceneBossAction& action : sceneEvent.actions)
        {
            if (!ReadInteger32(reader, action.serverObjectId) || !reader.ReadShortString(action.partName) ||
                action.partName.size() > NetworkProtocol::MaximumObjectNameLength ||
                !ReadInteger32(reader, action.action) || !ReadBoolean(reader, action.force))
            {
                return false;
            }
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::BossProgress& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.progress.size(), NetworkProtocol::MaximumBossProgress);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SceneBossProgress& progress = sceneEvent.progress[index];
            writer.WriteUnsigned32(static_cast<std::uint32_t>(progress.serverObjectId));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(progress.state));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(progress.explodedLoads));
            writer.WriteUnsigned8(progress.dead ? 1 : 0);
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::BossProgress& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumBossProgress)
        {
            return false;
        }
        sceneEvent.progress.resize(count);
        for (SceneBossProgress& progress : sceneEvent.progress)
        {
            std::uint8_t dead = 0;
            if (!ReadInteger32(reader, progress.serverObjectId) || !ReadInteger32(reader, progress.state) ||
                !ReadInteger32(reader, progress.explodedLoads) || !reader.ReadUnsigned8(dead) || dead > 1)
            {
                return false;
            }
            progress.dead = dead != 0;
        }
        return true;
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::BossArmHold& sceneEvent)
    {
        writer.WriteUnsigned32(static_cast<std::uint32_t>(sceneEvent.serverObjectId));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(sceneEvent.serverLoadId));
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::BossArmHold& sceneEvent)
    {
        return ReadInteger32(reader, sceneEvent.serverObjectId) && ReadInteger32(reader, sceneEvent.serverLoadId);
    }

    void WriteSceneEventFields(ByteWriter& writer, const SceneEvents::StaticAutoGuns& sceneEvent)
    {
        const std::size_t count = std::min(sceneEvent.staticAutoGuns.size(), NetworkProtocol::MaximumStaticAutoGuns);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const StaticAutoGunState& turret = sceneEvent.staticAutoGuns[index];
            writer.WriteShortString(turret.key, NetworkProtocol::MaximumStaticAutoGunKeyLength);
            writer.WriteFloat(turret.health);
            writer.WriteUnsigned8(turret.destroyed ? 1 : 0);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(turret.damageSource.kind));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(turret.damageSource.id));
        }
    }

    bool ReadSceneEventFields(ByteReader& reader, SceneEvents::StaticAutoGuns& sceneEvent)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumStaticAutoGuns)
        {
            return false;
        }
        sceneEvent.staticAutoGuns.resize(count);
        for (StaticAutoGunState& turret : sceneEvent.staticAutoGuns)
        {
            std::uint8_t destroyed = 0;
            std::uint8_t sourceKind = 0;
            if (!reader.ReadShortString(turret.key) || turret.key.empty() ||
                turret.key.size() > NetworkProtocol::MaximumStaticAutoGunKeyLength ||
                !reader.ReadFloat(turret.health) ||
                !reader.ReadUnsigned8(destroyed) || destroyed > 1 || !reader.ReadUnsigned8(sourceKind) ||
                sourceKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
                !ReadInteger32(reader, turret.damageSource.id))
            {
                return false;
            }
            turret.destroyed = destroyed != 0;
            turret.damageSource.kind = static_cast<SharedVehicleReference::Kind>(sourceKind);
        }
        return true;
    }

    bool ReadSceneEventFields(ByteReader&, SceneEvents::CinematicSkipped&)
    {
        return true;  // nothing more
    }

    // the kind's fields into sceneEvent, as that kind; false: a kind this protocol leaves out
    template <std::size_t Kind = 0>
    bool ReadSceneEventOfKind(ByteReader& reader, SceneEvent& sceneEvent, std::size_t kind)
    {
        if constexpr (Kind == std::variant_size_v<SceneEvent>)
        {
            return false;
        }
        else
        {
            return kind == Kind ? ReadSceneEventFields(reader, sceneEvent.emplace<Kind>())
                                : ReadSceneEventOfKind<Kind + 1>(reader, sceneEvent, kind);
        }
    }

    // parts of one kind as scene events
    template <class Event>
    std::vector<SceneEvent> ToSceneEvents(std::vector<Event> parts)
    {
        std::vector<SceneEvent> events;
        events.reserve(parts.size());
        for (Event& part : parts)
        {
            events.emplace_back(std::move(part));
        }
        return events;
    }

    // Parts of one scene event kind, each within limit bytes in its message: a part's own size is what emptyPart
    // encodes to as a scene event (the message's header, the scene event's, the part's counts and fields).
    template <class Part>
    SizeLimitedParts<Part> MakeSceneEventParts(std::size_t limit, Part emptyPart = {})
    {
        SceneEventPacket packet;
        packet.sceneEvent = emptyPart;
        const std::size_t emptySize = Encode(packet).size();
        return SizeLimitedParts<Part>(std::move(emptyPart), emptySize, limit);
    }

    template <class Event>
    std::vector<Event> SplitSceneChests(const std::vector<SceneChest>& chests)
    {
        SizeLimitedParts<Event> parts = MakeSceneEventParts<Event>(NetworkProtocol::MaximumReliablePartSize);
        for (SceneChest chest : chests)
        {
            if (chest.items.size() > NetworkProtocol::MaximumChestItems)
            {
                chest.items.resize(NetworkProtocol::MaximumChestItems);
            }
            const std::size_t size = MeasureWritten(chest, WriteSceneChest);
            parts.For(size, ListFull<&Event::chests>()).chests.push_back(std::move(chest));
        }
        return parts.Take();
    }

    // items in parts of at most Maximum each, into each part's Member, in their order (none for none)
    template <class Part, auto Member, std::size_t Maximum, class Item>
    std::vector<Part> SplitByCount(const std::vector<Item>& items)
    {
        std::vector<Part> parts;
        for (const Item& item : items)
        {
            if (parts.empty() || (parts.back().*Member).size() == Maximum)
            {
                parts.emplace_back();
            }
            (parts.back().*Member).push_back(item);
        }
        return parts;
    }
}

namespace NetworkProtocol
{
    void WriteSceneEvent(ByteWriter& writer, const SceneEvent& sceneEvent)
    {
        writer.WriteUnsigned8(static_cast<std::uint8_t>(sceneEvent.index()));
        std::visit([&writer](const auto& event) { WriteSceneEventFields(writer, event); }, sceneEvent);
    }

    bool ReadSceneEvent(ByteReader& reader, SceneEvent& sceneEvent)
    {
        std::uint8_t kind = 0;
        return reader.ReadUnsigned8(kind) && ReadSceneEventOfKind(reader, sceneEvent, kind);
    }
}

std::vector<SceneEvent> NetworkProtocol::SplitSceneObjects(const std::vector<SceneObject>& objects)
{
    SizeLimitedParts<SceneEvents::Objects> parts = MakeSceneEventParts<SceneEvents::Objects>(MaximumDatagramSize);
    for (const SceneObject& object : objects)
    {
        if (object.kind == SceneObject::Kind::Barricade &&
            (object.serialized.empty() || object.serialized.size() > MaximumObjectDataBytes))
        {
            continue;  // what its reader refuses: a barricade is made of its serialized form
        }
        parts.For(MeasureWritten(object, WriteSceneObject), ListFull<&SceneEvents::Objects::objects>()).objects.push_back(object);
    }
    parts.Last().objectsComplete = true;  // (none: one empty part says so)
    return ToSceneEvents(parts.Take());
}

std::vector<SceneEvent> NetworkProtocol::SplitBreakables(const std::vector<SceneBreakable>& breakables)
{
    SizeLimitedParts<SceneEvents::Breakables> parts = MakeSceneEventParts<SceneEvents::Breakables>(MaximumDatagramSize);
    for (const SceneBreakable& breakable : breakables)
    {
        parts.For(MeasureWritten(breakable, WriteSceneBreakable), ListFull<&SceneEvents::Breakables::breakables>())
            .breakables.push_back(breakable);
    }
    return ToSceneEvents(parts.Take());
}

std::vector<SceneEvent> NetworkProtocol::SplitSceneBreakables(const SceneBreakables& breakables)
{
    std::vector<SceneEvent> parts = SplitBreakables(breakables.changed);
    // the header, hash count, complete: 255 hashes are below MaximumDatagramSize
    static_assert(SceneEventHeaderSize + 1 + 0xFF * 4 + 1 <= MaximumDatagramSize);
    std::size_t index = 0;
    do
    {
        auto& part = parts.emplace_back().emplace<SceneEvents::PresentBreakables>();
        const std::size_t count = std::min<std::size_t>(breakables.present.size() - index, 0xFF);
        part.presentBreakables.assign(breakables.present.begin() + static_cast<std::ptrdiff_t>(index),
                                      breakables.present.begin() + static_cast<std::ptrdiff_t>(index + count));
        index += count;
        part.presentComplete = index == breakables.present.size();
    } while (index < breakables.present.size());
    return parts;
}

std::vector<SceneEvent> NetworkProtocol::SplitChests(const std::vector<SceneChest>& chests)
{
    return ToSceneEvents(SplitSceneChests<SceneEvents::Chests>(chests));
}

std::vector<SceneEvent> NetworkProtocol::SplitPresentChests(const std::vector<SceneChest>& chests)
{
    std::vector<SceneEvents::PresentChests> parts = SplitSceneChests<SceneEvents::PresentChests>(chests);
    if (parts.empty())
    {
        parts.emplace_back();
    }
    parts.back().presentComplete = true;
    return ToSceneEvents(std::move(parts));
}

std::vector<SceneEvent> NetworkProtocol::SplitTownGates(const std::vector<SceneTownGate>& townGates)
{
    return ToSceneEvents(SplitByCount<SceneEvents::TownGates, &SceneEvents::TownGates::townGates, MaximumTownGates>(townGates));
}

std::vector<SceneEvent> NetworkProtocol::SplitStaticAutoGuns(const std::vector<StaticAutoGunState>& turrets)
{
    return ToSceneEvents(SplitByCount<SceneEvents::StaticAutoGuns, &SceneEvents::StaticAutoGuns::staticAutoGuns, MaximumStaticAutoGuns>(turrets));
}

std::vector<SceneEvent> NetworkProtocol::SplitBossObjects(const std::vector<SceneBossObject>& objects)
{
    return ToSceneEvents(SplitByCount<SceneEvents::BossObjects, &SceneEvents::BossObjects::objects, MaximumBossObjects>(objects));
}

std::vector<SceneEvent> NetworkProtocol::SplitBossDamages(const std::vector<SceneBossDamage>& damages)
{
    return ToSceneEvents(SplitByCount<SceneEvents::BossDamages, &SceneEvents::BossDamages::damages, MaximumBossDamages>(damages));
}

std::vector<SceneEvent> NetworkProtocol::SplitBossActions(const std::vector<SceneBossAction>& actions)
{
    return ToSceneEvents(SplitByCount<SceneEvents::BossActions, &SceneEvents::BossActions::actions, MaximumBossActions>(actions));
}

std::vector<SceneEvent> NetworkProtocol::SplitBossProgress(const std::vector<SceneBossProgress>& progress)
{
    return ToSceneEvents(
        SplitByCount<SceneEvents::BossProgress, &SceneEvents::BossProgress::progress, MaximumBossProgress>(progress));
}

std::vector<NetworkProtocol::StaticAutoGunAimsPacket> NetworkProtocol::SplitStaticAutoGunAims(
    std::uint32_t sequence, const std::vector<StaticAutoGunAim>& aims)
{
    // the message's header, the sequence, the count, the largest aims (key, point)
    static_assert(MessageHeaderSize + 4 + 1 + MaximumStaticAutoGunAims * (1 + MaximumStaticAutoGunKeyLength + 12) <= MaximumDatagramSize);
    std::vector<StaticAutoGunAimsPacket> parts =
        SplitByCount<StaticAutoGunAimsPacket, &StaticAutoGunAimsPacket::aims, MaximumStaticAutoGunAims>(aims);
    for (StaticAutoGunAimsPacket& part : parts)
    {
        part.sequence = sequence;
    }
    return parts;
}

std::vector<SceneEvent> NetworkProtocol::SplitQuests(const std::vector<SceneQuest>& quests)
{
    return ToSceneEvents(SplitByCount<SceneEvents::Quests, &SceneEvents::Quests::quests, MaximumSceneQuests>(quests));
}

std::vector<SceneEvent> NetworkProtocol::SplitPresentQuests(const std::vector<SceneQuest>& quests)
{
    return ToSceneEvents(SplitByCount<SceneEvents::PresentQuests, &SceneEvents::PresentQuests::quests, MaximumSceneQuests>(quests));
}

std::vector<SceneEvent> NetworkProtocol::SplitShareQuests(const std::vector<SceneQuest>& quests)
{
    return ToSceneEvents(SplitByCount<SceneEvents::ShareQuests, &SceneEvents::ShareQuests::quests, MaximumSceneQuests>(quests));
}

std::vector<SceneEvent> NetworkProtocol::SplitSpokenCounts(const std::vector<SceneSpokenCount>& spokenCounts)
{
    return ToSceneEvents(SplitByCount<SceneEvents::SpokenCounts, &SceneEvents::SpokenCounts::spokenCounts, MaximumSceneSpokenCounts>(spokenCounts));
}

std::vector<SceneEvent> NetworkProtocol::SplitStoryVariables(const std::vector<SceneStoryVariable>& variables)
{
    return ToSceneEvents(SplitByCount<SceneEvents::StoryVariables, &SceneEvents::StoryVariables::storyVariables, MaximumSceneStoryVariables>(variables));
}

std::vector<SceneEvent> NetworkProtocol::SplitStoryRecords(const std::vector<SceneStoryRecord>& records)
{
    return ToSceneEvents(SplitByCount<SceneEvents::StoryRecords, &SceneEvents::StoryRecords::storyRecords, MaximumSceneStoryRecords>(records));
}

std::vector<SceneEvent> NetworkProtocol::SplitTownArticles(const std::vector<SceneTownArticles>& towns)
{
    std::vector<SceneEvents::TownArticles> parts;
    for (const SceneTownArticles& town : towns)
    {
        for (std::size_t first = 0; first < town.articles.size(); first += MaximumTownArticles)
        {
            SceneEvents::TownArticles& part = parts.emplace_back();
            part.townArticles.townName = town.townName;
            const std::size_t last = std::min(first + MaximumTownArticles, town.articles.size());
            part.townArticles.articles.assign(town.articles.begin() + static_cast<std::ptrdiff_t>(first),
                                              town.articles.begin() + static_cast<std::ptrdiff_t>(last));
        }
    }
    return ToSceneEvents(std::move(parts));
}

std::vector<SceneEvent> NetworkProtocol::SplitTolerances(const std::vector<SceneTolerance>& tolerances, bool reset,
                                                          float base)
{
    std::vector<SceneEvents::Relations> parts =
        SplitByCount<SceneEvents::Relations, &SceneEvents::Relations::tolerances, MaximumSceneTolerances>(tolerances);
    if (reset)
    {
        if (parts.empty())
        {
            parts.emplace_back();
        }
        parts.front().relationsReset = true;
        parts.front().relationsBase = base;
    }
    return ToSceneEvents(std::move(parts));
}

std::vector<SceneEvent> NetworkProtocol::SplitTownJobs(const std::vector<SceneTownJob>& jobs, bool all)
{
    std::vector<SceneEvents::TownJobs> parts =
        SplitByCount<SceneEvents::TownJobs, &SceneEvents::TownJobs::townJobs, MaximumSceneTownJobs>(jobs);
    if (all)
    {
        if (parts.empty())
        {
            parts.emplace_back();
        }
        for (SceneEvents::TownJobs& part : parts)
        {
            part.townJobsAll = true;
        }
        parts.back().townJobsComplete = true;
    }
    return ToSceneEvents(std::move(parts));
}

std::vector<SceneEvent> NetworkProtocol::SplitTownStorages(const SceneTownStorages& town)
{
    SceneEvents::TownStorages emptyPart;
    emptyPart.townStorages.townName = town.townName;  // in every part
    SizeLimitedParts<SceneEvents::TownStorages> parts = MakeSceneEventParts(MaximumReliablePartSize, std::move(emptyPart));
    for (const SceneStorageItem& item : town.items)
    {
        const std::size_t size = MeasureWritten(item, WriteSceneStorageItem);
        if (!parts.FitsAlone(size) || item.objectData.empty() || item.serverObjectId < 0)
        {
            continue;  // fits no part, or its reader refuses it (an item is made of its serialized form)
        }
        parts.For(size, [](const SceneEvents::TownStorages& part) { return part.townStorages.items.size() >= 0xFF; })
            .townStorages.items.push_back(item);
    }
    parts.Last().townStorages.complete = true;  // (empty storages: one empty part)
    return ToSceneEvents(parts.Take());
}

std::vector<SceneEvent> NetworkProtocol::SplitDebris(const std::vector<ScenePartLoss>& partLosses,
                                                     const std::vector<SceneDebrisRest>& debrisRests,
                                                     const std::vector<std::int32_t>& debrisRemoved,
                                                     const std::vector<SceneBreakableDebris>& breakableDebris)
{
    SizeLimitedParts<SceneEvents::Debris> parts = MakeSceneEventParts<SceneEvents::Debris>(MaximumDatagramSize);
    for (ScenePartLoss loss : partLosses)
    {
        if (loss.debrisIds.size() > MaximumLossDebris)
        {
            loss.debrisIds.resize(MaximumLossDebris);
        }
        parts.For(MeasureWritten(loss, WriteScenePartLoss), ListFull<&SceneEvents::Debris::partLosses>())
            .partLosses.push_back(std::move(loss));
    }
    for (SceneBreakableDebris debris : breakableDebris)
    {
        if (debris.debrisIds.size() > MaximumBreakableDebris)
        {
            debris.debrisIds.resize(MaximumBreakableDebris);
        }
        parts.For(MeasureWritten(debris, WriteSceneBreakableDebris), ListFull<&SceneEvents::Debris::breakableDebris>())
            .breakableDebris.push_back(std::move(debris));
    }
    for (const SceneDebrisRest& rest : debrisRests)
    {
        parts.For(MeasureWritten(rest, WriteSceneDebrisRest), ListFull<&SceneEvents::Debris::debrisRests>())
            .debrisRests.push_back(rest);
    }
    for (const std::int32_t objectId : debrisRemoved)
    {
        parts.For(MeasureWritten(objectId, WriteSceneDebrisRemoved), ListFull<&SceneEvents::Debris::debrisRemoved>())
            .debrisRemoved.push_back(objectId);
    }
    return ToSceneEvents(parts.Take());
}

namespace
{
    // A vehicle's list of items (a damage's parts, its hits) in parts of a scene event whose list holds the vehicles:
    // the vehicle's entry in every part its items go into (emptyEntry: the entry without items, measured by
    // writeEntry), each item measured by writeItem. Items: the entry's list (Entry::*items).
    template <class Part, auto Vehicles, class Entry, auto Items, class WriteEntry, class Item, class WriteItem>
    void AddVehicleItems(SizeLimitedParts<Part>& parts, const Entry& emptyEntry, WriteEntry writeEntry,
                         std::vector<Item> items, WriteItem writeItem)
    {
        const std::size_t entrySize = MeasureWritten(emptyEntry, writeEntry);
        Entry* entry = nullptr;  // the vehicle's entry in the last part
        for (Item& item : items)
        {
            const std::size_t itemSize = MeasureWritten(item, writeItem);
            const std::size_t partsBefore = parts.GetCount();
            Part& part = parts.For(itemSize + (entry != nullptr ? 0 : entrySize), [&entry](const Part& last)
            {
                return entry == nullptr ? (last.*Vehicles).size() >= 0xFF : ((*entry).*Items).size() >= 0xFF;
            });
            if (parts.GetCount() != partsBefore && entry != nullptr)
            {
                parts.Add(entrySize);  // a new part: the vehicle's entry again
                entry = nullptr;
            }
            if (entry == nullptr)
            {
                entry = &(part.*Vehicles).emplace_back(emptyEntry);
            }
            ((*entry).*Items).push_back(std::move(item));
        }
    }
}

std::vector<SceneEvent> NetworkProtocol::SplitVehicleDamages(const std::vector<SceneVehicleDamage>& vehicles)
{
    using Part = SceneEvents::VehicleDamages;
    SizeLimitedParts<Part> parts = MakeSceneEventParts<Part>(MaximumDatagramSize);
    for (const SceneVehicleDamage& vehicle : vehicles)
    {
        SceneVehicleDamage emptyEntry;
        emptyEntry.vehicle = vehicle.vehicle;
        emptyEntry.brokenWheels = vehicle.brokenWheels;
        std::vector<ScenePartDamage> damages = vehicle.parts;
        for (ScenePartDamage& damage : damages)
        {
            if (damage.groups.size() > MaximumPartGroups)
            {
                damage.groups.resize(MaximumPartGroups);
            }
        }
        if (damages.empty() && vehicle.brokenWheels != 0)  // only wheels: an entry without parts
        {
            parts.For(MeasureWritten(emptyEntry, WriteSceneVehicleDamage), ListFull<&Part::vehicleDamages>())
                .vehicleDamages.push_back(emptyEntry);
            continue;
        }
        AddVehicleItems<Part, &Part::vehicleDamages, SceneVehicleDamage, &SceneVehicleDamage::parts>(
            parts, emptyEntry, WriteSceneVehicleDamage, std::move(damages), WriteScenePartDamage);
    }
    return ToSceneEvents(parts.Take());
}

std::vector<SceneEvent> NetworkProtocol::SplitVehicleHits(const std::vector<SceneVehicleHits>& vehicles)
{
    using Part = SceneEvents::VehicleHits;
    SizeLimitedParts<Part> parts = MakeSceneEventParts<Part>(MaximumDatagramSize);
    for (const SceneVehicleHits& vehicle : vehicles)
    {
        SceneVehicleHits emptyEntry;
        emptyEntry.vehicle = vehicle.vehicle;
        AddVehicleItems<Part, &Part::vehicleHits, SceneVehicleHits, &SceneVehicleHits::hits>(
            parts, emptyEntry, WriteSceneVehicleHits, vehicle.hits, WriteScenePartHit);
    }
    return ToSceneEvents(parts.Take());
}
