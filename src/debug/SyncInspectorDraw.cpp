// SyncInspectorDraw.cpp - SyncInspector's tab in the ImGui window.

#include "debug/SyncInspector.h"

#include <imgui.h>

void SyncInspector::Draw(const std::optional<std::deque<Line>>& lines)
{
    if (!lines)
    {
        ImGui::TextUnformatted("Off: the server's sync-inspector is Disabled (coop-mode.toml).");
        return;
    }
    for (const Line& line : *lines)
    {
        const ImVec4 colour = line.kind == Line::Kind::Desync          ? ImVec4(1.0f, 0.65f, 0.25f, 1.0f)
                              : line.kind == Line::Kind::InvalidAction ? ImVec4(1.0f, 0.35f, 0.35f, 1.0f)
                                                                       : ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, colour);
        ImGui::TextWrapped("%s", line.text.c_str());
        ImGui::PopStyleColor();
    }
}
