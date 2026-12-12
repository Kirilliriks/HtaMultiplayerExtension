// TownPackets.cpp
//
// The bytes of the TownPackets.h messages: each packet's Write, then its Read.

#include "network/packets/TownPackets.h"

#include "network/ByteStream.h"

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

    // a TownDeal: the message header, sequence, kind, the town, the price, the amounts (slot,
    // weapon, amount, sold and bought prototype), the skin, the storage objects, the sold and bought
    // objects (none but an Item's)
    static_assert(MessageHeaderSize + 4 + 1 + 1 + NetworkProtocol::MaximumObjectNameLength + 4 + 1 +
                      NetworkProtocol::MaximumTownDealAmounts * (1 + NetworkProtocol::MaximumSlotNameLength + 1 + 4 + 8) + 1 +
                      1 + NetworkProtocol::MaximumDealStorageObjects * 4 + 2 <=
                  NetworkProtocol::MaximumDatagramSize);

    // ... an Item's: its amounts name no slot, its sold or bought objects one for each
    static_assert(MessageHeaderSize + 4 + 1 + 1 + NetworkProtocol::MaximumObjectNameLength + 4 + 1 +
                      NetworkProtocol::MaximumTownDealAmounts * (1 + 1 + 4 + 8) + 1 + 1 +
                      NetworkProtocol::MaximumDealStorageObjects * 4 + 2 + 2 * NetworkProtocol::MaximumTownDealAmounts * 4 <=
                  NetworkProtocol::MaximumDatagramSize);

    // a TradeWindowMove: the message header, sequence, the count, the moves (sides, slots,
    // prototype, object)
    static_assert(MessageHeaderSize + 4 + 1 +
                      NetworkProtocol::MaximumTradeWindowMoves * (2 + 2 * (1 + NetworkProtocol::MaximumSlotNameLength) + 8) <=
                  NetworkProtocol::MaximumDatagramSize);

    // the exchange window's kinds (TownDeal windowKind)
    bool IsTradeWindowKind(std::uint8_t kind)
    {
        return kind == static_cast<std::uint8_t>(NetworkProtocol::TownDealKind::Cabin) ||
               kind == static_cast<std::uint8_t>(NetworkProtocol::TownDealKind::Basket) ||
               kind == static_cast<std::uint8_t>(NetworkProtocol::TownDealKind::Truck);
    }
}

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const TownRequestPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.townRequest.action));
        writer.WriteShortString(message.townRequest.townName, MaximumObjectNameLength);
    }

    bool Read(ByteReader& reader, TownRequestPacket& message)
    {
        std::uint8_t action = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(action) ||
            action > static_cast<std::uint8_t>(TownAction::DriveCutsceneSkipped))
        {
            return false;
        }
        message.townRequest.action = static_cast<TownAction>(action);
        return reader.ReadShortString(message.townRequest.townName) && !message.townRequest.townName.empty();
    }

    void Write(ByteWriter& writer, const TownRequestAckPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(message.allowed ? 1 : message.queued ? 2 : 0);
    }

    bool Read(ByteReader& reader, TownRequestAckPacket& message)
    {
        std::uint8_t answer = 0;  // 0 refused, 1 allowed, 2 queued
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(answer) || answer > 2)
        {
            return false;
        }
        message.allowed = answer == 1;
        message.queued = answer == 2;
        return true;
    }

    void Write(ByteWriter& writer, const TownDealPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        const TownDeal& deal = message.townDeal;
        writer.WriteUnsigned8(static_cast<std::uint8_t>(deal.kind));
        writer.WriteShortString(deal.townName, MaximumObjectNameLength);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(deal.price));
        const std::size_t count = std::min(deal.amounts.size(), MaximumTownDealAmounts);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const TownDealAmount& amount = deal.amounts[index];
            writer.WriteShortString(amount.slotName, MaximumSlotNameLength);
            writer.WriteUnsigned8(amount.weaponIndex >= 0 ? static_cast<std::uint8_t>(amount.weaponIndex) : 0xFF);
            writer.WriteFloat(amount.amount);
            writer.WriteUnsigned32(static_cast<std::uint32_t>(amount.soldPrototypeId));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(amount.boughtPrototypeId));
        }
        writer.WriteUnsigned8(deal.skin >= 0 ? static_cast<std::uint8_t>(deal.skin) : 0xFF);
        writer.WriteUnsigned8(deal.wholeTruck ? 1 : 0);
        const std::size_t storageCount = std::min(deal.storageObjectIds.size(), MaximumDealStorageObjects);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(storageCount));
        for (std::size_t index = 0; index < storageCount; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(deal.storageObjectIds[index]));
        }
        for (const std::vector<std::int32_t>* const objectIds : {&deal.soldObjectIds, &deal.boughtObjectIds})
        {
            const std::size_t objectCount = std::min(objectIds->size(), MaximumTownDealAmounts);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(objectCount));
            for (std::size_t index = 0; index < objectCount; ++index)
            {
                writer.WriteUnsigned32(static_cast<std::uint32_t>((*objectIds)[index]));
            }
        }
    }

    bool Read(ByteReader& reader, TownDealPacket& message)
    {
        TownDeal& deal = message.townDeal;
        std::uint8_t kind = 0;
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(kind) ||
            kind > static_cast<std::uint8_t>(TownDealKind::Item) || IsTradeWindowKind(kind) ||
            !reader.ReadShortString(deal.townName) ||
            deal.townName.empty() || !ReadInteger32(reader, deal.price) || !reader.ReadUnsigned8(count) ||
            count > MaximumTownDealAmounts)
        {
            return false;
        }
        deal.kind = static_cast<TownDealKind>(kind);
        deal.amounts.resize(count);
        // an Item's items are numbered (the exchange window's trades come as its steps)
        const std::size_t indexes = deal.kind == TownDealKind::Item ? MaximumTownDealAmounts : MaximumWeapons;
        for (TownDealAmount& amount : deal.amounts)
        {
            std::uint8_t weaponIndex = 0;
            if (!reader.ReadShortString(amount.slotName) || amount.slotName.size() > MaximumSlotNameLength ||
                (deal.kind == TownDealKind::Item && !amount.slotName.empty()) || !reader.ReadUnsigned8(weaponIndex) || (weaponIndex != 0xFF && weaponIndex >= indexes) ||
                !reader.ReadFloat(amount.amount) || !(amount.amount > 0.0f) ||
                !ReadInteger32(reader, amount.soldPrototypeId) || !ReadInteger32(reader, amount.boughtPrototypeId) ||
                amount.soldPrototypeId < -1 || amount.boughtPrototypeId < -1)
            {
                return false;
            }
            amount.weaponIndex = weaponIndex != 0xFF ? weaponIndex : -1;
        }
        std::uint8_t skin = 0;
        if (!reader.ReadUnsigned8(skin) || (skin != 0xFF && skin > MaximumSkin) ||
            (deal.kind == TownDealKind::Skin && skin == 0xFF) ||
            (deal.kind != TownDealKind::Skin && skin != 0xFF))
        {
            return false;
        }
        deal.skin = skin != 0xFF ? skin : -1;
        std::uint8_t storageCount = 0;
        if (!ReadBoolean(reader, deal.wholeTruck) || !reader.ReadUnsigned8(storageCount) ||
            storageCount > MaximumDealStorageObjects)
        {
            return false;
        }
        deal.storageObjectIds.resize(storageCount);
        for (std::int32_t& objectId : deal.storageObjectIds)
        {
            if (!ReadInteger32(reader, objectId) || objectId < 0)
            {
                return false;
            }
        }
        for (std::vector<std::int32_t>* const objectIds : {&deal.soldObjectIds, &deal.boughtObjectIds})
        {
            std::uint8_t objectCount = 0;
            if (!reader.ReadUnsigned8(objectCount) || objectCount > MaximumTownDealAmounts ||
                (deal.kind != TownDealKind::Item && objectCount != 0))
            {
                return false;
            }
            objectIds->resize(objectCount);
            for (std::int32_t& objectId : *objectIds)
            {
                if (!ReadInteger32(reader, objectId) || objectId < 0)
                {
                    return false;
                }
            }
        }
        return true;
    }

    void Write(ByteWriter& writer, const TownDealResultPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(message.townDealResult.accepted ? 1 : 0);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.townDealResult.money));
        writer.WriteUnsigned8(message.townDealResult.price ? 1 : 0);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.townDealResult.price.value_or(0)));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.townDealResult.trunkCount));
    }

    bool Read(ByteReader& reader, TownDealResultPacket& message)
    {
        bool hasPrice = false;
        std::int32_t price = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !ReadBoolean(reader, message.townDealResult.accepted) ||
            !ReadInteger32(reader, message.townDealResult.money) || !ReadBoolean(reader, hasPrice) ||
            !ReadInteger32(reader, price) || !ReadInteger32(reader, message.townDealResult.trunkCount))
        {
            return false;
        }
        if (hasPrice)
        {
            message.townDealResult.price = price;
        }
        return true;
    }

    void Write(ByteWriter& writer, const TradeWindowOpenPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.townDeal.windowKind));
        writer.WriteShortString(message.townDeal.townName, MaximumObjectNameLength);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(
            message.townDeal.storageObjectIds.empty() ? -1 : message.townDeal.storageObjectIds.front()));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.townDeal.windowPrototypeId));
    }

    bool Read(ByteReader& reader, TradeWindowOpenPacket& message)
    {
        TownDeal& deal = message.townDeal;
        deal.kind = TownDealKind::WindowOpen;
        std::uint8_t windowKind = 0;
        std::int32_t objectId = -1;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(windowKind) ||
            !IsTradeWindowKind(windowKind) || !reader.ReadShortString(deal.townName) || deal.townName.empty() ||
            !ReadInteger32(reader, objectId) || objectId < -1 || !ReadInteger32(reader, deal.windowPrototypeId) ||
            deal.windowPrototypeId < 0)
        {
            return false;
        }
        deal.windowKind = static_cast<TownDealKind>(windowKind);
        if (objectId >= 0)
        {
            deal.storageObjectIds.push_back(objectId);
        }
        return true;
    }

    void Write(ByteWriter& writer, const TradeWindowMovePacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        const std::size_t count = std::min(message.townDeal.moves.size(), MaximumTradeWindowMoves);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const TradeWindowMove& move = message.townDeal.moves[index];
            writer.WriteUnsigned8(static_cast<std::uint8_t>(move.fromSide));
            writer.WriteShortString(move.fromSlot, MaximumSlotNameLength);
            writer.WriteUnsigned32(static_cast<std::uint32_t>(move.prototypeId));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(move.objectId));
            writer.WriteUnsigned8(static_cast<std::uint8_t>(move.toSide));
            writer.WriteShortString(move.toSlot, MaximumSlotNameLength);
        }
    }

    bool Read(ByteReader& reader, TradeWindowMovePacket& message)
    {
        TownDeal& deal = message.townDeal;
        deal.kind = TownDealKind::WindowMove;
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(count) || count == 0 ||
            count > MaximumTradeWindowMoves)
        {
            return false;
        }
        deal.moves.resize(count);
        for (TradeWindowMove& move : deal.moves)
        {
            std::uint8_t fromSide = 0;
            std::uint8_t toSide = 0;
            if (!reader.ReadUnsigned8(fromSide) || fromSide > static_cast<std::uint8_t>(TradeWindowSide::Workshop) ||
                !reader.ReadShortString(move.fromSlot) || move.fromSlot.size() > MaximumSlotNameLength ||
                !ReadInteger32(reader, move.prototypeId) || move.prototypeId < 0 || !ReadInteger32(reader, move.objectId) ||
                move.objectId < 0 || !reader.ReadUnsigned8(toSide) ||
                toSide > static_cast<std::uint8_t>(TradeWindowSide::Workshop) || !reader.ReadShortString(move.toSlot) ||
                move.toSlot.size() > MaximumSlotNameLength ||
                (fromSide == toSide && move.fromSlot == move.toSlot))
            {
                return false;
            }
            move.fromSide = static_cast<TradeWindowSide>(fromSide);
            move.toSide = static_cast<TradeWindowSide>(toSide);
        }
        return true;
    }

    void Write(ByteWriter& writer, const TradeWindowCancelPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
    }

    bool Read(ByteReader& reader, TradeWindowCancelPacket& message)
    {
        message.townDeal.kind = TownDealKind::WindowCancel;
        return reader.ReadUnsigned32(message.sequence);
    }

    void Write(ByteWriter& writer, const TradeWindowDealPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.townDeal.windowKind));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.townDeal.price));
        writer.WriteUnsigned8(message.townDeal.skin >= 0 ? static_cast<std::uint8_t>(message.townDeal.skin) : 0xFF);
    }

    bool Read(ByteReader& reader, TradeWindowDealPacket& message)
    {
        TownDeal& deal = message.townDeal;
        deal.kind = TownDealKind::WindowDeal;
        std::uint8_t windowKind = 0;
        std::uint8_t skin = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(windowKind) ||
            !IsTradeWindowKind(windowKind) || !ReadInteger32(reader, deal.price) || !reader.ReadUnsigned8(skin) ||
            (skin != 0xFF && (skin > MaximumSkin || windowKind != static_cast<std::uint8_t>(TownDealKind::Truck))))
        {
            return false;
        }
        deal.windowKind = static_cast<TownDealKind>(windowKind);
        deal.skin = skin != 0xFF ? skin : -1;
        return true;
    }
}
