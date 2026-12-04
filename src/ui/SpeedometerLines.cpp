// SpeedometerLines.cpp

#include "ui/SpeedometerLines.h"
#include "tools/PathText.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"
#include "ui/LayoutWindow.h"
#include "ui/MultiplayerToolsTab.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace
{
    constexpr const char* LayoutFile = "speedometerlineswnd.xml";
    constexpr std::string_view FrameName = "MultiplayerExtensionSpeedometerLines";  // the layout's window
    // the lines' patterns, top to bottom: the ping's, then two not used yet
    constexpr std::array<const char*, 3> LineNames{"wndLinePing", "wndLine2", "wndLine3"};
    constexpr int PingPlaces = 3;  // the radar's lines' digits
    // the ping plate's unit is a picture ("MS"); a Russian game's has it in Cyrillic: <plate>_ru.dds beside it
    constexpr std::string_view PingPlate = "speedometerline_ping.dds";
    constexpr std::string_view RussianSuffix = "_ru";
    constexpr int MaximumPing = 999;
    // the ping's digits: below GoodPing green, below BadPing yellow (lags may show), from it red
    constexpr int GoodPing = 100;  // ms
    constexpr int BadPing = 200;   // ms
    constexpr std::uint32_t GoodPingColor = 0xFF55DD33;
    constexpr std::uint32_t FairPingColor = 0xFFFFDD22;
    constexpr std::uint32_t BadPingColor = 0xFFFF3322;
}

bool SpeedometerLines::Start(const std::filesystem::path& dataDirectory, const MultiplayerToolsTab* newToolsTab,
                             WantedFunction newWanted)
{
    toolsTab = newToolsTab;
    wanted = std::move(newWanted);
    layoutFile = LayoutPath(dataDirectory, LayoutFile);
    if (!RegisterListener<&SpeedometerLines::OnWindowCreated>())
    {
        Log::Write("speedometer lines: none (the window created event is not available)");
        return false;
    }
    if (!RegisterListener<&SpeedometerLines::OnHudCounter>())
    {
        Log::Write("speedometer lines: the second line rests behind a shown quest countdown too (no HudCounterEvent)");
    }
    return true;
}

// The countdown, in the second line's look, is that line while the HUD has it: the line itself leaves its resting
// place behind the speedometer, as a radar line that slides out leaves its own.
void SpeedometerLines::OnHudCounter(const HudCounterEvent& event)
{
    if (counterLook && event.counter == counterLook->counter)
    {
        SetSecondLineTaken(event.shown != 0);
    }
}

// The second line out of the lines' frame (not drawn) or back in it, at its resting place.
void SpeedometerLines::SetSecondLineTaken(bool taken)
{
    if (taken == secondLineTaken || lines[1] == nullptr || frame == nullptr || !IsCurrent())
    {
        return;
    }
    if (taken ? frame->RemoveChild(lines[1]) : frame->AddChild(lines[1]))
    {
        secondLineTaken = taken;
    }
    else
    {
        Log::Write("speedometer lines: the second line could not be {}", taken ? "taken out" : "put back");
    }
}

// The HUD's setup, inside its creation, has made the speedometer its child: the lines come after it. Each line
// rests at its hide animation's end, as the radar's setup leaves its lines.
void SpeedometerLines::OnWindowCreated(const WindowCreatedEvent& event)
{
    if (event.windowId >= 0 && event.windowId == EngineUserInterface::GetWindowId(EngineWindows::CounterName))
    {
        counterLook.reset();  // a countdown made anew has the game's look
        FitCounter();
        return;
    }
    if (event.windowId >= 0 && event.windowId == EngineUserInterface::GetWindowId(EngineWindows::HudName))
    {
        MakeIn(event.windowId, static_cast<EngineWindow*>(event.window));
    }
}

