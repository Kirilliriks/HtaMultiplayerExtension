// SyncInspector.h - collects the desyncs the game's systems catch as they happen (ReportDesync,
// DesyncReport.h), each named where it went in, and the invalid actions this game was kept from. Exists only while the server's [server] sync-inspector
// is "Enabled" (a client hears it in its Welcome); without one the systems report nothing and nothing
// runs here. Once a minute it logs how many desync issues that minute had. The ImGui window shows it
// all (Console tab, SyncInspector).
//
// SyncInspectorDraw.cpp holds its ImGui tab, apart for the tests, which have no ImGui.

#pragma once

#include "network/WorldVehicleSnapshot.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>

class DesyncReport;
class Session;

class SyncInspector
{
public:
    static constexpr double SummaryIntervalSeconds = 60.0;

    struct Line
    {
        enum class Kind
        {
            Info,
            Desync,
            InvalidAction,  // DesyncReport::Level::InvalidAction
        };
        Kind kind = Kind::Info;
        std::string text;
    };

    SyncInspector();
    virtual ~SyncInspector() = default;

    // Once a level tick: the time, and the minute's count when a minute has passed.
    void Update(double now);
    // A system caught the games differing, or an invalid action (DesyncReport::GetLevel).
    void ReportDesync(const DesyncReport& report);
    // Called for every critical report (DesyncReport::IsCritical).
    void SetCriticalHandler(std::function<void()> handler) { criticalHandler = std::move(handler); }

    // Why this game has no such vehicle, for a report; nothing: it is known why and it is no desync
    // (its first state has just arrived, its first state said it is dead - a wreck gets no copy -, or its player is
    // dead). The server has no copies: nothing (ClientSyncInspector).
    virtual std::optional<std::string> ExplainMissingVehicle([[maybe_unused]] const SharedVehicleReference& vehicle) const
    {
        return std::nullopt;
    }

    const std::deque<Line>& GetLines() const { return lines; }
    // The SyncInspector tab; lines: a copy (it draws on another thread), nothing while it is disabled.
    static void Draw(const std::optional<std::deque<Line>>& lines);

protected:
    // Update's part of the role, after the minute's count.
    virtual void UpdateRole([[maybe_unused]] double now) {}

    double lastNow = 0.0;  // the last Update's time

private:
    void AddLine(Line::Kind kind, const std::string& text);

    std::set<std::string> minuteIssues;  // what was reported this minute, each counted once
    std::deque<Line> lines;
    double nextSummaryTime = -1.0;  // -1: the first update has not set it yet
    std::function<void()> criticalHandler;
};
