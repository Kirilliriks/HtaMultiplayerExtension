// MultiplayerToolsTab.h
//
// The Multiplayer Extension's page in the game's Options ("Extensions" tab, EngineProtocol's
// ExtensionToolsTab): the chat's, the votes', the gate queue's and the voice chat's keys, the
// voice chat's volumes and devices and the HUD's ping, kept per player profile. Esc always closes
// the chat line and keypad Enter always sends it; these can be changed:
//     chat-open      "Open the chat"     T      (an open line types it as its letter)
//     chat-send      "Send a chat line"  Enter
//     vote-agree     "Vote: agree"       F5     (the vote popup, ui/VotePopup)
//     vote-disagree  "Vote: disagree"    F6
//     vote-abstain   "Vote: abstain"     F9
//     gate-queue-cancel "Gate queue: cancel" F10 (the town gate queue popup, ui/GateQueuePopup)
//     voice-local    "Voice: talk nearby"         Caps Lock (held: client/VoiceChat)
//     voice-caravan  "Voice: talk to the caravan" X
// The voice keys' defaults are free in the game's key bindings (V and B, other games' usual
// team voice keys, are its vehicle info and bar). Above the keys, the voice chat's:
//     voice-volume             "Voice: others' volume"     0..20, 10 (tenths: 10 as they speak)
//     voice-microphone-volume  "Voice: microphone volume"  0..20, 10
//     voice-speakers           "Voice: speakers"           System default, or one of the system's
//     voice-microphone         "Voice: microphone"         System default, or one of the system's
// Last, the HUD's and the inventory's:
//     ping-shown               "Ping on the HUD"           on: the player's ping left of the speedometer
//     item-comparator          "Compare items"             on: the item under the mouse beside the truck's
//                                                          (optional/ItemComparator)
// The devices are listed once, when the page is described (the game's start); a choice is kept
// by its place in that list.

#pragma once

#include "settings/ExtensionToolsTab.h"

#include <functional>
#include <string>
#include <vector>

class MultiplayerToolsTab : public ExtensionToolsTab
{
public:
    // The names of this PC's audio devices (microphones: true), for the voice choices (VoiceChat::ListDevices).
    using DeviceLister = std::function<std::vector<std::string>(bool microphones)>;
    explicit MultiplayerToolsTab(DeviceLister listDevices) : listDevices(std::move(listDevices)) {}

    std::string GetTitle() const override { return "^ep_mp_OptionsTitle^"; }
    void Describe(ExtensionSettings& settings) override;

    int GetChatOpenKey() const { return chatOpenKey != nullptr ? chatOpenKey->GetKeyCode() : KeySetting::T; }
    int GetChatSendKey() const { return chatSendKey != nullptr ? chatSendKey->GetKeyCode() : KeySetting::Enter; }

    // DirectInput codes of the vote keys' defaults (free in the game's key bindings)
    static constexpr int DefaultVoteAgreeKey = KeySetting::F5;
    static constexpr int DefaultVoteDisagreeKey = KeySetting::F6;
    static constexpr int DefaultVoteAbstainKey = 0x43;  // DIK_F9
    int GetVoteAgreeKey() const { return voteAgreeKey != nullptr ? voteAgreeKey->GetKeyCode() : DefaultVoteAgreeKey; }
    int GetVoteDisagreeKey() const
    {
        return voteDisagreeKey != nullptr ? voteDisagreeKey->GetKeyCode() : DefaultVoteDisagreeKey;
    }
    int GetVoteAbstainKey() const
    {
        return voteAbstainKey != nullptr ? voteAbstainKey->GetKeyCode() : DefaultVoteAbstainKey;
    }
    static constexpr int DefaultVoiceLocalKey = KeySetting::CapsLock;
    static constexpr int DefaultVoiceCaravanKey = 0x2D;  // DIK_X
    int GetVoiceLocalKey() const { return voiceLocalKey != nullptr ? voiceLocalKey->GetKeyCode() : DefaultVoiceLocalKey; }
    int GetVoiceCaravanKey() const
    {
        return voiceCaravanKey != nullptr ? voiceCaravanKey->GetKeyCode() : DefaultVoiceCaravanKey;
    }
    // the voice chat's volumes (1: as it is) and devices (UTF-8 names; empty: the system's default)
    float GetVoiceVolume() const { return voiceVolume != nullptr ? voiceVolume->Get() / 10.0f : 1.0f; }
    float GetVoiceMicrophoneVolume() const
    {
        return voiceMicrophoneVolume != nullptr ? voiceMicrophoneVolume->Get() / 10.0f : 1.0f;
    }
    std::string GetVoiceSpeakers() const { return GetDevice(voiceSpeakers, speakerNames); }
    std::string GetVoiceMicrophone() const { return GetDevice(voiceMicrophone, microphoneNames); }
    // handler is told when the player chose other speakers or another microphone (null: nobody).
    void SetVoiceDevicesChangedHandler(std::function<void()> handler) { voiceDevicesChanged = std::move(handler); }

    // the player's ping in the line left of the speedometer (ui/SpeedometerLines)
    bool IsPingShown() const { return pingShown == nullptr || pingShown->IsOn(); }
    // the item under the mouse beside the truck's item it would replace (optional/ItemComparator)
    bool IsItemComparatorOn() const { return itemComparator == nullptr || itemComparator->IsOn(); }

    static constexpr int DefaultGateQueueCancelKey = 0x44;  // DIK_F10
    int GetGateQueueCancelKey() const
    {
        return gateQueueCancelKey != nullptr ? gateQueueCancelKey->GetKeyCode() : DefaultGateQueueCancelKey;
    }


private:
    KeySetting* chatOpenKey = nullptr;
    KeySetting* chatSendKey = nullptr;
    KeySetting* voteAgreeKey = nullptr;
    KeySetting* voteDisagreeKey = nullptr;
    KeySetting* voteAbstainKey = nullptr;
    KeySetting* gateQueueCancelKey = nullptr;
    KeySetting* voiceLocalKey = nullptr;
    KeySetting* voiceCaravanKey = nullptr;
    ToggleSetting* pingShown = nullptr;
    ToggleSetting* itemComparator = nullptr;
    SliderSetting* voiceVolume = nullptr;
    SliderSetting* voiceMicrophoneVolume = nullptr;
    ChoiceSetting* voiceSpeakers = nullptr;
    ChoiceSetting* voiceMicrophone = nullptr;
    DeviceLister listDevices;
    std::vector<std::string> speakerNames;     // the choices after "System default", UTF-8
    std::vector<std::string> microphoneNames;
    std::function<void()> voiceDevicesChanged;

    // a device choice's name: the list's (index 0: the system's default, empty)
    static std::string GetDevice(const ChoiceSetting* choice, const std::vector<std::string>& names);
    // "System default", then the names in the game's code page (what its combo box shows)
    static std::vector<std::string> MakeDeviceChoices(const std::vector<std::string>& names);
};
