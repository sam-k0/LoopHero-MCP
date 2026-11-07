# Loop Hero MCP

A YYToolkit plugin that runs an [MCP](https://modelcontextprotocol.io) server inside Loop Hero, so AI assistants can
read and change the running game.

It uses the Streamable HTTP transport (plain JSON responses, no SSE, no sessions) on `http://127.0.0.1:8787/mcp`.

# Installation
Requires [YYToolkit](https://github.com/sam-k0/YYToolkit_LoopHero/releases/latest).

1. Load `LoopHeroMCP.dll` as a YYToolkit plugin.
2. Start the game. The console prints `MCP server listening on http://127.0.0.1:8787/mcp`.
3. Add the server to your client, e.g. Claude Code:
   ```bash
   claude mcp add --transport http loophero http://127.0.0.1:8787/mcp
   ```

# Configuration
`options.ini` next to `Loop Hero.exe` (written with the defaults on first start):
```ini
[MCP]
Bind=127.0.0.1
Port=8787
```

Only change `Bind` (e.g. to `0.0.0.0`) if you want other machines to reach the server. There is no authentication.

# Tools
| Tool | What it does |
| --- | --- |
| `game_overview` | Live instance count per object, and whether the hero exists |
| `list_objects` | Object types of the game, optionally filtered by name |
| `list_instances` | Live instances (id, object, x, y), optionally of one object |
| `get_variables` | Variables of an instance or the globals, arrays and structs expanded up to `max_depth` |
| `set_variable` | Sets an instance or global variable |
| `call_function` | Calls any GML builtin function |
| `get_cards` | Cards in hand, free hand slots, and every card with its deck status (in deck, unlocked, locked) |
| `add_cards` | Puts cards into the hand by `card_index`, like the game's give-cards cheat |
| `remove_cards` | Discards cards from the hand the way the game does when the hand overflows |

`add_cards` and `remove_cards` run game scripts as the card (`__card_name`, `card_destroy`). Builtins can't do that, so
the work is queued and runs from the code execute callback during the card's next event.

Tool calls are queued and run on the game thread once per frame (in the `Present` callback), so they only run while
the game renders. If a call waits longer than 10 seconds it fails with a timeout.

`set_variable` and `call_function` change the live game. Passing wrong arguments to a GML function can raise a GML
error and crash the game.

# Building
Open `LoopHeroMCP.sln` in Visual Studio and build `Release|x86`. nlohmann-json comes from vcpkg in manifest mode
(`vcpkg.json`): the project uses `VCPKG_ROOT` if it is set, otherwise the vcpkg that ships with Visual Studio.
