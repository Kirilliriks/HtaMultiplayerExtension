// ClientGunReloadsManager.cpp

#include "client/ClientGunReloadsManager.h"

#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "logging/Log.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineGun.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace
{
    // The own truck's weapons of these bits (their index) that recharge stop recharging: a reload the server does
    // not make.
    void CancelRecharging(const std::vector<EngineGun*>& weapons, std::uint32_t weaponBits)
    {
        for (std::size_t index = 0; index < weapons.size() && index < NetworkProtocol::MaximumWeapons; ++index)
        {
            if ((weaponBits & (1u << index)) != 0 && weapons[index]->IsRecharging())
            {
                weapons[index]->CancelRecharging();
            }
        }
    }
}

bool ClientGunReloadsManager::Start(EngineProtocolScheduler& newScheduler)
{
    scheduler = &newScheduler;
    listener.SetReloadHandler([this](int gunId) { OnReload(gunId); });
    session.SetGunReloadAnswerHandler([this](const GunReloadAnswer& answer) { OnAnswer(answer); });
    return listener.Start();
}

void ClientGunReloadsManager::OnReload(int gunId)
{
    if (!session.IsStarted() || !session.IsConnected())
    {
        return;  // alone, the game's own
    }
    reloaded.insert(gunId);
    if (!scheduler->IsScheduled(sendTask))
    {
        sendTask = scheduler->RunNextFrame([this] { SendReloads(); });
    }
}

void ClientGunReloadsManager::SendReloads()
{
    const std::set<int> guns = std::exchange(reloaded, {});
    const std::vector<EngineGun*> weapons = WrappedPlayerVehicle::Find().GetWeapons();
    std::uint32_t reloadedWeapons = 0;
    for (std::size_t index = 0; index < weapons.size() && index < NetworkProtocol::MaximumWeapons; ++index)
    {
        if (guns.contains(weapons[index]->GetId()))
        {
            reloadedWeapons |= 1u << index;
        }
    }
    if (reloadedWeapons != 0 && !session.RequestGunReload(reloadedWeapons))
    {
        CancelRecharging(weapons, reloadedWeapons);
        Log::Write("guns: the reload of weapons {:#x} cannot go to the host (too many wait); their recharging stopped",
                   reloadedWeapons);
    }
}

void ClientGunReloadsManager::OnAnswer(const GunReloadAnswer& answer)
{
    if (answer.refusedWeapons == 0)
    {
        return;
    }
    CancelRecharging(WrappedPlayerVehicle::Find().GetWeapons(), answer.refusedWeapons);
    Log::Write("guns: the host could not reload weapons {:#x} (of {:#x}); their recharging stopped",
               answer.refusedWeapons, answer.weapons);
}
