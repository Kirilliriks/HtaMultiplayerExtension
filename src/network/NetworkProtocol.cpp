// NetworkProtocol.cpp
//
// The framing of every message (NetworkProtocol.h). Each packet's own bytes are in packets/<Area>Packets.cpp.

#include "network/NetworkProtocol.h"

#include "network/ByteStream.h"
#include "network/SizeLimitedParts.h"
#include "network/VehicleFields.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <variant>

NetworkProtocol::MessageType NetworkProtocol::GetType(const Message& message)
{
    return std::visit([](const auto& packet) { return std::decay_t<decltype(packet)>::Type; }, message);
}

std::optional<std::uint8_t> NetworkProtocol::FindOtherVersion(std::span<const std::uint8_t> datagram)
{
    std::uint32_t magic = 0;
    if (datagram.size() <= sizeof(magic))
    {
        return std::nullopt;
    }
    std::memcpy(&magic, datagram.data(), sizeof(magic));
    const std::uint8_t version = datagram[sizeof(magic)];
    return magic == Magic && version != Version ? std::optional<std::uint8_t>(version) : std::nullopt;
}

std::vector<std::uint8_t> NetworkProtocol::Encode(const Message& message)
{
    ByteWriter writer;
    writer.WriteUnsigned32(Magic);
    writer.WriteUnsigned8(Version);
    writer.WriteUnsigned8(static_cast<std::uint8_t>(GetType(message)));
    std::visit([&writer](const auto& packet) { Write(writer, packet); }, message);
    return writer.bytes;
}

namespace
{
    // each part a message of its own
    template <class Packet>
    std::vector<std::vector<std::uint8_t>> EncodeEach(const std::vector<Packet>& parts)
    {
        std::vector<std::vector<std::uint8_t>> datagrams;
        datagrams.reserve(parts.size());
        for (const Packet& part : parts)
        {
            datagrams.push_back(NetworkProtocol::Encode(part));
        }
        return datagrams;
    }
}

std::vector<std::vector<std::uint8_t>> NetworkProtocol::EncodeWorldVehicles(
    std::uint32_t sequence, std::uint32_t stateTime, const std::vector<WorldVehicleSnapshot>& vehicles)
{
    WorldVehiclesPacket emptyPart;
    emptyPart.sequence = sequence;
    emptyPart.stateTime = stateTime;
    SizeLimitedParts<WorldVehiclesPacket> parts(emptyPart, Encode(emptyPart).size(), MaximumDatagramSize);
    for (const WorldVehicleSnapshot& vehicle : vehicles)
    {
        parts.For(MeasureWritten(vehicle, WriteWorldVehicle), ListFull<&WorldVehiclesPacket::worldVehicles>())
            .worldVehicles.push_back(vehicle);
    }
    return EncodeEach(parts.Take());
}

std::vector<std::vector<std::uint8_t>> NetworkProtocol::EncodePhysicsMoves(std::uint32_t sequence, std::uint32_t stateTime,
                                                                          const std::vector<PhysicsMove>& moves)
{
    PhysicsMovesPacket emptyPart;
    emptyPart.sequence = sequence;
    emptyPart.stateTime = stateTime;
    const std::size_t emptySize = Encode(emptyPart).size();
    // every move takes as many bytes: what one adds to the message (its writer is the packet's own)
    PhysicsMovesPacket oneMove = emptyPart;
    oneMove.physicsMoves.emplace_back();
    const std::size_t moveSize = Encode(oneMove).size() - emptySize;
    SizeLimitedParts<PhysicsMovesPacket> parts(emptyPart, emptySize, MaximumDatagramSize);
    for (const PhysicsMove& move : moves)
    {
        parts.For(moveSize, ListFull<&PhysicsMovesPacket::physicsMoves>()).physicsMoves.push_back(move);
    }
    return EncodeEach(parts.Take());
}

std::uint32_t NetworkProtocol::HashObjectName(std::string_view objectName)
{
    std::uint32_t hash = 2166136261u;
    for (const char character : objectName)
    {
        hash = (hash ^ static_cast<std::uint8_t>(character)) * 16777619u;
    }
    return hash;
}

namespace
{
    using namespace NetworkProtocol;

    template <class Packet>
    bool ReadPacket(ByteReader& reader, Message& message)
    {
        Packet packet;
        if (!Read(reader, packet))
        {
            return false;
        }
        message = std::move(packet);
        return true;
    }

    // The packet of that message type into message: the Message alternative whose Type it is.
    template <std::size_t Index = 0>
    bool ReadMessageOfType(ByteReader& reader, Message& message, std::uint8_t type)
    {
        if constexpr (Index == std::variant_size_v<Message>)
        {
            reader.Fail("an unknown message type");
            return false;
        }
        else
        {
            using Packet = std::variant_alternative_t<Index, Message>;
            return static_cast<std::uint8_t>(Packet::Type) == type ? ReadPacket<Packet>(reader, message)
                                                                  : ReadMessageOfType<Index + 1>(reader, message, type);
        }
    }
}

bool NetworkProtocol::Decode(std::span<const std::uint8_t> datagram, Message& message, std::string* failure)
{
    ByteReader reader(datagram);
    std::uint32_t magic;
    std::uint8_t version;
    std::uint8_t type;
    if (!reader.ReadUnsigned32(magic) || magic != Magic || !reader.ReadUnsigned8(version) || version != Version ||
        !reader.ReadUnsigned8(type))
    {
        if (failure != nullptr)
        {
            *failure = std::format("no message of protocol {} ({} bytes)", Version, datagram.size());
        }
        return false;
    }
    const bool decoded = ReadMessageOfType(reader, message, type);
    if (!decoded && failure != nullptr)
    {
        *failure = std::format("message type {} ({} bytes): {} at byte {}", type, datagram.size(),
                               reader.GetFailure().empty() ? "the data ended early or a value is out of range"
                                                           : reader.GetFailure(),
                               reader.GetPosition());
    }
    return decoded;
}
