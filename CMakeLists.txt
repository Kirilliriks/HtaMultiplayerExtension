# Ex Machina / Hard Truck Apocalypse co-op - top-level CMake project.
#
# The co-op is an EngineProtocol extension. EngineProtocol is the git submodule
# "engine-protocol" (its own repository), built here together with
# the co-op, so one solution shows both:
#   input_di8.dll, engine-protocol.dll, engine-protocol-sdk   from engine-protocol/
#   multiplayer-extension.dll                                 from src/ (data/extensions)
#
# Configure with the preset in CMakePresets.json:
#   generate_solution.bat                   (ExMachinaMultiplayerExtension.sln in this folder, for
#                                            Rider or Visual Studio)
#
# The "deploy" target builds everything and copies it into the test game folders
# (ENGINE_PROTOCOL_DEPLOY_DIRECTORIES, default ../game and ../game2).

cmake_minimum_required(VERSION 3.24)

project(ExMachinaMultiplayerExtension
    VERSION 0.12.0
    DESCRIPTION "Co-op for Ex Machina / Hard Truck Apocalypse, an EngineProtocol extension"
    LANGUAGES CXX)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/engine-protocol/CMakeLists.txt")
    message(FATAL_ERROR
        "engine-protocol (git submodule) is missing. Run in this folder:\n"
        "  git submodule update --init\n"
        "(or clone with: git clone --recurse-submodules <url>).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Link the C/C++ runtime statically so the DLLs need nothing next to hta.exe.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Solution folders in Rider / Visual Studio: EngineProtocol, multiplayer-extension, deploy.
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# vcpkg installs the libraries of this project's vcpkg.json - EngineProtocol's included. Found
# here, so their targets are visible to EngineProtocol and to the co-op.
find_package(pugixml CONFIG)
find_package(tomlplusplus CONFIG)
find_package(imgui CONFIG)
find_package(zydis CONFIG)

add_subdirectory(engine-protocol)
add_subdirectory(src)
add_subdirectory(tests/extension)
