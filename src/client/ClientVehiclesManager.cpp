// ClientVehiclesManager.cpp

#include "client/ClientVehiclesManager.h"

void ClientVehiclesManager::UpdatePuppet(PlayerId playerId, Puppet& puppet, const RemotePlayer& player,
                                         [[maybe_unused]] double now)
{
    if (unsigned& applied = appliedAppearanceVersions[playerId]; player.appearanceVersion != applied)
    {
        puppet.GetController().ApplyAppearance(player.appearance);
        applied = player.appearanceVersion;
    }
    puppet.GetController().UpdateHealth(player.vehicle.health);
}
