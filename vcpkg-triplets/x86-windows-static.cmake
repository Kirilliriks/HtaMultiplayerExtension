# x86-windows-static, built with Visual Studio 2022's v143 toolset at the MSVC version its own
# default is (Microsoft.VCToolsVersion.v143.default.txt), which is what CMake's "Visual Studio 17
# 2022" generator builds the solution with. vcpkg by itself takes the newest Visual Studio and MSVC
# installed (e.g. Visual Studio 18's), and a library built with a newer MSVC needs STL functions
# the older MSVC's runtime does not have (the extension's link then fails: __std_rotate, ...).
set(VCPKG_TARGET_ARCHITECTURE x86)
set(VCPKG_CRT_LINKAGE static)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_PLATFORM_TOOLSET v143)

set(programFilesX86 "ProgramFiles(x86)")
file(GLOB defaultVersionFiles
     "$ENV{ProgramFiles}/Microsoft Visual Studio/2022/*/VC/Auxiliary/Build/Microsoft.VCToolsVersion.v143.default.txt"
     "$ENV{${programFilesX86}}/Microsoft Visual Studio/2022/*/VC/Auxiliary/Build/Microsoft.VCToolsVersion.v143.default.txt")
if(defaultVersionFiles)
    list(GET defaultVersionFiles 0 defaultVersionFile)
    file(STRINGS "${defaultVersionFile}" defaultVersion LIMIT_COUNT 1)
    string(STRIP "${defaultVersion}" defaultVersion)
    set(VCPKG_PLATFORM_TOOLSET_VERSION "${defaultVersion}")
endif()
