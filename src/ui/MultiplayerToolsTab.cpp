// MultiplayerToolsTab.cpp

#include "ui/MultiplayerToolsTab.h"

#include <windows.h>

void MultiplayerToolsTab::Describe(ExtensionSettings& settings)
{
    chatOpenKey = &settings.AddKey("chat-open", "^ep_mp_OptionChatOpen^", KeySetting::T);
    chatSendKey = &settings.AddKey("chat-send", "^ep_mp_OptionChatSend^", KeySetting::Enter);
    voteAgreeKey = &settings.AddKey("vote-agree", "^ep_mp_OptionVoteAgree^", DefaultVoteAgreeKey);
    voteDisagreeKey = &settings.AddKey("vote-disagree", "^ep_mp_OptionVoteDisagree^", DefaultVoteDisagreeKey);
    voteAbstainKey = &settings.AddKey("vote-abstain", "^ep_mp_OptionVoteAbstain^", DefaultVoteAbstainKey);
    gateQueueCancelKey = &settings.AddKey("gate-queue-cancel", "^ep_mp_OptionGateQueueCancel^", DefaultGateQueueCancelKey);
    voiceVolume = &settings.AddSlider("voice-volume", "^ep_mp_OptionVoiceVolume^", 0, 20, 10);
    voiceMicrophoneVolume = &settings.AddSlider("voice-microphone-volume", "^ep_mp_OptionVoiceMicrophoneVolume^", 0, 20, 10);
    speakerNames = listDevices ? listDevices(false) : std::vector<std::string>();
    microphoneNames = listDevices ? listDevices(true) : std::vector<std::string>();
    voiceSpeakers = &settings.AddChoice("voice-speakers", "^ep_mp_OptionVoiceSpeakers^", MakeDeviceChoices(speakerNames), 0);
    voiceMicrophone = &settings.AddChoice("voice-microphone", "^ep_mp_OptionVoiceMicrophone^", MakeDeviceChoices(microphoneNames), 0);
    const auto devicesChanged = [this](int) {
        if (voiceDevicesChanged)
        {
            voiceDevicesChanged();
        }
    };
    voiceSpeakers->OnChanged(devicesChanged);
    voiceMicrophone->OnChanged(devicesChanged);
    voiceLocalKey = &settings.AddKey("voice-local", "^ep_mp_OptionVoiceLocal^", DefaultVoiceLocalKey);
    voiceCaravanKey = &settings.AddKey("voice-caravan", "^ep_mp_OptionVoiceCaravan^", DefaultVoiceCaravanKey);
    pingShown = &settings.AddToggle("ping-shown", "^ep_mp_OptionPingShown^", true);
    itemComparator = &settings.AddToggle("item-comparator", "^ep_mp_OptionItemComparator^", true);
}

std::string MultiplayerToolsTab::GetDevice(const ChoiceSetting* choice, const std::vector<std::string>& names)
{
    const int index = choice != nullptr ? choice->GetIndex() : 0;
    // shortcut: kept by its place in the list of the game's start, so a device added or removed
    // since the choice may move it to another one; keep the name in the profile once settings
    // hold text
    return index >= 1 && index <= static_cast<int>(names.size()) ? names[static_cast<std::size_t>(index - 1)]
                                                                  : std::string();
}

std::vector<std::string> MultiplayerToolsTab::MakeDeviceChoices(const std::vector<std::string>& names)
{
    std::vector<std::string> choices{"^ep_mp_OptionVoiceDeviceDefault^"};
    for (const std::string& name : names)
    {
        std::wstring wide(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
        std::string shown(static_cast<std::size_t>(WideCharToMultiByte(CP_ACP, 0, wide.c_str(), -1, nullptr, 0, nullptr, nullptr)), '\0');
        WideCharToMultiByte(CP_ACP, 0, wide.c_str(), -1, shown.data(), static_cast<int>(shown.size()), nullptr, nullptr);
        shown.resize(shown.empty() ? 0 : shown.size() - 1);  // without the terminating zero
        choices.push_back(shown);
    }
    return choices;
}
