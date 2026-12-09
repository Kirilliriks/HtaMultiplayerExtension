# multiplayer-extension.dll: the co-op, an EngineProtocol extension (data\extensions).
#
# Includes are written relative to this folder and the SDK, e.g.
# "multiplayer/Session.h", "objects/EngineVehicle.h".

# Debug code (inside #ifdef MULTIPLAYER_EXTENSION_DEBUG): diagnostics, the debug target, every
# game's frame pacing, cursor, the ImGui window for every player with its debug tabs (a release
# build shows it to admins only). On in Debug builds (deploy_test_field_debug.bat), or with
# -DMULTIPLAYER_EXTENSION_DEBUG=ON.
option(MULTIPLAYER_EXTENSION_DEBUG "Build multiplayer-extension.dll with diagnostic logging and test aids" OFF)
set(multiplayer_extension_debug_build $<OR:$<BOOL:${MULTIPLAYER_EXTENSION_DEBUG}>,$<CONFIG:Debug>>)

set(multiplayer_extension_sources
    MultiplayerExtension.cpp

    configuration/MultiplayerExtensionConfiguration.cpp
    configuration/MultiplayerExtensionConfiguration.h
    configuration/TriggersMap.cpp
    configuration/TriggersMap.h

    debug/DebugMultiplayerExtensionExePatcher.cpp
    debug/DebugMultiplayerExtensionExePatcher.h
    debug/MultiplayerExtensionOverlay.cpp
    debug/MultiplayerExtensionOverlay.h
    debug/DesyncReport.h
    debug/SyncInspector.cpp
    debug/SyncInspector.h
    debug/SyncInspectorDraw.cpp
    client/debug/ClientSyncInspector.cpp
    client/debug/ClientSyncInspector.h

    multiplayer/AdminCommands.cpp
    multiplayer/AdminCommands.h
    multiplayer/TriggerZones.cpp
    multiplayer/TriggerZones.h
    multiplayer/Caravan.cpp
    multiplayer/Caravan.h
    multiplayer/ChestsManager.cpp
    multiplayer/ChestsManager.h
    server/ServerChestsManager.cpp
    server/ServerChestsManager.h
    client/ClientChestsManager.cpp
    client/ClientChestsManager.h
    multiplayer/CinematicsManager.cpp
    multiplayer/CinematicsManager.h
    server/ServerCinematicsManager.cpp
    server/ServerCinematicsManager.h
    client/ClientCinematicsManager.cpp
    client/ClientCinematicsManager.h
    multiplayer/PlayerControls.cpp
    multiplayer/PlayerControls.h
    server/ServerPlayerControls.cpp
    server/ServerPlayerControls.h
    client/ClientPlayerControls.cpp
    client/ClientPlayerControls.h
    server/TownGateKeeper.cpp
    server/TownGateKeeper.h
    multiplayer/CoopSave.cpp
    multiplayer/CoopSave.h
    multiplayer/DebrisManager.cpp
    multiplayer/DebrisManager.h
    server/ServerDebrisManager.cpp
    server/ServerDebrisManager.h
    client/ClientDebrisManager.cpp
    client/ClientDebrisManager.h
    multiplayer/DialogReplies.cpp
    multiplayer/DialogReplies.h
    multiplayer/DialogsManager.cpp
    multiplayer/DialogsManager.h
    server/ServerDialogsManager.cpp
    server/ServerDialogsManager.h
    client/ClientDialogsManager.cpp
    client/ClientDialogsManager.h
    server/ServerGunReloadsManager.cpp
    server/ServerGunReloadsManager.h
    client/ClientGunReloadsManager.cpp
    client/ClientGunReloadsManager.h
    multiplayer/InventoryCheck.cpp
    multiplayer/InventoryCheck.h
    multiplayer/NavPointsManager.cpp
    multiplayer/NavPointsManager.h
    server/ServerNavPointsManager.cpp
    server/ServerNavPointsManager.h
    client/ClientNavPointsManager.cpp
    client/ClientNavPointsManager.h
    multiplayer/ShotsManager.cpp
    multiplayer/ShotsManager.h
    server/ServerShotsManager.cpp
    server/ServerShotsManager.h
    server/ServerConsole.cpp
    server/ServerConsole.h
    client/ClientShotsManager.cpp
    client/ClientShotsManager.h
    multiplayer/ExploredMapManager.cpp
    multiplayer/ExploredMapManager.h
    server/ServerExploredMapManager.cpp
    server/ServerExploredMapManager.h
    client/ClientExploredMapManager.cpp
    client/ClientExploredMapManager.h
    multiplayer/TownPricesManager.cpp
    multiplayer/TownPricesManager.h
    server/ServerTownPricesManager.cpp
    server/ServerTownPricesManager.h
    client/ClientTownPricesManager.cpp
    client/ClientTownPricesManager.h
    multiplayer/MainPlayerBorrower.cpp
    multiplayer/MainPlayerBorrower.h
    multiplayer/InventoryManager.cpp
    multiplayer/InventoryManager.h
    server/ServerInventoryManager.cpp
    server/ServerInventoryManager.h
    client/ClientInventoryManager.cpp
    client/ClientInventoryManager.h
    multiplayer/Loner.cpp
    multiplayer/Loner.h
    client/Miniaudio.h
    client/MiniaudioImplementation.cpp
    multiplayer/PartDamageManager.cpp
    multiplayer/PartDamageManager.h
    server/ServerPartDamageManager.cpp
    server/ServerPartDamageManager.h
    client/ClientPartDamageManager.cpp
    client/ClientPartDamageManager.h
    multiplayer/QuestsManager.cpp
    multiplayer/QuestsManager.h
    server/ServerQuestsManager.cpp
    server/ServerQuestsManager.h
    client/ClientQuestsManager.cpp
    client/ClientQuestsManager.h
    multiplayer/RelationsManager.cpp
    multiplayer/RelationsManager.h
    server/ServerRelationsManager.cpp
    server/ServerRelationsManager.h
    client/ClientRelationsManager.cpp
    client/ClientRelationsManager.h
    multiplayer/RewardsManager.cpp
    multiplayer/RewardsManager.h
    server/ServerRewardsManager.cpp
    server/ServerRewardsManager.h
    client/ClientRewardsManager.cpp
    client/ClientRewardsManager.h
    multiplayer/SceneManager.cpp
    multiplayer/SceneManager.h
    server/ServerSceneManager.cpp
    server/ServerSceneManager.h
    server/PersonalTriggerContexts.cpp
    server/PersonalTriggerContexts.h
    server/CutsceneLineReader.cpp
    server/CutsceneLineReader.h
    server/CutsceneTime.cpp
    server/CutsceneTime.h
    server/ServerPersonalTriggers.cpp
    server/ServerPersonalTriggers.h
    client/ClientSceneManager.cpp
    client/ClientSceneManager.h
    multiplayer/SceneObjects.cpp
    multiplayer/SceneObjects.h
    multiplayer/BossesManager.cpp
    multiplayer/BossesManager.h
    server/ServerBossesManager.cpp
    server/ServerBossesManager.h
    client/ClientBossesManager.cpp
    client/ClientBossesManager.h
    multiplayer/StaticAutoGunsManager.cpp
    multiplayer/StaticAutoGunsManager.h
    server/ServerStaticAutoGunsManager.cpp
    server/ServerStaticAutoGunsManager.h
    client/ClientStaticAutoGunsManager.cpp
    client/ClientStaticAutoGunsManager.h
    multiplayer/StoryBook.cpp
    multiplayer/StoryBook.h
    multiplayer/StoryManager.cpp
    multiplayer/StoryManager.h
    multiplayer/StoryStateManager.cpp
    multiplayer/StoryStateManager.h
    server/ServerStoryStateManager.cpp
    server/ServerStoryStateManager.h
    client/ClientStoryStateManager.cpp
    client/ClientStoryStateManager.h
    multiplayer/StoryWalker.cpp
    multiplayer/StoryWalker.h
    server/TownDealCheck.cpp
    server/TownDealCheck.h
    multiplayer/TownDealsManager.cpp
    multiplayer/TownDealsManager.h
    server/ServerTownDealsManager.cpp
    server/ServerTownDealsManager.h
    client/ClientTownDealsManager.cpp
    client/ClientTownDealsManager.h
    multiplayer/TownJobsManager.cpp
    multiplayer/TownJobsManager.h
    server/ServerTownJobsManager.cpp
    server/ServerTownJobsManager.h
    client/ClientTownJobsManager.cpp
    client/ClientTownJobsManager.h
    multiplayer/TownsManager.cpp
    multiplayer/TownsManager.h
    server/ServerTownsManager.cpp
    server/ServerTownsManager.h
    client/ClientTownsManager.cpp
    client/ClientTownsManager.h
    multiplayer/TownShopsManager.cpp
    multiplayer/TownShopsManager.h
    server/ServerTownShopsManager.cpp
    server/ServerTownShopsManager.h
    client/ClientTownShopsManager.cpp
    client/ClientTownShopsManager.h
    multiplayer/TownStoragesManager.cpp
    multiplayer/TownStoragesManager.h
    server/ServerTownStoragesManager.cpp
    server/ServerTownStoragesManager.h
    client/ClientTownStoragesManager.cpp
    client/ClientTownStoragesManager.h
    server/ExitZone.h
    server/LocationTravelManager.cpp
    server/LocationTravelManager.h
    server/UserJoinQueue.cpp
    server/UserJoinQueue.h
    multiplayer/VehiclesManager.cpp
    multiplayer/VehiclesManager.h
    server/ServerVehiclesManager.cpp
    server/ServerVehiclesManager.h
    client/ClientVehiclesManager.cpp
    client/ClientVehiclesManager.h
    client/VoiceChat.cpp
    client/VoiceChat.h
    multiplayer/Votes.cpp
    server/RocketLock.h
    network/TruckMoveCheck.h
    multiplayer/Votes.h
    multiplayer/VotingManager.cpp
    multiplayer/VotingManager.h
    server/ServerVotingManager.cpp
    server/ServerVotingManager.h
    client/ClientVotingManager.cpp
    client/ClientVotingManager.h
    multiplayer/WorldObjectsManager.cpp
    multiplayer/WorldObjectsManager.h
    server/ServerWorldObjectsManager.cpp
    server/ServerWorldObjectsManager.h
    client/ClientWorldObjectsManager.cpp
    client/ClientWorldObjectsManager.h
    multiplayer/WorldVehiclesManager.cpp
    multiplayer/WorldVehiclesManager.h
    server/ServerWorldVehiclesManager.cpp
    server/ServerWorldVehiclesManager.h
    client/ClientWorldVehiclesManager.cpp
    client/ClientWorldVehiclesManager.h

    server/debug/DebugBotsManager.cpp
    server/debug/DebugBotsManager.h

    client/objects/PhysicsPuppetController.cpp
    client/objects/PhysicsPuppetController.h
    client/PhysicsCopies.cpp
    client/PhysicsCopies.h
    multiplayer/objects/PuppetController.h
    client/objects/StaticAutoGunPuppetController.cpp
    client/objects/StaticAutoGunPuppetController.h
    multiplayer/objects/VehiclePuppetController.cpp
    multiplayer/objects/VehiclePuppetController.h
    multiplayer/objects/WrappedPlayerVehicle.cpp
    multiplayer/objects/WrappedPlayerVehicle.h
    server/objects/WrappedServerPlayerVehicle.cpp
    server/objects/WrappedServerPlayerVehicle.h
    multiplayer/objects/WrappedTeam.cpp
    multiplayer/objects/WrappedTeam.h
    multiplayer/objects/WrappedTrigger.cpp
    multiplayer/objects/WrappedTrigger.h
    multiplayer/objects/WrappedVehicle.cpp
    multiplayer/objects/WrappedVehicle.h
    multiplayer/objects/WrappedWorldVehicle.cpp
    multiplayer/objects/WrappedWorldVehicle.h

    listeners/AppearanceListener.cpp
    listeners/AppearanceListener.h
    listeners/BodyMove.h
    listeners/ChestsListener.cpp
    listeners/ChestsListener.h
    listeners/DebrisListener.cpp
    listeners/DebrisListener.h
    listeners/DialogsListener.cpp
    listeners/DialogsListener.h
    listeners/GunReloadListener.cpp
    listeners/GunReloadListener.h
    listeners/InventoryListener.cpp
    listeners/InventoryListener.h
    listeners/PartDamageListener.cpp
    listeners/PartDamageListener.h
    listeners/PuppetListener.cpp
    listeners/PuppetListener.h
    listeners/QuestsListener.cpp
    listeners/QuestsListener.h
    listeners/RelationsListener.cpp
    listeners/RelationsListener.h
    listeners/RewardsListener.cpp
    listeners/RewardsListener.h
    listeners/SceneListener.cpp
    listeners/PausedScripts.cpp
    listeners/PausedScripts.h
    listeners/PersonalScriptRuns.cpp
    listeners/PersonalScriptRuns.h
    listeners/ScriptRun.h
    listeners/SceneListener.h
    listeners/StaticAutoGunsListener.cpp
    listeners/StaticAutoGunsListener.h
    listeners/StoryListener.cpp
    listeners/StoryListener.h
    listeners/TownJobsListener.cpp
    listeners/TownJobsListener.h
    listeners/TownArticlesListener.h
    listeners/TownStoragesListener.cpp
    listeners/TownStoragesListener.h
    listeners/TownsListener.cpp
    listeners/TownsListener.h
    listeners/WorkshopServiceListener.cpp
    listeners/WorkshopServiceListener.h
    listeners/WorldObjectsListener.cpp
    listeners/WorldObjectsListener.h
    listeners/WorldVehiclesListener.cpp
    listeners/WorldVehiclesListener.h

    multiplayer/modes/GameMode.cpp
    multiplayer/modes/GameModeConnection.cpp
    multiplayer/modes/GameModeGame.cpp
    multiplayer/modes/GameModeServerFollow.cpp
    multiplayer/modes/GameModeStatus.cpp
    multiplayer/modes/GameModeTrucks.cpp
    multiplayer/modes/GameMode.h
    client/CoopServerProcess.cpp
    client/CoopServerProcess.h
    client/modes/ClientMode.cpp
    client/modes/ClientModeConnection.cpp
    client/modes/ClientModeServerFollow.cpp
    client/modes/ClientModeOwnTruck.cpp
    client/modes/ClientModeWindows.cpp
    client/modes/ClientMode.h
    server/modes/ServerMode.h
    server/modes/CoopMode.cpp
    server/AdminTruckChanges.cpp
    server/AdminTruckChanges.h
    server/Autosaves.cpp
    server/Autosaves.h
    server/BanList.cpp
    server/BanList.h
    server/ScriptQuestions.cpp
    server/ScriptQuestions.h
    server/modes/CoopMode.h
    server/modes/OpenWorldMode.cpp
    server/modes/OpenWorldMode.h

    network/CameraAngles.h
    network/CaravanState.h
    network/GnsTransport.cpp
    network/GnsTransport.h
    network/SteamPlatform.cpp
    network/SteamPlatform.h
    multiplayer/Session.cpp
    multiplayer/Session.h
    server/ServerSession.cpp
    server/ServerSession.h
    client/ClientSession.cpp
    client/ClientSession.h
    client/RequestQueue.h
    client/PhysicsMoveOrder.h
    network/NetworkAddress.h
    network/NetworkProtocol.cpp
    network/ByteStream.h
    network/SizeLimitedParts.h
    network/VehicleFields.cpp
    network/VehicleFields.h
    network/packets/SceneEventPackets.cpp
    network/packets/AdminPackets.cpp
    network/packets/CaravanPackets.cpp
    network/packets/ChatPackets.cpp
    network/packets/ConnectionPackets.cpp
    network/packets/DialogPackets.cpp
    network/packets/InventoryPackets.cpp
    network/packets/PlayerPackets.cpp
    network/packets/ScenePackets.cpp
    network/packets/ShotPackets.cpp
    network/packets/TownPackets.cpp
    network/packets/VehiclePackets.cpp
    network/packets/WorldPackets.cpp
    network/NetworkProtocol.h
    network/Overloaded.h
    network/PrototypeRedirectionMap.cpp
    network/PrototypeRedirectionMap.h
    network/NetworkTransport.h
    network/ObjectXmlCodec.cpp
    network/ObjectXmlCodec.h
    network/packets/AdminPackets.h
    network/packets/CaravanPackets.h
    network/packets/ChatPackets.h
    network/packets/ConnectionPackets.h
    network/packets/DialogPackets.h
    network/packets/InventoryPackets.h
    network/packets/PacketBase.h
    network/packets/PlayerPackets.h
    network/packets/ScenePackets.h
    network/packets/ShotPackets.h
    network/packets/TownPackets.h
    network/packets/VehiclePackets.h
    network/packets/WorldPackets.h
    network/packets/SceneEventPackets.h
    network/StaticAutoGunState.h
    network/VehicleAppearance.h
    network/VehicleSnapshot.h
    network/VoteState.h
    network/WorldVehicleSnapshot.h

    ui/ChatWindow.cpp
    ui/ChatWindow.h
    ui/DialogRoleView.cpp
    ui/DialogRoleView.h
    ui/LayoutWindow.cpp
    ui/LayoutWindow.h
    ui/LocationExitPopup.cpp
    ui/LocationExitPopup.h
    ui/GateQueuePopup.cpp
    ui/GateQueuePopup.h
    ui/LobbyPlayersStrip.cpp
    ui/LobbyPlayersStrip.h
    ui/NoticePopup.cpp
    ui/NoticePopup.h
    ui/MultiplayerMenu.cpp
    ui/MultiplayerMenu.h
    ui/MultiplayerToolsTab.cpp
    ui/MultiplayerToolsTab.h
    ui/PlayerCard.h
    scripting/ScriptTriggers.cpp
    scripting/ScriptTriggers.h
    ui/ModalDialog.cpp
    ui/ModalDialog.h
    ui/ChatHelpWindow.h
    ui/NumberInputWindow.cpp
    ui/NumberInputWindow.h
    ui/PlayerActions.cpp
    ui/PlayerActions.h
    ui/PlayerActionsWindow.cpp
    ui/PlayerActionsWindow.h
    ui/TransferMoneyWindow.cpp
    ui/TransferMoneyWindow.h
    ui/PlayersInTownWindow.cpp
    ui/PlayersInTownWindow.h
    ui/ProfileCharacterView.cpp
    ui/ProfileCharacterView.h
    ui/ServerList.cpp
    ui/ServerList.h
    ui/SpeakerMarks.cpp
    ui/SpeakerMarks.h
    optional/ItemComparator.cpp
    optional/ItemComparator.h
    ui/SpeedometerLines.cpp
    ui/SpeedometerLines.h
    ui/VotePopup.cpp
    ui/VotePopup.h)

