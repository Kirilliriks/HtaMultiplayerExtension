// SizeLimitedParts.h
//
// A list cut into parts of one message kind, each within a size limit: what one datagram holds (MaximumDatagramSize)
// or one part of a reliable message (MaximumReliablePartSize). No size is counted by hand: an item's is what its own
// writer writes (MeasureWritten), a part's own - its message's header, its counts, its other fields - what an empty
// part encodes to, measured once by the caller. A list's count is one byte, so a part also ends at 255 items (ListFull).

#pragma once

#include "network/ByteStream.h"

#include <cstddef>
#include <utility>
#include <vector>

namespace NetworkProtocol
{
    // The bytes write(writer, value) writes.
    template <class Value, class Write>
    std::size_t MeasureWritten(const Value& value, Write&& write)
    {
        ByteWriter measure;
        write(measure, value);
        return measure.bytes.size();
    }

    template <class Part>
    class SizeLimitedParts
    {
    public:
        // emptyPart: a part as it starts (its fields besides the items); emptySize: the bytes it takes so; limit: the
        // bytes a part may take.
        SizeLimitedParts(Part emptyPart, std::size_t emptySize, std::size_t limit)
            : emptyPart(std::move(emptyPart)), emptySize(emptySize), limit(limit)
        {
        }

        // The part an item of itemSize bytes goes into, its size counted in it: the last part, or a new one when there
        // is none yet, when the item would not fit the last one or when full(last part) says it takes no more. An item
        // too big for any part (FitsAlone false) gets a part of its own: a caller that may not send it leaves it out.
        template <class Full>
        Part& For(std::size_t itemSize, Full&& full)
        {
            if (parts.empty() || size + itemSize > limit || full(parts.back()))
            {
                Start();
            }
            size += itemSize;
            return parts.back();
        }

        // A new part from here on.
        Part& Start()
        {
            parts.push_back(emptyPart);
            size = emptySize;
            return parts.back();
        }

        // Bytes the last part takes besides its items' own: an entry an item opened in it.
        void Add(std::size_t bytes) { size += bytes; }

        bool FitsAlone(std::size_t itemSize) const { return emptySize + itemSize <= limit; }
        std::size_t GetCount() const { return parts.size(); }
        // The last part, a new one when there is none: a list sent even when empty (its "complete" part).
        Part& Last() { return parts.empty() ? Start() : parts.back(); }
        std::vector<Part> Take() { return std::exchange(parts, {}); }

    private:
        Part emptyPart;
        std::size_t emptySize = 0;
        std::size_t limit = 0;
        std::size_t size = 0;  // the last part's
        std::vector<Part> parts;
    };

    // A For's full: the part's list (Member) holds the most a one-byte count tells.
    template <auto Member>
    auto ListFull()
    {
        return [](const auto& part) { return (part.*Member).size() >= 0xFF; };
    }
}
