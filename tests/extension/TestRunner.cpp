// TestRunner.cpp

#include "TestRunner.h"

#include "KeyNames.h"
#include "Screenshot.h"
#include "WindowTree.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "lua/LuaVehicle.h"
#include "math/MathTypes.h"
#include "objects/EngineGame.h"
#include "objects/EngineGun.h"
#include "objects/EngineObject.h"
#include "data/VehiclePrototypes.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineRepository.h"
#include "objects/EngineTown.h"
#include "objects/EngineTradeWindow.h"
#include "objects/EngineVehicle.h"
#include "objects/EngineWindow.h"

#include <d3d9.h>

#include <algorithm>
#include <charconv>
#include <deque>
#include <format>
#include <fstream>
#include <iterator>
#include <sstream>
#include <vector>

namespace
{
    constexpr int ScreenshotTimeoutFrames = 600;  // a game that draws nothing (a dedicated server) answers an error
    constexpr int MaximumLuaResults = 8;
    constexpr const char* LuaChunkGlobal = "multiplayer_extension_tests_chunk";  // a lua command's chunk while it runs
    constexpr int DefaultLogLines = 40;
    constexpr int MaximumLogLines = 2000;

    std::optional<int> ReadInteger(std::string_view text)
    {
        int value = 0;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        return error == std::errc{} && end == text.data() + text.size() ? std::optional<int>(value) : std::nullopt;
    }

    std::optional<float> ReadFloat(std::string_view text)
    {
        float value = 0.0f;
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        return error == std::errc{} && end == text.data() + text.size() ? std::optional<float>(value) : std::nullopt;
    }

    // the bit of a mouse button's name in the input plugin's buttons axis; nothing for another name
    std::optional<std::uint32_t> FindButton(std::string_view name)
    {
        if (name.empty() || name == "left")
        {
            return 1u;
        }
        if (name == "right")
        {
            return 2u;
        }
        if (name == "middle")
        {
            return 4u;
        }
        return std::nullopt;
    }
}

bool TestRunner::Start(ControlServer& newServer)
{
    server = &newServer;
    if (!RegisterListener<&TestRunner::OnFrame>())
    {
        return false;
    }
    if (!RegisterListener<&TestRunner::OnRenderPresent>())
    {
        Log::Write("test control: no RenderPresentEvent - no screenshots, no screen size");
    }
    if (!RegisterListener<&TestRunner::OnGunFireOrder>())
    {
        Log::Write("test control: no GunFireOrderEvent");
    }
    if (!RegisterListener<&TestRunner::OnTradeWindow>())
    {
        Log::Write("test control: no TradeWindowEvent - no trade-watch");
    }
    return true;
}

void TestRunner::OnTradeWindow(const TradeWindowEvent& event)
{
    EngineTown* const town = tradeWatchTown.empty() ? nullptr : EngineTown::FindByName(tradeWatchTown);
    EngineVehicle* const truck = EngineVehicle::Find(event.vehicleObjectId);
    EngineVehicle* const tradeVehicle = EngineVehicle::Find(event.tradeVehicleObjectId);
    if (town == nullptr || truck == nullptr)
    {
        return;
    }
    if (event.stage == EngineProtocolTradeWindowStage_Opened && tradeVehicle != nullptr)
    {
        // the traded object: the truck for sale, or the part on the try-on truck
        const EngineObject* const traded = event.kind == EngineProtocolWorkshopTradeKind_Cabin ? tradeVehicle->GetPart("CABIN")
                                           : event.kind == EngineProtocolWorkshopTradeKind_Basket
                                               ? tradeVehicle->GetPart("BASKET")
                                               : tradeVehicle;
        tradeWatchPrice = traded != nullptr ? EngineTradeWindow::Open(*town, *truck, *traded, *tradeVehicle)
                                            : EngineTradeWindow();
    }
    if (event.stage == EngineProtocolTradeWindowStage_Closing)
    {
        tradeWatchPrice = EngineTradeWindow();
        tradeWatchLines.push_back(std::format("closed (dealt {})", event.dealt));
        return;
    }
    const std::optional<std::int32_t> standIn = tradeWatchPrice.GetPrice(*truck);
    const bool known = event.playerPrice != -1 && event.workshopPrice != -1;
    const std::int32_t window = event.workshopPrice - event.playerPrice;
    tradeWatchLines.push_back(std::format(
        "{} kind {} truck {}: window {} (workshop {} - player {}), stand-in {}{}",
        event.stage == EngineProtocolTradeWindowStage_Opened ? "opened" : "changed", static_cast<int>(event.kind),
        event.tradeVehicleObjectId, known ? std::to_string(window) : "none", event.workshopPrice, event.playerPrice,
        standIn ? std::to_string(*standIn) : "none",
        known && standIn && *standIn == window ? " SAME" : known || standIn ? " DIFFERENT" : ""));
}

