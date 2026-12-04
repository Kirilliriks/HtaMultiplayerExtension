// AppearanceListener.cpp

#include "listeners/AppearanceListener.h"

bool AppearanceListener::Start()
{
    return RegisterListener<&AppearanceListener::OnVehicleAppearance>();
}

void AppearanceListener::OnVehicleAppearance(const VehicleAppearanceEvent& event)
{
    if (event.objectId >= 0)
    {
        changed.insert(event.objectId);
    }
}
