// InventoryPackets.cpp
//
// The bytes of the InventoryPackets.h messages: each packet's Write, then its Read.

#include "network/packets/InventoryPackets.h"

#include "network/ByteStream.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace
{
    using namespace NetworkProtocol;

    // a TakeChestsResult: the message header, sequence, its items, its parts, open
    static_assert(MessageHeaderSize + 4 + 1 + NetworkProtocol::MaximumTakenItems * 8 + 1 +
                      NetworkProtocol::MaximumTakenParts *
                          (2 + NetworkProtocol::MaximumObjectNameLength + NetworkProtocol::MaximumPrototypeNameLength) +
                      1 <=
                  NetworkProtocol::MaximumDatagramSize);

    // an InventoryChange (a reliable message): the message header, sequence, the chests, the trunk kinds, the slots,
    // window open, the objects (in, out, and two for each slot), the trunk's cells
    static_assert(MessageHeaderSize + 4 + 1 + NetworkProtocol::MaximumReplacedChests * 4 + 1 +
                      NetworkProtocol::MaximumChangedKinds * 8 + 1 +
                      NetworkProtocol::MaximumChangedSlots *
                          (2 + NetworkProtocol::MaximumObjectNameLength + NetworkProtocol::MaximumPrototypeNameLength) +
                      1 + 4 * (2 + NetworkProtocol::MaximumTrunkObjects * 8) + 2 +
                      NetworkProtocol::MaximumTrunkObjects * 12 <=
                  NetworkProtocol::MaximumReliablePartSize);

    // a cell: -1 (none) up to MaximumTrunkCell
    bool IsCell(std::int32_t value)
    {
        return value >= -1 && value <= NetworkProtocol::MaximumTrunkCell;
    }

    // an OwnInventory: the message header, sequence, its items
    static_assert(MessageHeaderSize + 4 + 1 + NetworkProtocol::MaximumInventoryItems * 8 <= NetworkProtocol::MaximumDatagramSize);

    // InventoryChange(Result): gun slots and what is on them (an empty prototype name: nothing)
    // a list of object id pairs (WindowObject, ObjectPair), at most MaximumTrunkObjects
    template <typename Pair, auto First, auto Second>
    void WriteIdPairs(ByteWriter& writer, const std::vector<Pair>& pairs)
    {
        const std::size_t count = std::min(pairs.size(), NetworkProtocol::MaximumTrunkObjects);
        writer.WriteUnsigned16(static_cast<std::uint16_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(pairs[index].*First));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(pairs[index].*Second));
        }
    }

    // WriteIdPairs': each id 0 or above, or -1 where noneAllowed
    template <typename Pair, auto First, auto Second>
    bool ReadIdPairs(ByteReader& reader, std::vector<Pair>& pairs, bool noneAllowed)
    {
        std::uint16_t count = 0;
        if (!reader.ReadUnsigned16(count) || count > MaximumTrunkObjects)
        {
            return false;
        }
        pairs.resize(count);
        const std::int32_t lowest = noneAllowed ? -1 : 0;
        for (Pair& pair : pairs)
        {
            if (!ReadInteger32(reader, pair.*First) || !ReadInteger32(reader, pair.*Second) || pair.*First < lowest ||
                pair.*Second < lowest)
            {
                return false;
            }
        }
        return true;
    }

    void WriteSlots(ByteWriter& writer, const std::vector<VehicleAppearance::Part>& slots)
    {
        const std::size_t count = std::min(slots.size(), NetworkProtocol::MaximumChangedSlots);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteShortString(slots[index].slotName, NetworkProtocol::MaximumObjectNameLength);
            writer.WriteShortString(slots[index].prototypeName, NetworkProtocol::MaximumPrototypeNameLength);
        }
    }

    bool ReadSlots(ByteReader& reader, std::vector<VehicleAppearance::Part>& slots)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumChangedSlots)
        {
            return false;
        }
        slots.resize(count);
        for (VehicleAppearance::Part& slot : slots)
        {
            if (!reader.ReadShortString(slot.slotName) || !reader.ReadShortString(slot.prototypeName) ||
                slot.slotName.empty())
            {
                return false;
            }
        }
        return true;
    }
}

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const TakeChestsPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
    }

    bool Read(ByteReader& reader, TakeChestsPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence);
    }

    void Write(ByteWriter& writer, const TakeChestsResultPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        const std::vector<InventoryItem>& items = message.takeResult.items;
        const std::size_t itemCount = std::min(items.size(), MaximumTakenItems);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(itemCount));
        for (std::size_t index = 0; index < itemCount; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(items[index].prototypeId));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(items[index].amount));
        }
        const std::vector<VehicleAppearance::Part>& parts = message.takeResult.parts;
        const std::size_t partCount = std::min(parts.size(), MaximumTakenParts);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(partCount));
        for (std::size_t index = 0; index < partCount; ++index)
        {
            writer.WriteShortString(parts[index].slotName, MaximumObjectNameLength);
            writer.WriteShortString(parts[index].prototypeName, MaximumPrototypeNameLength);
        }
        writer.WriteUnsigned8(message.takeResult.openInventory ? 1 : 0);
        const std::vector<std::int32_t>& pickedUp = message.takeResult.pickedUpPrototypeIds;
        const std::size_t pickedUpCount = std::min(pickedUp.size(), MaximumPickedUpItems);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(pickedUpCount));
        for (std::size_t index = 0; index < pickedUpCount; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(pickedUp[index]));
        }
        writer.WriteUnsigned8(message.takeResult.itemsLeft ? 1 : 0);
    }

    bool Read(ByteReader& reader, TakeChestsResultPacket& message)
    {
        std::uint8_t itemCount = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(itemCount) || itemCount > MaximumTakenItems)
        {
            return false;
        }
        message.takeResult.items.resize(itemCount);
        for (InventoryItem& item : message.takeResult.items)
        {
            if (!ReadInteger32(reader, item.prototypeId) || !ReadInteger32(reader, item.amount) || item.prototypeId < 0 ||
                item.amount <= 0)
            {
                return false;
            }
        }
        std::uint8_t partCount = 0;
        if (!reader.ReadUnsigned8(partCount) || partCount > MaximumTakenParts)
        {
            return false;
        }
        message.takeResult.parts.resize(partCount);
        for (VehicleAppearance::Part& part : message.takeResult.parts)
        {
            if (!reader.ReadShortString(part.slotName) || !reader.ReadShortString(part.prototypeName))
            {
                return false;
            }
        }
        std::uint8_t pickedUpCount = 0;
        if (!ReadBoolean(reader, message.takeResult.openInventory) || !reader.ReadUnsigned8(pickedUpCount) ||
            pickedUpCount > MaximumPickedUpItems)
        {
            return false;
        }
        message.takeResult.pickedUpPrototypeIds.resize(pickedUpCount);
        for (std::int32_t& prototypeId : message.takeResult.pickedUpPrototypeIds)
        {
            if (!ReadInteger32(reader, prototypeId) || prototypeId < 0)
            {
                return false;
            }
        }
        return ReadBoolean(reader, message.takeResult.itemsLeft);
    }

    void Write(ByteWriter& writer, const OwnInventoryPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        const std::size_t count = std::min(message.inventory.size(), MaximumInventoryItems);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(message.inventory[index].prototypeId));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(message.inventory[index].amount));
        }
        const std::size_t objectCount = std::min(message.objects.size(), MaximumTrunkObjects);
        writer.WriteUnsigned16(static_cast<std::uint16_t>(objectCount));
        for (std::size_t index = 0; index < objectCount; ++index)
        {
            const SerializedItem& object = message.objects[index];
            writer.WriteUnsigned32(static_cast<std::uint32_t>(object.prototypeId));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(object.objectId));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(object.gadgetSlot));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(object.column));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(object.row));
            writer.WriteBlob(object.serialized, MaximumSerializedPartBytes);
        }
    }

    bool Read(ByteReader& reader, OwnInventoryPacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(count) || count > MaximumInventoryItems)
        {
            return false;
        }
        message.inventory.resize(count);
        for (InventoryItem& item : message.inventory)
        {
            if (!ReadInteger32(reader, item.prototypeId) || !ReadInteger32(reader, item.amount) || item.prototypeId < 0 ||
                item.amount <= 0)
            {
                return false;
            }
        }
        std::uint16_t objectCount = 0;
        if (!reader.ReadUnsigned16(objectCount) || objectCount > MaximumTrunkObjects)
        {
            return false;
        }
        message.objects.resize(objectCount);
        for (SerializedItem& object : message.objects)
        {
            if (!ReadInteger32(reader, object.prototypeId) || object.prototypeId < 0 ||
                !ReadInteger32(reader, object.objectId) || object.objectId < 0 ||
                !ReadInteger32(reader, object.gadgetSlot) || object.gadgetSlot < -1 ||
                !ReadInteger32(reader, object.column) || !IsCell(object.column) || !ReadInteger32(reader, object.row) ||
                !IsCell(object.row) || !reader.ReadBlob(object.serialized, MaximumSerializedPartBytes))
            {
                return false;
            }
        }
        return true;
    }

    void Write(ByteWriter& writer, const InventoryChangePacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        const InventoryChange& change = message.inventoryChange;
        const std::size_t chestCount = std::min(change.chestIds.size(), MaximumReplacedChests);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(chestCount));
        for (std::size_t index = 0; index < chestCount; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(change.chestIds[index]));
        }
        const std::size_t kindCount = std::min(change.trunk.size(), MaximumChangedKinds);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(kindCount));
        for (std::size_t index = 0; index < kindCount; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(change.trunk[index].prototypeId));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(change.trunk[index].amount));
        }
        WriteSlots(writer, change.slots);
        writer.WriteUnsigned8(change.windowOpen ? 1 : 0);
        for (const std::vector<WindowObject>* const objects :
             {&change.trunkIn, &change.trunkOut, &change.slotsTakenOff, &change.slotsPutOn})
        {
            WriteIdPairs<WindowObject, &WindowObject::objectId, &WindowObject::serverChestItemId>(writer, *objects);
        }
        const std::size_t cellCount = std::min(change.trunkCells.size(), MaximumTrunkObjects);
        writer.WriteUnsigned16(static_cast<std::uint16_t>(cellCount));
        for (std::size_t index = 0; index < cellCount; ++index)
        {
            const TrunkCell& cell = change.trunkCells[index];
            writer.WriteUnsigned32(static_cast<std::uint32_t>(cell.objectId));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(cell.column));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(cell.row));
        }
    }

    bool Read(ByteReader& reader, InventoryChangePacket& message)
    {
        InventoryChange& change = message.inventoryChange;
        std::uint8_t chestCount = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(chestCount) ||
            chestCount > MaximumReplacedChests)
        {
            return false;
        }
        change.chestIds.resize(chestCount);
        for (std::int32_t& chestId : change.chestIds)
        {
            if (!ReadInteger32(reader, chestId))
            {
                return false;
            }
        }
        std::uint8_t kindCount = 0;
        if (!reader.ReadUnsigned8(kindCount) || kindCount > MaximumChangedKinds)
        {
            return false;
        }
        change.trunk.resize(kindCount);
        for (InventoryItem& item : change.trunk)
        {
            if (!ReadInteger32(reader, item.prototypeId) || !ReadInteger32(reader, item.amount) || item.prototypeId < 0 ||
                item.amount == 0)
            {
                return false;
            }
        }
        if (!ReadSlots(reader, change.slots) || !ReadBoolean(reader, change.windowOpen))
        {
            return false;
        }
        for (std::vector<WindowObject>* const objects :
             {&change.trunkIn, &change.trunkOut, &change.slotsTakenOff, &change.slotsPutOn})
        {
            if (!ReadIdPairs<WindowObject, &WindowObject::objectId, &WindowObject::serverChestItemId>(reader, *objects, true))
            {
                return false;
            }
        }
        std::uint16_t cellCount = 0;
        if (!reader.ReadUnsigned16(cellCount) || cellCount > MaximumTrunkObjects)
        {
            return false;
        }
        change.trunkCells.resize(cellCount);
        for (TrunkCell& cell : change.trunkCells)
        {
            if (!ReadInteger32(reader, cell.objectId) || cell.objectId < 0 || !ReadInteger32(reader, cell.column) ||
                !IsCell(cell.column) || !ReadInteger32(reader, cell.row) || !IsCell(cell.row))
            {
                return false;
            }
        }
        // one taken off and one put on for each slot entry
        return change.slotsTakenOff.size() == change.slots.size() && change.slotsPutOn.size() == change.slots.size();
    }

    void Write(ByteWriter& writer, const InventoryChangeResultPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(message.inventoryChangeResult.accepted ? 1 : 0);
        WriteSlots(writer, message.inventoryChangeResult.slots);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.inventoryChangeResult.trunkCount));
    }

    bool Read(ByteReader& reader, InventoryChangeResultPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) && ReadBoolean(reader, message.inventoryChangeResult.accepted) &&
               ReadSlots(reader, message.inventoryChangeResult.slots) &&
               ReadInteger32(reader, message.inventoryChangeResult.trunkCount);
    }

    void Write(ByteWriter& writer, const OwnInventoryAppliedPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        WriteIdPairs<ObjectPair, &ObjectPair::serverObjectId, &ObjectPair::objectId>(writer, message.objects);
    }

    bool Read(ByteReader& reader, OwnInventoryAppliedPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) &&
               ReadIdPairs<ObjectPair, &ObjectPair::serverObjectId, &ObjectPair::objectId>(reader, message.objects, false);
    }
}