engine_protocol_add_extension(multiplayer-extension ${multiplayer_extension_sources})
target_include_directories(multiplayer-extension PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
find_package(GameNetworkingSockets CONFIG REQUIRED)
# the voice chat: Opus codes it, miniaudio (a single header) runs the microphone and the speakers
find_package(Opus CONFIG REQUIRED)
find_path(MINIAUDIO_INCLUDE_DIR miniaudio.h REQUIRED)
# a serialized game object travels compressed (network/ObjectXmlCodec)
find_package(zstd CONFIG REQUIRED)
target_include_directories(multiplayer-extension PRIVATE ${MINIAUDIO_INCLUDE_DIR})
target_link_libraries(multiplayer-extension PRIVATE engine-protocol-toml ws2_32 Opus::opus zstd::libzstd
    GameNetworkingSockets::GameNetworkingSockets_s engine-protocol-sdk-imgui)
target_compile_definitions(multiplayer-extension PRIVATE
    $<${multiplayer_extension_debug_build}:MULTIPLAYER_EXTENSION_DEBUG>)
# its log and the ImGui window name the NOTES.md entry it was built from
engine_protocol_notes_version(multiplayer-extension MULTIPLAYER_EXTENSION_NOTES_VERSION "${PROJECT_SOURCE_DIR}/NOTES.md")
set_target_properties(multiplayer-extension PROPERTIES FOLDER "multiplayer-extension")
# every build checks that the roles' code keeps apart (CONTRIBUTING.md: Server, client and shared code)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_custom_target(check-layers
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/check_layers.py" "${CMAKE_CURRENT_SOURCE_DIR}"
        COMMENT "check_layers: the roles' includes")
    set_target_properties(check-layers PROPERTIES FOLDER "multiplayer-extension")
    add_dependencies(multiplayer-extension check-layers)
