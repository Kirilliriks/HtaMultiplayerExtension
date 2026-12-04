# Working on multiplayer-extension

These rules are the part of EngineProtocol's `engine-protocol/CONTRIBUTING.md` that applies to the
mod's own code. Work that adds to EngineProtocol (the engine data file, engine classes, hooks,
CodePatcher, the API) follows that file.

## The engine only through EngineProtocol
The mod holds no engine data of its own: no addresses, offsets, engine function names or
signatures, and no engine-internal values such as the format of the names the engine gives its
objects - not in code, and not in comments. Whatever the mod needs from the engine is first
defined in EngineProtocol (the engine data file, then an engine class, an API function and an SDK
method or constant) and the mod uses that.

## Catch changes, do not poll them
The mod reacts to EngineProtocol's events (`listeners/`) and to network messages as they arrive.
Nothing checks every tick whether the game changed something (a field read each frame to see
whether a script switched it, then set back). When no event tells of a change the mod needs,
EngineProtocol gets one (blockable when the change may be refused) and the mod listens to it.
Per-tick work is only for what really changes every tick (positions, driving).

## Repeat the game's own logic
The game's rules are the engine's, and only the engine's code runs them. Where the mod has to do
what the game itself does - a workshop's repair, refuel or exchange, a purchase, a price, a drop, an
inventory move, a quest change, done by the host with a client's puppet too - it runs the engine
function the game's own window or script uses (an EngineProtocol API function and SDK method). It
never re-creates a game rule by hand: no summed or rounded prices, no "what the money pays", no
health, fuel or shells written to imitate a service. A hand-made copy misses steps (a cabin swap
that loses the truck's skin, guns that do not move with their part) and drifts from the game (a
partial repair one unit dearer than the game's), and these drifts are the co-op's bugs.
- Find the routine first: reverse-engineer hta.exe (re-tools) until the function the game itself
  calls is known, and add it to EngineProtocol. A routine bound to the player's truck or money runs
  for another truck with the main player borrowed for the call (`multiplayer/MainPlayerBorrower`: the truck
  and the money put back when it ends), not through a copy.
- The mod's own logic is only what co-op adds on top of the game's: sync (cutscenes, talks, the
  world's state between games), who may do what (checks such as `InventoryCheck`, refusals and their
  undoing), and the co-op's own features. Where an engine function cannot fit co-op, the comment
  says why, and the game's behaviour stays the reference.

## Server, client and shared code
The mod runs in one of two roles, fixed when its game starts: the server (the hidden `hta.exe -mode=coop`, which
runs the shared world and has the players connected to it) or a client (every player's game, connected to one
server). Its code is kept apart by role, so whoever changes a file knows which game runs it:
- `src/multiplayer` - what both roles use: the shared data and the base classes. It includes nothing of
  `src/server` or `src/client`.
- `src/server` - the server's logic only. It may use `src/multiplayer` and `src/client`, and derive from their
  classes: a server class that extends a client one adds the server's part to it.
- `src/client` - the client's logic only. It includes nothing of `src/server`: a client has no connected players,
  sends nothing to them and decides nothing the server decides.
- `src/network` (the protocol, the transport) belongs to no role and includes neither.
- `src/configuration`, `src/debug`, `src/listeners`, `src/optional`, `src/scripting`, `src/ui` - what both roles'
  games use (the settings, the ImGui window, the engine's events, the windows): as `src/multiplayer`, they include
  nothing of `src/server` or `src/client`. What one of them needs of a role comes in from outside (a client's part
  of the SyncInspector is `client/debug/ClientSyncInspector`; the Options page gets the audio devices' names from
  `MultiplayerExtension.cpp`, which starts the role's mode and is the one file that may include any).

A class with work in both roles is split: its shared part in `src/multiplayer` (`TownsManager`,
`objects/WrappedPlayerVehicle`), each role's part in a child class named for the role, in the role's folder
(`server/ServerTownsManager`, `client/ClientTownsManager`, `server/objects/WrappedServerPlayerVehicle`). Code does not
ask which role it runs in: the role's own class does the role's work, and the role's mode (`ServerMode`, `ClientMode`)
holds the role's classes and the role's session.

`tools/check_layers.py` checks every include against these rules when multiplayer-extension.dll is built; a
forbidden one fails the build.

## Unused code is removed
The mod's own code that nothing uses any more is removed. This does not apply to EngineProtocol's
engine wrappers (the SDK objects' methods): they stay, as its CONTRIBUTING.md says.

## Texts by id, in the player's language
Everything the mod shows a player (a window's caption, a status line, a message, a popup) is a
text id of `src/game_files/text/en.xml`, `ru.xml`, ... (ids `ep_mp_...`, windows-1251; `en.xml`
has every id), shown with `EngineTexts::Get` / `Format` or `^ep_mp_...^` in a layout file of
`src/game_files/ui`, never text written into the code. Between games only ids and their arguments
travel - the game's own names (a reply's, a quest's, an object's) or the mod's text ids - never a
text made for showing: each game shows them in its own language, so players of different
languages play together. Only what a player types (a chat line, a name) goes as text. The Options
page's title, labels and choices are ids too, written `"^ep_mp_...^"` (EngineProtocol shows their
text). The logs and the ImGui debug window stay English.

## New content and overrides apart
`src/game_files` holds what the mod adds to the game - its own layouts, texts, pictures, libraries
and default settings, under names the game does not have - and, in `src/game_files/override/data` only,
what replaces one of the game's files: each at the path of the game file it replaces, under the
game's `data\` folder (`override\data\maps\r3m1\camera_paths.xml` replaces
`data\maps\r3m1\camera_paths.xml`). EngineProtocol's `GameDataOverrideSystem` redirects them when
the mod starts. How the co-op handles one of the game's triggers its own way (one player's own:
`personal`) is `src/game_files/override/triggers_map.toml`, by level and trigger name. A game text is replaced by its id, not by its file (the string files differ per
language): `src/game_files/text/override/en.xml`, `ru.xml`, ... hold only the game's ids with the
mod's text; `src/game_files/text` only the mod's own `ep_mp_` ids. A replacement never goes outside `override/data`, new content never into `override`, and the
code redirects no game file of its own.

## Comments are technical
The mod is written for a wide audience (it is meant to become open source), so code comments are
written for any developer who reads the code without knowing its history. A comment says what the
code does and why, in technical terms: the game's behaviour, the data, the invariant kept, the
case handled, the reason a simpler way does not work. It does not tell how the code came to be:
- no people's names, no "X's rule", "X's bug", "as X asked";
- no dates, version numbers, thread or chat references;
- no "now", "no longer", "used to", "the old way": describe what the code does, not what it did.
That history belongs in the commit messages.

Write for a reader new to the project:
- Use complete sentences and plain words, and say who does what. A leading `host:` or `client:` is
  fine: it says which game runs the code.
- Use the terms of the README's "Terms" section, the same way each time.
- Do not repeat the code. Say what it cannot show: why, the case handled, what must stay true.
- State what is known about the engine as seen in hta.exe, and mark a guess with `?`.

Not:
```
// in it (not only its child: what the "take" moved into a trunk still names the chest its
// parent, so a chest a take left half full looked as full as before - Alex's ghost items)
```
But:
```
// in it, not only its child: the "take" leaves the parent id of what it moved into a trunk
// unchanged, so the parent id alone counts taken items as still in the chest
```
