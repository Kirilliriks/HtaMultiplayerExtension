// VotePopup.cpp

#include "ui/VotePopup.h"

#include "logging/Log.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"
#include "ui/MultiplayerToolsTab.h"

#include <string>
#include <utility>

namespace
{
    constexpr const char* LayoutFile = "votewnd.xml";
    constexpr std::string_view TitleName = "lblVoteTitle";
    constexpr std::string_view CountsName = "lblVoteCounts";
    constexpr std::string_view AgreeName = "btnVoteAgree";
    constexpr std::string_view DisagreeName = "btnVoteDisagree";
    constexpr std::string_view AbstainName = "btnVoteAbstain";
    // the buttons' ids in votewnd.xml (their clicks)
    constexpr int AgreeId = 700061;
    constexpr int DisagreeId = 700062;
    constexpr int AbstainId = 700063;

    std::string FormatReason(const SharedVote& vote)
    {
        const std::string first = vote.reasonArguments.size() > 0 ? vote.reasonArguments[0] : std::string();
        const std::string second = vote.reasonArguments.size() > 1 ? vote.reasonArguments[1] : std::string();
        return EngineTexts::Format(vote.reasonTextId, {first, second});
    }

    const char* GetTitleId(VoteResult result)
    {
        switch (result)
        {
        case VoteResult::Passed:
            return "ep_mp_VotePassed";
        case VoteResult::Failed:
            return "ep_mp_VoteFailed";
        case VoteResult::Cancelled:
            return "ep_mp_VoteCancelled";
        case VoteResult::Open:
            break;
        }
        return "ep_mp_VoteTitle";
    }
}

bool VotePopup::Start(const std::filesystem::path& dataDirectory, const MultiplayerToolsTab* newKeys,
                      CastAction newCast, EngineProtocolScheduler& newScheduler)
{
    keys = newKeys;
    scheduler = &newScheduler;
    cast = std::move(newCast);
    SetLayout(dataDirectory, LayoutFile, "votes");
    const bool keyboard = RegisterListener<&VotePopup::OnKeyboardInput>();
    const bool buttons = RegisterListener<&VotePopup::OnWindowCommand>();
    if (!RegisterListener<&VotePopup::OnWindowToFront>())
    {
        Log::Write("votes: a window brought to the front later may cover the popup (the event is not available)");
    }
    if (!RegisterListener<&VotePopup::OnWindowHidden>())
    {
        Log::Write("votes: the popup stays hidden when the game hides it (the window hidden event is not available)");
    }
    if (!keyboard)
    {
        Log::Write("votes: no vote keys (the keyboard event is not available): the popup's buttons only");
    }
    if (!buttons)
    {
        Log::Write("votes: the popup's buttons do nothing (the window command event is not available)");
    }
    return keyboard;
}

void VotePopup::SetAvailable(bool newAvailable)
{
    if (newAvailable == available)
    {
        return;
    }
    available = newAvailable;
    Refresh();
}

void VotePopup::SetVotes(std::vector<SharedVote> newVotes)
{
    if (newVotes == votes)
    {
        return;
    }
    votes = std::move(newVotes);
    Refresh();
}

void VotePopup::SetAgreeKeyName(std::string reasonTextId, std::string keyName)
{
    agreeKeyNames[std::move(reasonTextId)] = std::move(keyName);
    Refresh();
}

int VotePopup::GetAgreeKey() const
{
    return keys != nullptr ? keys->GetVoteAgreeKey() : MultiplayerToolsTab::DefaultVoteAgreeKey;
}

int VotePopup::GetDisagreeKey() const
{
    return keys != nullptr ? keys->GetVoteDisagreeKey() : MultiplayerToolsTab::DefaultVoteDisagreeKey;
}

int VotePopup::GetAbstainKey() const
{
    return keys != nullptr ? keys->GetVoteAbstainKey() : MultiplayerToolsTab::DefaultVoteAbstainKey;
}

// The newest open vote, else the newest one that ended (shown a moment with its result).
const SharedVote* VotePopup::GetShownVote() const
{
    for (auto vote = votes.rbegin(); vote != votes.rend(); ++vote)
    {
        if (vote->result == VoteResult::Open)
        {
            return &*vote;
        }
    }
    return votes.empty() ? nullptr : &votes.back();
}

EventResult VotePopup::OnKeyboardInput(const KeyboardInputEvent& event)
{
    if (event.pressed == 0 || !shown || event.keyCode == KeySetting::None)
    {
        return EventResult::Continue;  // releases go on: nothing held stays on
    }
    const SharedVote* const vote = GetShownVote();
    if (vote == nullptr || vote->result != VoteResult::Open)
    {
        return EventResult::Continue;
    }
    VoteChoice choice = VoteChoice::None;
    if (event.keyCode == GetAgreeKey())
    {
        choice = VoteChoice::Agree;
    }
    else if (event.keyCode == GetDisagreeKey())
    {
        choice = VoteChoice::Disagree;
    }
    else if (event.keyCode == GetAbstainKey())
    {
        choice = VoteChoice::Abstain;
    }
    else
    {
        return EventResult::Continue;
    }
    Choose(choice);
    return EventResult::Block;
}

