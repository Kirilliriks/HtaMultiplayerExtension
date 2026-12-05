// VoiceChat.h
//
// The co-op's voice chat in a client's game. Push to talk with the two voice keys of the
// Multiplayer Extension's page in the game's Options (MultiplayerToolsTab): voice-local (Caps Lock)
// talks to the players near the own truck, voice-caravan (X) to the members of the caravan; both
// held, to both. The host's voice-chat-mode says which of them work (SetChannels).
//
// The microphone and the speakers of the same page (the system's default ones unless the player
// chose others; a change opens them again) through miniaudio (48 kHz, 16 bit, mono in, stereo out;
// WASAPI, else DirectSound or WinMM): opened when voice is first available, running while it is.
// The microphone's sound is kept only while a key is held, and TailSeconds after (the end of the
// last word). An automatic gain brings its speech to about TargetLevel, as voice chat programs do (a
// quiet microphone raised up to MaximumAutoGain, a loud one lowered), then the page's microphone
// volume scales it, and no sample is raised past full scale; it is coded with Opus in 20 ms frames (voice,
// 24 kbit/s, in-band error correction) and sent unreliable (ClientSession::
// SendVoiceFrame). Each player heard has an Opus decoder and a small jitter buffer of its own: a
// lost frame is rebuilt from the next one's correction data (or concealed), a late one is dropped,
// its sound starts once PrebufferFrames are there and never lags more than MaximumBufferedFrames. A
// frame after NewStreamSeconds of silence starts the speaker's numbering and decoder again (a
// player's numbering restarts with each connection, and a player id is given out again).
// A voice heard on the caravan channel is a radio: in both ears at full volume, wherever its truck
// is. One heard only on the local channel comes from where the speaker's truck is on the camera's
// left or right (equal-power panning; centred without a known truck), sounds muffled and a little
// quieter from behind the camera (a one-pole low-pass, BehindFilter and BehindGain fully behind: no
// HRTF) and is quieter the farther the truck is (MinimumLocalGain at the local voice distance).
// Every voice is scaled by the page's volume of the others.
//
// The devices' callbacks run on miniaudio's threads; what they share with the game thread is under
// a lock. Nothing of the player's system changes (the devices are opened in shared mode).

#pragma once

#include "listeners/EngineListener.h"
#include "math/MathTypes.h"
#include "client/ClientSession.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

class ChatWindow;
class MultiplayerToolsTab;
struct OpusEncoder;
struct OpusDecoder;

class VoiceChat : public EngineListener
{
public:
    // Where a player's truck is (UnassignedPlayerId: the own); nothing without one.
    using PositionFunction = std::function<std::optional<Vector3>(PlayerId playerId)>;

    VoiceChat();
    ~VoiceChat();
    VoiceChat(const VoiceChat&) = delete;
    VoiceChat& operator=(const VoiceChat&) = delete;

    // The names (UTF-8) of the system's speakers or microphones, as miniaudio lists them; none
    // without an audio system.
    static std::vector<std::string> ListDevices(bool microphones);

    // Registers the keyboard event; false when this game build has none (logged): this player
    // cannot talk, the others are heard. settings: the player's voice keys, volumes and devices
    // (null: the defaults); no key talks while chat's line is open or an edit box of the game takes
    // the keys.
    // detailedLogs: a line for each talk of this player (its speech level and automatic gain) and
    // each talk heard (its channel and gains).
    bool Start(MultiplayerToolsTab* settings, const ChatWindow& chat, bool detailedLogs);
    // The devices are closed, so no callback of theirs runs once this object goes. Game thread, from the game's
    // exit (EngineProtocol stops its extensions there, before the process ends): miniaudio's threads still run
    // and each device's uninit waits for its own.
    void Stop();

    // Every refresh: the channels this player may talk on now (NetworkProtocol::VoiceChannels
    // bits; 0: no voice chat now, every player heard is forgotten) and how far a local voice
    // reaches (metres).
    void SetChannels(std::uint8_t channels, float localDistance);

