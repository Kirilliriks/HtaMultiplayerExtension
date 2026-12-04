// CutsceneLineReader.h
//
// host: a cutscene's timing from its scripts' calls (CutsceneCalls), as CutsceneTime counts it: a line's time is
// its record's (the game's cinematic line records), its voice's length the host's own voice file's (read once per
// file). A player's game of another language plays its own voices; CutsceneTime::GraceSeconds is for them.

#pragma once

#include "listeners/ScriptRun.h"
#include "server/CutsceneTime.h"

#include <map>
#include <string>

class CutsceneLineReader
{
public:
    // The cutscene's length, seconds (waitWhenStopSeconds for an item that waits at its end).
    double GetSeconds(const CutsceneCalls& calls, double waitWhenStopSeconds);

private:
    double GetVoiceSeconds(const std::string& voice);

    std::map<std::string, double> voiceSeconds;  // by file
};
