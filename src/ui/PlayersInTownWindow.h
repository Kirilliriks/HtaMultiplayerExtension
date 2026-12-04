// PlayersInTownWindow.h
//
// The players in the player's town, as the town's bar shows its people: while the in-game panel is
// open in a town, a column on the panel's left - the mirror of the bar's column - lists every player
// whose truck is in this town (the own one too; the host tells who is in which town) with the
// player's profile character in the game's npc portrait window and the player's name on a button.
// The column is three children of the panel, back to front: a frame - the town window's right column
// mirrored, with the title - that stands still; the list, which slides in and out as the bar's list
// does (its layout's animations, played as the panel gains and loses it); and the frame's border, so
// the list slides under the border and over the frame's background. The frame and the border stay
// while the panel is open in a town: the panel's other pages open in front of them. The list comes
// with the window of the town's own page, of the pages with the town's people (its bar, its additional
// building) as the game shows it; the panel's other pages (the inventory and market, the journal, the
// map, the quest log, the workshop) and the panel's hiding hide it. Nothing of it shows during a
// cutscene (a town's entry opens the town's page before its cutscene ends).
//
// The rows are the bar's npc rows (data\if\dialogs\bardlg.xml's patterns at their places), 110 apart
// as the bar's are on the screen; up to five (as many as fit the column). A name button is the
// bar's: another player's click goes to the action function (the actions with that player); the
// own name's is disabled. A hidden column's portraits keep no model (a level's load keeps only the
// models its map names).

#pragma once

#include "listeners/EngineListener.h"
#include "ui/PlayerCard.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

class EngineWindow;

class PlayersInTownWindow : public EngineListener
{
public:
    using Player = PlayerCard;

    // inTown: whether the player's truck is in a town; players: the players in that town.
    using InTownFunction = std::function<bool()>;
    using PlayersFunction = std::function<std::vector<Player>()>;
    using OwnPlayerFunction = std::function<PlayerId()>;
    using ActionFunction = std::function<void(PlayerId playerId)>;

    // Registers the events; false when they are not available (logged). dataDirectory: the
    // extension's folder (ui\); wanted: whether a new in-game panel gets the frame (a client's co-op game; a
    // game played alone keeps its panel as the game makes it); ownPlayer: this game's player (its name
    // is no button); action: a click on another player's name.
    bool Start(const std::filesystem::path& dataDirectory, InTownFunction wanted, InTownFunction inTown,
               InTownFunction talkOpen, PlayersFunction players, OwnPlayerFunction ownPlayer, ActionFunction action);

    // The players in the town or their names or characters changed, or the truck entered or left a
    // town: the column shown or hidden, filled again.
    void Refresh();

    // A level was loaded: a cinematic the unload cut off (the main menu's scene has one) ends without its event.
    void ForgetCinematic() { cinematicPlaying = false; }

    // A session's level loaded: the frame goes into the in-game panel the game has, when it lacks it. A load may keep
    // the panel the game made while it was played alone, when this listener was off (no WindowCreatedEvent reached it).
    void AddToCurrentPanel();

private:
    void OnWindowCreated(const WindowCreatedEvent& event);
    void OnWindowShown(const WindowShownEvent& event);
    void OnWindowHidden(const WindowHiddenEvent& event);
    EventResult OnWindowCommand(const WindowCommandEvent& event);
    void OnWindowToFront(const WindowToFrontEvent& event);
    void OnMotherPanelPage(const MotherPanelPageEvent& event);
    void OnCinematic(const CinematicEvent& event);

    void AddToPanel(EngineWindow* panel);
    // Whether the panel the frame was added to is still the game's. The game deletes it with the interface (a level's
    // load; the main menu has none) and the frame, the border and the rows with it: when it is gone, they are
    // forgotten (Forget) before anything touches them.
    bool HasPanel();
    void Forget();
    // shown with the panel open in a town on one of these pages (the panel's page, -1: hidden)
    void Update(int panelPage);
    void Show();
    void Hide();
    void Fill();
    void ShowAt(EngineWindow* window, bool shown, float x, float y) const;

    // the list window of the current panel, null when it cannot be made
    EngineWindow* GetList();

    std::filesystem::path frameLayoutFile;  // relative to the game folder, as the game's own
    std::filesystem::path borderLayoutFile;
    std::filesystem::path listLayoutFile;
    std::filesystem::path rowLayoutFile;
    InTownFunction wanted;
    InTownFunction inTown;
    InTownFunction talkOpen;
    PlayersFunction players;
    OwnPlayerFunction ownPlayer;
    ActionFunction action;
    EngineWindow* panel = nullptr;   // the in-game panel the frame was added to (null: none)
    // the frame: in the panel (its child: it comes and goes with it); at its place while the panel is
    // open in a town, off it otherwise
    EngineWindow* frame = nullptr;
    EngineWindow* border = nullptr;  // as the frame, in front of the list
    float frameX = 0.0f, frameY = 0.0f;
    EngineWindow* list = nullptr;    // the rows' parent, in the panel while it shows or slides out
    bool listFailed = false;
    bool cinematicPlaying = false;   // between a cinematic's start and its end or skip
    std::vector<EngineWindow*> rows;     // the list's, made as needed
    float firstRowY = 0.0f;              // where the row's layout puts the first one
    std::vector<PlayerId> rowPlayers;    // whose each shown row is
    bool shown = false;
    bool frameShown = false;         // the frame and its border, on the panel
};
