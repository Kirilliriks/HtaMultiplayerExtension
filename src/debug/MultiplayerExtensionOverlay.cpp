// MultiplayerExtensionOverlay.cpp

#include "debug/MultiplayerExtensionOverlay.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <format>
#include <iterator>
#include <utility>

namespace
{
    template <typename... Arguments>
    void TextLine(std::format_string<Arguments...> format, Arguments&&... arguments)
    {
        const std::string text = std::format(format, std::forward<Arguments>(arguments)...);
        ImGui::TextUnformatted(text.data(), text.data() + text.size());
    }

    std::string DescribePing(double seconds)
    {
        return seconds >= 0.0 ? std::format("{:.0f} ms", seconds * 1000.0) : std::string("-");
    }

    std::string DescribeMoney(std::int32_t money)
    {
        return money >= 0 ? std::to_string(money) : std::string("-");
    }

#ifdef MULTIPLAYER_EXTENSION_DEBUG
    // in NetworkProtocol::BotBehaviour's order
    constexpr const char* BehaviourNames[] = {"NoMove", "FollowNearPlayer", "Circling", "OriginalAI"};
    constexpr int BehaviourCount = static_cast<int>(std::size(BehaviourNames));
#endif


    // EngineGame::Relationship: 1 enemy, 2 neutral, 3 ally, 4 the same side (0: not known)
    ImVec4 GetRelationshipColour(int relationship)
    {
        switch (relationship)
        {
        case 1: return ImVec4(0.95f, 0.30f, 0.30f, 1.0f);  // enemy: red
        case 2: return ImVec4(0.65f, 0.65f, 0.65f, 1.0f);  // neutral: gray
        case 3:
        case 4: return ImVec4(0.35f, 0.85f, 0.35f, 1.0f);  // friendly: green
        default: return ImGui::GetStyleColorVec4(ImGuiCol_Text);
        }
    }

    const char* DescribeRelationship(int relationship)
    {
        switch (relationship)
        {
        case 1: return "enemy";
        case 2: return "neutral";
        case 3: return "ally";
        case 4: return "own side";
        default: return "?";
        }
    }

    std::string DescribeSide(int belong, int relationship)
    {
        return std::format("{}{} ({})", belong, belong == EngineGame::PlayerBelong ? " players" : "", DescribeRelationship(relationship));
    }

    using Category = MultiplayerExtensionOverlay::Status::TruckOptions::Category;

    std::string Lower(std::string_view text)
    {
        std::string result(text);
        for (char& letter : result)
        {
            letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
        }
        return result;
    }

    bool Matches(std::string_view text, const std::string& wanted)
    {
        return wanted.empty() || Lower(text).find(wanted) != std::string::npos;
    }

