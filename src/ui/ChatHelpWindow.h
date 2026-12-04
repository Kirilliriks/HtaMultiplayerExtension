// ChatHelpWindow.h
//
// The chat commands' list (ui\chathelpwnd.xml), opened by the chat line /help: each command and what it does (the
// layout's own texts, ep_mp_ChatHelp...) and Close (3, as every game dialog). The server runs every command but
// /help (server/modes/CoopMode RunChatCommand).

#pragma once

#include "ui/ModalDialog.h"

class ChatHelpWindow : public ModalDialog
{
public:
    ChatHelpWindow() : ModalDialog("chathelpwnd.xml") {}

protected:
    void Fill() override {}
};
