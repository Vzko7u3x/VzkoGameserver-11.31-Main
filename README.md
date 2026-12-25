# VzkoGameserver-11.31

A gameserver for **Fortnite 11.31**, written in C++ by **Vzko**. It is a DLL injected into the dedicated server, using [MinHook](https://github.com/TsudaKageyu/minhook) and a generated SDK (Dumpspace / CppSDK) to hook game functions.

> Work in progress: some features are partial or unstable.

## Game modes

The mode is selected at compile time with a preprocessor definition.

| Mode | Definition | Status |
|------|-----------|--------|
| **Battle Royale** (default) | none | Solo with AI bots |
| **Creative** | `CREATIVE_BUILD` | Working |
| **Save the World** | `STW_BUILD` | Homebase only |

## Features

### Battle Royale solo with AI bots
- AI bots (`AFortAthenaMutator_Bots` + `ServerBotManager`) fill the match.
- Bots board the battle bus, jump and land.
- Bot deaths are handled and the remaining-players counter is kept up to date.
- Customizable bot names (`UseBotNames` and the `BotNames` list in `src/option.h`).
- Bots are disabled in Creative and STW.

### Creative
- Match start, player join, portal teleport and death handling.
- Creative-specific server RPC handling.
- Automatic XP gain: `CreativeXPPerMinute` in `src/option.h` (default 300).

### Save the World (Homebase only)
- Homebase loads and works.
- A mission list (outposts, Farmstead, City Park, Ghost Town, etc.) is prepared in `src/option.h`, but missions are not playable yet.

## Repository layout

| Folder | Purpose |
|---|---|
| `src/` | Gameserver code: `Gamemode`, `NetDriver`, `PC`, `Misc`, `Creative`, `World`, `Quest`, `Utils` |
| `SDK/` | Game SDK (CppSDK and Dumpspace) |
| `minhook/` | Hooking library |
| `EncryptionPatcher/` | Executable patching tool |

## Building

Requirements: Windows, Visual Studio 2022 (MSVC x64, C++ latest) and the Windows SDK.

1. Open `VzkoGameserver-11.31.sln` in Visual Studio.
2. Select **Release | x64** and build.
3. To build a specific mode, add `CREATIVE_BUILD` or `STW_BUILD` to the preprocessor definitions.

Some paths are hardcoded in the source (for example `stw_mission.txt`). Adjust them for your setup.

## Usage

1. Start the Fortnite 11.31 dedicated server.
2. Inject the built DLL into the process.
3. Hooks are enabled and the server starts. Logs are printed to the console.

## Credits

- **Vzko**: project author
- [MinHook](https://github.com/TsudaKageyu/minhook)
- SDK generated with Dumpspace / CppSDK use dumper7

## Disclaimer

Educational project, not affiliated with Epic Games. Fortnite is a trademark of Epic Games, Inc.

## OTHER

The AI (claude) Skid  a gameserver sorry for all and thank to person say to me.
