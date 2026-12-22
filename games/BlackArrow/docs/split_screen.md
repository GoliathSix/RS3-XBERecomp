# Split screen beyond the Xbox's

Black Arrow's own split screen is two players, one above the other. `src/game/split_layout.cpp` adds side by side views, `src/game/split_players.cpp` three and four players with a quarter of the picture each. `[[hook]]` entries at the end of `config/game.toml` reach the places inside functions. Addresses are for the xbe with SHA-1 `0f2c70a8ddb29259e69cb7587a1ad50033655153`.

## Playing

- **Options > Recomp Settings > General > Split Screen Players**: 2, 3 or 4, from the next round on. **Split Screen** picks top and bottom or side by side for two players, at once.
- Each player's devices are under Input Devices in the F10 overlay's Controller tab. Set as many players as there are devices: a round with a player whose controller is missing opens with the game's "controller disconnected" message.
- Players 1 and 2 choose sides and gear as before. The gear page then comes back for players 3 and 4.

A dead player's camera follows a living one from behind, and each player sees their weapon in first person: the original does neither in split screen.

## State

Tested with simulated controllers in a window: Terrorist Hunt and Practice Mission rounds with 2, 3 and 4 players, gear and options for each, night and thermal vision, deaths, retry, debriefing, and single player afterwards. Not yet tested: long rounds, a mission won, sniper scopes, the order menu and saved games with 3 or 4 players.

Players 3 and 4 can change their options on the gear page only, and the dead cannot choose whom to watch.

## Side by side

The game lays its split screen HUD out on the whole 640x480 picture, each player's part in a band 240 high. With side by side views each player gets the single player layout instead (the hooks change the bands' constants), drawn into their own part of the picture and kept in shape. A quarter is drawn the same way.

| Where | What |
|---|---|
| `0x29F690` | Places the two views. |
| `0x2D9640`, `0x2D9620` | The canvas made the whole picture, and put back: from the HUD, that picture is the player's part. |
| `0x207B30` | The radar, drawn in the view itself. |
| `0x2687A0` | A batch of 2D about to be drawn. Its pieces are moved here. |
| `0x269B10` | The line between the views. |
| `0x332BF0` | Sets a transform. The HUD's projection is doubled in every term, so that `gpu/screen2d.cpp` leaves it alone. |

## Three and four players

| Where | What |
|---|---|
| `0x1A6CF0` | Starts split screen as a map loads. After it, more views are made as `0x29F690` makes the second: client vtable `+0x84`, then the view's `+0x74` object, vtable `+0x68`. |
| View `+0xB0`, byte `+0x348` | Its controller. |
| Script `R6RainbowTeam.CreatePlayerTeam` | Makes team members 3 and 4, then removes them in split screen. They go to players 3 and 4 instead. |
| `0x33E825`, `0x33EEDA` | Visibility tests: 125 a view, numbered in a byte, which the fourth view overflows. 63 with more than two. |
| `0x263C97`, `0x3142DE` | A model's detail level, kept for two views. |
| `0x2AEC60`, `0x384150`, `0x384300`, `0x2D9E20` | Night and thermal vision and motion blur are kept for "player 1" and "not player 1". Players 2 to 4 each get their own, put in place as it is used. |
| `0x58FEBC` | Two saved render modes. Players 3 and 4 read past them, which gave a white picture. |
| `0x21B66C` | The debriefing listed two. |
| `Scripts()` | Changes to the loaded scripts: the spectator camera (`Spectate`) and first person weapons (`ShowWeapons`), for two players too, names and icons, when the mission is lost, whom the dead watch. All are put back when split screen ends (`0x29F610`). |

A script change must end on a whole statement: the game also reads scripts from end to end, jumps or not, and stops with "Bad expr token" while loading.

## Gear pages

| Where | What |
|---|---|
| `[0x5A7FD0]+0x3C` | The pages. `+0x78` main, `+0x80` gear, `+0x88` waiting, `+0x90` options, `+0xA0` list, `+0xA8` and `+0xB0` details, each for the left and right half. `+0x70`, `+0x74`: those showing. |
| `0x1F9E20` | Each frame. Both halves waiting starts the mission; with more than two players the pages run a second time first. |
| `[0x5A7D9C]+0x458` | The gear: four slots for two players, 16 byte strings. |
| `[0x5A7D74]+0x31` to `+0x38`, bits `0xF0` of `+0x70` | The options. |
| Client `+0x9C`, `+0x9D` | Player 1's and 2's controllers. Any other works the left half in the original (`0x96330`, `0x963A0`). |
| `0x349290` | Reads a script's fixed list: where `CreateTeamMember` takes a player's gear from the two there are, players 3 and 4 get theirs. |
| `0x284590`, `0x2CCB90` | A player's controller takes its options; a layout is given to a view. |
