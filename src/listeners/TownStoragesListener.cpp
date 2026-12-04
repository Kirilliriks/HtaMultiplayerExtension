// TownStoragesListener.cpp

#include "listeners/TownStoragesListener.h"

bool TownStoragesListener::Start()
{
    return RegisterListener<&TownStoragesListener::OnObjectRepositoryChanged>();
}

void TownStoragesListener::OnObjectRepositoryChanged(const ObjectRepositoryChangedEvent& event)
{
    for (void* const repository : {event.repository, event.previousRepository})
    {
        if (repository != nullptr)
        {
            changed.insert(reinterpret_cast<std::uintptr_t>(repository));
        }
    }
}
