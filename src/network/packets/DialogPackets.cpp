// DialogPackets.cpp
//
// The bytes of the DialogPackets.h messages: each packet's Write, then its Read.

#include "network/packets/DialogPackets.h"

#include "network/ByteStream.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const DialogPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.dialog.action));
        writer.WriteShortString(message.dialog.npcName, MaximumObjectNameLength);
        writer.WriteShortString(message.dialog.replyName, MaximumObjectNameLength);
        writer.WriteUnsigned8(message.dialog.speakerId);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.dialog.replyIndex));
    }

    bool Read(ByteReader& reader, DialogPacket& message)
    {
        std::uint8_t action = 0;
        std::uint8_t replyIndex = 0;
        Dialog& dialog = message.dialog;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(action) ||
            action > static_cast<std::uint8_t>(DialogAction::Hovered) || !reader.ReadShortString(dialog.npcName) ||
            dialog.npcName.size() > MaximumObjectNameLength || !reader.ReadShortString(dialog.replyName) ||
            dialog.replyName.size() > MaximumObjectNameLength || !reader.ReadUnsigned8(dialog.speakerId) ||
            !reader.ReadUnsigned8(replyIndex))
        {
            return false;
        }
        dialog.action = static_cast<DialogAction>(action);
        dialog.replyIndex = static_cast<std::int8_t>(replyIndex);
        return (dialog.action != DialogAction::Start || !dialog.npcName.empty()) &&
               (dialog.action != DialogAction::Reply || !dialog.replyName.empty());
    }
}
