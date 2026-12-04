// ProfileCharacterView.cpp

#include "configuration/WholeFile.h"
#include "tools/PathText.h"
#include "ui/ProfileCharacterView.h"

#include "ui/PlayerCard.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"
#include "ui/LayoutWindow.h"

#include <toml++/toml.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string_view>
#include <vector>

namespace
{
    constexpr const char* LayoutFile = "profilecharacterwnd.xml";
    constexpr const char* SetupLayoutFile = "charactersetupwnd.xml";
    constexpr std::string_view ControlsName = "MultiplayerExtensionProfileCharacter";
    constexpr std::string_view PortraitName = "wndCharacterModel";
    constexpr std::string_view SetupPortraitName = "wndSetupModel";
    constexpr std::string_view CharactersName = "lstCharacters";
    constexpr std::string_view DesignName = "lblDesign";
    constexpr std::string_view PreviousDesignName = "btnDesignPrev";
    constexpr std::string_view NextDesignName = "btnDesignNext";
    constexpr std::string_view StyleName = "lblStyle";
    constexpr std::string_view PreviousStyleName = "btnStylePrev";
    constexpr std::string_view NextStyleName = "btnStyleNext";
    constexpr int SetupId = 700081;
    constexpr int PreviousDesignId = 700092;
    constexpr int NextDesignId = 700093;
    constexpr int PreviousStyleId = 700094;
    constexpr int NextStyleId = 700095;
    constexpr int SelectId = 2;  // a ModalWnd closes itself on 1 .. 3: Select (2) and Exit (1) close it
    constexpr const char* FileName = "multiplayer-profile.toml";

    int GetDialogId()
    {
        return EngineUserInterface::GetWindowId(EngineWindows::ChangeProfileName);
    }

    int Wrapped(int index, int count)
    {
        return count > 0 ? (index % count + count) % count : 0;
    }

    std::vector<int> GetDesigns(std::string_view model)
    {
        std::vector<int> cfgs;
        for (const EngineCharacterDesign& design : EngineCharacterModels::Designs)
        {
            if (model == design.model)
            {
                cfgs.push_back(design.cfg);
            }
        }
        return cfgs;
    }

    // A selector's line: "Pre-designed 2 of 3", its arrows only with something to go to.
    void ShowSelector(EngineWindow* setup, std::string_view label, std::string_view previous, std::string_view next,
                      int index, int count, const char* textId, const char* oneTextId)
    {
        if (EngineWindow* const window = setup->FindChild(label))
        {
            window->SetText(count > 1 ? EngineTexts::Format(textId, {std::to_string(index + 1), std::to_string(count)})
                                      : EngineTexts::Get(oneTextId));
        }
        for (const std::string_view arrow : {previous, next})
        {
            if (EngineWindow* const button = setup->FindChild(arrow))
            {
                button->SetEnabled(count > 1);
            }
        }
    }

    // a character's name in the player's language (ep_mp_ProfileCharacter_<model>), else its id
    std::string GetCharacterName(std::string_view model)
    {
        const std::string id = "ep_mp_ProfileCharacter_" + std::string(model);
        const std::string name = EngineTexts::Get(id);
        return name.empty() || name == id ? std::string(model) : name;
    }
}

bool ProfileCharacterView::Start(const std::filesystem::path& dataDirectory, EngineProtocolScheduler& newScheduler)
{
    scheduler = &newScheduler;
    layoutFile = LayoutPath(dataDirectory, LayoutFile);
    setupLayoutFile = LayoutPath(dataDirectory, SetupLayoutFile);
    if (!RegisterListener<&ProfileCharacterView::OnWindowCreated>() ||
        !RegisterListener<&ProfileCharacterView::OnWindowHidden>() ||
        !RegisterListener<&ProfileCharacterView::OnWindowCommand>())
    {
        Log::Write("profiles: no character in the Change Profile window (the window events are not available)");
        UnregisterListeners();
        return false;
    }
    return true;
}

void ProfileCharacterView::OnWindowCreated(const WindowCreatedEvent& event)
{
    if (event.windowId >= 0 && event.windowId == GetDialogId())
    {
        AddControls(static_cast<EngineWindow*>(event.window));
    }
}

