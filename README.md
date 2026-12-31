# airbomb2

Top-view space combat for 1-8 ships: drifting flight, ships that break apart piece by piece,
fragmenting comets, and an arena that wraps around at the edges or has bouncy walls. MIT licence.

Play against bots, with a friend on one computer, or online with up to eight players, on the desktop
and in the browser. Remaining work is listed in [PLAN.md](PLAN.md).

## Play on the desktop

Needs CMake 3.20, a C++20 compiler, pkg-config, SDL2 2.0.18 or newer and OpenGL 3.3.

```
cmake -S . -B build
cmake --build build -j
build/airbomb2
```

`build/airbomb2 --demo --bots 7` lets the bots fight each other.

## Play in the browser

Needs Emscripten for the page, and Boost 1.80 or newer for the server.

```
emcmake cmake -S . -B build-web && cmake --build build-web -j
cmake -S . -B build -DBoost_ROOT=/path/to/boost && cmake --build build -j
build/airbomb2-server --web-root build-web --port 8080
```

Then open `http://localhost:8080`. The server also prints the address for others on your network.

## Play online

One server delivers the page and runs the matches; there are no accounts and nothing is stored.

1. Start the server as above and open its network address, not `localhost`.
2. Choose PLAY ONLINE, pick a nickname and create a room.
3. Send the invite link to your friends. It opens the room directly.
4. Everybody presses ready, and the host starts. Bots fill as many seats as the host likes.

In a match, press T to chat and Esc to leave. If your connection drops, a bot flies your ship and you
have 60 seconds to come back; reloading the page is enough. Whoever joins during a match takes over a
bot, or watches until the next one. A room can have a password.

The desktop game joins the same rooms: enter the server's address or paste an invite link, or run
`build/airbomb2 --join LINK --name NICKNAME`. It needs Boost at build time, and OpenSSL for servers
with HTTPS.

### On the internet

Let the server listen on the machine itself only, and put a web server with HTTPS in front.
[docs/hosting/Caddyfile](docs/hosting/Caddyfile) is a complete example for Caddy.

```
build/airbomb2-server --web-root build-web --bind 127.0.0.1 --port 8080
```

Everybody with the address can open rooms, so share it with people you trust. The server limits
players (200), rooms (100), and how much each player may send. `/health` shows how many are playing.
Each player needs about 35 kB/s down and 1 kB/s up.

## Controls

| | Player 1 | Player 2 |
|---|---|---|
| Turn, thrust, reverse | A D, W, S | arrow keys |
| Cannon | G | M or Right Ctrl |
| Missile | H | N or Right Shift |
| Boost | J or Left Shift | Enter |
| Flare | Space | `.` |
| Mine | K | `,` |
| Special weapon | L | `/` (the key right of `.`) |

Alone, you can use both sets.

On one computer, SIDES can put both players on the same team against the bots. Teammates have
noses, fins and wing tips in different colours, also shown beside their names. The ring around
player 1's ship is dashed, player 2's is a double line.

Game controllers work too: the first one connected flies player 1, the second player 2, and the
keyboard stays usable beside them. If one drops out, it gets its place back when it returns.

| Controller | |
|---|---|
| Turn | left stick or direction pad |
| Thrust, reverse | R2, L2, or direction pad up and down |
| Cannon, missile | A, X |
| Boost | R1 |
| Special weapon | L1 |
| Flare, mine | B, Y |
| Pause, or play again after a match | Start (Menu on a Stadia controller) |
| Back to the menu, while paused or after a match | Select (Options on a Stadia controller) |

Stick and triggers are analog: small movements give fine control, for aiming and careful flying.

The controller shakes when your ship is hit, and hard when it is lost. Most controllers do this out of the
box. For a Stadia controller on Linux, your user must be allowed to talk to it directly:

```
sudo cp docs/linux/70-stadia-controller.rules /etc/udev/rules.d/
sudo udevadm control --reload
```

Then switch the controller off and on again.

In the menus, the stick or direction pad chooses, A confirms and B goes back. Online, Select leaves
the match; names, codes and chat need a keyboard.

