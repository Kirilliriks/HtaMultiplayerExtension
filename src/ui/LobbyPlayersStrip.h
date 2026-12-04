// LobbyPlayersStrip.h
//
// The players waiting in the lobby, in a row in the lobby window's frame under its status line
// (MultiplayerMenu's lobbyhostwnd.xml, lobbywaitwnd.xml): each player's profile character in the
// game's npc portrait window on the town bar's portrait background, its name centred below
// (ui\lobbyplayercell.xml). Up to three are shown, a little apart, in the middle of the dialog's frame
// however wide its text made it; with more, the dialog's arrows beside them,
// btnPlayersPrev / btnPlayersNext show and
// scroll the row by one player. Only the shown players' models are loaded, and a hidden strip's
// portraits keep none (a level's load keeps only the models its map names).

#pragma once

#include "ui/PlayerCard.h"

#include <cstddef>
#include <filesystem>
#include <vector>

class EngineWindow;

class LobbyPlayersStrip
{
public:
    // cellLayoutFile: relative to the game folder, as the game's own
    void SetCellLayout(std::filesystem::path file) { cellLayoutFile = std::move(file); }

    // Shows the players in the dialog (a lobby window of the current interface); unchanged players
    // are not shown again.
    void Show(EngineWindow* dialog, const std::vector<PlayerCard>& players);
    // The dialog's scroll arrows: -1 one player back, 1 one on.
    void Scroll(int step);
    // The dialog is hidden (null: it is not in the current interface, its windows are gone).
    void Hide(EngineWindow* dialog);

private:
    void Place();

    std::filesystem::path cellLayoutFile;
    EngineWindow* owner = nullptr;      // the dialog the cells are children of
    std::vector<EngineWindow*> cells;   // one per shown place, made as needed
    std::vector<PlayerCard> players;
    std::size_t first = 0;              // the first shown player
    EngineWindow* previous = nullptr;   // the dialog's arrows: in it only while some players do not fit
    EngineWindow* next = nullptr;
};
