// CutsceneTime.h
//
// How long a cutscene plays, from what its scripts gave the cinematic (SceneListener keeps their calls): the host
// times by it how long it waits for the players' copies of a cutscene - a shared one (ServerCinematicsManager) and a
// player's personal one, which the host's game does not play (ServerPersonalTriggers). Each player's game tells its
// copy's end; the host waits for that word at most this length plus GraceSeconds, so a game that never tells holds
// nothing for good.
//
// The engine's timing ([cinematic] in EngineProtocol's engine data): each camera item waits its fade-in time twice
// (its start, its fade-in), plays until the time left is its fade-out time (its played time runs from the fade-in
// on), then waits its fade-out time twice (its fade-out, its end). An item that waits at its end (SetWaitWhenStop)
// ends only when a later script changes the cinematic. The cinema panel's lines hold an item's play: each shows its
// delay after the one before ended and ends once its time has passed and its voice stopped. Every line is counted
// after every item (the longest order).
//
// A voice's length: an Ogg Vorbis file's last page's granule position (its samples) over the identification
// header's sample rate.
//
// Only the standard library: tests/SessionTest.cpp checks it.

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

struct CutsceneItemTime
{
    float time = 0.0f;
    float fadeInTime = 0.0f;
    float fadeOutTime = 0.0f;
    bool waitWhenStop = false;
};

struct CutsceneLineTime
{
    float delay = 0.0f;
    float time = 0.0f;          // its record's (the least it shows)
    float voiceSeconds = 0.0f;  // its voice's length (0: none)
};

namespace CutsceneTime
{
    // What the host waits past a cutscene's length for the players' copies: their games' frames, and their voices
    // when they are of another language than the host's (it times by its own voice files).
    constexpr double GraceSeconds = 60.0;
    // A personal cutscene's item that waits at its end: a later script of its player ends it, and the host, which
    // plays none of it, cannot see when (a shared one's: the host's own copy shows it, ServerCinematicsManager).
    constexpr double WaitWhenStopSeconds = 60.0;
    constexpr double UnknownLineSeconds = 10.0;  // a line with no record (the panel's default time)

    // The cutscene's length, seconds, by the engine's timing; waitWhenStopSeconds for an item that waits at its end.
    double GetSeconds(const std::vector<CutsceneItemTime>& items, const std::vector<CutsceneLineTime>& lines,
                      double waitWhenStopSeconds);

    // An Ogg Vorbis file's length, seconds; nothing when it is no such file.
    std::optional<double> GetOggVorbisSeconds(std::span<const std::uint8_t> file);
}