EventResult VotePopup::OnWindowCommand(const WindowCommandEvent& event)
{
    if (!shown || window == nullptr || event.window != window || event.commandType != EngineWindow::ClickedCommand)
    {
        return EventResult::Continue;
    }
    switch (event.commandId)
    {
    case AgreeId:
        Choose(VoteChoice::Agree);
        break;
    case DisagreeId:
        Choose(VoteChoice::Disagree);
        break;
    case AbstainId:
        Choose(VoteChoice::Abstain);
        break;
    default:
        return EventResult::Continue;
    }
    // the mouse's release lets a pressed button go: the own choice's is pressed again after it
    if (scheduler != nullptr)
    {
        scheduler->RunNextFrame([this] { Refresh(); });
    }
    return EventResult::Block;
}

void VotePopup::Choose(VoteChoice choice)
{
    const SharedVote* const vote = GetShownVote();
    if (vote == nullptr || vote->result != VoteResult::Open || vote->ownChoice == choice || !cast)
    {
        return;
    }
    cast(vote->id, choice);
}

// The window as the votes and the availability have it: hidden, or the shown vote's texts and
// buttons (the own choice's stays pressed; all greyed once it ended).
void VotePopup::Refresh()
{
    const SharedVote* const vote = GetShownVote();
    if (!available || vote == nullptr)
    {
        if (vote != nullptr && !shown)
        {
            Log::Write("votes: vote {} not shown: no level is played here", vote->id);
        }
        Hide();
        return;
    }
    if (GetWindow() == nullptr)
    {
        return;
    }
    if (EngineWindow* const title = window->FindChild(TitleName))
    {
        title->SetText(EngineTexts::Format(GetTitleId(vote->result), {FormatReason(*vote)}));
    }
    if (EngineWindow* const counts = window->FindChild(CountsName))
    {
        counts->SetText(EngineTexts::Format("ep_mp_VoteCounts", {std::to_string(vote->agree),
                                                                 std::to_string(vote->disagree)}));
    }
    const bool open = vote->result == VoteResult::Open;
    const auto keyName = [](int keyCode)
    { return keyCode != KeySetting::None ? std::string(KeySetting::GetKeyName(keyCode)) : std::string(); };
    const auto setButton = [this, vote, open](std::string_view name, const char* textId, const std::string& key,
                                              VoteChoice choice)
    {
        if (EngineWindow* const button = window->FindChild(name))
        {
            const std::string text = EngineTexts::Get(textId);
            button->SetText(!key.empty() ? text + " (" + key + ")" : text);
            button->SetEnabled(open);
            button->SetPressed(vote->ownChoice == choice);  // a disabled button's look wins over it
        }
    };
    const auto agreeKey = agreeKeyNames.find(vote->reasonTextId);
    setButton(AgreeName, "ep_mp_VoteAgree", agreeKey != agreeKeyNames.end() ? agreeKey->second : keyName(GetAgreeKey()),
              VoteChoice::Agree);
    setButton(DisagreeName, "ep_mp_VoteDisagree", keyName(GetDisagreeKey()), VoteChoice::Disagree);
    setButton(AbstainName, "ep_mp_VoteAbstain", keyName(GetAbstainKey()), VoteChoice::Abstain);
    fit.Apply(window);
    const bool wasShown = shown;
    ShowInFront();
    if (!wasShown)
    {
        const EngineWindow* const parent = window->GetParent();
        Log::Write("votes: popup shown (vote {}), under '{}'{}", vote->id,
                   parent != nullptr ? std::string(parent->GetName()) : std::string("no parent"),
                   EngineUserInterface::IsWindowShown(windowId) ? "" : ", but the game shows it as hidden");
    }
}

// A window the engine brings to the front after the popup (the game's view among the top windows
// at a cutscene's end) would lie over it.
void VotePopup::OnWindowToFront(const WindowToFrontEvent& event)
{
    if (event.window != static_cast<void*>(window))
    {
        BringToFront();
    }
}

// Shown again in the next frame while a vote is still there.
void VotePopup::OnWindowHidden(const WindowHiddenEvent& event)
{
    if (WasHiddenByGame(event.windowId) && scheduler != nullptr && !scheduler->IsScheduled(showAgainTask))
    {
        showAgainTask = scheduler->RunNextFrame([this] { Refresh(); });
    }
}
