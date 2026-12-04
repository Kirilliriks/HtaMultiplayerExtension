"""Drives and reads a test game through its test control (multiplayer-extension-tests.dll, deployed
by Debug builds; its port is in data\\extensions\\multiplayer-extension-tests\\
multiplayer-extension-tests.toml, which test_game.bat writes: 27401 (host) / 27402 (client),
the dedicated server a game starts 27411 / 27412).

Usage:
    game_control.py [--port N] <command> [arguments]   one command, its answer printed
    game_control.py [--port N] run <script>            a script's commands, one a line, in order;
                                                        "#" starts a comment; stops at an error
Read the game as text first (info, ui, window, log); a screenshot only for what they do not tell.
The commands (see tests/extension/TestRunner.h): ping, state, info, ui [all], window <name>,
click-window <name> [button], press-window <name>, log [name] [lines], move <x> <y>,
click <x> <y> [button], mousedown|mouseup [button], key|keydown|keyup <key> [shift], type <text>,
wait <frames>, screenshot <file.png>, lua <chunk>, save-object <id> <file>, load-object <file>,
trade-price <town>, trade-deal <town> <id>, parts <id>, slot-part <id> <slot> <object id>,
trade-watch [town], enter-town <town>, show-window <id>, fire-gun <id> <slot> <frames>.
The exit code is 0 when every command answered ok, 1 at the first error, 2 when the game cannot be
reached.
"""

import argparse
import socket
import sys

DEFAULT_PORT = 27401
GAME_ENCODING = "cp1251"  # the game's texts (its windows, its logs) are windows-1251


def send(connection, reader, command):
    """Sends one command; returns its answer's lines (the first "ok ..." or "error ...")."""
    connection.sendall((command + "\n").encode(GAME_ENCODING, errors="replace"))
    lines = []
    while True:
        line = reader.readline()
        if not line:
            raise ConnectionError("the game closed the connection")
        line = line.rstrip("\r\n")
        if line == ".":
            return lines
        lines.append(line[1:] if line.startswith("..") else line)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", type=int, default=DEFAULT_PORT)
    parser.add_argument("--timeout", type=float, default=120.0, help="seconds an answer may take")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    arguments = parser.parse_args()
    if not arguments.command:
        parser.error("no command")

    if arguments.command[0] == "run":
        if len(arguments.command) != 2:
            parser.error("usage: run <script>")
        with open(arguments.command[1], encoding="utf-8") as script:
            commands = [line.strip() for line in script]
        commands = [command for command in commands if command and not command.startswith("#")]
    else:
        commands = [" ".join(arguments.command)]

    try:
        connection = socket.create_connection(("127.0.0.1", arguments.port), timeout=arguments.timeout)
    except OSError as error:
        print(f"the game's test control on port {arguments.port} cannot be reached: {error}", file=sys.stderr)
        return 2
    with connection, connection.makefile("r", encoding=GAME_ENCODING, errors="replace", newline="\n") as reader:
        for command in commands:
            answer = send(connection, reader, command)
            if len(commands) > 1:
                print(f"> {command}")
            print("\n".join(answer))
            if not answer or not answer[0].startswith("ok"):
                return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
