"""Switches on every debug setting in test games' settings files.

Usage: enable_debug_settings.py "<game folder>[;<game folder>...]"
       enable_debug_settings.py --self-test

deploy_test_field_debug.bat runs it after copying, because a deploy keeps a game's own settings files,
and test_game.bat before each start, because it writes multiplayer-extension.toml anew. A key the file
does not have (a file older than the key) is added. Everything else in the files stays as it is.
A new debug setting is one line in DEBUG_SETTINGS.
"""

import os
import re
import sys
import tempfile

SETTINGS_FOLDER = os.path.join("data", "extensions", "multiplayer-extension")

# file -> (section, key, value as TOML writes it)
DEBUG_SETTINGS = {
    "multiplayer-extension.toml": [
        ("coop", "all-player-admins", "true"),
        ("test", "detailed-logs", "true"),
    ],
    "coop-mode.toml": [
        ("server", "server-view-expose", "true"),
        ("server", "sync-inspector", '"Enabled"'),
    ],
}


def set_key(text, section, key, value):
    """The text with key = value in its section; the section is added when it is missing."""
    newline = "\r\n" if "\r\n" in text else "\n"
    # ends before the line's newline, of either kind: a new key goes after that
    header = re.search(rf"(?m)^\[{re.escape(section)}\][^\S\r\n]*(?=\r?$)", text)
    if header is None:
        if text and not text.endswith("\n"):
            text += newline
        return f"{text}{newline}[{section}]{newline}{key} = {value}{newline}"
    next_section = re.search(r"(?m)^\[", text[header.end():])
    end = header.end() + next_section.start() if next_section else len(text)
    body = text[header.end():end]
    # a function: the value is taken as it is, whatever a replacement string would read in it
    line = rf"(?m)^{re.escape(key)}[^\S\r\n]*=[^\r\n]*"
    new_line = f"{key} = {value}"
    if re.search(line, body):
        return text[:header.end()] + re.sub(line, lambda _: new_line, body, count=1) + text[end:]
    return text[:header.end()] + newline + new_line + text[header.end():]


def enable(game_folder):
    for file_name, settings in DEBUG_SETTINGS.items():
        path = os.path.join(game_folder, SETTINGS_FOLDER, file_name)
        if not os.path.exists(path):
            continue  # its next start or deploy writes it
        # the bytes as they are: newlines kept, comments of any encoding
        with open(path, "r", encoding="latin-1", newline="") as source:
            before = source.read()
        after = before
        for section, key, value in settings:
            after = set_key(after, section, key, value)
        if after != before:
            with open(path, "w", encoding="latin-1", newline="") as target:
                target.write(after)
            print(f"debug settings on: {path}")


def self_test():
    text = "# top\n[coop]\nall-player-admins = false # why\nport = 1\n\n[test]\ndetailed-logs = false\n"
    done = set_key(set_key(text, "coop", "all-player-admins", "true"), "test", "detailed-logs", "true")
    assert "[coop]\nall-player-admins = true\nport = 1\n" in done
    assert "[test]\ndetailed-logs = true\n" in done
    assert set_key(done, "test", "detailed-logs", "true") == done, "a second run changes nothing"
    added = set_key("[server]\r\nport = 1\r\n", "server", "sync-inspector", '"Enabled"')
    assert added == '[server]\r\nsync-inspector = "Enabled"\r\nport = 1\r\n', "a missing key, the file's newlines"
    assert set_key("[other]\nkey = 1\n", "test", "key", "2") == "[other]\nkey = 1\n\n[test]\nkey = 2\n", "a missing section"
    assert set_key("[a]\nkey = 1\n[b]\nkey = 2\n", "b", "key", "3") == "[a]\nkey = 1\n[b]\nkey = 3\n", "only its section"
    with tempfile.TemporaryDirectory() as game:
        os.makedirs(os.path.join(game, SETTINGS_FOLDER))
        path = os.path.join(game, SETTINGS_FOLDER, "coop-mode.toml")
        with open(path, "w", encoding="latin-1", newline="") as target:
            target.write("[server]\r\nport = 1\r\n")
        enable(game)
        with open(path, "r", encoding="latin-1", newline="") as source:
            written = source.read()
        assert 'sync-inspector = "Enabled"\r\n' in written and "server-view-expose = true\r\n" in written
    print("ok")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    if sys.argv[1] == "--self-test":
        self_test()
    else:
        for folder in filter(None, sys.argv[1].split(";")):
            enable(folder)