void TestRunner::OnFrame(const FrameEvent& event)
{
    frame = event.frameNumber;
    if (stepping)
    {
        return;
    }
    if (parsing != nullptr && !parsing->answered)
    {
        Log::Write("test control: {} -> ok running (it runs the game's frames)", parsing->request.line);
        server->Reply(parsing->request, "ok running");
        parsing->answered = true;
    }
    if (!current)
    {
        std::optional<ControlServer::Request> request = server->Take();
        if (!request)
        {
            return;
        }
        auto command = std::make_unique<Command>();
        command->request = std::move(*request);
        Command* const outer = parsing;
        parsing = command.get();
        Parse(*command);
        parsing = outer;
        if (command->answered)
        {
            // the frames inside took the commands after it: current may be one of them
            Log::Write("test control: {} returned: {}", command->request.line,
                       command->error.empty() ? "ok " + command->result : "error " + command->error);
            return;
        }
        current = std::move(command);
    }
    // one step a frame: the next one sees what the game made of this one
    if (current->error.empty() && !current->steps.empty())
    {
        stepping = true;
        const bool done = current->steps.front()();
        stepping = false;
        if (done)
        {
            current->steps.pop_front();
        }
    }
    if (current->error.empty() && !current->steps.empty())
    {
        return;
    }
    const std::string answer = current->error.empty() ? "ok " + current->result : "error " + current->error;
    Log::Write("test control: {} -> {}", current->request.line, answer.substr(0, answer.find('\n')));
    server->Reply(current->request, answer);
    current.reset();
}

void TestRunner::OnRenderPresent(const RenderPresentEvent& event)
{
    auto* const device = static_cast<IDirect3DDevice9*>(event.device);
    if (device == nullptr)
    {
        return;
    }
    D3DVIEWPORT9 viewport{};
    if (SUCCEEDED(device->GetViewport(&viewport)))
    {
        screenWidth = static_cast<int>(viewport.Width);
        screenHeight = static_cast<int>(viewport.Height);
    }
    if (!screenshotFile)
    {
        return;
    }
    int width = 0;
    int height = 0;
    std::string errorMessage;
    screenshotResult = Screenshot::Save(*device, *screenshotFile, width, height, errorMessage)
                           ? std::format("ok {}x{} {}", width, height, screenshotFile->string())
                           : "error " + errorMessage;
    screenshotFile.reset();
}

