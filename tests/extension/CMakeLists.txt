# multiplayer-extension-tests.dll: the co-op's test control, an EngineProtocol extension of its own
# (MultiplayerExtensionTests.cpp). Deployed from Debug builds only (deploy_test_field_debug.bat, the
# solution's deploy project in Debug): a Release deploy never has it, and build_zip.bat leaves it out of
# every zip, a Debug one too.

set(multiplayer_extension_tests_sources
    ControlServer.cpp
    ControlServer.h
    KeyNames.cpp
    KeyNames.h
    MultiplayerExtensionTests.cpp
    Screenshot.cpp
    Screenshot.h
    TestRunner.cpp
    TestRunner.h
    WindowTree.cpp
    WindowTree.h)

engine_protocol_add_extension(multiplayer-extension-tests DEBUG_DEPLOY_ONLY ${multiplayer_extension_tests_sources})
target_include_directories(multiplayer-extension-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(multiplayer-extension-tests PRIVATE engine-protocol-toml ws2_32 windowscodecs ole32)
target_compile_definitions(multiplayer-extension-tests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
set_target_properties(multiplayer-extension-tests PROPERTIES FOLDER "multiplayer-extension")
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${multiplayer_extension_tests_sources})