// A hidden window's portrait keeps no model: a level's load keeps only the models its map names and
// would free the character it shows. A window over the Change Profile window closed: Customize
// character (its Select), or the game's Create and Delete, which fill the list again (the selection
// may be another profile then, without a command of the list).
void ProfileCharacterView::OnWindowHidden(const WindowHiddenEvent& event)
{
    if (EngineUserInterface::IsWindowShown(event.windowId))
    {
        return;
    }
    if (event.windowId == GetDialogId() || (setupId >= 0 && event.windowId == setupId))
    {
        EngineWindow* const window = EngineUserInterface::GetWindow(event.windowId);
        EngineWindow* const holder = event.windowId == setupId ? window : window != nullptr ? window->FindChild(ControlsName) : nullptr;
        if (EngineModelWindow* const portrait = GetPortrait(holder))
        {
            portrait->ShowCharacter("", 0, 0);
        }
    }
    if (event.windowId != GetDialogId() && GetShownDialog() != nullptr && scheduler != nullptr &&
        !scheduler->IsScheduled(refreshTask))
    {
        refreshTask = scheduler->RunNextFrame([this] { Refresh(); });
    }
}

EventResult ProfileCharacterView::OnWindowCommand(const WindowCommandEvent& event)
{
    const auto* const window = static_cast<const EngineWindow*>(event.window);
    auto* const sender = static_cast<EngineWindow*>(event.sender);
    if (window == nullptr || sender == nullptr)
    {
        return EventResult::Continue;
    }
    const bool clicked = event.commandType == EngineWindow::ClickedCommand;
    const bool selectionChanged = event.commandType == EngineListBoxWindow::SelectionChangedCommand;
    if (selectionChanged && window->GetWindowId() == GetDialogId() &&
        sender->GetName() == EngineWindows::ChangeProfileListName)
    {
        Refresh();
        return EventResult::Continue;
    }
    if (clicked && event.commandId == SetupId && window->GetName() == ControlsName)
    {
        OpenSetup();
        return EventResult::Block;
    }
    if (setupId < 0 || window->GetWindowId() != setupId)
    {
        return EventResult::Continue;
    }
    if (selectionChanged && sender->GetName() == CharactersName)
    {
        const auto* const list = sender->As<EngineListBoxWindow>();
        const int chosen = list != nullptr ? list->GetSelection() : -1;
        if (chosen >= 0 && chosen != GetModelIndex(picked.model))
        {
            Pick(chosen);
        }
        return EventResult::Continue;
    }
    if (clicked && (event.commandId == PreviousDesignId || event.commandId == NextDesignId))
    {
        const std::vector<int> designs = GetDesigns(picked.model);
        const auto found = std::ranges::find(designs, picked.cfg);
        const int index = found != designs.end() ? static_cast<int>(found - designs.begin()) : 0;
        if (!designs.empty())
        {
            picked.cfg = designs[Wrapped(index + (event.commandId == NextDesignId ? 1 : -1), static_cast<int>(designs.size()))];
        }
        RefreshSetup(GetShownSetup());
        return EventResult::Block;
    }
    if (clicked && (event.commandId == PreviousStyleId || event.commandId == NextStyleId))
    {
        picked.skin = Wrapped(picked.skin + (event.commandId == NextStyleId ? 1 : -1), pickedStyles);
        RefreshSetup(GetShownSetup());
        return EventResult::Block;
    }
    if (clicked && event.commandId == SelectId)
    {
        Select();  // the window then closes itself
    }
    return EventResult::Continue;
}

// Below Delete, in line with Delete's frame (which is as much wider than the button as the
// layout's top Node is); the game's npc portrait window from the layout's pattern, as a bar's npc
// button makes its own.
void ProfileCharacterView::AddControls(EngineWindow* dialog)
{
    if (dialog == nullptr || dialog->FindChild(ControlsName) != nullptr)
    {
        return;
    }
    const EngineWindow* const deleteButton = dialog->FindChild(EngineWindows::ChangeProfileDeleteName);
    if (deleteButton == nullptr)
    {
        Log::Write("profiles: the Change Profile window has no Delete button: no character shown");
        return;
    }
    EngineWindow* const controls = EngineUserInterface::CreateWindowFromLayout(EngineClasses::Window, layoutFile);
    // added last, it would be drawn under the window's background
    if (controls == nullptr || !dialog->AddChild(controls) || !dialog->MoveChildToFront(controls))
    {
        Log::Write("profiles: the character controls were not added ({})", PathText(layoutFile));
        return;
    }
    const EngineWindow::Rectangle below = deleteButton->GetRectangle();
    const float inset = (controls->GetRectangle().width - below.width) * 0.5f;
    controls->SetPosition(below.x - inset, below.y + below.height + inset * 3.0f);
    EngineModelWindow::CreateFromPattern(controls->FindChild(PortraitName));
    Log::Write("profiles: character controls added to the Change Profile window (portrait {})",
               GetPortrait(controls) != nullptr);
}

