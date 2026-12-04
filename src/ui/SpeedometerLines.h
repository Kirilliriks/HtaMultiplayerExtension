// SpeedometerLines.h
//
// Three lines left of the speedometer, the mirror of the radar's distance lines right of the radar: the radar's
// plates mirrored (ui\speedometerlineswnd.xml), each line a digit window that rests behind the speedometer with
// its plate's edge out and slides out while it shows a number, as the radar's lines do. The first line shows the
// player's ping in milliseconds ("ms" is on its plate, in Cyrillic on a Russian game's), its digits green, yellow or red
// by how much lag it can
// bring, while the Options page's ping-shown is on; the other two
// show nothing yet. The game's countdown of a timed quest (IW_WND_COUNTER, a top window shown while such a quest runs)
// stands in the second line's row: while the lines are there it takes that line's look - its plate, the line's place
// out from behind the speedometer (no slide of its own: it is there while the game has it up), its places where the
// line's digits are - and the line itself steps out of its resting place while the HUD has the countdown
// (HudCounterEvent). The countdown gets the game's own look back when the session ends (RestoreCounter) or a HUD is
// made without lines.
//
// The lines are a child of the HUD, made in each HUD the game makes (a level's load makes the interface again)
// while lines are wanted (a client's game). They are the HUD's last child: the speedometer, an earlier child of
// the HUD, is drawn over them, as the radar's dial is over its lines. The HUD's own switching off and on (a
// cutscene, the in-game menu) takes them with it.

#pragma once

#include "listeners/EngineListener.h"
#include "objects/EngineWindow.h"

#include <array>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class MultiplayerToolsTab;

class SpeedometerLines : public EngineListener
{
public:
    using WantedFunction = std::function<bool()>;

    // Registers the events; false when they are not available (logged). dataDirectory: the extension's folder
    // (ui\); toolsTab: the Options page (null: the defaults); wanted: whether a new HUD gets the lines.
    bool Start(const std::filesystem::path& dataDirectory, const MultiplayerToolsTab* toolsTab, WantedFunction wanted);

    // The ping (seconds; nullopt: not known): the ping line shows it in milliseconds (at most 999), or slides
    // back behind the speedometer while it is not known or not wanted. Once a level tick: only a change does
    // anything.
    void SetPing(std::optional<double> seconds);

    // The quest countdown gets the game's own look back (the session ended: this listener is off while the game is
    // played alone, so a HUD made then does not reach it).
    void RestoreCounter();

    // A session's level loaded: the lines go into the HUD the game has, when it lacks them. A load may keep the HUD
    // the game made while it was played alone, when this listener was off (no WindowCreatedEvent reached it).
    void AddToCurrentHud();

private:
    void OnWindowCreated(const WindowCreatedEvent& event);
    // the lines made in this HUD (wanted or not: without them the countdown gets the game's look back)
    void MakeIn(int newHudId, EngineWindow* newHud);
    void OnHudCounter(const HudCounterEvent& event);
    void SetSecondLineTaken(bool taken);
    // the lines' windows belong to the HUD the game has now
    bool IsCurrent() const;
    void FitCounter();

    // the countdown's own look, kept while it has the second line's
    struct CounterLook
    {
        EngineWindow* counter = nullptr;  // the countdown window it is of
        std::string plate;
        std::vector<std::uint8_t> showAnimation;
        std::vector<std::uint8_t> hideAnimation;
        EngineWindow::Rectangle place;
        std::vector<std::pair<EngineWindow*, EngineWindow::Rectangle>> places;
    };

    std::filesystem::path layoutFile;  // relative to the game folder, as the game's own
    const MultiplayerToolsTab* toolsTab = nullptr;
    WantedFunction wanted;
    int hudId = -1;
    EngineWindow* hud = nullptr;  // the HUD the lines were made in (null: none)
    EngineWindow* frame = nullptr;  // the lines' frame, a child of the HUD
    float secondDigitOffset = 0.0f;  // the second line's first place from the line's left edge
    std::string secondPlate;          // the second line's picture (its layout's backimage)
    std::optional<CounterLook> counterLook;
    bool secondLineTaken = false;  // the second line out of the frame: the shown countdown stands in for it
    std::array<EngineDigitalWindow*, 3> lines{};
    std::optional<int> shownPing;
};
