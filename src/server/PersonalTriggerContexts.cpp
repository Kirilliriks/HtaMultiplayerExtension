// PersonalTriggerContexts.cpp

#include "server/PersonalTriggerContexts.h"

PersonalTriggerContexts::Verdict PersonalTriggerContexts::Check(PlayerId playerId, const std::string& triggerName,
                                                                bool activeInLevel, Event event, bool listened,
                                                                std::string_view eventTown,
                                                                std::string_view playerTown) const
{
    if (!IsActive(playerId, triggerName, activeInLevel))
    {
        return Verdict::NotActive;
    }
    if (!listened)
    {
        return Verdict::NotItsEvent;
    }
    switch (event)
    {
    case Event::ServerRaised:
        return Verdict::ServerRaised;
    case Event::CutsceneMoment:
        return IsCutscenePlaying(playerId) ? Verdict::Run : Verdict::NoCutscene;
    case Event::TownLeave:
        return !playerTown.empty() && playerTown == eventTown ? Verdict::Run : Verdict::NotInTown;
    case Event::Other:
        break;
    }
    return Verdict::Unchecked;
}

void PersonalTriggerContexts::ForgetPlayer(PlayerId playerId)
{
    std::erase_if(overrides, [&](const auto& entry) { return entry.first.first == playerId; });
    cutscenes.erase(playerId);
}