    // Every tick: the microphone's frames to the host, each speaker's volume and direction.
    void Update(ClientSession& session, const PositionFunction& positionOf, double now);
    // Another player's frame (the session's voice frame handler).
    void Receive(const VoiceFrame& frame, double now);
    // The players heard within the last SpeakingSeconds.
    std::vector<PlayerId> GetSpeakingPlayers(double now) const;
    // This player talks (a voice key held, or its tail) with a microphone that records: as the last
    // Update found.
    bool IsTalking() const { return talking; }

private:
    static constexpr int SampleRate = 48000;
    static constexpr int FrameSamples = SampleRate / 50;  // 20 ms
    static constexpr int OutputChannels = 2;
    static constexpr int Bitrate = 24000;
    static constexpr double TailSeconds = 0.25;
    static constexpr double SpeakingSeconds = 0.3;
    static constexpr std::size_t PrebufferFrames = 3;        // 60 ms before a voice starts playing
    static constexpr std::size_t MaximumBufferedFrames = 10;  // 200 ms: the oldest are dropped beyond
    static constexpr std::uint32_t MaximumRebuiltFrames = 5;  // a longer gap is a new talk, not losses
    static constexpr double NewStreamSeconds = 1.0;  // a speaker's frame after this long a silence: a new stream
    static constexpr float MinimumLocalGain = 0.2f;
    static constexpr float BehindGain = 0.7f;     // a voice right behind the camera
    static constexpr float BehindFilter = 0.18f;  // ... low-passed: about 1.5 kHz at 48 kHz (1 - e^(-2 pi fc / fs))
    static constexpr float TargetLevel = 0.1f;      // the speech's RMS, of full scale (-20 dBFS)
    static constexpr float PauseLevel = 0.004f;     // RMS: a quieter frame is a pause (-48 dBFS), no gain change
    static constexpr float MaximumAutoGain = 8.0f;  // +18 dB
    static constexpr float MinimumAutoGain = 0.5f;
    static constexpr float LevelRise = 0.3f;   // per frame: a louder word is followed fast
    static constexpr float LevelFall = 0.02f;  // ... a quieter one slowly (about a second)
    static constexpr float PeakSample = 32000.0f;

    struct Devices;  // miniaudio's

    struct Speaker
    {
        OpusDecoder* decoder = nullptr;
        bool sequenceKnown = false;
        std::uint32_t nextSequence = 0;
        std::uint8_t channels = 0;  // of its newest frame
        double heardTime = -1.0;
        // shared with the playback callback (lock)
        std::deque<std::int16_t> samples;
        bool playing = false;
        float leftGain = 1.0f;
        float rightGain = 1.0f;
        float filter = 1.0f;    // the low-pass's share of each new sample (1: none)
        float filtered = 0.0f;  // the low-pass's last output (the playback callback's)
        double talkStartTime = -1.0;  // detailed logs: the talk heard, logged once (-1: none)
    };

    EventResult OnKeyboardInput(const KeyboardInputEvent& event);
    bool OpenDevices();
    void StartDevices();
    // The page's device choice changed: the devices open again with it (when open).
    void ReopenDevices();
    // The devices closed (when open): their callbacks have ended when it returns.
    void CloseDevices();
    void Forget();
    void Queue(Speaker& speaker, const std::int16_t* samples, int count);
    static void OnPlayback(void* user, std::int16_t* output, std::uint32_t frameCount);
    static void OnCapture(void* user, const std::int16_t* input, std::uint32_t frameCount);

    MultiplayerToolsTab* settings = nullptr;
    const ChatWindow* chat = nullptr;
    std::unique_ptr<Devices> devices;
    bool devicesFailed = false;  // logged once, not tried again until the choice changes
    OpusEncoder* encoder = nullptr;
    std::uint8_t channels = 0;
    float localDistance = 0.0f;
    bool localKeyHeld = false;
    bool caravanKeyHeld = false;
    std::uint8_t talkChannels = 0;  // of the last key held
    double talkEndTime = -1.0;
    bool talking = false;
    bool detailedLogs = false;
    float speechLevel = 0.0f;    // the microphone's speech RMS, followed over the talks (0: none yet)
    float autoGain = 1.0f;       // TargetLevel / speechLevel, within its bounds
    float lastFrameGain = 1.0f;  // a frame's gain goes over to the next one's along the frame
    double ownTalkStartTime = -1.0;  // detailed logs (-1: not talking)

    mutable std::mutex lock;
    std::map<PlayerId, Speaker> speakers;    // the map changes under the lock
    std::vector<std::int16_t> captured;      // the microphone's samples not sent yet (lock)
    float volume = 1.0f;                     // the others' (lock)
    std::vector<std::int32_t> mix;           // the playback callback's (left, right, ...)
    std::atomic<bool> capturing = false;     // a key held (or its tail): the microphone's sound is kept
    std::atomic<bool> silent = true;         // the devices give and take nothing
};