EngineWindow* ProfileCharacterView::GetShownDialog()
{
    const int dialogId = GetDialogId();
    return dialogId >= 0 && EngineUserInterface::IsWindowShown(dialogId) ? EngineUserInterface::GetWindow(dialogId)
                                                                          : nullptr;
}

EngineWindow* ProfileCharacterView::GetShownSetup() const
{
    return setupId >= 0 && EngineUserInterface::IsWindowShown(setupId) ? EngineUserInterface::GetWindow(setupId)
                                                                       : nullptr;
}

// The portrait window has its pattern's name and lies in front of it: the first of the name.
EngineModelWindow* ProfileCharacterView::GetPortrait(EngineWindow* window)
{
    if (window == nullptr)
    {
        return nullptr;
    }
    EngineModelWindow* const portrait = window->FindChildAs<EngineModelWindow>(PortraitName);
    return portrait != nullptr ? portrait : window->FindChildAs<EngineModelWindow>(SetupPortraitName);
}

std::string ProfileCharacterView::GetSelectedProfile(EngineWindow* dialog)
{
    EngineListBoxWindow* const list =
        dialog != nullptr ? dialog->FindChildAs<EngineListBoxWindow>(EngineWindows::ChangeProfileListName) : nullptr;
    const int selection = list != nullptr ? list->GetSelection() : -1;
    return selection >= 0 ? std::string(list->GetItemText(selection)) : EngineGame::GetProfileName();
}

void ProfileCharacterView::Refresh()
{
    EngineWindow* const dialog = GetShownDialog();
    if (dialog == nullptr)
    {
        return;
    }
    profile = GetSelectedProfile(dialog);
    character = Load(profile);
    ShowCharacter(GetPortrait(dialog->FindChild(ControlsName)), character);
}

// The list names every character, the profile's marked; it and the portrait start at the profile's.
void ProfileCharacterView::OpenSetup()
{
    Refresh();
    EngineWindow* setup = setupId >= 0 ? EngineUserInterface::GetWindow(setupId) : nullptr;
    if (setup == nullptr)
    {
        setup = EngineUserInterface::CreateWindowFromLayout(EngineClasses::ModalWindow, setupLayoutFile);
        setupId = setup != nullptr ? EngineUserInterface::AddWindow(setup) : -1;
        if (setupId < 0)
        {
            Log::Write("profiles: the Customize character window could not be made ({})", PathText(setupLayoutFile));
            return;
        }
        EngineModelWindow::CreateFromPattern(setup->FindChild(SetupPortraitName));
    }
    if (EngineListBoxWindow* const list = setup->FindChildAs<EngineListBoxWindow>(CharactersName))
    {
        list->Clear();
        for (const char* const model : EngineCharacterModels::All)
        {
            const std::string name = GetCharacterName(model);
            list->AddItem(model == character.model ? EngineTexts::Format("ep_mp_CharacterSetupSelected", {name}) : name);
        }
    }
    picked = character;
    // before the show: a modal window's ShowWindow returns once it is closed again
    RefreshSetup(setup);
    EngineUserInterface::ShowWindow(setupId);
}

