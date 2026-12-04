// PlayerPackets.cpp
//
// The bytes of the PlayerPackets.h messages: each packet's Write, then its Read.

#include "network/packets/PlayerPackets.h"

#include "network/ByteStream.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const PlayerNamePacket& message)
    {
        writer.WriteUnsigned8(message.playerId);
        writer.WriteShortString(message.playerName, MaximumPlayerNameLength);
        writer.WriteShortString(message.characterModel, MaximumObjectNameLength);
        writer.WriteUnsigned8(message.characterSkin);
        writer.WriteUnsigned16(message.characterCfg);
    }

    bool Read(ByteReader& reader, PlayerNamePacket& message)
    {
        return reader.ReadUnsigned8(message.playerId) && reader.ReadShortString(message.playerName) &&
               reader.ReadShortString(message.characterModel) && reader.ReadUnsigned8(message.characterSkin) &&
               reader.ReadUnsigned16(message.characterCfg);
    }

    void Write(ByteWriter& writer, const PlayerRewardPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.money));
    }

    bool Read(ByteReader& reader, PlayerRewardPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) && ReadInteger32(reader, message.money);
    }

    void Write(ByteWriter&, const GetUnstuckRequestPacket&)
    {
    }

    bool Read(ByteReader&, GetUnstuckRequestPacket&)
    {
        return true;
    }

    void Write(ByteWriter& writer, const GetUnstuckResultPacket& message)
    {
        writer.WriteVector(message.position);
        writer.WriteQuaternion(message.rotation);
    }

    bool Read(ByteReader& reader, GetUnstuckResultPacket& message)
    {
        return reader.ReadVector(message.position) && reader.ReadQuaternion(message.rotation);
    }

    void Write(ByteWriter& writer, const MoneyTransferPacket& message)
    {
        writer.WriteUnsigned8(message.toPlayerId);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.amount));
    }

    bool Read(ByteReader& reader, MoneyTransferPacket& message)
    {
        return reader.ReadUnsigned8(message.toPlayerId) && ReadInteger32(reader, message.amount) && message.amount > 0;
    }

    void Write(ByteWriter& writer, const MoneyTransferResultPacket& message)
    {
        writer.WriteUnsigned8(message.fromPlayerId);
        writer.WriteUnsigned8(message.toPlayerId);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.amount));
        writer.WriteUnsigned8(message.done ? 1 : 0);
    }

    bool Read(ByteReader& reader, MoneyTransferResultPacket& message)
    {
        return reader.ReadUnsigned8(message.fromPlayerId) && reader.ReadUnsigned8(message.toPlayerId) &&
               ReadInteger32(reader, message.amount) && ReadBoolean(reader, message.done);
    }

    void Write(ByteWriter& writer, const NavPointPacket& message)
    {
        writer.WriteShortString(message.levelName, MaximumLevelNameLength);
        writer.WriteUnsigned8(message.present ? 1 : 0);
        writer.WriteVector(message.position);
        writer.WriteUnsigned8(message.playerId);
    }

    bool Read(ByteReader& reader, NavPointPacket& message)
    {
        return reader.ReadShortString(message.levelName) && !message.levelName.empty() &&
               message.levelName.size() <= MaximumLevelNameLength && ReadBoolean(reader, message.present) &&
               reader.ReadVector(message.position) && reader.ReadUnsigned8(message.playerId);
    }

    void Write(ByteWriter& writer, const MapCellsPacket& message)
    {
        writer.WriteShortString(message.levelName, MaximumLevelNameLength);
        const std::size_t count = std::min(message.cells.size(), MaximumMapCells);
        writer.WriteUnsigned16(static_cast<std::uint16_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned16(message.cells[index]);
        }
    }

    bool Read(ByteReader& reader, MapCellsPacket& message)
    {
        std::uint16_t count = 0;
        if (!reader.ReadShortString(message.levelName) || message.levelName.empty() ||
            message.levelName.size() > MaximumLevelNameLength || !reader.ReadUnsigned16(count))
        {
            return false;
        }
        message.cells.resize(count);
        for (std::uint16_t& cell : message.cells)
        {
            if (!reader.ReadUnsigned16(cell))
            {
                return false;
            }
        }
        return true;
    }

    void Write(ByteWriter& writer, const TownPricesPacket& message)
    {
        writer.WriteShortString(message.levelName, MaximumLevelNameLength);
        writer.WriteShortString(message.townName, MaximumObjectNameLength);
        const std::size_t count = std::min(message.prices.size(), MaximumTownPrices);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(message.prices[index].prototypeId));
            writer.WriteFloat(message.prices[index].buy);
            writer.WriteFloat(message.prices[index].sell);
        }
    }

    bool Read(ByteReader& reader, TownPricesPacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadShortString(message.levelName) || message.levelName.empty() ||
            message.levelName.size() > MaximumLevelNameLength || !reader.ReadShortString(message.townName) ||
            message.townName.empty() || message.townName.size() > MaximumObjectNameLength ||
            !reader.ReadUnsigned8(count))
        {
            return false;
        }
        message.prices.resize(count);
        for (TownPrice& price : message.prices)
        {
            if (!ReadInteger32(reader, price.prototypeId) || price.prototypeId < 0 || !reader.ReadFloat(price.buy) ||
                !reader.ReadFloat(price.sell))
            {
                return false;
            }
        }
        return true;
    }

    void Write([[maybe_unused]] ByteWriter& writer, [[maybe_unused]] const PlayerActivityPacket& message)
    {
    }

    void Write(ByteWriter& writer, const LocationExitWaitPacket& message)
    {
        writer.WriteUnsigned8(message.present);
        writer.WriteUnsigned8(message.total);
    }

    bool Read(ByteReader& reader, LocationExitWaitPacket& message)
    {
        return reader.ReadUnsigned8(message.present) && reader.ReadUnsigned8(message.total);
    }

    void Write(ByteWriter& writer, const AfkPlayersPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(message.protectedTrucks ? 1 : 0);
        const std::size_t count = std::min(message.afkPlayerIds.size(), MaximumCaravanMembers);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned8(message.afkPlayerIds[index]);
        }
    }

    bool Read(ByteReader& reader, AfkPlayersPacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !ReadBoolean(reader, message.protectedTrucks) ||
            !reader.ReadUnsigned8(count) || count > MaximumCaravanMembers)
        {
            return false;
        }
        message.afkPlayerIds.resize(count);
        for (PlayerId& playerId : message.afkPlayerIds)
        {
            if (!reader.ReadUnsigned8(playerId))
            {
                return false;
            }
        }
        return true;
    }

    bool Read([[maybe_unused]] ByteReader& reader, [[maybe_unused]] PlayerActivityPacket& message)
    {
        return true;
    }
}
