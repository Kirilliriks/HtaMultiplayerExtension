// InventoryPackets.h
//
// What the players' trucks carry: the chests' take, the host's trunk, the inventory window.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "network/packets/PacketBase.h"
#include "network/VehicleAppearance.h"

#include <cstdint>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    // OwnInventory: a kind of item in a truck's trunk, by its prototype id (the host's, as
    // every id on the network: PrototypeRedirectionMap) - all of that kind together.
    struct InventoryItem
    {
        std::int32_t prototypeId = -1;
        std::int32_t amount = 0;

        bool operator==(const InventoryItem& other) const = default;
    };

    // TakeChestsResult: what the client's puppet took from the chests near it in the host's game.
    struct TakeChestsResult
    {
        std::vector<InventoryItem> items;           // into the trunk (kinds and amounts)
        std::vector<VehicleAppearance::Part> parts; // guns onto free gun slots
        bool openInventory = false;                 // nothing taken: the inventory window opens
        std::vector<std::int32_t> pickedUpPrototypeIds;  // each item object taken, in the game's order: its line
        bool itemsLeft = false;                     // fewer taken than there were (the trunk full): its line

        bool operator==(const TakeChestsResult& other) const = default;
    };

    // One of the host's objects and the client's own object that is it (the host keeps these per
    // client: a client's request names its own objects, ServerInventoryManager finds the host's).
    struct ObjectPair
    {
        std::int32_t serverObjectId = -1;
        std::int32_t objectId = -1;  // the client's

        bool operator==(const ObjectPair&) const = default;
    };

    // An object the client's inventory window moved: the client's own object (the host knows which of
    // its objects it is: ObjectPair), and for an item of one of the host's chests on the window's
    // ground the host's object (SceneChestItem::serverObjectId), which the host pairs with it then.
    struct WindowObject
    {
        std::int32_t objectId = -1;         // the client's (-1: none)
        std::int32_t serverChestItemId = -1;  // the host's chest item it is a copy of (-1: not one)

        bool operator==(const WindowObject&) const = default;
    };

    // The cell of the trunk's grid an item object lies at (its place's column and row): the trunk's layout, which the
    // game's windows keep where the player dropped each item.
    struct TrunkCell
    {
        std::int32_t objectId = -1;  // InventoryChange: the client's; SerializedItem's is the host's
        std::int32_t column = -1;
        std::int32_t row = -1;

        bool operator==(const TrunkCell&) const = default;
    };
    constexpr std::int32_t MaximumTrunkCell = 255;  // a column or row above any trunk's grid

    // InventoryChange: the inventory window's work, from its opening to its closing.
    struct InventoryChange
    {
        std::vector<std::int32_t> chestIds;          // the host's chests whose items its ground had
        std::vector<InventoryItem> trunk;            // kinds into (+) or out of (-) the trunk
        std::vector<VehicleAppearance::Part> slots;  // gun slots now (prototypeName empty: emptied)
        // a move while the window is still open: what went onto its ground is no chest yet
        bool windowOpen = false;
        // the very objects, so the host moves the same ones: what came into the trunk, what left it, and
        // for each slots entry the part taken off it and the part on it now (objectId -1: none)
        std::vector<WindowObject> trunkIn;
        std::vector<WindowObject> trunkOut;
        std::vector<WindowObject> slotsTakenOff;
        std::vector<WindowObject> slotsPutOn;
        // every item object of the trunk after the window's work, at its cell (the client's ids): the host puts its
        // puppet's at the same cells, so a place free in one game is free in the other
        std::vector<TrunkCell> trunkCells;

        bool operator==(const InventoryChange& other) const = default;
    };

    // InventoryChangeResult: whether the host did it; refused: the slots of the change as the
    // host's puppet has them (empty prototypeName: empty). Done, while the server's sync-inspector is
    // Enabled: the number of items in the player's trunk (-1: not sent), for the client to compare.
    struct InventoryChangeResult
    {
        bool accepted = false;
        std::vector<VehicleAppearance::Part> slots;
        std::int32_t trunkCount = -1;

        bool operator==(const InventoryChangeResult& other) const = default;
    };

    // TakeChests (client -> host): the player pressed "take" by chests: the host's game takes them
    // with the client's puppet (its room, first come first served). Numbered; answered by its
    // TakeChestsResult
    struct TakeChestsPacket
    {
        static constexpr MessageType Type = MessageType::TakeChests;

        std::uint32_t sequence = 0;
    };

    // TakeChestsResult (host -> client): what the puppet took (TakeChestsResult: kinds into the
    // trunk, guns onto slots) or that nothing was (the client opens its inventory window)
    struct TakeChestsResultPacket
    {
        static constexpr MessageType Type = MessageType::TakeChestsResult;

        std::uint32_t sequence = 0;   // the TakeChests'
        TakeChestsResult takeResult;
    };

    // A trunk's item object or a cabin's gadget serialized (EngineObject::SaveXml through ObjectXmlCodec: its
    // affixes, its condition; empty when it cannot be written or is above MaximumSerializedPartBytes: a trunk item
    // made of its prototype), and its id in the host's game, which the client names back with its own object made
    // of it (OwnInventoryApplied).
    struct SerializedItem
    {
        std::int32_t prototypeId = -1;
        std::vector<std::uint8_t> serialized;
        std::int32_t objectId = -1;
        std::int32_t gadgetSlot = -1;  // the cabin's gadget slot it is in (-1: in the trunk)
        std::int32_t column = -1;      // in the trunk: the cell it lies at (TrunkCell), which the client puts it at
        std::int32_t row = -1;

        bool operator==(const SerializedItem&) const = default;
    };

    // OwnInventory (host -> client): what the client's truck carries as the host keeps it (its
    // puppet's trunk: prototype id and amount of each kind, InventoryItem, and each item object
    // serialized, the cabin's gadgets with them; on each spawn, after a refusal, after a deal, after a take): the
    // client's trunk and gadgets become the same.
    // The client never reports its trunk (the host's is the one). Numbered; the client keeps it until
    // its truck is there and answers OwnInventoryApplied then
    struct OwnInventoryPacket
    {
        static constexpr MessageType Type = MessageType::OwnInventory;

        std::uint32_t sequence = 0;
        std::vector<InventoryItem> inventory;  // by prototype id
        // every item object among them, serialized, with the host's id (at most MaximumTrunkObjects)
        std::vector<SerializedItem> objects;
    };

    // OwnInventoryApplied (client -> host): the client's truck has the OwnInventory of this
    // sequence (until then the host does not change the client's trunk), and which of its own
    // objects each of the host's is
    struct OwnInventoryAppliedPacket
    {
        static constexpr MessageType Type = MessageType::OwnInventoryApplied;

        std::uint32_t sequence = 0;  // the OwnInventory's
        std::vector<ObjectPair> objects;  // at most MaximumTrunkObjects
    };

    // InventoryChange (client -> host): what the client's player did in its inventory window
    // (InventoryChange: the chests whose items its ground had, what went into or out of the trunk,
    // the gun slots changed): the host checks that nothing was made up (every item came from those
    // chests, the trunk or a slot) and does the same with the puppet. windowOpen: a move made while
    // the window is still open (between the slots, the trunk and its ground; nothing taken from the
    // ground): what went down stays on the window's ground at the host until the window's closing
    // work comes, which makes the chest. Numbered, one at a time in order, each after the one
    // before's result
    struct InventoryChangePacket
    {
        static constexpr MessageType Type = MessageType::InventoryChange;

        std::uint32_t sequence = 0;
        InventoryChange inventoryChange;
    };

    // InventoryChangeResult (host -> client): done or refused (then the host gives the client its
    // trunk again, OwnInventory, and the slots it has)
    struct InventoryChangeResultPacket
    {
        static constexpr MessageType Type = MessageType::InventoryChangeResult;

        std::uint32_t sequence = 0;                   // the InventoryChange's
        InventoryChangeResult inventoryChangeResult;
    };

    // Each packet's bytes, written and read the same way (InventoryPackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const TakeChestsPacket& message);
    bool Read(ByteReader& reader, TakeChestsPacket& message);
    void Write(ByteWriter& writer, const TakeChestsResultPacket& message);
    bool Read(ByteReader& reader, TakeChestsResultPacket& message);
    void Write(ByteWriter& writer, const OwnInventoryPacket& message);
    bool Read(ByteReader& reader, OwnInventoryPacket& message);
    void Write(ByteWriter& writer, const InventoryChangePacket& message);
    bool Read(ByteReader& reader, InventoryChangePacket& message);
    void Write(ByteWriter& writer, const InventoryChangeResultPacket& message);
    bool Read(ByteReader& reader, InventoryChangeResultPacket& message);
    void Write(ByteWriter& writer, const OwnInventoryAppliedPacket& message);
    bool Read(ByteReader& reader, OwnInventoryAppliedPacket& message);
}
