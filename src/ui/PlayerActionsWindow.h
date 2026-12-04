// PlayerActionsWindow.h
//
// The actions with a player (ui\playeractionswnd.xml): the player's profile character and name, a button per action
// (ui\playeractionrow.xml each, below the ones before; the window grows for them, up to the screen's height) and
// Close. What it offers is the mod's triggers file's: a script opens it and adds its buttons (ui/PlayerActions), and a
// button's click closes it and runs the button's trigger for the window's player.

#pragma once

#include "network/packets/PacketBase.h"
#include "objects/EngineWindow.h"
#include "ui/ModalDialog.h"
#include "ui/PlayerCard.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

class PlayerActionsWindow : public ModalDialog
{
public:
    // A player of the session as the window shows one (nothing: not in it).
    using CardFunction = std::function<std::optional<PlayerCard>(PlayerId playerId)>;
    // A button's click: its trigger, the window's player.
    using ActionFunction = std::function<void(const std::string& trigger, PlayerId playerId)>;

    PlayerActionsWindow() : ModalDialog("playeractionswnd.xml") {}

    void SetFunctions(CardFunction newCards, ActionFunction newAction);
    // Opens it for that player, without buttons yet; nothing when the player is not in the session (logged).
    void OpenFor(PlayerId playerId);
    // caption: the button's text ("^id^": the mod's text of id)
    void AddButton(std::string trigger, std::string caption);
    PlayerId GetPlayer() const { return player; }

    bool OnClick(const EngineWindow* sender, int commandId) override;

protected:
    void OnCreated() override;
    void Fill() override;

private:
    struct Button
    {
        std::string trigger;
        std::string caption;
    };
    struct Placed
    {
        EngineWindow* window = nullptr;
        std::string name;
        EngineWindow::Rectangle rectangle;
    };

    CardFunction cards;
    ActionFunction action;
    PlayerId player = NetworkProtocol::UnassignedPlayerId;
    std::vector<Button> buttons;
    std::vector<EngineWindow*> rows;         // one per button shown, made as needed
    std::vector<Placed> layout;              // the window's own children at their layout's places
    EngineModelWindow* portrait = nullptr;
};
