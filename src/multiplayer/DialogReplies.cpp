// DialogReplies.cpp

#include "multiplayer/DialogReplies.h"

#include "objects/EngineNpc.h"

std::optional<DialogReplies::Reply> DialogReplies::Find(const std::string& replyName)
{
    const std::optional<EngineNpc::DialogReply> reply = EngineNpc::GetDialogReply(replyName.c_str());
    if (!reply)
    {
        return std::nullopt;
    }
    return Reply{reply->text, reply->picked, !reply->result.empty(), reply->dynamic};
}

bool DialogReplies::HasServerResult(const std::string& replyName)
{
    const std::optional<Reply> reply = Find(replyName);
    return reply && reply->hasResult && !reply->townJob;
}
