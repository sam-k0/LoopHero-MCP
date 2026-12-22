# Loop Hero MCP

A YYToolkit plugin that runs an [MCP](https://modelcontextprotocol.io) server inside Loop Hero, letting AI assistants inspect and change the running game. It uses Streamable HTTP (plain JSON responses, no SSE or sessions) at `http://127.0.0.1:8787/mcp` by default. 

## Features

- Inspect the current expedition: loop, battle state, hero, equipment, inventory and cards
- Read and modify live object instances and global variables
- Call any GML builtin function
- Add or remove cards from the hand
- Small dependency-free HTTP server and MCP implementation built into the plugin
- Tool groups can be disabled in `options.ini`
- Local-only by default, with Origin checks against DNS rebinding

## Tools

| Tool | Purpose |
| --- | --- |
| `expedition_overview` | Summarizes the expedition: paused state, loop, battle, hero position/HP, time of day, potions, hand and enemies |
| `player_state` | Hero class, HP/max HP, XP, XP to next level and healing potions |
| `get_equipment` | Equipped items, inventory items and the hero's displayed stats |
| `get_cards` | Cards in hand, free hand slots and every card with its deck status |
| `add_cards` | Puts cards into the hand by `card_index`, like the give-cards cheat |
| `remove_cards` | Discards cards from the hand the way the game does on overflow |
| `game_overview` | Live instance counts per object and which screen the game is on |
| `list_objects` | Game object types, optionally filtered by name |
| `list_instances` | Live instances (id, object, x, y), optionally filtered by object |
| `get_variables` | Variables of an instance or the globals, expanding arrays/structs up to `max_depth` |
| `set_variable` | Sets an instance or global variable |
| `call_function` | Calls any GML builtin function |

`add_cards` and `remove_cards` run game scripts as the card (`__card_name`, `card_destroy`), so their work is queued and runs from the code-execute callback during the card's next event. All tool calls are queued and executed on the game thread once per frame, so they only run while the game is rendering; calls that wait longer than 10 seconds time out.

`set_variable` and `call_function` modify the live game. `set_variable` only changes existing variables and refuses values whose type doesn't match the current value. Passing wrong arguments to a GML function can raise a GML error and crash the game.

## Setup

Assumes YYToolkit and Loop Hero are already set up.

1. Load `LoopHeroMCP.dll` (from `Release/`) as a YYToolkit plugin.
2. Start Loop Hero. The plugin creates `options.ini` next to `Loop Hero.exe` with the default settings and prints `MCP server listening on http://127.0.0.1:8787/mcp` to the console when ready.
3. Connect your MCP client to `http://127.0.0.1:8787/mcp`. For example, with Claude Code:

   ```bash
   claude mcp add --transport http loophero http://127.0.0.1:8787/mcp
   ```

### Port configuration

The server reads its bind address and port from the `[MCP]` section of `options.ini` next to `Loop Hero.exe`:

```ini
[MCP]
Bind=127.0.0.1
Port=8787
Verbose=0
```

- Change `Port` if `8787` is already in use, then update the URL in your MCP client (and any firewall rules) to match. An invalid port falls back to `8787` with a console warning.
- Keep `Bind=127.0.0.1` unless another machine needs access; use `0.0.0.0` to listen on all interfaces. There is no authentication, so exposing it beyond localhost is at your own risk.
- Restart the game after editing the file. If the port can't be bound, the plugin logs the error and stays loaded without serving requests.
- The default tool groups (`ExpeditionTools` and `DataTools`) can be disabled by setting them to `0` in the same `[MCP]` section.
- Set `Verbose=1` to log each MCP request and its HTTP response code to the console, with the called tool name(s) for `tools/call` requests (for example `tool get_cards -> 200`).

## Building

Open `LoopHeroMCP.sln` in Visual Studio and build `Release|x86`. nlohmann-json comes from vcpkg in manifest mode (`vcpkg.json`): the project uses `VCPKG_ROOT` if set, otherwise the vcpkg bundled with Visual Studio.