void TestRunner::Parse(Command& command)
{
    std::istringstream words(command.request.line);
    std::string name;
    words >> name;
    std::string rest;
    std::getline(words >> std::ws, rest);
    std::vector<std::string> arguments;
    for (std::istringstream argumentWords(rest); argumentWords;)
    {
        if (std::string argument; argumentWords >> argument)
        {
            arguments.push_back(std::move(argument));
        }
    }
    const auto argument = [&](std::size_t index) { return index < arguments.size() ? arguments[index] : std::string(); };

    if (name == "ping")
    {
        command.result = "pong";
    }
    else if (name == "state")
    {
        command.result = DescribeState();
    }
    else if (name == "info")
    {
        command.result = DescribeGame();
    }
    else if (name == "ui")
    {
        if (!argument(0).empty() && argument(0) != "all")
        {
            command.error = "usage: ui [all]";
            return;
        }
        const std::vector<WindowTree::Entry> windows = WindowTree::Read(argument(0) == "all");
        command.result = std::format("{} window(s)\n{}", windows.size(), WindowTree::Describe(windows, 0, argument(0) == "all"));
    }
    else if (name == "window" || name == "click-window")
    {
        const std::optional<WindowTree::Entry> window = WindowTree::FindShown(argument(0));
        const std::optional<std::uint32_t> button = FindButton(argument(1));
        if (argument(0).empty() || (name == "click-window" && !button))
        {
            command.error = std::format("usage: {} <name or parent/child>{}", name,
                                        name == "click-window" ? " [left|right|middle]" : "");
            return;
        }
        if (!window)
        {
            command.error = std::format("no shown window '{}'", argument(0));
            return;
        }
        if (name == "window")
        {
            command.result = WindowTree::Describe(WindowTree::ReadSubtree(*window), window->depth);
            return;
        }
        AddMove(command, window->x + window->width / 2, window->y + window->height / 2);
        AddButton(command, *button, true);
        AddButton(command, *button, false);
    }
    else if (name == "show-window")
    {
        // a top window shown by its uiwindows.xml id, as the game's code shows it
        const int windowId = rest.empty() ? -1 : EngineUserInterface::GetWindowId(rest.c_str());
        if (windowId < 0)
        {
            command.error = "usage: show-window <uiwindows.xml id, e.g. IW_WND_WORKSHOP>";
            return;
        }
        command.result = EngineUserInterface::ShowWindow(windowId) ? "shown" : "not shown";
    }
    else if (name == "headless")
    {
        // a game's headless mode (a dedicated server's: its window hidden, its frames not rendered)
        if (rest != "on" && rest != "off")
        {
            command.error = "usage: headless on|off";
            return;
        }
        command.result = EngineGame::SetHeadless(rest == "on") ? "done" : "not done (logged)";
    }
    else if (name == "enter-town")
    {
        EngineTown* const town = rest.empty() ? nullptr : EngineTown::FindByName(rest);
        EngineVehicle* const truck = EngineVehicle::Find(EngineGame::GetOwnPlayerVehicleId());
        if (town == nullptr || truck == nullptr)
        {
            command.error = "usage: enter-town <town name> (the player's truck in the level)";
            return;
        }
        command.result = town->LetVehicleIn(*truck) ? "letting in" : "not let in (a vehicle on its path?)";
    }
    else if (name == "trade-watch")
    {
        if (!rest.empty())
        {
            if (EngineTown::FindByName(rest) == nullptr)
            {
                command.error = std::format("no town '{}'", rest);
                return;
            }
            tradeWatchTown = rest;
            tradeWatchLines.clear();
            command.result = std::format("watching the exchange windows in '{}'", rest);
            return;
        }
        std::string lines;
        for (const std::string& line : tradeWatchLines)
        {
            lines += line + "\n";
        }
        command.result = lines;
    }
    else if (name == "press-window")
    {
        // the window's click as its parent takes it (its command, without the mouse)
        const std::optional<WindowTree::Entry> window = WindowTree::FindShown(rest);
        EngineWindow* const parent = window ? window->window->GetParent() : nullptr;
        if (rest.empty() || !window || parent == nullptr)
        {
            command.error = rest.empty() ? "usage: press-window <name or parent/child>"
                                         : std::format("no shown window '{}' with a parent", rest);
            return;
        }
        command.result = parent->SendCommand(window->window->GetCommandId()) ? "handled" : "not handled";
    }
    else if (name == "log")
    {
        const std::string logName = argument(0).empty() ? "multiplayer-extension" : argument(0);
        const std::optional<int> lines = argument(1).empty() ? std::optional<int>(DefaultLogLines) : ReadInteger(argument(1));
        if (!lines || *lines <= 0 || *lines > MaximumLogLines)
        {
            command.error = std::format("usage: log [name] [lines: 1 .. {}]", MaximumLogLines);
            return;
        }
        command.result = ReadLog(logName, *lines, command.error);
    }
    else if (name == "move" || name == "click")
    {
        const std::optional<int> x = ReadInteger(argument(0));
        const std::optional<int> y = ReadInteger(argument(1));
        const std::optional<std::uint32_t> button = FindButton(argument(2));
        if (!x || !y || (name == "click" && !button))
        {
            command.error = std::format("usage: {} <x> <y>{}", name, name == "click" ? " [left|right|middle]" : "");
            return;
        }
        AddMove(command, *x, *y);
        if (name == "click")
        {
            AddButton(command, *button, true);
            AddButton(command, *button, false);
        }
    }
    else if (name == "mousedown" || name == "mouseup")
    {
        const std::optional<std::uint32_t> button = FindButton(argument(0));
        if (!button)
        {
            command.error = std::format("usage: {} [left|right|middle]", name);
            return;
        }
        AddButton(command, *button, name == "mousedown");
    }
    else if (name == "key" || name == "keydown" || name == "keyup")
    {
        const std::optional<int> keyCode = KeyNames::Find(argument(0));
        const bool shift = argument(1) == "shift";
        if (!keyCode || (!argument(1).empty() && !shift))
        {
            command.error = std::format("usage: {} <key name or 0x code> [shift]", name);
            return;
        }
        if (name != "keyup")
        {
            AddKey(command, *keyCode, true, shift);
        }
        if (name != "keydown")
        {
            AddKey(command, *keyCode, false, shift);
        }
    }
    else if (name == "type")
    {
        for (const char character : rest)
        {
            const std::optional<KeyNames::TypedKey> key = KeyNames::FindTyped(character);
            if (!key)
            {
                command.error = std::format("no key types '{}'", character);
                return;
            }
            AddKey(command, key->keyCode, true, key->shift);
            AddKey(command, key->keyCode, false, key->shift);
        }
    }
    else if (name == "wait")
    {
        const std::optional<int> frames = ReadInteger(argument(0));
        if (!frames || *frames < 0)
        {
            command.error = "usage: wait <frames>";
            return;
        }
        AddWait(command, *frames);
    }
    else if (name == "screenshot")
    {
        if (rest.empty())
        {
            command.error = "usage: screenshot <file.png>";
            return;
        }
        AddScreenshot(command, rest);
    }
    else if (name == "lua")
    {
        RunLua(command, rest);
    }
    else if (name == "save-object")
    {
        const std::optional<int> objectId = ReadInteger(argument(0));
        const EngineObject* const object = objectId ? EngineObject::Find(*objectId) : nullptr;
        if (!objectId || argument(1).empty())
        {
            command.error = "usage: save-object <object id> <file>";
            return;
        }
        const std::optional<std::string> text = object != nullptr ? object->SaveXml() : std::nullopt;
        if (!text)
        {
            command.error = object == nullptr ? std::format("no object {}", *objectId) : "not written (engine-protocol log)";
            return;
        }
        std::ofstream(argument(1), std::ios::binary) << *text;
        command.result = std::format("{} {}", text->size(), argument(1));
    }
    else if (name == "load-object")
    {
        std::ifstream file(rest, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (rest.empty() || text.empty())
        {
            command.error = "usage: load-object <file> (a file save-object wrote)";
            return;
        }
        const int objectId = EngineObject::LoadXml(text);
        if (objectId < 0)
        {
            command.error = "no object made (engine-protocol log)";
            return;
        }
        command.result = std::to_string(objectId);
    }
    else if (name == "trade-price")
    {
        // the exchange window's price of each truck for sale in the town for the player's truck,
        // and the town's own prices of the two trucks to compare
        EngineTown* const town = rest.empty() ? nullptr : EngineTown::FindByName(rest);
        EngineVehicle* const truck = EngineVehicle::Find(EngineGame::GetOwnPlayerVehicleId());
        const EngineRepository* const storage = town != nullptr ? town->GetStorage(EngineTown::StorageKind::Vehicles) : nullptr;
        if (town == nullptr || truck == nullptr || storage == nullptr)
        {
            command.error = "usage: trade-price <town name> (a town with trucks for sale; the player's truck in the level)";
            return;
        }
        std::ostringstream lines;
        lines << std::format("player truck {} sells for {}\n", truck->GetId(), town->GetObjectPrice(*truck, false));
        for (const EngineRepositoryItem& item : storage->GetItems())
        {
            EngineVehicle* const forSale = item.objectId >= 0 ? EngineVehicle::Find(item.objectId) : nullptr;
            if (forSale == nullptr)
            {
                continue;
            }
            const EngineTradeWindow price = EngineTradeWindow::Open(*town, *truck, *forSale, *forSale);
            const std::optional<std::int32_t> cost = price.GetPrice(*truck);
            const std::optional<std::int32_t> again = price.GetPrice(*truck);
            lines << std::format("truck {} ({}) costs {}: window price {} (again {})\n", forSale->GetId(),
                                 EnginePrototype::GetName(forSale->GetPrototypeId()), town->GetObjectPrice(*forSale, true),
                                 cost ? std::to_string(*cost) : "none", again ? std::to_string(*again) : "none");
        }
        // each cabin and basket for sale on a try-on truck of the player's, as the window makes one
        if (const EngineRepository* const parts = town->GetStorage(EngineTown::StorageKind::CabinsAndBaskets))
        {
            for (const EngineRepositoryItem& item : parts->GetItems())
            {
                const EngineObject* const part = item.objectId >= 0 ? EngineObject::Find(item.objectId) : nullptr;
                EngineVehicle* const tryOn = part != nullptr ? truck->MakeTradeVehicle(*part) : nullptr;
                if (tryOn == nullptr)
                {
                    continue;
                }
                std::optional<std::int32_t> cost;
                {
                    const EngineTradeWindow price = EngineTradeWindow::Open(*town, *truck, *part, *tryOn);
                    cost = price.GetPrice(*truck);
                }
                lines << std::format("part {} ({}) costs {}: window price {}\n", part->GetId(),
                                     EnginePrototype::GetName(part->GetPrototypeId()), town->GetObjectPrice(*part, true),
                                     cost ? std::to_string(*cost) : "none");
                EngineVehicle::DeleteTradeVehicle(tryOn->GetId());
            }
        }
        command.result = lines.str();
    }
    else if (name == "fire-gun")
    {
        // the game's fire order to the vehicle's gun every frame for that many frames, then off;
        // aim x y z: the vehicle's aim point first (else the one it has)
        const std::optional<int> vehicleId = ReadInteger(argument(0));
        const std::optional<int> frames = ReadInteger(argument(2));
        const EngineVehicle* const vehicle = vehicleId ? EngineVehicle::Find(*vehicleId) : nullptr;
        const EngineObject* const part = vehicle != nullptr ? vehicle->GetPart(argument(1)) : nullptr;
        const EngineGun* const gun = part != nullptr ? EngineGun::Find(part->GetId()) : nullptr;
        if (gun == nullptr || !frames || *frames <= 0)
        {
            command.error = "usage: fire-gun <vehicle id> <gun slot> <frames> [aim x y z]";
            return;
        }
        std::optional<Vector3> aimPoint;
        if (argument(3) == "aim")
        {
            const std::optional<float> x = ReadFloat(argument(4));
            const std::optional<float> y = ReadFloat(argument(5));
            const std::optional<float> z = ReadFloat(argument(6));
            if (!x || !y || !z)
            {
                command.error = "usage: fire-gun <vehicle id> <gun slot> <frames> [aim x y z]";
                return;
            }
            aimPoint = Vector3(*x, *y, *z);
        }
        fireOrders = 0;
        const int gunId = gun->GetId();
        const int shellsBefore = gun->GetShellsInCharge() + gun->GetShellsInPool();
        const std::string slotName = argument(1);
        command.steps.push_back([this, &command, id = *vehicleId, gunId, slotName, shellsBefore, aimPoint, left = *frames,
                                 frames = 0, shots = 0, firingFrames = 0, aimChanged = 0]() mutable {
            EngineVehicle* const firing = EngineVehicle::Find(id);
            const EngineGun* const shooting = EngineGun::Find(gunId);
            if (firing == nullptr || shooting == nullptr)
            {
                command.error = "the vehicle or its gun is gone";
                return true;
            }
            const bool on = --left > 0;
            if (aimPoint)
            {
                // every frame before the order, as a puppet's (something else may write it between)
                const std::optional<Vector3> before = firing->GetAimPoint();
                aimChanged += frames > 0 && (!before || (*before - *aimPoint).Length() > 0.01f) ? 1 : 0;
                firing->SetAimPoint(*aimPoint);
            }
            firing->FireGun(slotName, on);
            if (on)
            {
                ++frames;
                shots += shooting->GetSecondsSinceLastShot() == 0.0f ? 1 : 0;  // a shot sets it to 0
                firingFrames += shooting->IsFiring() ? 1 : 0;
            }
            if (!on)
            {
                const std::optional<Vector3> aim = firing->GetAimPoint();
                command.result = std::format(
                    "{} shot(s) in {} frame(s) (firing {}, aim point changed by another {} time(s)), shells used {}, "
                    "fire orders changed {} time(s), rate {} per minute, aim {}",
                    shots, frames, firingFrames, aimChanged, shellsBefore - shooting->GetShellsInCharge() - shooting->GetShellsInPool(),
                    fireOrders, shooting->GetFiringRate(),
                    aim ? std::format("{:.1f} {:.1f} {:.1f}", aim->x, aim->y, aim->z) : "none");
            }
            return !on;
        });
    }
    else if (name == "parts")
    {
        // each filled part slot of the vehicle: the part's object id and prototype
        const std::optional<int> vehicleId = ReadInteger(argument(0));
        const EngineVehicle* const vehicle = vehicleId ? EngineVehicle::Find(*vehicleId) : nullptr;
        if (vehicle == nullptr)
        {
            command.error = "usage: parts <vehicle object id>";
            return;
        }
        if (std::string errorMessage;
            VehiclePrototypes::GetPartSlotNames().empty() && !VehiclePrototypes::Load(EngineProtocol::GetGameDirectory(), errorMessage))
        {
            command.error = std::format("the slot names cannot be read: {}", errorMessage);
            return;
        }
        std::ostringstream lines;
        for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
        {
            if (const EngineObject* const part = vehicle->GetPart(slotName))
            {
                lines << std::format("{} {} {}\n", slotName, part->GetId(), EnginePrototype::GetName(part->GetPrototypeId()));
            }
        }
        command.result = lines.str();
    }
    else if (name == "slot-part")
    {
        // a loose gun or gadget (e.g. load-object's) onto the vehicle's empty slot
        const std::optional<int> vehicleId = ReadInteger(argument(0));
        const std::optional<int> partId = ReadInteger(argument(2));
        EngineVehicle* const vehicle = vehicleId ? EngineVehicle::Find(*vehicleId) : nullptr;
        const EngineObject* const part = partId ? EngineObject::Find(*partId) : nullptr;
        if (vehicle == nullptr || part == nullptr || argument(1).empty())
        {
            command.error = "usage: slot-part <vehicle object id> <slot> <gun or gadget object id>";
            return;
        }
        command.result = vehicle->SetSlotPart(argument(1), *part) ? "on the slot" : "not on the slot (engine-protocol log)";
    }
    else if (name == "trade-deal")
    {
        // the exchange window's deal of that cabin or basket for sale on the player's truck, on a
        // stand-in window (EngineTradeWindow): the truck's part and trunk before and after
        EngineTown* const town = argument(0).empty() ? nullptr : EngineTown::FindByName(argument(0));
        EngineVehicle* const truck = EngineVehicle::Find(EngineGame::GetOwnPlayerVehicleId());
        const std::optional<int> partId = ReadInteger(argument(1));
        const EngineObject* const part = partId ? EngineObject::Find(*partId) : nullptr;
        if (town == nullptr || truck == nullptr || part == nullptr)
        {
            command.error = "usage: trade-deal <town name> <object id of a cabin or basket for sale> (the player's truck in the level)";
            return;
        }
        const auto describe = [truck]
        {
            const EngineObject* const cabin = truck->GetPart("CABIN");
            const EngineObject* const basket = truck->GetPart("BASKET");
            const EngineRepository* const cargo = truck->GetCargoRepository();
            return std::format("cabin {}, basket {}, {} trunk item(s)", cabin != nullptr ? cabin->GetId() : -1,
                               basket != nullptr ? basket->GetId() : -1, cargo != nullptr ? cargo->GetItems().size() : 0);
        };
        const std::string before = describe();
        if (EngineVehicle* const forSale = EngineVehicle::Find(*partId))
        {
            // a truck for sale: the truck deal, the truck for sale in the player truck's place
            const EngineTradeWindow window = EngineTradeWindow::Open(*town, *truck, *forSale, *forSale);
            const std::optional<std::int32_t> price = window.GetPrice(*truck);
            const bool dealt = window.Deal(*town, *truck);
            command.result = std::format("price {}, deal {}; before: truck {} {}; player truck now {}",
                                         price ? std::to_string(*price) : "none", dealt ? "done" : "not done",
                                         truck->GetId(), before, EngineGame::GetOwnPlayerVehicleId());
            return;
        }
        EngineVehicle* const tryOn = truck->MakeTradeVehicle(*part);
        if (tryOn == nullptr)
        {
            command.error = std::format("no try-on truck for object {}", *partId);
            return;
        }
        const EngineTradeWindow window = EngineTradeWindow::Open(*town, *truck, *part, *tryOn);
        const std::optional<std::int32_t> price = window.GetPrice(*truck);
        const bool dealt = window.Deal(*town, *truck);
        if (!dealt && EngineVehicle::Find(tryOn->GetId()) != nullptr)
        {
            EngineVehicle::DeleteTradeVehicle(tryOn->GetId());
        }
        command.result = std::format("price {}, deal {}; before: {}; after: {}", price ? std::to_string(*price) : "none",
                                     dealt ? "done" : "not done", before, describe());
    }
    else
    {
        command.error = std::format("unknown command '{}' (ping, state, info, ui, window, click-window, log, move, "
                                    "click, mousedown, mouseup, key, keydown, keyup, type, wait, screenshot, lua, "
                                    "save-object, load-object, trade-price, press-window, enter-town, trade-watch, show-window, trade-deal, parts, slot-part, fire-gun)",
                                    name);
    }
}

void TestRunner::AddMove(Command& command, int x, int y)
{
    command.steps.push_back([this, &command, x, y] {
        int cursorX = 0;
        int cursorY = 0;
        if (!EngineGame::GetMouseCursor(cursorX, cursorY))
        {
            command.error = "the game's cursor cannot be read";
        }
        else if (!EngineGame::InjectMouse(x - cursorX, y - cursorY, 0, buttonsHeld))
        {
            command.error = "the mouse cannot be given (no input plugin)";
        }
        return true;
    });
    // the frame after: the game moved its cursor (kept on the screen)
    command.steps.push_back([&command] {
        int cursorX = 0;
        int cursorY = 0;
        EngineGame::GetMouseCursor(cursorX, cursorY);
        command.result = std::format("cursor={},{}", cursorX, cursorY);
        return true;
    });
}

void TestRunner::AddButton(Command& command, std::uint32_t button, bool down)
{
    command.steps.push_back([this, &command, button, down] {
        buttonsHeld = down ? buttonsHeld | button : buttonsHeld & ~button;
        if (!EngineGame::InjectMouse(0, 0, 0, buttonsHeld))
        {
            command.error = "the mouse cannot be given (no input plugin)";
        }
        return true;
    });
}

void TestRunner::AddKey(Command& command, int keyCode, bool down, bool shift)
{
    command.steps.push_back([&command, keyCode, down, shift] {
        if (!EngineGame::InjectKey(keyCode, down, shift))
        {
            command.error = "the key cannot be given (no input plugin, or its [input] keyboard data)";
        }
        return true;
    });
}

void TestRunner::AddWait(Command& command, int frames)
{
    command.steps.push_back([left = frames]() mutable { return --left <= 0; });
}

void TestRunner::AddScreenshot(Command& command, const std::filesystem::path& file)
{
    command.steps.push_back([this, file] {
        screenshotFile = file;
        screenshotResult.reset();
        return true;
    });
    command.steps.push_back([this, &command, waited = 0]() mutable {
        if (!screenshotResult)
        {
            if (++waited < ScreenshotTimeoutFrames)
            {
                return false;
            }
            screenshotFile.reset();
            command.error = "no frame drawn (a dedicated server's game draws none)";
            return true;
        }
        if (screenshotResult->starts_with("ok "))
        {
            command.result = screenshotResult->substr(3);
        }
        else
        {
            command.error = screenshotResult->substr(6);
        }
        return true;
    });
}

void TestRunner::RunLua(Command& command, const std::string& chunk)
{
    const std::vector<LuaValue> loaded = LuaScript::CallFunctionWithResults("loadstring", {LuaValue(chunk)}, 2);
    if (!LuaScript::LastCallSucceeded() || loaded.empty() || !loaded[0].IsReference())
    {
        command.error = loaded.size() > 1 ? LuaScript::ToDisplayString(loaded[1]) : LuaScript::GetLastError();
        return;
    }
    LuaScript::SetGlobal(LuaChunkGlobal, loaded[0]);
    std::vector<LuaValue> results = LuaScript::CallFunctionWithResults(LuaChunkGlobal, {}, MaximumLuaResults);
    const bool succeeded = LuaScript::LastCallSucceeded();
    const std::string error = LuaScript::GetLastError();
    LuaScript::SetGlobal(LuaChunkGlobal, LuaValue());
    if (!succeeded)
    {
        command.error = error;
        return;
    }
    while (!results.empty() && results.back().IsNil())
    {
        results.pop_back();
    }
    for (const LuaValue& result : results)
    {
        command.result += (command.result.empty() ? "" : " ") + LuaScript::ToDisplayString(result);
    }
}

std::string TestRunner::DescribeState() const
{
    int cursorX = -1;
    int cursorY = -1;
    EngineGame::GetMouseCursor(cursorX, cursorY);
    return std::format("frame={} cursor={},{} screen={}x{}", frame, cursorX, cursorY, screenWidth, screenHeight);
}

std::string TestRunner::DescribeGame()
{
    std::string text;
    int money = 0;
    text += LuaGame::GetPlayerMoney(money) ? std::format("money={}", money) : "money=none";
    int truckId = -1;
    const LuaVehicle truck = LuaGame::GetPlayerVehicle();
    const EngineVehicle* const vehicle = truck.IsValid() && truck.GetId(truckId) ? EngineVehicle::Find(truckId) : nullptr;
    if (vehicle == nullptr)
    {
        text += "\ntruck=none";
    }
    else
    {
        Vector3 position;
        truck.GetPosition(position);
        text += std::format("\ntruck={} {} position={:.1f},{:.1f},{:.1f} health={:.1f}/{:.1f} fuel={:.1f}", truckId,
                            EnginePrototype::GetName(vehicle->GetPrototypeId()), position.x, position.y, position.z,
                            vehicle->GetHealth().value_or(-1.0f), vehicle->GetMaxHealth().value_or(-1.0f),
                            vehicle->GetFuel().value_or(-1.0f));
    }
    const EngineWindow* const keyboard = EngineUserInterface::GetKeyboardWindow();
    text += std::format("\nkeyboard={}", keyboard != nullptr ? keyboard->GetName() : std::string_view("game"));
    std::string topWindows;
    for (const WindowTree::Entry& entry : WindowTree::Read(false))
    {
        if (entry.depth == 0)
        {
            topWindows += std::format("{}{}", topWindows.empty() ? "" : " ", entry.window->GetName());
        }
    }
    text += "\nwindows=" + topWindows;
    return text;
}

std::string TestRunner::ReadLog(std::string_view name, int lines, std::string& errorMessage)
{
    if (name.find_first_of("/\\:.") != std::string_view::npos)
    {
        errorMessage = std::format("'{}' is no extension name", name);
        return {};
    }
    const std::filesystem::path data = EngineProtocol::GetGameDirectory() / "data";
    const std::filesystem::path folder =
        name == "engine-protocol" ? data / "engine-protocol" / "logs" : data / "extensions" / std::string(name) / "logs";
    std::error_code error;
    std::filesystem::path newest;
    std::filesystem::file_time_type newestTime{};
    // this process's newest log: a player's game and the dedicated server it started share the game folder, both run
    // the test control and both log, each file's first line naming its process; an extension may log into folders
    // under logs (multiplayer-extension: one per role)
    const std::string process = std::format(", process {}", GetCurrentProcessId());
    for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(folder, error))
    {
        if (entry.path().extension() != ".log")
        {
            continue;
        }
        const std::filesystem::file_time_type time = entry.last_write_time(error);
        std::ifstream candidate(entry.path());
        if (std::string first; time >= newestTime && std::getline(candidate, first) && first.ends_with(process))
        {
            newestTime = time;
            newest = entry.path();
        }
    }
    std::ifstream file(newest);
    if (newest.empty() || !file)
    {
        errorMessage = std::format("no log of this process in {}", folder.string());
        return {};
    }
    std::deque<std::string> last;
    for (std::string line; std::getline(file, line);)
    {
        last.push_back(std::move(line));
        if (static_cast<int>(last.size()) > lines)
        {
            last.pop_front();
        }
    }
    std::string text = newest.filename().string();
    for (const std::string& line : last)
    {
        text += '\n' + line;
    }
    return text;
}
