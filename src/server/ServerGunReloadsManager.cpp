// ServerGunReloadsManager.cpp

#include "server/ServerGunReloadsManager.h"

#include "multiplayer/VehiclesManager.h"
#include "logging/Log.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineGun.h"

#include <cstdint>
#include <format>
#include <string>
#include <vector>

namespace
{
    // The reload of a puppet's gun: done when it recharges now (this reload, or one of its own) or its charge
    // refilled at once; not with a full charge or an empty pool.
    bool ReloadPuppetGun(EngineGun& gun)
    {
        if (gun.IsRecharging())
        {
            return true;
        }
        if (gun.GetShellsInCharge() >= gun.GetChargeSize())
        {
            return false;
        }
        return gun.Reload();
    }
}

void ServerGunReloadsManager::Start(const VehiclesManager& newVehiclesManager)
{
    vehiclesManager = &newVehiclesManager;
    session.SetGunReloadHandler([this](const ReceivedGunReload& reload) { ReloadPuppet(reload); });
}

void ServerGunReloadsManager::ReloadPuppet(const ReceivedGunReload& reload)
{
    const WrappedPlayerVehicle* const puppet = vehiclesManager->FindPuppet(reload.playerId);
    const std::vector<EngineGun*> weapons = puppet != nullptr ? puppet->GetWeapons() : std::vector<EngineGun*>();
    std::uint32_t refusedWeapons = 0;
    std::string counts;  // the refused guns' charge and pool here
    for (std::size_t index = 0; index < NetworkProtocol::MaximumWeapons; ++index)
    {
        const std::uint32_t weapon = 1u << index;
        if ((reload.weapons & weapon) != 0 && (index >= weapons.size() || !ReloadPuppetGun(*weapons[index])))
        {
            refusedWeapons |= weapon;
            if (index < weapons.size())
            {
                counts += std::format(", gun {}: charge {} / {}, pool {}", index, weapons[index]->GetShellsInCharge(),
                                      weapons[index]->GetChargeSize(), weapons[index]->GetShellsInPool());
            }
        }
    }
    session.AnswerGunReload(reload.playerId, reload.sequence, refusedWeapons);
    if (refusedWeapons != 0)
    {
        Log::Write("guns: player {}'s puppet could not reload weapons {:#x} (of {:#x}{}{})", reload.playerId,
                   refusedWeapons, reload.weapons, puppet != nullptr ? "" : ", no puppet", counts);
    }
}