void SpeedometerLines::AddToCurrentHud()
{
    const int currentId = EngineUserInterface::GetWindowId(EngineWindows::HudName);
    EngineWindow* const currentHud = currentId >= 0 ? EngineUserInterface::GetWindow(currentId) : nullptr;
    if (currentHud != nullptr && currentHud->FindChild(FrameName) == nullptr)
    {
        MakeIn(currentId, currentHud);
    }
}

void SpeedometerLines::MakeIn(int newHudId, EngineWindow* newHud)
{
    hudId = newHudId;
    hud = nullptr;
    frame = nullptr;
    lines = {};
    secondLineTaken = false;
    shownPing.reset();
    if (!wanted || !wanted())
    {
        RestoreCounter();
        return;
    }
    const EngineWindow* const speedometer =
        EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(EngineWindows::SpeedometerName));
    if (speedometer == nullptr || speedometer->GetParent() != newHud)
    {
        Log::Write("speedometer lines: none (the HUD has no speedometer)");
        return;
    }
    EngineWindow* const newFrame = EngineUserInterface::CreateWindowFromLayout(EngineClasses::Window, layoutFile);
    if (newFrame == nullptr || !newHud->AddChild(newFrame))
    {
        Log::Write("speedometer lines: none (their layout {} was not made)", PathText(layoutFile));
        return;
    }
    // where the second line's digits start in it (its pattern's places become the digit window's)
    const EngineWindow* const secondLine = newFrame->FindChild(LineNames[1]);
    const EngineWindow* const secondPlace = newFrame->FindChild(std::string(LineNames[1]) + "_0");
    secondDigitOffset = secondLine != nullptr && secondPlace != nullptr
                            ? secondPlace->GetRectangle().x - secondLine->GetRectangle().x
                            : 0.0f;
    // the lines' plates (4:3 or 16:9, the layout's pictures), read from the patterns: a digit window made from one draws
    // its picture but keeps no file name of it (the pattern is deleted)
    std::array<std::string, LineNames.size()> plates;
    for (std::size_t index = 0; index < LineNames.size(); ++index)
    {
        if (const EngineWindow* const pattern = newFrame->FindChild(LineNames[index]))
        {
            plates[index] = pattern->GetBackImage();
        }
    }
    secondPlate = plates[1];
    for (std::size_t index = 0; index < LineNames.size(); ++index)
    {
        lines[index] = EngineDigitalWindow::CreateFromPattern(newFrame->FindChild(LineNames[index]));
        if (lines[index] != nullptr)
        {
            lines[index]->PlayAnimation(false);
        }
    }
    // the ping's plate in the game's language
    if (std::string plate = plates[0];
        lines[0] != nullptr && EngineTexts::GetGameLanguage() == "ru" && plate.ends_with(PingPlate))
    {
        plate.insert(plate.size() - std::string_view(".dds").size(), RussianSuffix);
        if (!lines[0]->SetBackImage(plate))
        {
            Log::Write("speedometer lines: the ping's Russian plate {} was not loaded", plate);
        }
    }
    hud = newHud;
    frame = newFrame;
    Log::Write("speedometer lines: made in the HUD ({} of {} lines)",
               std::ranges::count_if(lines, [](const EngineDigitalWindow* line) { return line != nullptr; }),
               lines.size());
    FitCounter();
}

