// TestRunner.h
//
// Runs the test control's commands (ControlServer) in the game's frames, one at a time and in the
// order they came, as a player would act: each step waits for the frame it needs (a mouse button
// pressed in one frame and released in the next, as the game's windows see a click). The game is
// read as text first (ui, info, log); a screenshot is for what the text does not tell. The answer:
// "ok <result>" (more lines after it for some) or "error <why>". The commands (key names:
// KeyNames; x, y: the game's screen pixels):
//   ping                      ok pong
//   state                     ok frame=<n> cursor=<x>,<y> screen=<width>x<height> (screen: the last
//                             frame drawn; 0x0 before one, and in a dedicated server's game)
//   info                      the player's money, truck (prototype, place, health, fuel), the
//                             window the keys go to and the shown top windows, a line each
//   ui [all]                  the shown windows, a line each, indented by depth: name, "text",
//                             x,y (screen) width x height, id=<command id>; all: the hidden top
//                             windows too, and each window's flags (WindowTree)
//   window <name>             that shown window (a path "parent/child" narrows it) and its shown
//                             children, as ui writes them
//   click-window <name> [left|right|middle]
//                             a click in the middle of that shown window
//   press-window <name>       that shown window's click as its parent takes it (its command, no
//                             mouse: works in a windowed game too; ok handled / not handled)
//   log [name] [lines]        the last lines (40) of the newest log of an extension
//                             (multiplayer-extension; engine-protocol: EngineProtocol's)
//   move <x> <y>              the cursor to x, y (ok cursor=<x>,<y> where it is then)
//   click <x> <y> [left|right|middle]
//                             the cursor there, the button down, next frame up
//   mousedown|mouseup [left|right|middle]
//   key <name> [shift]        the key down, next frame up (shift: with a Shift key held)
//   keydown|keyup <name> [shift]
//   type <text>               each character's key down and up (a US layout), one a frame
//   wait <frames>
//   screenshot <file.png>     the next frame drawn, as the game shows it (ok <width>x<height> <file>)
//   lua <chunk>               runs the chunk in the game's Lua (ok <its return values>)
//   save-object <id> <file>   the object as the game's save writes it, into file (ok <bytes> <file>)
//   load-object <file>        a new object from such a file (ok <its id>)
//   trade-price <town>        the exchange window's price (EngineTradeWindow) of each truck,
//                             cabin and basket for sale in the town for the player's truck, with
//                             the town's own prices
//   fire-gun <vehicle id> <slot> <frames> [aim x y z]
//                             the game's fire order to that gun every frame, then off: shells used
//   parts <vehicle id>        each filled part slot of the vehicle: slot, object id, prototype
//   slot-part <vehicle id> <slot> <object id>
//                             a loose gun or gadget (load-object's) onto the vehicle's empty slot
//   trade-deal <town> <id>    the exchange window's deal on the player's truck on a stand-in
//                             (EngineTradeWindow::Deal): a cabin or basket for sale on a try-on
//                             truck, or a truck for sale; its price and the truck before and after
//   show-window <id>          a top window shown by its uiwindows.xml id (e.g. IW_WND_WORKSHOP)
//   enter-town <town>         the player's truck let into the town as the town lets it in (the
//                             gate, the entry cinematic, then the town's window)
//   trade-watch [town]        with a town: from now on each exchange window the player opens there
//                             gets a stand-in (EngineTradeWindow) at its opening, and each
//                             opening and change compares the window's own price (workshop's sum
//                             less the player's, TradeWindowEvent) with the stand-in's; without:
//                             the comparisons so far
// A command whose own code runs the game's frames (press-window or show-window that opens a modal
// window, whose loop runs until it closes; a Lua chunk that loads a level) is answered "ok running"
// at the first of those frames, so the next commands act in them; what it returns later goes to
// the log only.

#pragma once

#include "ControlServer.h"

#include "listeners/EngineListener.h"
#include "objects/EngineTradeWindow.h"

#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class EngineWindow;

class TestRunner : public EngineListener
{
public:
    // Takes server's commands from the next frame on. False when the game raises no frames.
    bool Start(ControlServer& server);

private:
    // One step of a command, run once a frame until it is done: true done, false not yet; an
    // error ends the command.
    using Step = std::function<bool()>;

    struct Command
    {
        ControlServer::Request request;
        std::deque<Step> steps;
        std::string result;  // ok's text
        std::string error;   // set: the command failed
        bool answered = false;  // "ok running": its Parse ran the game's frames
    };

    void OnFrame(const FrameEvent& event);
    void OnRenderPresent(const RenderPresentEvent& event);
    void OnTradeWindow(const TradeWindowEvent& event);
    void OnGunFireOrder(const GunFireOrderEvent& event) { fireOrders += event.gunObjectId >= 0 ? 1 : 0; }

    // The command's steps from its line (command.error for a line no command reads).
    void Parse(Command& command);
    void AddMove(Command& command, int x, int y);
    void AddButton(Command& command, std::uint32_t button, bool down);
    void AddKey(Command& command, int keyCode, bool down, bool shift);
    void AddWait(Command& command, int frames);
    void AddScreenshot(Command& command, const std::filesystem::path& file);
    void RunLua(Command& command, const std::string& chunk);
    std::string DescribeState() const;
    static std::string DescribeGame();
    static std::string ReadLog(std::string_view name, int lines, std::string& errorMessage);

    ControlServer* server = nullptr;
    // the command whose steps run, one a frame; on the heap, as its steps keep its address
    std::unique_ptr<Command> current;
    Command* parsing = nullptr;  // the command whose Parse runs now (the frames inside it answer it)
    bool stepping = false;       // a step runs: frames inside it advance nothing
    std::uint32_t frame = 0;
    std::uint32_t buttonsHeld = 0;  // the injected mouse buttons
    int screenWidth = 0;            // the last frame drawn's
    int screenHeight = 0;
    // screenshot: the file the next frame drawn goes to, and how it went (RenderPresentEvent)
    std::optional<std::filesystem::path> screenshotFile;
    std::optional<std::string> screenshotResult;  // "ok ..." or "error ..."
    // trade-watch: the town, the stand-in of the window open now, the comparisons
    std::string tradeWatchTown;
    EngineTradeWindow tradeWatchPrice;
    std::vector<std::string> tradeWatchLines;
    int fireOrders = 0;  // fire-gun: the GunFireOrderEvents since it started
};