- **Cannon:** short range, fires in dense bursts with a pause between them. Ammo packs add guns, up to four.
- **Missiles:** long range. Tap to fire straight ahead. Hold with an enemy inside the cone and the
  ring closes; when it is complete, a homing missile launches. Letting go early cancels, and
  a comet or meteor at least as big as a ship, or a star, between you breaks the lock.
- **Mines:** a 1.2 s fuse and a huge blast, shown on screen. Drop one beside a slow or resting ship
  while passing at full speed: only a boost will save it. The blast hurts you too, so keep moving.
- **Locking across the edges:** when the arena wraps around, whatever you see ahead of you can be locked,
  even if the way round behind you is shorter.
- **Damage shows in how you fly:** without its left wing a ship cannot turn right, and the other way
  round; losing only the outer wing slows turns to that side. With one engine the ship veers off under
  thrust: steer against it, or throttle back.
- **Wrecks:** with little of the ship left, the core melts down. You have up to about 20 seconds to
  reach a green pack before it explodes, or to take someone with you.
- **Black holes** tear comets and meteors apart before swallowing them. Keep your distance.
- **Bouncy walls:** set ARENA EDGES to have walls instead of edges that lead to the other side. Ships,
  comets, mines and even bullets bounce off unharmed; missiles explode. Blasts and locks do not reach
  through.
- **Being chased:** a missile with a red ring around it is after you. Drop a flare, turn across its
  path or boost away; it is only a little faster than you.
- **Packs:** destroyed comets and meteors sometimes drop one. Green mends your ship and grows back
  one lost part; if there is (almost) nothing to mend, it puts a green shield around you that takes damage
  worth half your ship. Yellow refills missiles, mines and flares, cools the cannon and adds a gun, until
  the ship is lost.
- **Special weapons** are in rare, round, glowing packs. You carry one at a time: picking up another
  discards the first, and one shot uses it up. A coloured spark circling a ship shows what it carries.
  - **Singularity** (violet): a seed flies ahead and opens into a small black hole for four seconds. It
    pulls on everybody, you too; close in, only a boost gets away.
  - **Lance** (red): charges for a second while you turn slowly and everybody sees the line. Then it cuts
    through all ships and rocks on it.
  - **Comet tamer** (sand): grips the nearest big rock and hurls it at the enemy ahead of you. The rock
    passes you unharmed. Without a rock in reach, nothing happens and you keep it.
  - **EMP** (blue): engines, boosters and locks of all enemies around you are dead for two seconds, and
    missiles nearby lose their target. No damage.
- **Comets and meteors** crack or break when they collide hard. A few meteors are much faster than the
  rest. New ones never appear on course to hit you within the next seconds, as long as you hold yours.

## Music

Every round starts another track. Under MUSIC TRACKS in the menu you can listen to each one and
switch off those you do not like; or pause (P) while one is playing and press X. Your choices are
remembered.

## Development

```
ctest --test-dir build                       # rules, physics and bot balance gates
build/net_tests lines                        # online play over bad connections; other parts: see the source
build/balance                                # full bot statistics
build/light_check                            # global illumination against a brute-force tracer
build/render_audio match.wav 90              # listen to a bot match; add --music or --effects
cmake -S . -B build-asan -DAIRBOMB_SANITIZE=ON
SDL_VIDEODRIVER=offscreen build/airbomb2 --gallery --screenshot gallery.bmp   # everything in one picture
SDL_VIDEODRIVER=offscreen build/airbomb2 --demo --bots 7 --bench 300          # frame times
```

All gameplay numbers are in `src/sim/tuning.hpp`.

## Lighting

The light comes from [Holographic Radiance Cascades](https://arxiv.org/abs/2505.02041) by Rouli Freeman,
Alexander Sannikov and Adrian Margel, implemented here as fragment shaders and extended to an arena
that wraps around. If the game stutters, set LIGHT QUALITY to LOW; AUTOMATIC adjusts itself.

## Third-party

- [stb_truetype](https://github.com/nothings/stb) (public domain or MIT)
- [Rajdhani](https://github.com/itfoundry/rajdhani) font, reduced to Latin letters (SIL Open Font License, see
  `third_party/rajdhani/OFL.txt`)

Everything else you see and hear is computed by the game.
