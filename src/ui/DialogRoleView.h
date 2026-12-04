// DialogRoleView.h
//
// The player's part in a talk with an npc that its story walker shares, shown in the talk window:
// the story teller picks the replies; a listener's window follows the story teller's picks. A
// label at the bottom of the npc text box (ui\dialogrolewnd.xml, a child of the conversation
// window, over the text box, filled with the text screen's grey) says it in the player's own texts:
//
//     You are the Storyteller - select the answer
//     You are a Listener - Alice selects the answer
//     This is Your personal dialogue          (a job talk, or a story talk with nobody else in
//                                             the walker: nobody else sees it)
//
// "Storyteller", "Your" and the story teller's name in the colour of a reply line under the mouse
// (the colour a listener's window shows the story teller's mouse in), "Listener" in grey.
//
// The role comes from the role function (DialogsManager) when the npc says a line
// (DialogMessageChangedEvent: the text box and the replies are new). Without a role (no shared
// talk, a game of its own) the label is empty.

#pragma once

#include "listeners/EngineListener.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

class EngineWindow;

class DialogRoleView : public EngineListener
{
public:
    enum class Role
    {
        None,         // no talk the walker shares
        StoryTeller,  // this player picks the replies
        Listener,     // another member picks them (storyTellerName)
        Personal,     // its own talk nobody else sees (a job talk)
    };

    struct State
    {
        Role role = Role::None;
        std::string storyTellerName;  // Listener: the player who picks
    };

    using RoleFunction = std::function<State()>;

    // Registers the event; false when it is not available (logged). dataDirectory: the
    // extension's folder (ui\).
    bool Start(const std::filesystem::path& dataDirectory, RoleFunction role);

private:
    void OnDialogMessageChanged(const DialogMessageChangedEvent& event);

    // The label in the conversation window, made when first needed (null: none, or it failed).
    EngineWindow* GetLabel(EngineWindow* textWindow, bool create);
    static std::string GetText(const State& state, std::uint32_t textColor);

    std::filesystem::path layoutFile;  // relative to the game folder, as the game's own
    RoleFunction role;
    bool labelFailed = false;  // the label's layout could not be opened (logged once)
};
