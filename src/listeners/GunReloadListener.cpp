// GunReloadListener.cpp

#include "listeners/GunReloadListener.h"

bool GunReloadListener::Start()
{
    return RegisterListener<&GunReloadListener::OnGunReload>();
}

void GunReloadListener::OnGunReload(const GunReloadEvent& event)
{
    if (event.started != 0 && event.objectId >= 0 && reloadHandler)
    {
        reloadHandler(event.objectId);
    }
}
