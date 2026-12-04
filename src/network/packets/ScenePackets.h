// ScenePackets.h
//
// The host's scene: its scripts (SceneEvent), clock, weather, radar, quests, message boxes
// and shared cutscenes.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "network/packets/PacketBase.h"
#include "network/RadarSettings.h"
#include "network/packets/SceneEventPackets.h"

#include <cstdint>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    // SceneEvent (host -> client): a trigger script the host ran (SceneEvent); numbered per client
    // (stream + sequence), the client runs them in order, each once. The first ones a client gets
    // when its truck spawns are the host's scene objects (buildings, effects) and breakable objects
    // instead, in parts; the changes of the host's breakable objects (trees, fences, ...) are scene
    // events too, and so are its quests' states
    struct SceneEventPacket
    {
        static constexpr MessageType Type = MessageType::SceneEvent;

        std::uint32_t stream = 0;
        std::uint32_t sequence = 0;
        SceneEvent sceneEvent;
        // Read only, never written: why its scene event could not be read (empty: it was). The stream and the
        // sequence are read apart from it, so the client skips that one event and the rest of its stream goes on.
        std::string unreadable;
    };

    // GameTime (host -> client): the host's game time (the time of day of its level's clock); sent
    // when a client's truck spawns, when the host's clock jumps (set by a script or a load, or it
    // runs again after standing still) and when a client asks, numbered; the client follows it
    struct GameTimePacket
    {
        static constexpr MessageType Type = MessageType::GameTime;

        std::uint32_t sequence = 0;
        std::int64_t gameTime = -1;  // the host's game time (milliseconds)
    };

    // GameTimeRequest (client -> host): the client's own clock jumped (set by a script, or it runs
    // again after a cinematic or a pause): it asks for the host's game time, with the newest
    // sequence it has
    struct GameTimeRequestPacket
    {
        static constexpr MessageType Type = MessageType::GameTimeRequest;

        PlayerId playerId = UnassignedPlayerId;
        std::uint32_t sequence = 0;              // the newest it has
    };

    // Weather (host -> client): the host's weather and the part of the day its world shows; sent
    // only when one changes (and to a client that starts playing), numbered
    struct WeatherPacket
    {
        static constexpr MessageType Type = MessageType::Weather;

        std::uint32_t sequence = 0;
        std::int32_t weather = -1;   // the host's weather (index)
        std::int32_t dayTime = -1;   // the part of the day the host's world shows (0 .. 3)
    };

    // RadarSettings (host -> client): what the host's radar shows (its scripts' radar upgrade), the
    // same for every player: sent to a client whose truck spawns and to all when the host's scripts
    // change it, numbered
    struct RadarSettingsPacket
    {
        static constexpr MessageType Type = MessageType::RadarSettings;

        std::uint32_t sequence = 0;
        RadarSettings radar;
    };

    // QuestChange (client -> host): a quest change its game made and did not do (blocked): the host
    // decides it
    struct QuestChangePacket
    {
        static constexpr MessageType Type = MessageType::QuestChange;

        std::string questName;
        std::uint8_t questAction = 0;  // EngineProtocolQuestAction (TimeOut not sent)
    };

    // MessageBoxQuestion (host -> client): (the story teller) a message box of the level's scripts
    // (its message id, the script's pause), for its player to answer; numbered (sequence)
    struct MessageBoxQuestionPacket
    {
        static constexpr MessageType Type = MessageType::MessageBoxQuestion;

        std::uint32_t sequence = 0;
        std::int32_t messageBoxId = 0;  // the message's id (data\if\msgs)
        bool messageBoxPause = false;   // the script's pause
    };

    // MessageBoxAnswer (client -> host): the player's answer to that box (its sequence)
    struct MessageBoxAnswerPacket
    {
        static constexpr MessageType Type = MessageType::MessageBoxAnswer;

        std::uint32_t sequence = 0;         // the question's
        std::int32_t messageBoxAnswer = 0;  // 1 yes / ok, 2 no, 3 cancel, -1 unknown id
    };

    // SceneProgress (client -> host, unreliable: when it changes and once a second): how many of the host's
    // scene events of that stream its game has received. The host tells from it which client is behind.
    struct SceneProgressPacket
    {
        static constexpr MessageType Type = MessageType::SceneProgress;

        std::uint32_t stream = 0;
        std::uint32_t seenSceneEvents = 0;
    };

    // PersonalTrigger (client -> host): a personal trigger (configuration/TriggersMap) fired in its game, its
    // player's own, by that game event (its triggers.xml eventid): the host runs it for that player
    // (PersonalScriptRuns::RunFor) when the player's context allows it (ServerPersonalTriggers) and sends the run to it alone
    struct PersonalTriggerPacket
    {
        static constexpr MessageType Type = MessageType::PersonalTrigger;

        std::string triggerName;
        std::int32_t eventId = -1;
    };

    // PersonalCutsceneEnd: client -> host, its player's personal cutscene of that number (both games count them from
    // the level's start) ended in its game (skipped: by its skip key); host -> client, the host ended it (its longest
    // time passed first, ServerPersonalTriggers): the client's game ends its copy.
    struct PersonalCutsceneEndPacket
    {
        static constexpr MessageType Type = MessageType::PersonalCutsceneEnd;

        std::uint32_t number = 0;
        bool skipped = false;

        bool operator==(const PersonalCutsceneEndPacket&) const = default;
    };

    // CinematicSkip (client -> host): its player pressed the skip key in a shared cutscene (voting
    // modes: the host starts the skip vote of its walker, the player agreeing). Numbered
    struct CinematicSkipPacket
    {
        static constexpr MessageType Type = MessageType::CinematicSkip;

        std::uint32_t sequence = 0;
        std::uint32_t seenSceneEvents = 0;  // of the host's scene events, how many its game had when it pressed
    };

    // CinematicCopyEnded (client -> host): its game's copy of the shared cutscene played all of it (its last item
    // would have ended: it waits for the host's end). The host ends the cutscene once every viewer's copy did.
    struct CinematicCopyEndedPacket
    {
        static constexpr MessageType Type = MessageType::CinematicCopyEnded;

        std::uint32_t seenSceneEvents = 0;  // of the host's scene events, how many its game had (as CinematicSkip's)

        bool operator==(const CinematicCopyEndedPacket&) const = default;
    };

    // Each packet's bytes, written and read the same way (ScenePackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const SceneEventPacket& message);
    bool Read(ByteReader& reader, SceneEventPacket& message);
    void Write(ByteWriter& writer, const GameTimePacket& message);
    bool Read(ByteReader& reader, GameTimePacket& message);
    void Write(ByteWriter& writer, const WeatherPacket& message);
    bool Read(ByteReader& reader, WeatherPacket& message);
    void Write(ByteWriter& writer, const RadarSettingsPacket& message);
    bool Read(ByteReader& reader, RadarSettingsPacket& message);
    void Write(ByteWriter& writer, const GameTimeRequestPacket& message);
    bool Read(ByteReader& reader, GameTimeRequestPacket& message);
    void Write(ByteWriter& writer, const SceneProgressPacket& message);
    bool Read(ByteReader& reader, SceneProgressPacket& message);
    void Write(ByteWriter& writer, const PersonalTriggerPacket& message);
    bool Read(ByteReader& reader, PersonalTriggerPacket& message);
    void Write(ByteWriter& writer, const PersonalCutsceneEndPacket& message);
    bool Read(ByteReader& reader, PersonalCutsceneEndPacket& message);
    void Write(ByteWriter& writer, const CinematicSkipPacket& message);
    bool Read(ByteReader& reader, CinematicSkipPacket& message);
    void Write(ByteWriter& writer, const CinematicCopyEndedPacket& message);
    bool Read(ByteReader& reader, CinematicCopyEndedPacket& message);
    void Write(ByteWriter& writer, const MessageBoxQuestionPacket& message);
    bool Read(ByteReader& reader, MessageBoxQuestionPacket& message);
    void Write(ByteWriter& writer, const MessageBoxAnswerPacket& message);
    bool Read(ByteReader& reader, MessageBoxAnswerPacket& message);
    void Write(ByteWriter& writer, const QuestChangePacket& message);
    bool Read(ByteReader& reader, QuestChangePacket& message);
}
