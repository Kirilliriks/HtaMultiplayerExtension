// Loner.h
//
// One player with an own story (StoryWalker): its own quest progress, dialogs, journal and town
// jobs, apart from every other player's. A server may have many. It is always its own story
// teller.
//
// Prepared only, for an open world game on a server (OpenWorldMode, not implemented yet):
// nothing founds one, and the host's game has one story at a time (the caravan's). Keep in mind:
// the host's game has one world, so what a loner's story does to it (triggers, spawned teams,
// relationships, removed objects, cutscenes) is there for everyone.

#pragma once

#include "multiplayer/StoryWalker.h"

class Loner final : public StoryWalker
{
public:
    Kind GetKind() const override { return Kind::Loner; }

    // Its player's story is its own from the start: nothing to share.
    void ShareStory(PlayerId, StorySharing&) override {}

    // player alone in the story, its story teller.
    void Found(PlayerId player);
    void Disband();
    PlayerId GetPlayer() const { return storyTellerId; }
};
