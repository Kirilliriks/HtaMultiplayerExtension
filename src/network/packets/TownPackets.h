// TownPackets.h
//
// The towns: their gates, workshops and shops (TownDeal, the exchange window) and their jobs.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "network/packets/PacketBase.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    // TownRequest: what the client's truck does at a town (its object name).
    enum class TownAction : std::uint8_t
    {
        Enter = 0,   // its player honked, its own game would let it in: may it?
        Passed = 1,  // the leaving truck has passed the gate (its game would close it now)
        Inside = 2,  // the truck the host let in is inside (its entry cinematic ended)
        Leave = 3,   // the truck leaves the town (drives out along the exit path)
        AskLeave = 4,  // its player asks to leave the town's window: may it? (answered in its gate's turn)
        CancelWait = 5,  // its player leaves the line it waits in at the town's gate (Enter, AskLeave queued)
        SkipPassage = 6,  // its player pressed the skip key in its town's entry / exit drive: the host skips it
        LeftByScript = 7,  // a personal trigger's script left the town with its truck and placed it itself: no
                           // drive along the exit path, no passage through the gate
        LeaveQuick = 8,    // the town's quick leave (Lua LeaveTown(true), a talk's reply): its game put the truck at the
                           // exit path's end at once, with no drive and so no gate closing behind it (Passed)
        DriveCutsceneEnded = 9,    // the cutscene of its entry / exit drive ended in its game (GE_END_CINEMATIC there)
        DriveCutsceneSkipped = 10,  // ... was skipped (GE_SKIP_CINEMATIC there)
    };

    struct TownRequest
    {
        std::string townName;
        TownAction action = TownAction::Enter;

        bool operator==(const TownRequest&) const = default;
    };

    // TownDeal: what the client's player paid for in a town's workshop.
    enum class TownDealKind : std::uint8_t
    {
        Repair = 0,    // health of parts (slotName; VehiclePrototypes::ChassisSlot: the truck's own health)
        Refuel = 1,    // fuel (one amount)
        Recharge = 2,  // shells of guns (weaponIndex: WrappedVehicle::GetWeapons order)
        Skin = 3,      // a skin (TownDeal::skin; one amount of 1)
        Cabin = 4,     // the exchange window's kinds (windowKind of its steps, below)
        Basket = 5,
        Truck = 6,
        Gun = 7,       // a gun dragged from the town's shop onto a slot (bought) or from a slot into
                       // the shop (sold): one amount, its slot and sold or bought prototype
        Item = 8,      // items of one prototype bought into the trunk or sold from it: an amount
                       // for each (weaponIndex its number from 0, no slot)
        // the exchange window's steps (TradeWindowOpen ... TradeWindowDeal): windowKind Cabin,
        // Basket or Truck; no amounts
        WindowOpen = 9,     // townName, windowPrototypeId and storageObjectIds (none: not known): the
                            // host's part or truck for sale
        WindowMove = 10,    // moves
        WindowCancel = 11,
        WindowDeal = 12,    // price: what the client's game took; Truck: skin, the bought truck's
    };

    // TradeWindowMove: the exchange window's two trucks
    enum class TradeWindowSide : std::uint8_t
    {
        Player = 0,    // the player's truck (the host's puppet)
        Workshop = 1,  // the workshop's: the try-on truck with the part for sale, or the truck for sale
    };

    // one object moved: a gun or gadget from a slot onto a slot or into a trunk, or an item from a
    // trunk onto a slot or into the other trunk (an empty slot name: the trunk)
    struct TradeWindowMove
    {
        TradeWindowSide fromSide = TradeWindowSide::Player;
        std::string fromSlot;
        std::int32_t prototypeId = -1;
        TradeWindowSide toSide = TradeWindowSide::Workshop;
        std::string toSlot;
        // the client's own object (from a trunk: the host moves its object that is it, ObjectPair; from
        // a slot: the host moves that slot's part and pairs it with this one)
        std::int32_t objectId = -1;

        bool operator==(const TradeWindowMove&) const = default;
    };

    struct TownDealAmount
    {
        std::string slotName;          // Repair
        std::int32_t weaponIndex = -1; // Recharge; Item, a trade's trunk item: its number in the deal
        float amount = 0.0f;           // health, fuel or shells gained; a sold part's condition
                                       // (its health share, 0.01 .. 1), 1 for a bought one (above 0)
        std::int32_t soldPrototypeId = -1;    // a trade, Gun, Item: what the slot had or was sold (-1: nothing)
        std::int32_t boughtPrototypeId = -1;  // ... and has now, or was bought

        bool operator==(const TownDealAmount&) const = default;
    };

    struct TownDeal
    {
        TownDealKind kind = TownDealKind::Repair;
        std::string townName;               // the town's object name
        std::int32_t price = -1;            // what the client's game took for it (-1: not known)
        std::vector<TownDealAmount> amounts;
        std::int32_t skin = -1;             // Skin: the one bought (0 .. MaximumSkin); WindowDeal of a
                                            // Truck: the bought truck's (-1: its own); else -1
        // the host's storage objects whose copies it bought (a truck, a cabin or basket, a gun or
        // item), as far as the client knows them (TownStoragesManager); the host takes these
        std::vector<std::int32_t> storageObjectIds;
        // Item sold: the client's own trunk objects its player sold, one for each amount (soldPrototypeId
        // and amount, the object's condition, describe it); the host sells its objects that are these
        // (ObjectPair) and no others: items of one prototype differ (their affixes, their condition)
        std::vector<std::int32_t> soldObjectIds;
        // Item bought: the client's own objects its game put into the trunk, one for each amount; the
        // host pairs them with its objects the trade put into the puppet's (a storage's one object, or
        // a shop's new wares, all alike)
        std::vector<std::int32_t> boughtObjectIds;
        TownDealKind windowKind = TownDealKind::Cabin;  // WindowOpen, WindowDeal: Cabin, Basket or Truck
        std::int32_t windowPrototypeId = -1;            // WindowOpen: the part's or truck's prototype
        std::vector<TradeWindowMove> moves;             // WindowMove (1 .. MaximumTradeWindowMoves)
        // Repair, Refuel, Recharge: the page's "all" button (else the list's item of its one amount)
        bool wholeTruck = false;

        bool operator==(const TownDeal&) const = default;
    };

    // TownDealResult: whether the host did it, and the money the player has now (-1: not known). Done:
    // what the host's game priced it at (a window's single step has none), and while the server's
    // sync-inspector is Enabled the number of items in the player's trunk (-1: not sent), each for the
    // client to compare with its own game.
    struct TownDealResult
    {
        bool accepted = false;
        std::int32_t money = -1;
        std::optional<std::int32_t> price;
        std::int32_t trunkCount = -1;

        bool operator==(const TownDealResult&) const = default;
    };

    // TownRequest (client -> host): the client's truck at a town (TownRequest): Enter - its player
    // honked at the town's gate and its own game would let it in; the host checks the client's
    // puppet as the town checks the horn and decides (any number of trucks at once: the gate opens
    // for each); Inside - the truck it let in is in the town (its entry cinematic ended); Leave -
    // the truck drives out along the exit path; Passed - it has passed the gate on its way out. The
    // host's gate is open while a truck is between Enter and Inside or Leave and Passed. Numbered,
    // one at a time in order, each after the one before's answer
    struct TownRequestPacket
    {
        static constexpr MessageType Type = MessageType::TownRequest;

        std::uint32_t sequence = 0;
        TownRequest townRequest;
    };

    // TownRequestAck (host -> client): the answer to the request of this sequence: allowed (Enter:
    // the host opened its gate, the client drives its truck in), refused, or queued (Enter,
    // AskLeave: it waits in its gate's line; the turn, or the end of the wait, comes as SceneEvent
    // TownTurn)
    struct TownRequestAckPacket
    {
        static constexpr MessageType Type = MessageType::TownRequestAck;

        std::uint32_t sequence = 0;  // the TownRequest's
        bool allowed = false;
        bool queued = false;         // it waits in its gate's line
    };

    // TownDeal (client -> host): one thing the client's player paid for in a town, as its game did
    // it (TownDeal: a workshop's repair, fuel, ammunition, a skin, a trade of the cabin, basket or
    // truck, a gun bought or sold, an item bought into the trunk or sold from it, how much of it
    // for which part or gun; every deal in a town is checked by the host as it
    // happens): the host prices it with its own shop and workshop of that town and the client's
    // puppet, takes the money from the player's (the host's record) and gives the puppet the repair
    // or the trunk, the shop the stock. Numbered, one at a time in order, each after the one
    // before's result
    struct TownDealPacket
    {
        static constexpr MessageType Type = MessageType::TownDeal;

        std::uint32_t sequence = 0;
        TownDeal townDeal;
    };

    // TownDealResult (host -> client): done (the money the player has now) or refused (the money it
    // has: the client undoes the deal)
    struct TownDealResultPacket
    {
        static constexpr MessageType Type = MessageType::TownDealResult;

        std::uint32_t sequence = 0;     // the TownDeal's
        TownDealResult townDealResult;
    };

    // TradeWindowOpen (client -> host): a workshop's exchange window opened in the client's game
    // (the host keeps a copy of the window, the client tells it each step): the kind (cabin,
    // basket, whole truck), the town and the host's object it is for (the part or truck for sale);
    // the host puts the part on a try-on truck of the puppet's kind, as the window does
    struct TradeWindowOpenPacket
    {
        static constexpr MessageType Type = MessageType::TradeWindowOpen;

        std::uint32_t sequence = 0;  // the TownDeal sequence
        TownDeal townDeal;           // kind WindowOpen: windowKind, townName, windowPrototypeId, storageObjectIds (at most one)
    };

    // TradeWindowMove (client -> host): what the window moved between the two trucks since the last
    // step (a gun or gadget from a slot onto a slot or into a trunk, items between the trunks): the
    // host moves the same on its copy
    struct TradeWindowMovePacket
    {
        static constexpr MessageType Type = MessageType::TradeWindowMove;

        std::uint32_t sequence = 0;  // the TownDeal sequence
        TownDeal townDeal;           // kind WindowMove: moves
    };

    // TradeWindowCancel (client -> host): the window's cancel: the host gives its copy up as the
    // window does
    struct TradeWindowCancelPacket
    {
        static constexpr MessageType Type = MessageType::TradeWindowCancel;

        std::uint32_t sequence = 0;  // the TownDeal sequence
        TownDeal townDeal;           // kind WindowCancel
    };

    // TradeWindowDeal (client -> host): the window's deal (what the client's game paid): the host
    // runs the game's own deal with its copy, priced by itself The four ride the TownDeal sequence
    // (one at a time in order, each after the one before's TownDealResult) and are answered by it
    struct TradeWindowDealPacket
    {
        static constexpr MessageType Type = MessageType::TradeWindowDeal;

        std::uint32_t sequence = 0;  // the TownDeal sequence
        TownDeal townDeal;           // kind WindowDeal: windowKind, price, skin
    };

    // Each packet's bytes, written and read the same way (TownPackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const TownRequestPacket& message);
    bool Read(ByteReader& reader, TownRequestPacket& message);
    void Write(ByteWriter& writer, const TownRequestAckPacket& message);
    bool Read(ByteReader& reader, TownRequestAckPacket& message);
    void Write(ByteWriter& writer, const TownDealPacket& message);
    bool Read(ByteReader& reader, TownDealPacket& message);
    void Write(ByteWriter& writer, const TownDealResultPacket& message);
    bool Read(ByteReader& reader, TownDealResultPacket& message);
    void Write(ByteWriter& writer, const TradeWindowOpenPacket& message);
    bool Read(ByteReader& reader, TradeWindowOpenPacket& message);
    void Write(ByteWriter& writer, const TradeWindowMovePacket& message);
    bool Read(ByteReader& reader, TradeWindowMovePacket& message);
    void Write(ByteWriter& writer, const TradeWindowCancelPacket& message);
    bool Read(ByteReader& reader, TradeWindowCancelPacket& message);
    void Write(ByteWriter& writer, const TradeWindowDealPacket& message);
    bool Read(ByteReader& reader, TradeWindowDealPacket& message);
}
