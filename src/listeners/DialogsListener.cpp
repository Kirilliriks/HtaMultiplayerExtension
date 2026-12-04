// DialogsListener.cpp

#include "listeners/DialogsListener.h"

bool DialogsListener::Start()
{
    const bool start = RegisterListener<&DialogsListener::OnNpcTalkStart>();
    const bool end = RegisterListener<&DialogsListener::OnNpcTalkEnd>();
    const bool reply = RegisterListener<&DialogsListener::OnDialogReply>();
    picksAvailable = RegisterListener<&DialogsListener::OnDialogPick>();
    // without them a seen talk's window is not opened again or put over the others
    RegisterListener<&DialogsListener::OnWindowShown>();
    RegisterListener<&DialogsListener::OnWindowHidden>();
    RegisterListener<&DialogsListener::OnMotherPanelPage>();
    RegisterListener<&DialogsListener::OnWindowToFront>();
    hoverAvailable = RegisterListener<&DialogsListener::OnDialogReplyHover>();
    keysAvailable = RegisterListener<&DialogsListener::OnDialogReplyKey>();
    return start && end && reply;
}

void DialogsListener::OnWindowShown([[maybe_unused]] const WindowShownEvent& event)
{
    if (windowsHandler)
    {
        windowsHandler();
    }
}

void DialogsListener::OnMotherPanelPage(const MotherPanelPageEvent& event)
{
    if (event.opened != 0 && panelPageHandler)
    {
        panelPageHandler();
    }
}

void DialogsListener::OnWindowToFront([[maybe_unused]] const WindowToFrontEvent& event)
{
    if (windowToFrontHandler)
    {
        windowToFrontHandler();
    }
}

void DialogsListener::OnWindowHidden([[maybe_unused]] const WindowHiddenEvent& event)
{
    if (windowsHandler)
    {
        windowsHandler();
    }
}

EventResult DialogsListener::OnNpcTalkStart(const NpcTalkStartEvent& event)
{
    if (event.stage == EngineProtocolWorkshopServiceStage_Before)
    {
        return !startDecision || startDecision(event.npcObjectId, event.origin) ? EventResult::Continue
                                                                                : EventResult::Block;
    }
    // a conversation going on with another npc that could not: the talk is still the one before
    if (event.started == 0 && event.origin != EngineProtocolNpcTalkOrigin_Continue && endHandler)
    {
        endHandler(event.npcObjectId);
    }
    return EventResult::Continue;
}

void DialogsListener::OnNpcTalkEnd(const NpcTalkEndEvent& event)
{
    if (endHandler)
    {
        endHandler(event.npcObjectId);
    }
}

EventResult DialogsListener::OnDialogReply(const DialogReplyEvent& event)
{
    const bool before = event.stage == EngineProtocolWorkshopServiceStage_Before;
    const bool allowed = !replyObserver || replyObserver(event.npcObjectId, event.replyName, before);
    return before && !allowed ? EventResult::Block : EventResult::Continue;
}

EventResult DialogsListener::OnDialogPick(const DialogPickEvent& event)
{
    if (event.stage != EngineProtocolWorkshopServiceStage_Before || !pickDecision)
    {
        return EventResult::Continue;
    }
    return pickDecision(event.npcObjectId, event.replyName) ? EventResult::Continue : EventResult::Block;
}

EventResult DialogsListener::OnDialogReplyHover(const DialogReplyHoverEvent& event)
{
    if (!hoverDecision)
    {
        return EventResult::Continue;
    }
    return hoverDecision(event.replyName, event.index, event.entered != 0) ? EventResult::Continue : EventResult::Block;
}

EventResult DialogsListener::OnDialogReplyKey(const DialogReplyKeyEvent& event)
{
    if (!keyDecision)
    {
        return EventResult::Continue;
    }
    return keyDecision(event.replyName, event.index) ? EventResult::Continue : EventResult::Block;
}
