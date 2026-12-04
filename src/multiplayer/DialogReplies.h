// DialogReplies.h
//
// The game's dialog replies by reply name, as the game loaded them (EngineNpc::GetDialogReply: its
// replies of data\if\diz\DialogsGlobal.xml and DynamicDialogsGlobal.xml): each one's text, whose
// line it is (the npc's or a reply the player picks) and whether it has a result. The host runs
// every result of a talk in its game (EngineNpc::RunDialogReplyResult, DialogsManager): a client only
// names its picks, so no script of a client's ever runs in the host's game. A member who sees
// another's talk as chat lines gets the texts from here.
// The towns' jobs' replies (those of the dynamic dialogs file, as EngineProtocol tells them apart
// while the game loads them) are marked (Reply::townJob): what their results give is the job's,
// not a story script's (TownJobsManager).

#pragma once

#include <optional>
#include <string>

class DialogReplies
{
public:
    struct Reply
    {
        std::string text;      // windows-1251
        bool picked = false;   // a reply the player picks (else the npc's line)
        bool hasResult = false;
        bool townJob = false;  // of the towns' jobs' dialogs file
    };

    // The reply with this name, as the game loaded it; nothing when there is none.
    static std::optional<Reply> Find(const std::string& replyName);
    // The reply has a result whose rewards are a story script's: it has one and is no town job's.
    static bool HasServerResult(const std::string& replyName);
};
