// InventoryListener.cpp

#include "listeners/InventoryListener.h"

bool InventoryListener::Start()
{
    windowEvent = RegisterListener<&InventoryListener::OnInventoryWindow>();
    RegisterListener<&InventoryListener::OnItemDragged>();
    itemsChangeEvent = RegisterListener<&InventoryListener::OnRepositoryItemsChange>();
    return RegisterListener<&InventoryListener::OnPlayerTakeChests>();
}

EventResult InventoryListener::OnPlayerTakeChests([[maybe_unused]] const PlayerTakeChestsEvent& event)
{
    if (!blocking)
    {
        return EventResult::Continue;
    }
    ++pressCount;
    return EventResult::Block;
}

void InventoryListener::OnInventoryWindow(const InventoryWindowEvent& event)
{
    if (blocking && windowFunction)
    {
        windowFunction(event);
    }
}

EventResult InventoryListener::OnRepositoryItemsChange(const RepositoryItemsChangeEvent& event)
{
    return itemsChangeFunction ? itemsChangeFunction(event) : EventResult::Continue;
}

void InventoryListener::OnItemDragged(const ItemDraggedEvent& event)
{
    if (dragFunction)
    {
        dragFunction(event);
    }
}
