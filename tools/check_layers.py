"""Check that the co-op's code keeps its roles apart: every #include of src/ against the rules of its folder.

The mod runs as the server (the hidden hta.exe -mode=coop) or as a client (a player's game); CONTRIBUTING.md's
"Server, client and shared code" gives the rules this checks:
  src/multiplayer   what both roles use: includes nothing of src/server or src/client
  src/client        the client's logic: includes nothing of src/server
  src/server        the server's logic: may include src/multiplayer and src/client
  src/network       the protocol and the transport, role-free: includes nothing of src/server or src/client
  src/configuration, debug, listeners, optional, scripting, ui: what both roles' games use, the same as
                    src/multiplayer (MultiplayerExtension.cpp, which starts the role's mode, may include any)
Every file of src/ also keeps off EngineProtocol's engine types (its engine-types folder: truxx/..., core/...,
EngineTypes*.h, the hta:: structs), which the SDK's headers bring along: the mod knows the engine only through the SDK
(engine-protocol/CONTRIBUTING.md), and the types' functions and globals link only into engine-protocol.dll.
A forbidden include is printed as "<file>:<line>: error: ..." (Visual Studio's error format) and the exit code is 1,
which fails the build (src/CMakeLists.txt runs this before multiplayer-extension.dll is built).

usage: python check_layers.py [<src folder>]   (default: ../src next to this file)
"""
import re
import sys
from pathlib import Path

# folder of the including file -> the folders its includes may not name
FORBIDDEN = {
    "multiplayer": ("server", "client"),
    "client": ("server",),
    "network": ("server", "client"),
    "configuration": ("server", "client"),
    "debug": ("server", "client"),
    "listeners": ("server", "client"),
    "optional": ("server", "client"),
    "scripting": ("server", "client"),
    "ui": ("server", "client"),
}
INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"')
ENGINE_TYPES_INCLUDE = re.compile(r'^(truxx|core)/|^EngineTypes\w*\.h$|^stringm3d\.h$')
ENGINE_TYPES_USE = re.compile(r'\bhta::')


def check(source: Path) -> list[str]:
    errors = []
    for folder, forbidden in FORBIDDEN.items():
        for file in sorted((source / folder).rglob("*")):
            if file.suffix not in (".h", ".cpp"):
                continue
            for number, line in enumerate(file.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
                match = INCLUDE.match(line)
                if match is None:
                    continue
                included = match.group(1).replace("\\", "/")
                top = included.split("/", 1)[0]
                if top in forbidden:
                    errors.append(f"{file}:{number}: error: src/{folder} may not include src/{top} "
                                  f"(\"{included}\"; CONTRIBUTING.md: Server, client and shared code)")
    for file in sorted(source.rglob("*")):
        if file.suffix not in (".h", ".cpp"):
            continue
        for number, line in enumerate(file.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            match = INCLUDE.match(line)
            if match is not None and ENGINE_TYPES_INCLUDE.search(match.group(1).replace("\\", "/")):
                errors.append(f"{file}:{number}: error: \"{match.group(1)}\" is one of EngineProtocol's engine types: "
                              f"use the SDK (engine-protocol/CONTRIBUTING.md: extensions know the engine only through "
                              f"EngineProtocol)")
            elif match is None and ENGINE_TYPES_USE.search(line.split("//", 1)[0]):
                errors.append(f"{file}:{number}: error: hta:: is EngineProtocol's engine types: use the SDK "
                              f"(engine-protocol/CONTRIBUTING.md: extensions know the engine only through EngineProtocol)")
    return errors


def main() -> int:
    source = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent / "src"
    errors = check(source)
    for error in errors:
        print(error)
    if errors:
        print(f"check_layers: {len(errors)} forbidden include(s)")
        return 1
    print("check_layers: the roles' includes are as the rules say, and no engine type is used")
    return 0


if __name__ == "__main__":
    sys.exit(main())