// The list shows the picked character's model (its selection made here is ignored as a pick:
// OnWindowCommand takes only another one), the portrait the character, the selectors its pre-designed
// look and its style.
void ProfileCharacterView::RefreshSetup(EngineWindow* setup)
{
    if (setup == nullptr)
    {
        return;
    }
    if (EngineListBoxWindow* const list = setup->FindChildAs<EngineListBoxWindow>(CharactersName))
    {
        list->Select(GetModelIndex(picked.model));
    }
    EngineModelWindow* const portrait = GetPortrait(setup);
    ShowCharacter(portrait, picked);
    pickedStyles = portrait != nullptr ? std::max(1, portrait->GetTextureSetCount()) : 1;
    if (picked.skin >= pickedStyles)
    {
        picked.skin = 0;
        ShowCharacter(portrait, picked);
    }
    const std::vector<int> designs = GetDesigns(picked.model);
    const auto found = std::ranges::find(designs, picked.cfg);
    ShowSelector(setup, DesignName, PreviousDesignName, NextDesignName,
                 found != designs.end() ? static_cast<int>(found - designs.begin()) : 0, static_cast<int>(designs.size()),
                 "ep_mp_CharacterSetupDesign", "ep_mp_CharacterSetupOneDesign");
    ShowSelector(setup, StyleName, PreviousStyleName, NextStyleName, picked.skin, pickedStyles,
                 "ep_mp_CharacterSetupStyle", "ep_mp_CharacterSetupOneStyle");
}

// The main menu's map loads only the models its own scene uses, a level's only its own: the shown
// character's model is loaded first, when it is not.
void ProfileCharacterView::ShowCharacter(EngineModelWindow* portrait, const Character& shown) const
{
    if (portrait == nullptr)
    {
        return;
    }
    const bool ok = portrait->ShowCharacter(LoadCharacterModel(shown.model), shown.skin, shown.cfg);
    Log::Write("profiles: profile '{}' shows character {} skin {} cfg {}{}", profile, shown.model, shown.skin, shown.cfg,
               ok ? "" : " (not shown)");
}

// Another model: its plain form, in its first style.
void ProfileCharacterView::Pick(int index)
{
    if (index >= 0 && index < static_cast<int>(EngineCharacterModels::All.size()))
    {
        picked = {EngineCharacterModels::All[index], 0, 0};
        RefreshSetup(GetShownSetup());
    }
}

void ProfileCharacterView::Select()
{
    character = picked;
    Save(profile, character);
    Refresh();  // the window under this one shows the profile's new character
}

int ProfileCharacterView::GetModelIndex(const std::string& model)
{
    const auto& models = EngineCharacterModels::All;
    const auto found = std::ranges::find(models, std::string_view(model));
    return found != models.end() ? static_cast<int>(found - models.begin()) : -1;
}

std::filesystem::path ProfileCharacterView::GetFile(const std::string& profile)
{
    return EngineProtocol::GetGameDirectory() / "data" / "profiles" / std::filesystem::path(profile) / FileName;
}

ProfileCharacterView::Character ProfileCharacterView::Load(const std::string& profile)
{
    Character loaded{EngineCharacterModels::All.front(), 0, 0};
    const std::filesystem::path file = GetFile(profile);
    if (std::error_code accessError; profile.empty() || !std::filesystem::exists(file, accessError))
    {
        return loaded;
    }
    toml::parse_result parsed = toml::parse_file(file.u8string());
    if (!parsed)
    {
        Log::Write("profiles: {} not read: line {}: {}", PathText(file), parsed.error().source().begin.line,
                   parsed.error().description());
        return loaded;
    }
    loaded.model = parsed.table()["character"]["model"].value_or(loaded.model);
    loaded.skin = std::max(0, parsed.table()["character"]["skin"].value_or(0));
    loaded.cfg = std::max(0, parsed.table()["character"]["cfg"].value_or(0));
    return loaded;
}

void ProfileCharacterView::Save(const std::string& profile, const Character& character)
{
    const std::filesystem::path file = GetFile(profile);
    if (profile.empty() || !std::filesystem::is_directory(file.parent_path()))
    {
        Log::Write("profiles: the character of profile '{}' is not kept (no profile folder)", profile);
        return;
    }
    std::ostringstream text;
    text << "# Multiplayer Extension: this profile's character (the main menu's Change Profile window).\n\n";
    text << toml::table{{"character", toml::table{{"model", character.model}, {"skin", character.skin}, {"cfg", character.cfg}}}} << "\n";
    if (!WriteWholeFile(file, text.str()))
    {
        Log::Write("profiles: {} could not be written", PathText(file));
    }
}
