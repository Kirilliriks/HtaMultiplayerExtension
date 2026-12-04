// ClientRelationsManager.cpp

#include "client/ClientRelationsManager.h"

#include "logging/Log.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineGame.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

void ClientRelationsManager::UpdateRole()
{
    listener.SetBlocking(session.IsConnected());
    // its own (not logged: every hit of a fight is one); the server's follow
    listener.TakeChanged();
    listener.TakeLoaded();
    listener.TakeBlocked();
}

void ClientRelationsManager::Apply(const SceneEvents::Relations& sceneEvent)
{
    if (sceneEvent.relationsReset)
    {
        int minimum = 0;
        int maximum = 0;
        if (EngineGame::GetSideRange(minimum, maximum))
        {
            for (int belong1 = minimum; belong1 <= maximum; ++belong1)
            {
                for (int belong2 = belong1 + 1; belong2 <= maximum; ++belong2)
                {
                    EngineGame::SetTolerance(belong1, belong2, sceneEvent.relationsBase);
                }
            }
        }
        Log::Write("relations: every pair of sides {} .. {} has the host's {:.2f}, except the ones that follow",
                   minimum, maximum, sceneEvent.relationsBase);
    }
    for (const SceneTolerance& tolerance : sceneEvent.tolerances)
    {
        EngineGame::SetTolerance(tolerance.belong1, tolerance.belong2, tolerance.tolerance);
    }
}
