// ByteStream.h
//
// The bytes of a message as every packet writes and reads them (packets/*.cpp): little endian integers,
// IEEE 754 floats, short strings (a length byte, then the bytes) and blobs (a 32-bit size, then the bytes).
// A reader's Read* returns false when the data ends early or a value is out of range; Decode then drops the message.
// A writer never writes what its reader refuses: a float that is no finite number goes as 0, a vector's components
// within MaximumVectorComponent.

#pragma once

#include "network/packets/PacketBase.h"
#include "math/MathTypes.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace NetworkProtocol
{
    template <class T, class... Kinds>
    concept OneOf = (std::same_as<T, Kinds> || ...);

    // magic, version, type: every message's
    constexpr std::size_t MessageHeaderSize = 4 + 1 + 1;

    class ByteWriter
    {
    public:
        void WriteUnsigned8(std::uint8_t value) { bytes.push_back(value); }

        void WriteUnsigned16(std::uint16_t value)
        {
            bytes.push_back(static_cast<std::uint8_t>(value));
            bytes.push_back(static_cast<std::uint8_t>(value >> 8));
        }

        void WriteUnsigned32(std::uint32_t value)
        {
            for (int shift = 0; shift < 32; shift += 8)
            {
                bytes.push_back(static_cast<std::uint8_t>(value >> shift));
            }
        }

        // a NaN or an infinity (a physics blow-up in the sender's game) as 0: ReadFloat refuses it
        void WriteFloat(float value) { WriteUnsigned32(std::bit_cast<std::uint32_t>(std::isfinite(value) ? value : 0.0f)); }

        void WriteVector(const Vector3& vector)
        {
            for (const float component : {vector.x, vector.y, vector.z})
            {
                WriteFloat(std::clamp(component, -MaximumVectorComponent, MaximumVectorComponent));
            }
        }

        void WriteQuaternion(const Quaternion& rotation)
        {
            WriteFloat(rotation.x);
            WriteFloat(rotation.y);
            WriteFloat(rotation.z);
            WriteFloat(rotation.w);
        }

        void WriteBytes(std::span<const std::uint8_t> written)
        {
            bytes.insert(bytes.end(), written.begin(), written.end());
        }

        // Its size, then its bytes; data above maximum goes as none (size 0), which ReadBlob takes (a reader that needs
        // the data refuses none: what is made of it is left out before, SplitSceneObjects, SplitTownStorages).
        void WriteBlob(std::span<const std::uint8_t> data, std::size_t maximum)
        {
            const std::size_t size = data.size() <= maximum ? data.size() : 0;
            WriteUnsigned32(static_cast<std::uint32_t>(size));
            WriteBytes(data.first(size));
        }

        void WriteShortString(std::string_view text, std::size_t maximumLength)
        {
            const std::string_view written = text.substr(0, maximumLength);
            WriteUnsigned8(static_cast<std::uint8_t>(written.size()));
            bytes.insert(bytes.end(), written.begin(), written.end());
        }

        std::vector<std::uint8_t> bytes;
    };

    class ByteReader
    {
    public:
        explicit ByteReader(std::span<const std::uint8_t> data) : data(data) {}

        // Each check compares a count with what is left (position never passes the data's end): position + count
        // could wrap around in 32 bits.
        bool ReadUnsigned8(std::uint8_t& value)
        {
            if (position >= data.size())
            {
                return false;
            }
            value = data[position++];
            return true;
        }

        bool ReadUnsigned16(std::uint16_t& value)
        {
            if (2 > data.size() - position)
            {
                return false;
            }
            value = static_cast<std::uint16_t>(data[position] | (data[position + 1] << 8));
            position += 2;
            return true;
        }

        bool ReadUnsigned32(std::uint32_t& value)
        {
            if (4 > data.size() - position)
            {
                return false;
            }
            value = 0;
            for (int byteIndex = 0; byteIndex < 4; ++byteIndex)
            {
                value |= static_cast<std::uint32_t>(data[position++]) << (8 * byteIndex);
            }
            return true;
        }

        // false for a NaN or an infinity: no value from the network reaches the game's physics or sums so
        bool ReadFloat(float& value)
        {
            std::uint32_t bits;
            if (!ReadUnsigned32(bits))
            {
                return false;
            }
            value = std::bit_cast<float>(bits);
            if (!std::isfinite(value))
            {
                Fail("a value that is no finite number");
                return false;
            }
            return true;
        }

        // a place, a speed or a direction: false for a component beyond MaximumVectorComponent
        bool ReadVector(Vector3& vector)
        {
            if (!ReadFloat(vector.x) || !ReadFloat(vector.y) || !ReadFloat(vector.z))
            {
                return false;
            }
            if (std::abs(vector.x) > MaximumVectorComponent || std::abs(vector.y) > MaximumVectorComponent ||
                std::abs(vector.z) > MaximumVectorComponent)
            {
                Fail(std::format("the vector ({}, {}, {}) is beyond {}", vector.x, vector.y, vector.z, MaximumVectorComponent));
                return false;
            }
            return true;
        }

        bool ReadQuaternion(Quaternion& rotation)
        {
            return ReadFloat(rotation.x) && ReadFloat(rotation.y) && ReadFloat(rotation.z) && ReadFloat(rotation.w);
        }

        bool ReadBytes(std::size_t count, std::vector<std::uint8_t>& read)
        {
            if (count > data.size() - position)
            {
                return false;
            }
            const auto bytes = data.subspan(position, count);
            read.assign(bytes.begin(), bytes.end());
            position += count;
            return true;
        }

        // WriteBlob's: false for a size above maximum.
        bool ReadBlob(std::vector<std::uint8_t>& blob, std::size_t maximum)
        {
            std::uint32_t size = 0;
            blob.clear();
            return ReadUnsigned32(size) && size <= maximum && (size == 0 || ReadBytes(size, blob));
        }

        bool ReadShortString(std::string& text)
        {
            std::uint8_t length;
            if (!ReadUnsigned8(length) || length > data.size() - position)
            {
                return false;
            }
            const auto characters = data.subspan(position, length);
            text.assign(characters.begin(), characters.end());
            position += length;
            return true;
        }

        std::size_t GetPosition() const { return position; }
        // What a reader that checks a value found wrong (Decode's failure; empty: the data ended or a check without one)
        void Fail(std::string why) { failure = std::move(why); }
        const std::string& GetFailure() const { return failure; }

    private:
        std::span<const std::uint8_t> data;
        std::size_t position = 0;
        std::string failure;
    };

    inline bool ReadBoolean(ByteReader& reader, bool& value)
    {
        std::uint8_t byte = 0;
        if (!reader.ReadUnsigned8(byte))
        {
            return false;
        }
        value = byte != 0;
        return true;
    }

    inline bool ReadInteger32(ByteReader& reader, std::int32_t& value)
    {
        std::uint32_t bits = 0;
        if (!reader.ReadUnsigned32(bits))
        {
            return false;
        }
        value = static_cast<std::int32_t>(bits);
        return true;
    }

    inline bool ReadInteger64(ByteReader& reader, std::int64_t& value)
    {
        std::uint32_t low = 0;
        std::uint32_t high = 0;
        if (!reader.ReadUnsigned32(low) || !reader.ReadUnsigned32(high))
        {
            return false;
        }
        value = static_cast<std::int64_t>((static_cast<std::uint64_t>(high) << 32) | low);
        return true;
    }
}