else()
    message(STATUS "Python 3 not found: the build does not check the roles' includes (tools/check_layers.py)")
endif()

# the offline test of the network protocol, the session and the co-op save: built only when asked for
add_executable(session-test EXCLUDE_FROM_ALL
    ../tests/SessionTest.cpp
    debug/SyncInspector.cpp
    client/debug/ClientSyncInspector.cpp
    multiplayer/Caravan.cpp
    multiplayer/CoopSave.cpp
    multiplayer/InventoryCheck.cpp
    multiplayer/Loner.cpp
    multiplayer/StoryBook.cpp
    multiplayer/StoryManager.cpp
    multiplayer/StoryWalker.cpp
    server/TownDealCheck.cpp
    server/PersonalTriggerContexts.cpp
    server/CutsceneTime.cpp
    multiplayer/Votes.cpp
    multiplayer/Session.cpp
    server/ServerSession.cpp
    client/ClientSession.cpp
    network/NetworkProtocol.cpp
    network/ByteStream.h
    network/SizeLimitedParts.h
    network/VehicleFields.cpp
    network/VehicleFields.h
    network/packets/SceneEventPackets.cpp
    network/packets/AdminPackets.cpp
    network/packets/CaravanPackets.cpp
    network/packets/ChatPackets.cpp
    network/packets/ConnectionPackets.cpp
    network/packets/DialogPackets.cpp
    network/packets/InventoryPackets.cpp
    network/packets/PlayerPackets.cpp
    network/packets/ScenePackets.cpp
    network/packets/ShotPackets.cpp
    network/packets/TownPackets.cpp
    network/packets/VehiclePackets.cpp
    network/packets/WorldPackets.cpp
    network/ObjectXmlCodec.cpp
    network/PrototypeRedirectionMap.cpp
    ${PROJECT_SOURCE_DIR}/engine-protocol/src/native/engine-protocol-sdk/logging/Log.cpp)
