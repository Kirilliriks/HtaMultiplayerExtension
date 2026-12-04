// DialogPackets.h
//
// The talks with npcs.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "network/packets/PacketBase.h"

#include <cstdint>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    // Dialog: a talk with an npc, as the host decides it (DialogsManager).
    enum class DialogAction : std::uint8_t
    {
        Start = 0,    // client -> host: its player clicked the npc: may it talk? (its game waits)
        End = 1,      // client -> host: its talk ended
        Granted = 2,  // host -> client, to a Start: it talks now (the content follows as a scene event)
        Refused = 3,  // host -> client, to a Start: not now (speakerId tells a story talk, else itself)
        Ended = 4,    // host -> client, to an End
        Reply = 5,    // client -> host: its player picked the reply replyName (its window waits)
        Replied = 6,  // host -> client, to a Reply: taken (the content follows as a scene event)
        Hover = 7,    // client -> host: the reply line under its player's mouse (replyName, replyIndex;
                      // none: replyIndex -1)
        Hovered = 8,  // host -> client, to a Hover
    };

    struct Dialog
    {
        DialogAction action = DialogAction::Start;
        std::string npcName;                       // Start, Reply, End: the npc's object name
        std::string replyName;                     // Reply, Hover
        PlayerId speakerId = UnassignedPlayerId;   // Granted, Refused: who talks now
        std::int8_t replyIndex = -1;               // Hover: the line's place in the replies' list

        // a client's request (else the host's answer)
        bool IsRequest() const
        {
            return action == DialogAction::Start || action == DialogAction::End || action == DialogAction::Reply ||
                   action == DialogAction::Hover;
        }

        bool operator==(const Dialog&) const = default;
    };

    // Dialog (client -> host): Start: its player clicked an npc (npcName) to talk; its game opens
    // the talk only with the host's content (SceneEvent DialogLine Start); Reply: its player picked
    // this reply (replyName, of the dialogs' files) in its talk: the host runs its result and decides
    // what follows (SceneEvent DialogLine Line); End: its talk ended. Numbered, one at a time in
    // order, each after the one before's answer
    // host -> client: the answer to the request of this sequence: Granted or Refused to a Start,
    // Replied or Refused (not offered) to a Reply, Ended to an End
    struct DialogPacket
    {
        static constexpr MessageType Type = MessageType::Dialog;

        std::uint32_t sequence = 0;
        Dialog dialog;
    };

    // Each packet's bytes, written and read the same way (DialogPackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const DialogPacket& message);
    bool Read(ByteReader& reader, DialogPacket& message);
}
