// VoiceChat.cpp

#include "client/VoiceChat.h"
#include "client/ClientSession.h"

#include "client/Miniaudio.h"
#include "logging/Log.h"
#include "objects/EngineClass.h"
#include "objects/EngineGame.h"
#include "objects/EngineWindow.h"
#include "ui/ChatWindow.h"
#include "ui/MultiplayerToolsTab.h"

#include <opus.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>

struct VoiceChat::Devices
{
    ma_context context{};
    ma_device playback{};
    ma_device capture{};
    bool playbackOpen = false;
    bool captureOpen = false;
};

namespace
{
    // The system's devices of one kind, listed by the context.
    std::span<const ma_device_info> GetDevices(ma_context& context, bool microphones)
    {
        ma_device_info* playback = nullptr;
        ma_device_info* capture = nullptr;
        ma_uint32 playbackCount = 0;
        ma_uint32 captureCount = 0;
        if (ma_context_get_devices(&context, &playback, &playbackCount, &capture, &captureCount) != MA_SUCCESS)
        {
            return {};
        }
        return microphones ? std::span<const ma_device_info>(capture, captureCount)
                           : std::span<const ma_device_info>(playback, playbackCount);
    }

    // The device of that name (nothing: the system's default, also for a name not there).
    const ma_device_id* FindDevice(std::span<const ma_device_info> devices, const std::string& name)
    {
        for (const ma_device_info& device : devices)
        {
            if (!name.empty() && name == device.name)
            {
                return &device.id;
            }
        }
        return nullptr;
    }
}

VoiceChat::VoiceChat() = default;

VoiceChat::~VoiceChat() = default;  // the devices are left to the process's end, see Stop

std::vector<std::string> VoiceChat::ListDevices(bool microphones)
{
    std::vector<std::string> names;
    ma_context context;
    if (ma_context_init(nullptr, 0, nullptr, &context) != MA_SUCCESS)
    {
        return names;
    }
    for (const ma_device_info& device : GetDevices(context, microphones))
    {
        names.emplace_back(device.name);
    }
    ma_context_uninit(&context);
    return names;
}

bool VoiceChat::Start(MultiplayerToolsTab* newSettings, const ChatWindow& newChat, bool newDetailedLogs)
{
    settings = newSettings;
    chat = &newChat;
    detailedLogs = newDetailedLogs;
    if (settings != nullptr)
    {
        settings->SetVoiceDevicesChangedHandler([this] { ReopenDevices(); });
    }
    if (!RegisterListener<&VoiceChat::OnKeyboardInput>())
    {
        Log::Write("voice chat: no KeyboardInputEvent, this player cannot talk");
        return false;
    }
    return true;
}

void VoiceChat::Stop()
{
    silent = true;
    capturing = false;
    if (settings != nullptr)
    {
        settings->SetVoiceDevicesChangedHandler(nullptr);
    }
    if (devices)
    {
        static_cast<void>(devices.release());  // still used by miniaudio's threads until the process ends
    }
}

void VoiceChat::SetChannels(std::uint8_t newChannels, float newLocalDistance)
{
    localDistance = newLocalDistance;
    if (newChannels == channels)
    {
        return;
    }
    channels = newChannels;
    if (channels == 0)
    {
        silent = true;
        capturing = false;
        Forget();
        if (devices)
        {
            if (devices->captureOpen)
            {
                ma_device_stop(&devices->capture);
            }
            if (devices->playbackOpen)
            {
                ma_device_stop(&devices->playback);
            }
        }
        Log::Write("voice chat off");
        return;
    }
    if (!devices && !devicesFailed && !OpenDevices())
    {
        devicesFailed = true;
    }
    StartDevices();
    Log::Write("voice chat on:{}{}", (channels & NetworkProtocol::VoiceChannels::Local) != 0 ? " nearby" : "",
               (channels & NetworkProtocol::VoiceChannels::Caravan) != 0 ? " caravan" : "");
}