target_include_directories(session-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/engine-protocol/src/native/engine-protocol-sdk)
target_link_libraries(session-test PRIVATE engine-protocol-toml zstd::libzstd)
# one file of many tests: more sections than an object file holds by default
target_compile_options(session-test PRIVATE /bigobj)
# (its own folder: src\Debug would be src\debug, sources, on a case-insensitive file system)
set_target_properties(session-test PROPERTIES FOLDER "multiplayer-extension"
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/.cmake/session-test")
# the offline test of the EngineProtocolScheduler (its frames are RunFrame calls; it stubs the listener's
# registration, so it takes the scheduler's source alone, not the SDK): built and run with the session test
add_executable(scheduler-test EXCLUDE_FROM_ALL
    ../tests/EngineProtocolSchedulerTest.cpp
    ${PROJECT_SOURCE_DIR}/engine-protocol/src/native/engine-protocol-sdk/tools/EngineProtocolScheduler.cpp)
target_include_directories(scheduler-test PRIVATE ${PROJECT_SOURCE_DIR}/engine-protocol/src/native/engine-protocol-sdk)
set_target_properties(scheduler-test PROPERTIES FOLDER "multiplayer-extension"
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/.cmake/scheduler-test")
add_custom_target(run-session-test
    COMMAND session-test > session-test.log
    COMMAND scheduler-test > scheduler-test.log
    WORKING_DIRECTORY ${PROJECT_BINARY_DIR}
    COMMENT "SessionTest and the scheduler's test (their output: session-test.log, scheduler-test.log)")
set_target_properties(run-session-test PROPERTIES FOLDER "multiplayer-extension")
# its window layouts (ui\) and its texts (text\en.xml, ru.xml) -> data\extensions\multiplayer-extension
engine_protocol_add_extension_files(multiplayer-extension ${CMAKE_CURRENT_SOURCE_DIR}/game_files)

# Show the same folders in the IDE's solution tree.
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${multiplayer_extension_sources})