// The countdown in the second line's look: its plate (the line's, 4:3 or 16:9 as the line's layout), the line's place
// out from behind the speedometer (its show animation's end, from the lines' frame, a child of the HUD at its corner,
// to the screen), its own show and hide animations off - it is just there while the HUD has it - and its places moved
// by as much as puts its first where the line's first digit is.
void SpeedometerLines::FitCounter()
{
    EngineWindow* const counter =
        EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(EngineWindows::CounterName));
    EngineWindow* const plate = counter != nullptr ? counter->FindChild(EngineWindows::CounterPlateName) : nullptr;
    const EngineDigitalWindow* const line = lines[1];
    if (!IsCurrent() || frame == nullptr || line == nullptr || plate == nullptr ||
        (counterLook && counterLook->counter == counter))
    {
        return;
    }
    CounterLook look{counter, std::string(plate->GetBackImage()), counter->GetAnimationRecord(true),
                     counter->GetAnimationRecord(false), counter->GetRectangle(), {}};
    const EngineWindow* const firstPlace = counter->FindChild(EngineWindows::CounterPlaceNames[0]);
    const float shift = firstPlace != nullptr ? secondDigitOffset - firstPlace->GetRectangle().x : 0.0f;
    for (const char* const name : EngineWindows::CounterPlaceNames)
    {
        if (EngineWindow* const place = counter->FindChild(name))
        {
            const EngineWindow::Rectangle rectangle = place->GetRectangle();
            look.places.emplace_back(place, rectangle);
            place->SetPosition(rectangle.x + shift, rectangle.y);
        }
    }
    // (a picture the game cannot load leaves the window without one: then its own goes back)
    if (secondPlate.empty() || !plate->SetBackImage(secondPlate))
    {
        Log::Write("speedometer lines: the countdown keeps its plate (the line's, '{}', was not loaded)", secondPlate);
        plate->SetBackImage(look.plate);
    }
    float shownX = 0.0f;
    float shownY = 0.0f;
    if (line->GetAnimationEnd(true, shownX, shownY))
    {
        const EngineWindow::Rectangle origin = frame->GetRectangle();
        counter->SetPosition(origin.x + shownX, origin.y + shownY);
    }
    counter->SetAnimationEnabled(true, false);
    counter->SetAnimationEnabled(false, false);
    counterLook = std::move(look);
    SetSecondLineTaken(counter->GetParent() == hud);  // a hunt's countdown up now
    Log::Write("speedometer lines: the quest countdown takes the second line's look (its places moved by {:.0f})", shift);
}

void SpeedometerLines::RestoreCounter()
{
    if (!counterLook)
    {
        return;
    }
    const CounterLook look = std::move(*counterLook);
    counterLook.reset();
    SetSecondLineTaken(false);
    EngineWindow* const counter =
        EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(EngineWindows::CounterName));
    if (counter == nullptr || counter != look.counter)
    {
        return;  // made anew since: the game's look
    }
    if (EngineWindow* const plate = counter->FindChild(EngineWindows::CounterPlateName))
    {
        plate->SetBackImage(look.plate);
    }
    counter->SetAnimationRecord(true, look.showAnimation);
    counter->SetAnimationRecord(false, look.hideAnimation);
    counter->SetPosition(look.place.x, look.place.y);
    for (const auto& [place, rectangle] : look.places)
    {
        place->SetPosition(rectangle.x, rectangle.y);
    }
    Log::Write("speedometer lines: the quest countdown has the game's look again");
}

// The HUD by its id: a HUD gone (the main menu's interface) or made again leaves the lines' pointers stale, and a
// HUD made again first raises OnWindowCreated.
bool SpeedometerLines::IsCurrent() const
{
    return hud != nullptr && EngineUserInterface::GetWindow(hudId) == hud;
}

void SpeedometerLines::SetPing(std::optional<double> seconds)
{
    std::optional<int> milliseconds;
    if (seconds && (toolsTab == nullptr || toolsTab->IsPingShown()))
    {
        milliseconds = std::clamp(static_cast<int>(std::lround(*seconds * 1000.0)), 0, MaximumPing);
    }
    if (milliseconds == shownPing || lines[0] == nullptr || !IsCurrent())
    {
        return;
    }
    EngineDigitalWindow* const line = lines[0];
    if (milliseconds)
    {
        line->SetNumber(*milliseconds, PingPlaces);
        line->SetColor(*milliseconds < GoodPing ? GoodPingColor : *milliseconds < BadPing ? FairPingColor : BadPingColor);
        if (!shownPing)
        {
            line->PlayAnimation(true);
        }
    }
    else
    {
        line->Clear();
        line->PlayAnimation(false);
    }
    shownPing = milliseconds;
}
