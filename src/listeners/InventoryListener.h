// InventoryListener.h
//
// The player's "take" by chests (PlayerTakeChestsEvent) and the inventory window
// (InventoryWindowEvent), for InventoryManager. Blocking (a co-op client): this game takes nothing
// and opens no window on a "take"; the press is counted for the host to take them (the chests are
// the host's). The inventory window's opening, closing and close are handed to the window
// function (InventoryManager reads the truck then: the world may stand still while it is open, so
// no tick sees it). Items dragged out of a window (ItemDraggedEvent) are handed to
// the drag function (a co-op client's moves in its windows; the host's own window's drags). The
// scripts' changes of a trunk (RepositoryItemsChangeEvent) are handed to the items change
// function, whose answer may block one.

#pragma once

#include "listeners/EngineListener.h"

#include <functional>
#include <utility>

class InventoryListener : public EngineListener
{
public:
    // Registers the events. False when the "take" is not available (logged by EngineProtocol);
    // the window event alone may be missing (logged).
    bool Start();

    void SetBlocking(bool newBlocking) { blocking = newBlocking; }
    bool IsBlocking() const { return blocking; }

    // blocking: the presses since the last call.
    unsigned TakePressCount() { return std::exchange(pressCount, 0); }

    // Called for every InventoryWindowEvent while blocking (game thread).
    void SetWindowFunction(std::function<void(const InventoryWindowEvent&)> function)
    {
        windowFunction = std::move(function);
    }
    // Called for every ItemDraggedEvent (game thread).
    void SetDragFunction(std::function<void(const ItemDraggedEvent&)> function) { dragFunction = std::move(function); }
    bool HasItemsChangeEvent() const { return itemsChangeEvent; }
    // Called for every RepositoryItemsChangeEvent (game thread); Block blocks it before.
    void SetItemsChangeFunction(std::function<EventResult(const RepositoryItemsChangeEvent&)> function)
    {
        itemsChangeFunction = std::move(function);
    }

private:
    EventResult OnPlayerTakeChests(const PlayerTakeChestsEvent& event);
    void OnInventoryWindow(const InventoryWindowEvent& event);
    void OnItemDragged(const ItemDraggedEvent& event);
    EventResult OnRepositoryItemsChange(const RepositoryItemsChangeEvent& event);

    bool blocking = false;
    bool windowEvent = false;
    bool itemsChangeEvent = false;
    unsigned pressCount = 0;  // game thread
    std::function<void(const InventoryWindowEvent&)> windowFunction;
    std::function<void(const ItemDraggedEvent&)> dragFunction;
    std::function<EventResult(const RepositoryItemsChangeEvent&)> itemsChangeFunction;
};
