// SyncInspector.cpp

#include "debug/SyncInspector.h"

#include "debug/DesyncReport.h"
#include "logging/Log.h"

#include <cstddef>
#include <format>

namespace
{
    constexpr std::size_t MaximumLines = 100;
}

SyncInspector::SyncInspector()
{
    AddLine(Line::Kind::Info, "on: this server's sync-inspector is Enabled");
}

void SyncInspector::Update(double now)
{
    lastNow = now;
    if (nextSummaryTime < 0.0)
    {
        nextSummaryTime = now + SummaryIntervalSeconds;
    }
    else if (now >= nextSummaryTime)
    {
        nextSummaryTime = now + SummaryIntervalSeconds;
        AddLine(Line::Kind::Info, std::format("{} desync issue(s) in the last minute", minuteIssues.size()));
        minuteIssues.clear();
    }
    UpdateRole(now);
}

void SyncInspector::ReportDesync(const DesyncReport& report)
{
    if (minuteIssues.insert(report.GetKey()).second)
    {
        AddLine(report.GetLevel() == DesyncReport::Level::InvalidAction ? Line::Kind::InvalidAction : Line::Kind::Desync,
                report.Describe());
    }
    if (report.IsCritical() && criticalHandler)
    {
        criticalHandler();  // every report: the notice stays while they come
    }
}

void SyncInspector::AddLine(Line::Kind kind, const std::string& text)
{
    Log::Write("SyncInspector: {}{}",
               kind == Line::Kind::Desync          ? "desync: "
               : kind == Line::Kind::InvalidAction ? "invalid action: "
                                                   : "",
               text);
    lines.push_back({kind, text});
    if (lines.size() > MaximumLines)
    {
        lines.pop_front();
    }
}
