// ServerMode.h
//
// The dedicated server's game (hta.exe -mode=<mode>): hidden, it hosts (ServerSession) and runs the shared world for
// its clients. CoopMode or OpenWorldMode, as the settings name.

#pragma once

#include "multiplayer/modes/GameMode.h"
#include "server/ServerCinematicsManager.h"
#include "server/ServerDialogsManager.h"
#include "server/ServerExploredMapManager.h"
#include "server/ServerGunReloadsManager.h"
#include "server/ServerInventoryManager.h"
#include "server/ServerNavPointsManager.h"
#include "server/ServerPlayerControls.h"
#include "server/ServerRewardsManager.h"
#include "server/ServerSceneManager.h"
#include "server/ServerShotsManager.h"
#include "server/ServerBossesManager.h"
#include "server/ServerStaticAutoGunsManager.h"
#include "server/ServerTownDealsManager.h"
#include "server/ServerTownJobsManager.h"
#include "server/ServerTownPricesManager.h"
#include "server/ServerVehiclesManager.h"
#include "server/ServerVotingManager.h"
#include "server/ServerWorldVehiclesManager.h"

// The server's session, a base of ServerMode before GameMode: made before GameMode, which keeps a reference to it,
// and destroyed after it.
struct ServerSessionHolder
{
    ServerSession serverSession;
};

class ServerMode : protected ServerSessionHolder, public GameMode
{
protected:
    ServerMode() : GameMode(serverSession, {serverNavPointsManager, serverExploredMapManager, serverTownPricesManager,
                                                     serverStaticAutoGunsManager, serverCinematicsManager,
                                                     serverVotingManager, serverPlayerControls,
                                                     serverTownDealsManager, serverInventoryManager, serverRewardsManager,
                                                     serverTownJobsManager, serverDialogsManager,
                                                     serverShotsManager, serverWorldVehiclesManager,
                                                     serverVehiclesManager, serverSceneManager, serverBossesManager}) {}

    // The server has no copies of world vehicles to check: its SyncInspector only collects the reports.
    std::shared_ptr<SyncInspector> MakeSyncInspector() override { return std::make_shared<SyncInspector>(); }

    ServerNavPointsManager serverNavPointsManager{serverSession};
    ServerExploredMapManager serverExploredMapManager{serverSession};
    ServerTownPricesManager serverTownPricesManager{serverSession};
    ServerStaticAutoGunsManager serverStaticAutoGunsManager{serverSession};
    ServerVotingManager serverVotingManager{serverSession};
    ServerPlayerControls serverPlayerControls{serverSession};
    ServerVehiclesManager serverVehiclesManager{serverSession};
    ServerBossesManager serverBossesManager{serverSession, serverVehiclesManager};
    ServerSceneManager serverSceneManager{serverSession};
    ServerInventoryManager serverInventoryManager{serverSession, serverSceneManager.GetServerChests()};
    ServerTownDealsManager serverTownDealsManager{serverSession, serverInventoryManager, serverVehiclesManager,
                                                  serverSceneManager.GetServerShops(),
                                                  serverSceneManager.GetServerStorages()};
    ServerRewardsManager serverRewardsManager{serverSession, serverInventoryManager};
    ServerTownJobsManager serverTownJobsManager{serverSession};
    ServerDialogsManager serverDialogsManager{serverSession};
    ServerWorldVehiclesManager serverWorldVehiclesManager{serverSession};
    ServerShotsManager serverShotsManager{serverSession, serverWorldVehiclesManager};
    ServerCinematicsManager serverCinematicsManager{serverSession, serverVotingManager};
    ServerGunReloadsManager serverGunReloadsManager{serverSession};  // a client's reloads, made with its puppet
};
