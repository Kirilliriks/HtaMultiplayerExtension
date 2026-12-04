// Loner.cpp

#include "multiplayer/Loner.h"

void Loner::Found(PlayerId player)
{
    storyTellerId = player;
    memberIds = {player};
    OnMembersChanged();
}

void Loner::Disband()
{
    storyTellerId = NetworkProtocol::UnassignedPlayerId;
    memberIds.clear();
    ForgetLeftSpeaker();
    OnMembersChanged();
}
