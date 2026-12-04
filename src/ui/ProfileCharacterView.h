// ProfileCharacterView.h
//
// Each player profile's character, chosen in the main menu's Change Profile window: under its
// Delete button the character of the profile selected in its list (the profile in use while none
// is selected), in the game's npc portrait window on the town bar's portrait background, idling as
// a bar's npc, and the button Customize character. That opens a window over it (Customize
// character): the game's models (EngineCharacterModels::All) by name in a list, the profile's own
// selected and marked "(Selected)", the picked character large, and under it two selectors with a
// previous and a next arrow (they go round): its pre-designed look, one of the body parts its model
// has in the game's own files (EngineCharacterModels::Designs), and its style, one of the model's
// texture sets. Select keeps the picked character, Exit leaves the profile's. A profile's character
// is kept next to the game's profile.xml, in data\profiles\<profile>\multiplayer-profile.toml:
//
//     [character]
//     model = "r1_man"   # an id of data\models\animmodels.xml
//     skin = 1           # its style: a texture set
//     cfg = 190          # its pre-designed look: the body parts (see EngineCharacters.h)
//
// A profile without the file shows the first character until a character is selected.
//
// The main menu's map loads only the models its own scene uses: a character's model is loaded when
// it is to be shown (EngineGame::LoadAnimatedModels), and a hidden window's portrait keeps none,
// since a level's load keeps only the models its map names.

#pragma once

#include "listeners/EngineListener.h"
#include "tools/EngineProtocolScheduler.h"

#include <filesystem>
#include <string>

class EngineModelWindow;
class EngineWindow;

class ProfileCharacterView : public EngineListener
{
public:
    // Registers the events; false when they are not available (logged). dataDirectory: the
    // extension's folder (ui\).
    bool Start(const std::filesystem::path& dataDirectory, EngineProtocolScheduler& scheduler);

    struct Character
    {
        std::string model;
        int skin = 0;
        int cfg = 0;
    };
    // A profile's character, as its multiplayer-profile.toml keeps it (the first character without one).
    static Character Load(const std::string& profile);

private:

    void OnWindowCreated(const WindowCreatedEvent& event);
    void OnWindowHidden(const WindowHiddenEvent& event);
    EventResult OnWindowCommand(const WindowCommandEvent& event);

    void AddControls(EngineWindow* dialog);
    static EngineWindow* GetShownDialog();   // the Change Profile window while it is shown
    EngineWindow* GetShownSetup() const;     // the Customize character window while it is shown
    static EngineModelWindow* GetPortrait(EngineWindow* window);
    static std::string GetSelectedProfile(EngineWindow* dialog);
    void Refresh();  // the selected profile's character under Delete
    void OpenSetup();
    void RefreshSetup(EngineWindow* setup);  // the picked character in its list, portrait and selectors
    void ShowCharacter(EngineModelWindow* portrait, const Character& shown) const;
    void Pick(int index);  // of EngineCharacterModels::All
    void Select();         // the picked character becomes the profile's
    static int GetModelIndex(const std::string& model);  // -1: not one of EngineCharacterModels::All

    static std::filesystem::path GetFile(const std::string& profile);
    static void Save(const std::string& profile, const Character& character);

    std::filesystem::path layoutFile;       // relative to the game folder, as the game's own
    std::filesystem::path setupLayoutFile;
    EngineProtocolScheduler* scheduler = nullptr;
    EngineProtocolScheduler::Handle refreshTask = 0;
    int setupId = -1;     // the Customize character window in the UI manager
    std::string profile;  // whose character is shown
    Character character;  // the profile's
    Character picked;     // in Customize character, until Select
    int pickedStyles = 1; // the picked model's texture sets
};