bool VoiceChat::OpenDevices()
{
    auto opened = std::make_unique<Devices>();
    if (ma_context_init(nullptr, 0, nullptr, &opened->context) != MA_SUCCESS)
    {
        Log::Write("voice chat: no audio system, nobody is heard and this player cannot talk");
        return false;
    }
    const std::string speakersName = settings != nullptr ? settings->GetVoiceSpeakers() : std::string();
    const std::string microphoneName = settings != nullptr ? settings->GetVoiceMicrophone() : std::string();
    ma_device_config playback = ma_device_config_init(ma_device_type_playback);
    playback.playback.pDeviceID = FindDevice(GetDevices(opened->context, false), speakersName);
    playback.playback.format = ma_format_s16;
    playback.playback.channels = OutputChannels;
    playback.sampleRate = SampleRate;
    playback.pUserData = this;
    playback.dataCallback = [](ma_device* device, void* output, const void*, ma_uint32 frameCount) {
        OnPlayback(device->pUserData, static_cast<std::int16_t*>(output), frameCount);
    };
    opened->playbackOpen = ma_device_init(&opened->context, &playback, &opened->playback) == MA_SUCCESS;
    ma_device_config capture = ma_device_config_init(ma_device_type_capture);
    capture.capture.pDeviceID = FindDevice(GetDevices(opened->context, true), microphoneName);
    capture.capture.format = ma_format_s16;
    capture.capture.channels = 1;
    capture.sampleRate = SampleRate;
    capture.pUserData = this;
    capture.dataCallback = [](ma_device* device, void*, const void* input, ma_uint32 frameCount) {
        OnCapture(device->pUserData, static_cast<const std::int16_t*>(input), frameCount);
    };
    opened->captureOpen = ma_device_init(&opened->context, &capture, &opened->capture) == MA_SUCCESS;
    int error = OPUS_OK;
    if (encoder == nullptr)
    {
        encoder = opus_encoder_create(SampleRate, 1, OPUS_APPLICATION_VOIP, &error);
        if (encoder != nullptr)
        {
            opus_encoder_ctl(encoder, OPUS_SET_BITRATE(Bitrate));
            opus_encoder_ctl(encoder, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
            opus_encoder_ctl(encoder, OPUS_SET_COMPLEXITY(5));
            opus_encoder_ctl(encoder, OPUS_SET_INBAND_FEC(1));
            opus_encoder_ctl(encoder, OPUS_SET_PACKET_LOSS_PERC(10));
        }
    }
    Log::Write("voice chat: speakers {}, microphone {}{}", opened->playbackOpen ? opened->playback.playback.name : "NOT available",
               opened->captureOpen ? opened->capture.capture.name : "NOT available",
               encoder != nullptr ? "" : std::format(", Opus encoder NOT made ({})", error));
    if (!opened->playbackOpen && !opened->captureOpen)
    {
        ma_context_uninit(&opened->context);
        return false;
    }
    devices = std::move(opened);
    return true;
}

void VoiceChat::StartDevices()
{
    if (!devices)
    {
        return;
    }
    silent = false;
    if (devices->playbackOpen && ma_device_start(&devices->playback) != MA_SUCCESS)
    {
        Log::Write("voice chat: the speakers did not start, nobody is heard");
    }
    if (devices->captureOpen && ma_device_start(&devices->capture) != MA_SUCCESS)
    {
        Log::Write("voice chat: the microphone did not start, this player cannot talk");
    }
}

void VoiceChat::ReopenDevices()
{
    devicesFailed = false;
    if (!devices)
    {
        return;  // opened with the new choice once voice is available
    }
    silent = true;
    if (devices->captureOpen)
    {
        ma_device_uninit(&devices->capture);
    }
    if (devices->playbackOpen)
    {
        ma_device_uninit(&devices->playback);
    }
    ma_context_uninit(&devices->context);
    devices.reset();
    {
        std::lock_guard guard(lock);
        for (auto& [playerId, speaker] : speakers)
        {
            speaker.samples.clear();
            speaker.playing = false;
        }
        captured.clear();
    }
    if (channels != 0)
    {
        devicesFailed = !OpenDevices();
        StartDevices();
    }
}

void VoiceChat::Forget()
{
    std::lock_guard guard(lock);
    for (auto& [playerId, speaker] : speakers)
    {
        opus_decoder_destroy(speaker.decoder);
    }
    speakers.clear();
    captured.clear();
}

EventResult VoiceChat::OnKeyboardInput(const KeyboardInputEvent& event)
{
    const int localKey = settings != nullptr ? settings->GetVoiceLocalKey() : MultiplayerToolsTab::DefaultVoiceLocalKey;
    const int caravanKey =
        settings != nullptr ? settings->GetVoiceCaravanKey() : MultiplayerToolsTab::DefaultVoiceCaravanKey;
    if (event.keyCode == KeySetting::None || (event.keyCode != localKey && event.keyCode != caravanKey))
    {
        return EventResult::Continue;
    }
    // a press while the player types is a letter; a release always ends the talk
    const EngineWindow* const keyboardWindow = EngineUserInterface::GetKeyboardWindow();
    if (event.pressed != 0 &&
        ((chat != nullptr && chat->IsOpen()) || (keyboardWindow != nullptr && keyboardWindow->IsKindOf(EngineClasses::EditWindow))))
    {
        return EventResult::Continue;
    }
    if (event.keyCode == localKey)
    {
        localKeyHeld = event.pressed != 0;
    }
    if (event.keyCode == caravanKey)
    {
        caravanKeyHeld = event.pressed != 0;
    }
    return EventResult::Continue;
}

void VoiceChat::Update(ClientSession& session, const PositionFunction& positionOf, double now)
{
    talking = false;
    if (channels == 0 || !devices)
    {
        return;
    }
    const std::uint8_t held = static_cast<std::uint8_t>(
        ((localKeyHeld ? NetworkProtocol::VoiceChannels::Local : 0) | (caravanKeyHeld ? NetworkProtocol::VoiceChannels::Caravan : 0)) &
        channels);
    if (held != 0)
    {
        talkChannels = held;
        talkEndTime = now + TailSeconds;
    }
    const std::uint8_t talkingOn = now < talkEndTime ? talkChannels : 0;
    talking = talkingOn != 0 && devices->captureOpen && encoder != nullptr;
    if (capturing.exchange(talkingOn != 0) && talkingOn == 0)
    {
        std::lock_guard guard(lock);
        captured.clear();  // what came after the tail
    }
    if (detailedLogs && talking != (ownTalkStartTime >= 0.0))
    {
        if (talking)
        {
            ownTalkStartTime = now;
        }
        else
        {
            Log::Write("voice chat: talked {:.1f} s; speech level {:.4f} of full scale ({:.0f} dBFS), automatic gain "
                       "{:.2f}, microphone volume {:.2f}", now - ownTalkStartTime, speechLevel,
                       speechLevel > 0.0f ? 20.0f * std::log10(speechLevel) : -99.0f, autoGain,
                       settings != nullptr ? settings->GetVoiceMicrophoneVolume() : 1.0f);
            ownTalkStartTime = -1.0;
        }
    }
    const float microphoneVolume = settings != nullptr ? settings->GetVoiceMicrophoneVolume() : 1.0f;
    std::array<std::int16_t, FrameSamples> frame{};
    std::array<unsigned char, NetworkProtocol::MaximumVoiceFrameBytes> packet{};
    while (talkingOn != 0 && encoder != nullptr)
    {
        {
            std::lock_guard guard(lock);
            if (captured.size() < FrameSamples)
            {
                break;
            }
            std::copy_n(captured.begin(), FrameSamples, frame.begin());
            captured.erase(captured.begin(), captured.begin() + FrameSamples);
        }
        float squares = 0.0f;
        float peak = 0.0f;
        for (const std::int16_t sample : frame)
        {
            squares += static_cast<float>(sample) * static_cast<float>(sample);
            peak = std::max(peak, std::abs(static_cast<float>(sample)));
        }
        const float level = std::sqrt(squares / FrameSamples) / 32768.0f;
        if (level > PauseLevel)
        {
            speechLevel = speechLevel == 0.0f ? level
                                              : speechLevel + (level > speechLevel ? LevelRise : LevelFall) * (level - speechLevel);
            autoGain = std::clamp(TargetLevel / speechLevel, MinimumAutoGain, MaximumAutoGain);
        }
        float frameGain = autoGain * microphoneVolume;
        if (peak * frameGain > PeakSample)
        {
            frameGain = PeakSample / peak;
        }
        for (std::size_t index = 0; index < frame.size(); ++index)
        {
            const float share = static_cast<float>(index + 1) / static_cast<float>(frame.size());
            const float gain = lastFrameGain + (frameGain - lastFrameGain) * share;
            frame[index] = static_cast<std::int16_t>(std::clamp(static_cast<float>(frame[index]) * gain, -32768.0f, 32767.0f));
        }
        lastFrameGain = frameGain;
        const opus_int32 size = opus_encode(encoder, frame.data(), FrameSamples, packet.data(), static_cast<opus_int32>(packet.size()));
        if (size > 0)
        {
            session.SendVoiceFrame(talkingOn, std::span(packet.data(), static_cast<std::size_t>(size)));
        }
    }

    // a caravan voice is a radio; a local one from its truck's side of the camera, muffled from
    // behind, quieter farther away
    const std::optional<Vector3> ownPosition = positionOf(NetworkProtocol::UnassignedPlayerId);
    std::array<float, 16> camera{};
    const bool cameraKnown = EngineGame::GetViewProjection(camera);
    std::lock_guard guard(lock);
    volume = settings != nullptr ? settings->GetVoiceVolume() : 1.0f;
    for (auto& [playerId, speaker] : speakers)
    {
        const bool radio = (speaker.channels & NetworkProtocol::VoiceChannels::Caravan) != 0;
        if (detailedLogs)
        {
            if (speaker.heardTime >= 0.0 && now - speaker.heardTime < SpeakingSeconds)
            {
                if (speaker.talkStartTime < 0.0)
                {
                    speaker.talkStartTime = now;
                    Log::Write("voice chat: player {} talks on the {} channel (gains left {:.2f}, right {:.2f}, "
                               "volume {:.2f})", playerId, radio ? "caravan" : "local", speaker.leftGain,
                               speaker.rightGain, volume);
                }
            }
            else
            {
                speaker.talkStartTime = -1.0;
            }
        }
        if (radio)
        {
            speaker.filter = 1.0f;
            speaker.leftGain = 1.0f;
            speaker.rightGain = 1.0f;
            continue;
        }
        float gain = 1.0f;
        float side = 0.0f;    // -1 left .. 1 right
        float behind = 0.0f;  // 0 beside or in front .. 1 right behind
        if (const std::optional<Vector3> position = positionOf(playerId))
        {
            if (ownPosition && localDistance > 0.0f)
            {
                const float share = std::min((*position - *ownPosition).Length() / localDistance, 1.0f);
                gain = 1.0f - (1.0f - MinimumLocalGain) * share;
            }
            if (cameraKnown)
            {
                // clip x is the camera's right, w its forward (both scaled by the projection)
                const float right = position->x * camera[0] + position->y * camera[4] + position->z * camera[8] + camera[12];
                const float forward = position->x * camera[3] + position->y * camera[7] + position->z * camera[11] + camera[15];
                const float length = std::hypot(right, forward);
                side = length > 0.0f ? right / length : 0.0f;
                behind = length > 0.0f ? std::max(-forward / length, 0.0f) : 0.0f;
            }
        }
        // equal power, raised so that a voice in the middle keeps its whole volume on both sides
        const float angle = (side + 1.0f) * std::numbers::pi_v<float> / 4.0f;
        gain *= 1.0f - (1.0f - BehindGain) * behind;
        speaker.filter = 1.0f - (1.0f - BehindFilter) * behind;
        speaker.leftGain = gain * std::min(std::cos(angle) * std::numbers::sqrt2_v<float>, 1.0f);
        speaker.rightGain = gain * std::min(std::sin(angle) * std::numbers::sqrt2_v<float>, 1.0f);
    }
}

void VoiceChat::Receive(const VoiceFrame& frame, double now)
{
    if (channels == 0 || !devices || !devices->playbackOpen)
    {
        return;
    }
    Speaker* speaker = nullptr;
    {
        std::lock_guard guard(lock);
        speaker = &speakers[frame.playerId];
    }
    if (speaker->decoder == nullptr)
    {
        int error = OPUS_OK;
        speaker->decoder = opus_decoder_create(SampleRate, 1, &error);
        if (speaker->decoder == nullptr)
        {
            Log::Write("voice chat: no Opus decoder for player {} ({})", frame.playerId, error);
            return;
        }
    }
    std::array<std::int16_t, FrameSamples> samples{};
    const auto* data = frame.data.data();
    const auto size = static_cast<opus_int32>(frame.data.size());
    // a frame after a silence starts a new stream: a player that joined again (or another one given its id) counts
    // its frames from the start, and its earlier numbers would drop them as late
    if (speaker->sequenceKnown && now - speaker->heardTime > NewStreamSeconds)
    {
        speaker->sequenceKnown = false;
        opus_decoder_ctl(speaker->decoder, OPUS_RESET_STATE);
    }
    if (speaker->sequenceKnown)
    {
        const std::uint32_t ahead = frame.sequence - speaker->nextSequence;
        if (ahead >= 0x80000000u)
        {
            return;  // late, or twice
        }
        if (ahead > 0 && ahead <= MaximumRebuiltFrames)
        {
            // the lost frames: the last one from this frame's correction data, the others concealed
            for (std::uint32_t lost = 1; lost < ahead; ++lost)
            {
                Queue(*speaker, samples.data(), opus_decode(speaker->decoder, nullptr, 0, samples.data(), FrameSamples, 0));
            }
            Queue(*speaker, samples.data(), opus_decode(speaker->decoder, data, size, samples.data(), FrameSamples, 1));
        }
    }
    speaker->sequenceKnown = true;
    speaker->nextSequence = frame.sequence + 1;
    speaker->channels = frame.channels;
    speaker->heardTime = now;
    Queue(*speaker, samples.data(), opus_decode(speaker->decoder, data, size, samples.data(), FrameSamples, 0));
}

void VoiceChat::Queue(Speaker& speaker, const std::int16_t* samples, int count)
{
    if (count <= 0)
    {
        return;
    }
    std::lock_guard guard(lock);
    speaker.samples.insert(speaker.samples.end(), samples, samples + count);
    constexpr std::size_t MaximumSamples = MaximumBufferedFrames * FrameSamples;
    if (speaker.samples.size() > MaximumSamples)
    {
        speaker.samples.erase(speaker.samples.begin(), speaker.samples.end() - MaximumSamples);
    }
}

std::vector<PlayerId> VoiceChat::GetSpeakingPlayers(double now) const
{
    std::vector<PlayerId> speaking;
    std::lock_guard guard(lock);
    for (const auto& [playerId, speaker] : speakers)
    {
        if (speaker.heardTime >= 0.0 && now - speaker.heardTime < SpeakingSeconds)
        {
            speaking.push_back(playerId);
        }
    }
    return speaking;
}

// miniaudio's playback thread: every voice that has enough buffered, mixed into left and right.
void VoiceChat::OnPlayback(void* user, std::int16_t* output, std::uint32_t frameCount)
{
    auto& chat = *static_cast<VoiceChat*>(user);
    const std::size_t outputSamples = static_cast<std::size_t>(frameCount) * OutputChannels;
    std::fill_n(output, outputSamples, std::int16_t{0});
    if (chat.silent)
    {
        return;
    }
    chat.mix.assign(outputSamples, 0);
    {
        std::lock_guard guard(chat.lock);
        for (auto& [playerId, speaker] : chat.speakers)
        {
            if (!speaker.playing && speaker.samples.size() >= PrebufferFrames * FrameSamples)
            {
                speaker.playing = true;
            }
            if (!speaker.playing)
            {
                continue;
            }
            const float left = speaker.leftGain * chat.volume;
            const float right = speaker.rightGain * chat.volume;
            const std::size_t count = std::min<std::size_t>(frameCount, speaker.samples.size());
            for (std::size_t index = 0; index < count; ++index)
            {
                speaker.filtered += speaker.filter * (static_cast<float>(speaker.samples[index]) - speaker.filtered);
                const float sample = speaker.filtered;
                chat.mix[index * 2] += static_cast<std::int32_t>(sample * left);
                chat.mix[index * 2 + 1] += static_cast<std::int32_t>(sample * right);
            }
            speaker.samples.erase(speaker.samples.begin(), speaker.samples.begin() + static_cast<std::ptrdiff_t>(count));
            speaker.playing = !speaker.samples.empty();
        }
    }
    for (std::size_t index = 0; index < outputSamples; ++index)
    {
        output[index] = static_cast<std::int16_t>(std::clamp<std::int32_t>(chat.mix[index], -32768, 32767));
    }
}

// miniaudio's capture thread: the microphone's samples, kept while a key is held.
void VoiceChat::OnCapture(void* user, const std::int16_t* input, std::uint32_t frameCount)
{
    auto& chat = *static_cast<VoiceChat*>(user);
    if (chat.silent || !chat.capturing || input == nullptr)
    {
        return;
    }
    constexpr std::size_t MaximumSamples = SampleRate;  // a second: the game thread stood still
    std::lock_guard guard(chat.lock);
    chat.captured.insert(chat.captured.end(), input, input + frameCount);
    if (chat.captured.size() > MaximumSamples)
    {
        chat.captured.erase(chat.captured.begin(), chat.captured.end() - MaximumSamples);
    }
}