    // A list's combo opened, with the filter typed into it (emptied as it opens); false: closed.
    bool BeginPick(const char* label, const std::string& chosen, char* filter, std::size_t filterSize)
    {
        ImGui::SetNextItemWidth(240.0f);
        if (!ImGui::BeginCombo(label, chosen.empty() ? "(choose)" : chosen.c_str(), ImGuiComboFlags_HeightLarge))
        {
            return false;
        }
        if (ImGui::IsWindowAppearing())
        {
            filter[0] = '\0';
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::InputText("##filter", filter, filterSize);
        return true;
    }

    // A list of names with a filter typed in it (the case does not matter); the one clicked is chosen.
    void PickName(const char* label, const std::vector<std::string>& names, std::string& chosen, char* filter,
                  std::size_t filterSize)
    {
        if (!BeginPick(label, chosen, filter, filterSize))
        {
            return;
        }
        const std::string wanted = Lower(filter);
        for (const std::string& name : names)
        {
            if (Matches(name, wanted) && ImGui::Selectable(name.c_str(), name == chosen))
            {
                chosen = name;
            }
        }
        ImGui::EndCombo();
    }

    void DrawCategory(const Category& category, std::string& chosen)
    {
        for (const Category& child : category.categories)
        {
            if (ImGui::TreeNode(child.name.c_str()))
            {
                DrawCategory(child, chosen);
                ImGui::TreePop();
            }
        }
        for (const std::string& name : category.names)
        {
            if (ImGui::Selectable(name.c_str(), name == chosen))
            {
                chosen = name;
            }
        }
    }

    // the names whose name or category matches, flat, each with its category
    void DrawMatches(const Category& category, const std::string& path, const std::string& wanted, std::string& chosen)
    {
        for (const Category& child : category.categories)
        {
            DrawMatches(child, path.empty() ? child.name : path + " / " + child.name, wanted, chosen);
        }
        for (const std::string& name : category.names)
        {
            const std::string label = (path.empty() ? name : name + "  (" + path + ")") + "##" + name;
            if ((Matches(name, wanted) || Matches(path, wanted)) && ImGui::Selectable(label.c_str(), name == chosen))
            {
                chosen = name;
            }
        }
    }

    // A list of names in categories: a tree; with a filter typed, the matching names flat.
    void PickName(const char* label, const Category& names, std::string& chosen, char* filter, std::size_t filterSize)
    {
        if (!BeginPick(label, chosen, filter, filterSize))
        {
            return;
        }
        if (const std::string wanted = Lower(filter); wanted.empty())
        {
            DrawCategory(names, chosen);
        }
        else
        {
            DrawMatches(names, std::string(), wanted, chosen);
        }
        ImGui::EndCombo();
    }

    std::string DescribeHealth(const MultiplayerExtensionOverlay::Status::Vehicle& vehicle)
    {
        return vehicle.exists ? std::format("{:.0f}", vehicle.health) : std::string("-");
    }
}

void MultiplayerExtensionOverlay::Publish(const Status& status)
{
    const std::lock_guard lock(statusMutex);
    publishedStatus = status;
    statusPublished = true;
    publishTime = std::chrono::steady_clock::now();
}

std::vector<MultiplayerExtensionOverlay::Request> MultiplayerExtensionOverlay::TakeRequests()
{
    const std::lock_guard lock(statusMutex);
    std::vector<Request> taken;
    taken.swap(requests);
    return taken;
}

void MultiplayerExtensionOverlay::AddRequest(const Request& request)
{
    const std::lock_guard lock(statusMutex);
    requests.push_back(request);
}

// A release build: an admin's game only (the host role, every player with the host's [coop]
// all-player-admins), in a co-op game.
bool MultiplayerExtensionOverlay::MayShow() const
{
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    return true;
#else
    const std::lock_guard lock(statusMutex);
    return statusPublished && publishedStatus.sessionStarted && publishedStatus.admin;
#endif
}

void MultiplayerExtensionOverlay::DrawContent()
{
    Status status;
    bool published = false;
    double secondsSincePublish = 0.0;
    {
        const std::lock_guard lock(statusMutex);
        published = statusPublished;
        status = publishedStatus;
        secondsSincePublish = std::chrono::duration<double>(std::chrono::steady_clock::now() - publishTime).count();
    }
    if (!ImGui::BeginTabBar("tabs"))
    {
        return;
    }
    if (ImGui::BeginTabItem("Info"))
    {
        if (published)
        {
            DrawInfo(status, secondsSincePublish);
        }
        else
        {
            ImGui::TextUnformatted("no tick yet (no level running)");
        }
        if (published && status.dedicatedServer)
        {
            // its shown window's sound: music, speech and effects together
            ImGui::Separator();
            if (ImGui::SliderFloat("Sound volume", &soundVolume, 0.0f, 100.0f, "%.0f%%"))
            {
                AddRequest({.kind = Request::Kind::SetSoundVolume, .amount = soundVolume / 100.0f});
            }
        }
        ImGui::Separator();
        DrawWindowControls();
        ImGui::EndTabItem();
    }
    // the admins' tabs: the host, and every player with the host's [coop] all-player-admins
    const bool admin = published && status.sessionStarted && status.admin;
    if (admin && ImGui::BeginTabItem("Admin"))
    {
        DrawAdmin(status);
        ImGui::EndTabItem();
    }
    if (admin && ImGui::BeginTabItem("Players"))
    {
        DrawPlayers(status);
        ImGui::EndTabItem();
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if (admin && ImGui::BeginTabItem("Bots"))
    {
        DrawBots(status);
        ImGui::EndTabItem();
    }
#endif
    if (ImGui::BeginTabItem("Scripts"))
    {
        // for the scripts' writers: their changes without a restart (the windows they open take them at their next open)
        ImGui::TextUnformatted("server\\scripts\\server_global.xml of this game");
        if (ImGui::Button("Reload Scripts"))
        {
            AddRequest({.kind = Request::Kind::ReloadScripts});
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("its triggers anew (the log tells how many, or what is wrong)");
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Console"))
    {
        if (ImGui::BeginTabBar("console"))
        {
            if (ImGui::BeginTabItem("Game"))
            {
                DrawLogLines();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("SyncInspector"))
            {
                SyncInspector::Draw(status.syncInspector);
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
    if (truckWindowOpen && admin)
    {
        DrawTruckChange(status);
        if (!truckWindowOpen)
        {
            AddRequest({.kind = Request::Kind::ShowTruckOptions});  // closed
        }
    }
}

void MultiplayerExtensionOverlay::DrawInfo(const Status& status, double secondsSincePublish)
{
    TextLine("multiplayer-extension {}", status.moduleVersion);
    if (!status.networkRunning)
    {
        ImGui::TextUnformatted("co-op off (see the log)");
        return;
    }
    if (!status.sessionStarted)
    {
        ImGui::TextUnformatted("Role: playing alone");
    }
    else if (status.host)
    {
        TextLine("Role: host{}", status.admin ? " (admin)" : "");
    }
    else
    {
        TextLine("Role: client, {}{}", status.connected ? "connected" : "NOT connected",
                 status.admin ? " (admin)" : "");
    }
    TextLine("Player: {} (id {})", status.localPlayerName, status.localPlayerId);
    if (status.sessionStarted)
    {
        TextLine("Server: {}", status.serverName);
        if (!status.host)
        {
            TextLine("Ping: {}", DescribePing(status.serverPing));
            if (status.serverTicksPerSecond >= 0.0f)
            {
                TextLine("Server tick rate: {:.1f} ticks/s", status.serverTicksPerSecond);
            }
        }
    }
    TextLine("FPS: {:.0f}", ImGui::GetIO().Framerate);
    if (status.hasLocalVehicle)
    {
        TextLine("Position: {:.1f}, {:.1f}, {:.1f}", status.localPosition.x, status.localPosition.y,
                 status.localPosition.z);
    }
    else
    {
        TextLine("Position: - ({})", status.localVehicleFailure);
    }
    TextLine("Money: {}", DescribeMoney(status.localMoney));
    if (ImGui::CollapsingHeader("Details"))
    {
        TextLine("tick {}, last {:.1f} s ago", status.tickCount, secondsSincePublish);
        TextLine("{} puppet(s), {} snap(s), {} world vehicle(s)", status.puppetCount, status.snapCount,
                 status.worldVehicleCount);
    }
}

void MultiplayerExtensionOverlay::DrawAdmin(const Status& status)
{
    using Kind = Request::Kind;
    const SharedVehicleReference own{SharedVehicleReference::Kind::Player, status.localPlayerId};
    if (!status.host && status.sessionStarted && status.serverViewExposed)
    {
        // a dedicated server's window: its world as it runs there (Players tab: whose truck it follows)
        ImGui::SeparatorText("Server window");
        if (ImGui::Button("Show"))
        {
            AddRequest({.kind = Kind::ShowServerView, .amount = 1.0f});
        }
        ImGui::SameLine();
        if (ImGui::Button("Hide"))
        {
            AddRequest({.kind = Kind::ShowServerView, .amount = 0.0f});
        }
    }
    ImGui::TextUnformatted("Your own truck");
    ImGui::SeparatorText("Teleport");
    ImGui::InputFloat3("Coordinates", teleportPosition, "%.1f");
    if (ImGui::Button("Teleport"))
    {
        AddRequest({.kind = Kind::TeleportToPosition,
                    .target = own,
                    .position = Vector3(teleportPosition[0], teleportPosition[1], teleportPosition[2])});
    }
    ImGui::SameLine();
    if (ImGui::Button("Teleport at aim point"))
    {
        AddRequest({.kind = Kind::TeleportToAimPoint, .target = own});
    }
    ImGui::SameLine();
    if (ImGui::Button("Teleport to navigation point"))
    {
        AddRequest({.kind = Kind::TeleportToNavPoint, .target = own});
    }
    ImGui::SameLine();
    if (ImGui::Button("Use my position") && status.hasLocalVehicle)
    {
        teleportPosition[0] = status.localPosition.x;
        teleportPosition[1] = status.localPosition.y;
        teleportPosition[2] = status.localPosition.z;
    }
    ImGui::SeparatorText("Repair");
    if (ImGui::Button("Repair##own"))
    {
        AddRequest({.kind = Kind::Repair, .target = own});
    }
    const auto local = std::ranges::find_if(status.players, [](const Status::Player& player) { return player.local; });
    DrawTruckStateButtons(local != status.players.end() ? &*local : nullptr, "own");
    ImGui::SeparatorText("Money");
    ImGui::InputInt("Money##own", &ownMoney, 100, 1000);
    ownMoney = std::max(ownMoney, 0);
    ImGui::SameLine();
    if (ImGui::Button("Set Money##own"))
    {
        AddRequest({.kind = Kind::SetMoney, .target = own, .amount = static_cast<float>(ownMoney)});
    }
    ImGui::SeparatorText("World");
    // the host's infection zones send their gangs again as soon as the game lets them (a truck inside one)
    if (ImGui::Button("Clear infection-zone timers"))
    {
        AddRequest({.kind = Kind::ResetInfectionZones});
    }
    ImGui::SeparatorText("Caravan");
    // a lifeline for members that cannot reach the story teller
    if (ImGui::Button("Caravan teleport"))
    {
        AddRequest({.kind = Kind::CaravanTeleport});
    }
    ImGui::SetItemTooltip("Every other caravan member to a free place next to the story teller's truck");
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if (status.host)
    {
        // the vote popup on every member's screen (VotingManager), with no system behind it
        ImGui::SeparatorText("Votes");
        if (ImGui::Button("Test vote (half)"))
        {
            AddRequest({.kind = Kind::StartTestVoteHalf});
        }
        ImGui::SameLine();
        if (ImGui::Button("Test vote (all)"))
        {
            AddRequest({.kind = Kind::StartTestVoteAll});
        }
    }
#endif
}

void MultiplayerExtensionOverlay::DrawPlayers(const Status& status)
{
    const Status::Player* selected = nullptr;
    constexpr ImGuiTableFlags TableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg;
    if (ImGui::BeginTable("players", 6, TableFlags))
    {
        ImGui::TableSetupColumn("name");
        ImGui::TableSetupColumn("id");
        ImGui::TableSetupColumn("ping");
        ImGui::TableSetupColumn("truck");
        ImGui::TableSetupColumn("health");
        ImGui::TableSetupColumn("last state");
        ImGui::TableHeadersRow();
        for (const Status::Player& player : status.players)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const std::string label =
                std::format("{}{}{}{}{}##{}", player.name.empty() ? "?" : player.name, player.hostRole ? " (host role)" : "",
                            player.leader ? " (leader)" : "", player.storyTeller ? " (story teller)" : "",
                            player.local ? " (you)" : "", player.playerId);
            if (ImGui::Selectable(label.c_str(), selectedPlayerId == player.playerId,
                                  ImGuiSelectableFlags_SpanAllColumns))
            {
                selectedPlayerId = player.playerId;
                if (truckWindowOpen && truckPlayerId != player.playerId)
                {
                    ShowTruckChange(player.playerId);  // the open window follows the selection
                }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
                if (status.host)  // the server's shown window
                {
                    AddRequest({.kind = Request::Kind::WatchPlayer,
                                .target = {SharedVehicleReference::Kind::Player, static_cast<PlayerId>(player.playerId)}});
                }
#endif
            }
            if (selectedPlayerId == player.playerId)
            {
                selected = &player;
            }
            ImGui::TableNextColumn();
            TextLine("{}", player.playerId);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(DescribePing(player.ping).c_str());  // to the host (an admin knows them all)
            ImGui::TableNextColumn();
            if (player.destroyed)
            {
                ImGui::TextUnformatted("destroyed");
            }
            else if (player.vehicle.exists)
            {
                TextLine("{:.0f}, {:.0f}, {:.0f}", player.vehicle.position.x, player.vehicle.position.y,
                         player.vehicle.position.z);
            }
            else
            {
                ImGui::TextUnformatted("none");
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(player.destroyed ? "0" : DescribeHealth(player.vehicle).c_str());
            ImGui::TableNextColumn();
            if (player.local)
            {
                ImGui::TextUnformatted("-");
            }
            else
            {
                TextLine("{:.1f} s ago", player.secondsSinceState);
            }
        }
        ImGui::EndTable();
    }
    const std::string title = selected != nullptr ? "Player: " + selected->name : "Player: select one";
    ImGui::SeparatorText(title.c_str());
    const SharedVehicleReference target = selected != nullptr
                                              ? SharedVehicleReference{SharedVehicleReference::Kind::Player, selected->playerId}
                                              : SharedVehicleReference{};
    DrawVehicleActions(status, target, selected != nullptr && selected->local, playerInputs);
    ImGui::BeginDisabled(selected == nullptr);
    ImGui::InputInt("##money", &playerMoney, 100, 1000);
    playerMoney = std::max(playerMoney, 0);
    ImGui::SameLine();
    if (ImGui::Button("Set Money##player") && selected != nullptr)
    {
        AddRequest({.kind = Request::Kind::SetMoney, .target = target, .amount = static_cast<float>(playerMoney)});
    }
    if (ImGui::Button("Change Truck") && selected != nullptr)
    {
        ShowTruckChange(selected->playerId);
    }
    ImGui::EndDisabled();
    // not the own player (the server refuses the host-role player's: its leave ends the server)
    ImGui::BeginDisabled(selected == nullptr || selected->local);
    if (ImGui::Button("Kick") && selected != nullptr)
    {
        AddRequest({.kind = Request::Kind::KickPlayer, .target = target});
    }
    ImGui::SetItemTooltip("Out of the session; it may join again");
    ImGui::SameLine();
    if (ImGui::Button("Ban") && selected != nullptr)
    {
        AddRequest({.kind = Request::Kind::BanPlayer, .target = target});
    }
    ImGui::SetItemTooltip("Out of the session and kept out: the server's banned.toml (delete its entry to lift it)");
    ImGui::EndDisabled();
    DrawTruckStateButtons(selected, "player");
    if (selected != nullptr)
    {
        ImGui::SeparatorText("Selected vehicle");
        TextLine("Money: {}", DescribeMoney(selected->money));
        if (selected->destroyed)
        {
            ImGui::TextUnformatted("Destroyed");
        }
        DrawVehicleInfo(status, selected->vehicle);
    }
}

#ifdef MULTIPLAYER_EXTENSION_DEBUG
void MultiplayerExtensionOverlay::DrawBots(const Status& status)
{
    using Kind = Request::Kind;
    if (ImGui::Button("Spawn new bot"))
    {
        AddRequest({.kind = Kind::SpawnBot});
    }
    ImGui::SameLine();
    if (ImGui::Button("Remove all bots"))
    {
        AddRequest({.kind = Kind::RemoveAllBots});
    }
    ImGui::SameLine();
    TextLine("{} bot(s)", status.bots.size());

    const Status::Bot* selected = nullptr;
    constexpr ImGuiTableFlags TableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg;
    if (ImGui::BeginTable("bots", 5, TableFlags))
    {
        ImGui::TableSetupColumn("name");
        ImGui::TableSetupColumn("id");
        ImGui::TableSetupColumn("health");
        ImGui::TableSetupColumn("distance");
        ImGui::TableSetupColumn("behaviour");
        ImGui::TableHeadersRow();
        for (const Status::Bot& bot : status.bots)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const std::string label = std::format("{}##{}", bot.name, bot.objectId);
            if (ImGui::Selectable(label.c_str(), selectedBotId == bot.objectId, ImGuiSelectableFlags_SpanAllColumns))
            {
                selectedBotId = bot.objectId;
            }
            if (selectedBotId == bot.objectId)
            {
                selected = &bot;
            }
            ImGui::TableNextColumn();
            TextLine("{}", bot.objectId);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(bot.destroyed ? "destroyed" : DescribeHealth(bot.vehicle).c_str());
            ImGui::TableNextColumn();
            if (status.hasLocalVehicle && bot.vehicle.exists)
            {
                TextLine("{:.0f} m", (bot.vehicle.position - status.localPosition).Length());
            }
            else
            {
                ImGui::TextUnformatted("-");
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(bot.behaviour >= 0 && bot.behaviour < BehaviourCount ? BehaviourNames[bot.behaviour]
                                                                                       : "-");
        }
        ImGui::EndTable();
    }

    const std::string title = selected != nullptr ? "Bot: " + selected->name : "Bot: select one";
    ImGui::SeparatorText(title.c_str());
    const SharedVehicleReference target = selected != nullptr
                                              ? SharedVehicleReference{SharedVehicleReference::Kind::World, selected->objectId}
                                              : SharedVehicleReference{};
    DrawVehicleActions(status, target, false, botInputs);
    ImGui::BeginDisabled(selected == nullptr);
    ImGui::Combo("Behaviour Mode", &botBehaviour, BehaviourNames, BehaviourCount);
    ImGui::SameLine();
    if (ImGui::Button("Apply Behaviour"))
    {
        AddRequest({.kind = Kind::SetBotBehaviour,
                    .target = target,
                    .behaviour = static_cast<NetworkProtocol::BotBehaviour>(botBehaviour)});
    }
    if (ImGui::Button("Remove##bot"))
    {
        AddRequest({.kind = Kind::RemoveBot, .target = target});
    }
    ImGui::EndDisabled();
    if (selected != nullptr)
    {
        ImGui::SeparatorText("Selected vehicle");
        TextLine("Behaviour: {}", selected->behaviour >= 0 && selected->behaviour < BehaviourCount
                                      ? BehaviourNames[selected->behaviour]
                                      : "- (the host knows it)");
        if (selected->destroyed)
        {
            ImGui::TextUnformatted("Destroyed");
        }
        DrawVehicleInfo(status, selected->vehicle);
    }
}
#endif

void MultiplayerExtensionOverlay::DrawVehicleActions(const Status& status, const SharedVehicleReference& target,
                                                     bool own, VehicleActionInputs& inputs)
{
    using Kind = Request::Kind;
    ImGui::BeginDisabled(target.kind == SharedVehicleReference::Kind::None);
    ImGui::BeginDisabled(own);
    if (ImGui::Button("Teleport to selected vehicle"))
    {
        AddRequest({.kind = Kind::TeleportToVehicle, .target = target});
    }
    ImGui::SameLine();
    if (ImGui::Button("Teleport selected vehicle to my vehicle"))
    {
        AddRequest({.kind = Kind::TeleportVehicleHere, .target = target});
    }
    ImGui::EndDisabled();
    if (ImGui::Button("Teleport selected vehicle to navigation point"))
    {
        AddRequest({.kind = Kind::TeleportToNavPoint, .target = target});
    }
    if (ImGui::Button("Repair"))
    {
        AddRequest({.kind = Kind::Repair, .target = target});
    }
    ImGui::SameLine();
    if (ImGui::Button("Refuel"))
    {
        AddRequest({.kind = Kind::Refuel, .target = target});
    }
    ImGui::SameLine();
    if (ImGui::Button("Restock Ammo"))
    {
        AddRequest({.kind = Kind::RestockAmmo, .target = target});
    }
    ImGui::InputFloat("##health", &inputs.health, 100.0f, 1000.0f, "%.0f");
    inputs.health = std::max(inputs.health, 0.0f);
    ImGui::SameLine();
    if (ImGui::Button("Set Health"))
    {
        AddRequest({.kind = Kind::SetHealth, .target = target, .amount = inputs.health});
    }
    ImGui::InputFloat("##fuel", &inputs.fuel, 10.0f, 100.0f, "%.0f");
    inputs.fuel = std::max(inputs.fuel, 0.0f);
    ImGui::SameLine();
    if (ImGui::Button("Set Fuel"))
    {
        AddRequest({.kind = Kind::SetFuel, .target = target, .amount = inputs.fuel});
    }
    DrawSideCombo(status, inputs.belong);
    ImGui::SameLine();
    if (ImGui::Button("Change Side"))
    {
        AddRequest({.kind = Kind::SetSide, .target = target, .belong = inputs.belong});
    }
    ImGui::EndDisabled();
}

void MultiplayerExtensionOverlay::DrawTruckStateButtons(const Status::Player* player, const std::string& idSuffix)
{
    using Kind = Request::Kind;
    const SharedVehicleReference target =
        player != nullptr ? SharedVehicleReference{SharedVehicleReference::Kind::Player, player->playerId}
                          : SharedVehicleReference{};
    const bool invincible = player != nullptr && player->invincible;
    const bool noCollision = player != nullptr && player->noCollision;
    ImGui::BeginDisabled(player == nullptr);
    const std::string invincibility =
        std::string(invincible ? "Disable invincibility" : "Enable invincibility") + "##" + idSuffix;
    if (ImGui::Button(invincibility.c_str()))
    {
        AddRequest({.kind = Kind::SetInvincible, .target = target, .amount = invincible ? 0.0f : 1.0f});
    }
    ImGui::SameLine();
    const std::string collision =
        std::string(noCollision ? "Disable no collision" : "Enable no collision") + "##" + idSuffix;
    if (ImGui::Button(collision.c_str()))
    {
        AddRequest({.kind = Kind::SetNoCollision, .target = target, .amount = noCollision ? 0.0f : 1.0f});
    }
    ImGui::EndDisabled();
}

// The sides of the vehicles in the game (and the players'), each in the colour of what the own
// truck's side thinks of it; another belong can be typed in.
void MultiplayerExtensionOverlay::DrawSideCombo(const Status& status, int& belong)
{
    const auto find = [&](int wanted) {
        const auto side = std::ranges::find(status.sides, wanted, &Status::Side::belong);
        return side != status.sides.end() ? side->relationship : 0;
    };
    const int chosenRelationship = find(belong);
    ImGui::SetNextItemWidth(ImGui::CalcItemWidth() * 0.6f);
    ImGui::PushStyleColor(ImGuiCol_Text, GetRelationshipColour(chosenRelationship));
    const bool open = ImGui::BeginCombo("##side", DescribeSide(belong, chosenRelationship).c_str());
    ImGui::PopStyleColor();
    if (open)
    {
        for (const Status::Side& side : status.sides)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, GetRelationshipColour(side.relationship));
            const std::string label = DescribeSide(side.belong, side.relationship) + "##" + std::to_string(side.belong);
            if (ImGui::Selectable(label.c_str(), side.belong == belong))
            {
                belong = side.belong;
            }
            ImGui::PopStyleColor();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::CalcItemWidth() * 0.4f);
    ImGui::InputInt("##belong", &belong, 0, 0);
}

void MultiplayerExtensionOverlay::DrawVehicleInfo(const Status& status, const Status::Vehicle& vehicle)
{
    if (!vehicle.exists)
    {
        ImGui::TextUnformatted("No vehicle in this game");
        return;
    }
    TextLine("Vehicle: {} (object {})", vehicle.prototypeName, vehicle.objectId);
    TextLine("Health: {:.0f} / {:.0f}", vehicle.health, vehicle.maximumHealth);
    if (vehicle.fuel >= 0.0f)
    {
        TextLine("Fuel: {:.0f} / {:.0f}", vehicle.fuel, vehicle.maximumFuel);
    }
    else
    {
        ImGui::TextUnformatted("Fuel: - (no chassis)");
    }
    ImGui::TextUnformatted("Side:");
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, GetRelationshipColour(vehicle.relationship));
    ImGui::TextUnformatted(DescribeSide(vehicle.belong, vehicle.relationship).c_str());
    ImGui::PopStyleColor();
    TextLine("Position: {:.1f}, {:.1f}, {:.1f}", vehicle.position.x, vehicle.position.y, vehicle.position.z);
    if (status.hasLocalVehicle)
    {
        TextLine("Distance: {:.0f} m", (vehicle.position - status.localPosition).Length());
    }
    if (vehicle.guns.empty())
    {
        ImGui::TextUnformatted("Guns: none");
    }
    for (const Status::Vehicle::Gun& gun : vehicle.guns)
    {
        TextLine("Gun {}: charge {} / {}, pool {} / {}", gun.prototypeName, gun.shellsInCharge, gun.chargeSize,
                 gun.shellsInPool, gun.fullShellsInPool);
    }
}

// The Truck Change window opened for that player, its choices cleared; the game reads that player's truck for it.
void MultiplayerExtensionOverlay::ShowTruckChange(int playerId)
{
    truckWindowOpen = true;
    truckPlayerId = playerId;
    chosenKind.clear();
    chosenTruck.clear();
    chosenParts.clear();
    chosenItem.clear();
    AddRequest({.kind = Request::Kind::ShowTruckOptions,
                .target = {SharedVehicleReference::Kind::Player, static_cast<PlayerId>(playerId)}});
}

// The Truck Change window: the player's truck replaced by a new one of a type, a part put on a slot (only
// those the game lets on it, as this game has the truck), items put into or taken out of its trunk. Each
// is an admin command, done by the host with its puppet of the truck.
void MultiplayerExtensionOverlay::DrawTruckChange(const Status& status)
{
    using Kind = Request::Kind;
    ImGui::SetNextWindowSize(ImVec2(560.0f, 600.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Truck Change", &truckWindowOpen))
    {
        ImGui::End();
        return;
    }
    const auto player = std::ranges::find(status.players, truckPlayerId, &Status::Player::playerId);
    const Status::TruckOptions* const options =
        status.truckOptions != nullptr && status.truckOptions->playerId == truckPlayerId ? status.truckOptions.get()
                                                                                         : nullptr;
    if (player == status.players.end())
    {
        ImGui::TextUnformatted("The player is not in the game");
    }
    else if (options == nullptr || !options->truckFound)
    {
        TextLine("Player: {} - {}", player->name, options == nullptr ? "reading its truck" : "no truck in this game");
    }
    else
    {
        const SharedVehicleReference target{SharedVehicleReference::Kind::Player, static_cast<PlayerId>(truckPlayerId)};
        TextLine("Player: {} - {}", player->name, player->vehicle.prototypeName);
        ImGui::SeparatorText("Truck (a new one, its trunk empty)");
        PickName("Kind", options->kinds, chosenKind, nameFilter, sizeof(nameFilter));
        ImGui::SameLine();
        ImGui::BeginDisabled(chosenKind.empty());
        if (ImGui::Button("Change Truck##kind"))
        {
            AddRequest({.kind = Kind::ChangeTruck, .target = target, .prototypeName = chosenKind});
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("default parts: the first cabin and basket that fit, no guns");
        PickName("Prefab", options->prefabs, chosenTruck, nameFilter, sizeof(nameFilter));
        ImGui::SameLine();
        ImGui::BeginDisabled(chosenTruck.empty());
        if (ImGui::Button("Change Truck##prefab"))
        {
            AddRequest({.kind = Kind::ChangeTruck, .target = target, .prototypeName = chosenTruck});
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("the prefab's own parts");
        ImGui::SeparatorText("Parts");
        // each column as wide as its content, the player may drag it wider
        if (ImGui::BeginTable("slots", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable |
                                               ImGuiTableFlags_SizingFixedFit))
        {
            ImGui::TableSetupColumn("slot");
            ImGui::TableSetupColumn("part");
            ImGui::TableSetupColumn("new part");
            ImGui::TableHeadersRow();
            for (const Status::TruckOptions::Slot& slot : options->slots)
            {
                ImGui::PushID(slot.name.c_str());
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(slot.name.c_str());
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(slot.part.empty() ? "-" : slot.part.c_str());
                ImGui::TableNextColumn();
                std::string& chosen = chosenParts[slot.name];
                PickName("##part", slot.fitting, chosen, nameFilter, sizeof(nameFilter));
                ImGui::SameLine();
                ImGui::BeginDisabled(chosen.empty());
                if (ImGui::Button("Set"))
                {
                    AddRequest({.kind = Kind::SetPart, .target = target, .prototypeName = chosen, .slotName = slot.name});
                }
                ImGui::EndDisabled();
                if (!slot.body)
                {
                    ImGui::SameLine();
                    ImGui::BeginDisabled(slot.part.empty());
                    if (ImGui::Button("Take off"))
                    {
                        AddRequest({.kind = Kind::SetPart, .target = target, .slotName = slot.name});
                    }
                    ImGui::EndDisabled();
                }
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::SeparatorText("Trunk");
        ImGui::SetNextItemWidth(120.0f);
        ImGui::InputInt("Amount", &itemAmount, 1, 10);
        itemAmount = std::clamp(itemAmount, 1, 10000);
        PickName("##item", options->items, chosenItem, nameFilter, sizeof(nameFilter));
        ImGui::SameLine();
        ImGui::BeginDisabled(chosenItem.empty());
        if (ImGui::Button("Add"))
        {
            AddRequest({.kind = Kind::AddItems, .target = target, .amount = static_cast<float>(itemAmount),
                        .prototypeName = chosenItem});
        }
        ImGui::EndDisabled();
        if (options->trunk.empty())
        {
            ImGui::TextUnformatted("The trunk is empty");
        }
        for (const auto& [itemName, amount] : options->trunk)
        {
            ImGui::PushID(itemName.c_str());
            if (ImGui::Button("Remove"))
            {
                AddRequest({.kind = Kind::RemoveItems, .target = target, .amount = static_cast<float>(itemAmount),
                            .prototypeName = itemName});
            }
            ImGui::SameLine();
            TextLine("{} x{}", itemName, amount);
            ImGui::PopID();
        }
    }
    ImGui::End();
}
