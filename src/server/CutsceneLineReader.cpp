// CutsceneLineReader.cpp

#include "server/CutsceneLineReader.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"

#include <fstream>
#include <iterator>
#include <optional>
#include <vector>

double CutsceneLineReader::GetSeconds(const CutsceneCalls& calls, double waitWhenStopSeconds)
{
    std::vector<CutsceneItemTime> items;
    items.reserve(calls.items.size());
    for (const CutsceneCalls::Item& item : calls.items)
    {
        items.push_back({item.time, item.fadeInTime, item.fadeOutTime, item.waitWhenStop});
    }
    std::vector<CutsceneLineTime> lines;
    lines.reserve(calls.lines.size());
    for (const CutsceneCalls::Line& line : calls.lines)
    {
        const std::optional<EngineGame::CinematicLine> record = EngineGame::GetCinematicLine(line.id);
        lines.push_back({line.delay, record ? record->time : static_cast<float>(CutsceneTime::UnknownLineSeconds),
                         record ? static_cast<float>(GetVoiceSeconds(record->voice)) : 0.0f});
    }
    return CutsceneTime::GetSeconds(items, lines, waitWhenStopSeconds);
}

// A file the host cannot read counts nothing: the line's record time stands (the grace is for what is not known).
double CutsceneLineReader::GetVoiceSeconds(const std::string& voice)
{
    if (voice.empty())
    {
        return 0.0;
    }
    if (const auto known = voiceSeconds.find(voice); known != voiceSeconds.end())
    {
        return known->second;
    }
    std::ifstream file(EngineProtocol::GetGameDirectory() / voice, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    const std::optional<double> seconds = CutsceneTime::GetOggVorbisSeconds(bytes);
    if (!seconds)
    {
        Log::Write("scene: the voice '{}' cannot be read: its line's own time counts", voice);
    }
    return voiceSeconds.emplace(voice, seconds.value_or(0.0)).first->second;
}
