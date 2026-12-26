# airbomb2: top-view space combat with 2D global illumination and network play

Status: approved 2026-12-24. Phases 0 to 3 are done; phase 5 has a first version. Next: phase 4.

## 1. Goal

Turn the current two-plane line-drawn duel into a top-view space skirmish for 2-8 players:
quick drifting ships that break apart, fragmenting comets, a wrap-around arena, real 2D global
illumination, synthesized ambient music and effects, and network play on desktop and in the
browser through one standalone server with a lobby.

### Decisions made

| Topic | Decision |
|---|---|
| Graphics | WebGL2 on the web, OpenGL on desktop, one set of shaders, no compute |
| Flight | Inertial drift, light damping, soft speed cap |
| Matches | 2-8 players, free-for-all and teams, bots can fill any slot |
| Server access | Friends; nickname only, invite links, optional room password |
| Damage | Breakable modules |
| Arena | Whole arena always visible, edges wrap |
| Art | Generated in code, dark and glowing |
| Audio | Music and effects synthesized live in code |
| Arena centre | Chosen in the lobby: empty, star, double star, black hole or random |
| Licence | MIT, open source; new files carry an SPDX MIT header |

### Not included

Accounts, rankings, chat moderation, touch controls, spectators, replays, and protection against
determined cheaters. The server decides all outcomes, but aimbots are not addressed.

## 2. What is wrong today

Measured by driving the current code headless, 40 games per scenario:

| Finding | Evidence | Cause |
|---|---|---|
| Bullets do no damage | 966 hits, 0 with non-zero damage | `take_damage` truncates to int, and damage is 270/350 = 0.77 at rest (`src/plane.hpp`) |
| Bomb shrapnel does essentially no damage | from the code: at most 1.0 before truncation | same truncation |
| AI rarely fires missiles | 0 missiles in 40 one-minute games against a moving target | needs 1.5 s of unbroken aim within about 8.6 degrees, only in the ENGAGE state |
| AI gives up when damaged | from the code | EVADE cannot be left at 3 health or less, and health never recovers |
| Ships are sluggish | 4.3 units/s^2; top speed seen 42 units/s in a 400-unit world | thrust / mass; the boost gives 104 units/s^2, but only for 0.5 s |
| Ships are too big | 27 units long, 6.75% of the arena width | constants |
| Player 2 key clash | Right Ctrl is both missile and roll | `src/input.hpp` |

The scenarios become regression tests, so "the AI fights back" stays a measured property.

## 3. Architecture

C++20 throughout. One simulation library is shared by every program.

```
src/
  sim/      rules, physics, modules, weapons, comets, AI. No SDL, GL, clock or global RNG.
  net/      message encoding, snapshots, prediction; no sockets, so all of it is testable
  render/   GL wrapper, HRC lighting, ships/comets/particles, HUD, post-processing
  audio/    synth, effects, music generator, mixer
  ui/       menus and lobby, drawn by the game itself
  client/   SDL2 app: desktop executable and web build
  server/   standalone server: HTTP, WebSocket, lobby, rooms
tests/      unit, simulation, protocol, server and browser tests
tools/      headless balance runner, WAV renderer, lighting comparison
```

- **Session interface.** The client talks to a `Session`. `LocalSession` runs the simulation
  in-process (offline against bots, or two players on one keyboard). `RemoteSession` talks to a
  server. Rendering, audio and UI do not know which one is in use.
- **Simulation contract.** `World::step(inputs)` at a fixed 60 Hz, with its own seeded random
  generator. Same build + seed + inputs = same result, which makes tests repeatable. Different
  platforms do not need to match bit for bit, because the server is authoritative.
- **Data layout.** Visual particles are stored as separate arrays (SoA): measured about 3x faster
  than AoS at 2,000-200,000 particles. Bullets and other simulation objects stay plain structs:
  with 8 hard bots there are about 5 bullets alive on average (23 at most), and moving them takes
  about 2% of a 13 us tick, spent on collision tests.
- **No threads in the web build.** Browsers only allow shared-memory threads and AudioWorklet on
  HTTPS or localhost. Avoiding both lets a friend join at `http://192.168.x.x:8080` on a LAN.

### Dependencies

| Library | Used for | Available |
|---|---|---|
| SDL2 | window, input, audio device | system 2.32.4; Emscripten port |
| Boost.Beast 1.92 | HTTP and WebSocket: server and desktop client | `/opt-4/boost-1.92.0-*` |
| OpenSSL | `wss://` from the desktop client | system |
| Emscripten 6.0.9 | web build | `/opt-3` |
| stb_truetype + one open-licensed font | text, including letters such as ö | to be vendored |

The font is the only outside asset.

## 4. Gameplay

Tuned after Björn's first playtest (2026-12-24). All numbers live in `src/sim/tuning.hpp`.

### Arena and wrap-around

- 1600 x 800 units (2:1). On a 16:9 screen this leaves a strip for the HUD.
- Positions wrap on both axes. All distances, aiming, homing, collisions and sound panning use the
  shortest wrapped difference, through one helper rather than scattered special cases.
- Anything crossing an edge is drawn on both sides.

### Arena centre

Set by the host:

| Option | Effect |
|---|---|
| Empty | Comets still circle the middle; ships feel nothing |
| Star | Pulls on everything, burns ships that come close, destroys what touches it |
| Double star | Two smaller stars orbiting each other, so the safe routes keep changing |
| Black hole | Strongest pull, no heat; tears comets and meteors apart by its tides, and whatever crosses the horizon is gone |
| Random | One of the four, drawn anew each round |

Gravity fades smoothly to zero at 400 units, half the arena height. Without that, the pull would
flip direction abruptly where the arena wraps. In phase 3 the stars become the main light source.

### Flight

| | Now | New |
|---|---|---|
| Ship length | 27 of 400 (6.75%) | 33 of 1600 (2.1%) |
| Thrust | 4.3 units/s^2 | 260 units/s^2 |
| Speed cap | none in practice | about 240 units/s, soft; boost to about 350 |
| Time to cross the arena | about 14 s | about 7 s |

Extra drag rises smoothly above the cap, so momentum matters but fights stay on screen. Releasing
the stick damps rotation. Reverse thrusters push straight back at 44% of full thrust, up to about 120
units/s backwards. The old constant downward gravity is removed.

### Weapons

- **Cannon:** short-range bursts of four, limited by heat.
- **Missiles:** the long-range weapon, carried on visible pylons and only about 15% faster than a
  ship at full thrust. Holding the button with an enemy in a 25 degree cone builds a lock over
  0.9 s, which decays when aim slips and resets when a star, or a comet or meteor at least as big
  as a ship, blocks the line of sight; a homing missile launches when it completes. A tap fires
  straight ahead. Homing uses proportional navigation with a limited turn rate.
- **Mines are time bombs:** 1.2 s fuse, 230-unit blast that keeps nearly full force to its rim, and
  nothing but the fuse sets them off. Dropped at full speed beside a resting ship, the bomber gets
  clear; the victim is destroyed if it stays, crippled if it thrusts away, and escapes only by
  boosting. Tests hold the numbers to that.
- **Chaff becomes flares:** decoys that are also bright moving lights.
- **Boost** stays. **Roll** is dropped, as it has no meaning from above.
- Ammunition returns slowly; ammo packs are the quick way to restock.

### Breakable ships

Twelve modules in an attachment tree:

```
core (reactor) -- nose (cannon, seeker)
               -- left/right inner wing -- left/right outer wing -- left/right pylon
               -- left/right engine
               -- fore and aft steering thrusters
```

- Hits damage the module they touch. A destroyed module breaks off with everything attached to it
  and becomes drifting debris that can hit others.
- Mass, centre of mass, inertia, thrust and turning are recomputed from what remains:
  - one engine lost: half the thrust, and the ship pulls to one side
  - steering thrusters lost: slower turning
  - pylon or wing lost: its missiles are gone
  - nose lost: cannon scatter grows and lock takes longer
- Built-in trim cancels part of the pull, so a damaged ship is hard to fly but not hopeless.
- Below 50% health a module smokes. Below 25% it can burn, which does slow damage, can spread to
  neighbours and may burn out. A burning pylon can set off its missile.
- Smoke and fire grow with the total damage, so a wreck is easy to find. With less than 24% of its
  health left, the core melts down within about 20 seconds and explodes, unless a repair pack comes in
  time. The kill goes to whoever hit the ship last.
- The ship dies when its core is destroyed.

### Comets

- Icy bodies with glowing tails that circle the arena centre on wide curved paths, whichever centre
  the host picked.
- Irregular convex shapes with seams fixed from the start. Damage opens the seams as visible
  cracks. A rock breaks into exactly the 2-4 pieces they outline, which start in place and drift
  apart, conserving momentum; the smallest crumble. Seams and outlines are drawn jagged, in a way
  that belongs to the material, so both sides of a break match. Collisions use the shapes without
  the jags, which are under two units.
- They damage ships by impact speed, block shots, and cast real shadows. Hits push them, and turn
  them when off-centre; pieces inherit the spin.
- New ones enter gradually, up to a cap set by the host. On a wrapped arena nothing is
  "off-screen", so they fade in far from any ship.

### Meteors and packs

- Meteors are rock: tougher and heavier than comets, without a tail, and they cross the arena in any
  direction instead of circling.
- Any destroyed comet or meteor has a 16-22% chance to drop a pack. A repair pack restores half of
  every surviving module, puts out fires and grows back one lost part. An ammo pack refills
  missiles, mines and flares and cools the cannon.

### AI

- Chooses between attack, missile set-up, evade missile, break off and avoid comet by scoring them,
  so it cannot get stuck in one state.
- Aims with proper interception over the shortest wrapped path, and allows for its own drift.
- Compensates for its own damage, and picks targets in free-for-all and team games.
- Easy, normal and hard differ in reaction delay, aim error and aggression, never in cheating.

### Match rules

Free-for-all or teams; last ship standing over several rounds (default best of 5), or timed score
with respawns. The host sets bots, difficulty, arena centre, comet density and friendly
fire.

## 5. Rendering

### Frame

1. Draw the scene to material buffers: emission, opacity, albedo, normals.
2. Draw a low-resolution emission + opacity image, the input to the lighting.
3. Compute global illumination.
4. Combine: material x light, plus emission, plus dust and gas lit by the same light.
5. Particles, bloom, tone mapping, then HUD.

### Global illumination (Holographic Radiance Cascades, arXiv 2505.02041)

From the paper: light is gathered in four 90 degree quadrants. For each one, short ray segments are
merged into longer ones (`T_n`, "merge up"), then light is gathered from far to near (`R_n`, "merge
down"). The first three levels are traced directly. A small cross-shaped blur removes the
checkerboard pattern. Cost does not depend on the number of lights or objects.

**As fragment shaders.** Every value depends only on earlier layers, so each layer is one draw into
an RGBA16F texture: colour in RGB, transmittance in alpha.

| Light grid | GPU memory for `T` | Paper's time, scaled by area |
|---|---|---|
| 512 x 256 | about 15 MB | about 0.9 ms |
| 1024 x 512 | about 63 MB | about 3.8 ms |

The times are scaled from the paper's CUDA results on an RTX 3080 Laptop. **Ours will differ**;
measuring them is the first task of phase 3. A quality setting picks the grid and adjusts itself to
the measured frame time.

**Beyond the paper** (all in `src/render/cascades.cpp`):

- **Wrapping light.** Lookups wrap around, which is why both grid sides are powers of two. One extra
  level (two on the short axis) makes every probe see at least one full turn of the arena; past that,
  the world is assumed to be as bright as on average. Without these, tests showed up to 23% of the
  light missing.
- **The first step counts.** The paper reads the result one cell ahead and skips what lies between.
  Including it corrects lights that were too dark inside and solid rims that were too bright.
- **Opposite directions are solved together**, and rays are stored so that all indices are shifts and
  masks: 40% faster on the integrated GPU.
- **Small lights** are soft blobs at least nine cells wide, with their total light unchanged.
- **Surface shading** uses a main light direction taken from the four quadrants. Faces are lit by the
  light *around* each solid thing, spread inwards, since inside it the solver's light dies away. Bump
  maps, computed at start-up, give meteors craters and comets ridged ice; hulls are slightly domed. **Bounces** come from
  the previous frame. **Smoke** casts shade. **Dust** absorbs light, or a wrapped arena would fill with
  it evenly and no shadow would survive.

### Look

Nothing that falls into a star or black hole just vanishes. Stars brake it, and it sinks, glowing and
wrapped in flames. Black holes draw it out long and thin, with a glare as it crosses the horizon.

Stars have moving currents, hot swells, cool spots and flares. The light solver reads its light from
that surface, so the side facing a swell really gets more and whiter light.

Ship hulls, comets and debris are generated as shapes with normals, panel lines and team colours.
Broken edges glow and cool. Comets steam only in sunlight, away from the suns, leaving streaks
of fog that evaporate slowly. Exhaust, fire, explosions, flares and missile trails emit into the
lighting; smoke and dust absorb it. Background stars and nebula stay dim so the action reads well.
Team colours are backed by shape markers for colour-blind players, and flashes can be reduced.

## 6. Audio

- One synth in C++ fills the output buffer; the code is the same on desktop and web.
- **Music:** slow evolving pads, a soft bass and sparse bells over a generated chord progression,
  with reverb. Layers enter and filters open as the action builds. It never loops audibly.
- **Tracks:** six named ones, each a set of chords and playing instructions in
  `src/audio/tracks.cpp`. Every round starts another; players can listen to them and switch any off.
- **Effects:** cannon, missile launch and flight, lock tone, explosions by size, hull hits, module
  tearing off, comet cracking, fire, boost, flares, engine hum, menu clicks. Panned by position.
- Voice limit with priorities, and a limiter so eight players cannot cause clipping.
- Separate music and effects volume. Browsers require a click before sound can start, so audio
  begins at the "Play" button.

I can check levels, clipping and silence automatically, but **I cannot judge whether it sounds
good**. `tools/` will render WAV files for you to listen to.

## 7. Networking

### Transport

WebSocket for every client. One port serves the web page, the game connection and a health check.
WebSocket runs over TCP, so a lost packet briefly delays the ones behind it. That is acceptable for
a few friends on decent connections, and transport sits behind an interface so WebRTC could be
added if real play shows a need.

### Model

- The server runs the simulation at 60 Hz. Clients send only inputs.
- State goes out 30 times a second in rounded form. What never changes, such as the shape of a rock,
  is sent once; the connection is reliable, so the server knows what each client has.
- *Changed from the first plan, which showed others 100 ms late.* A client runs the same simulation a
  little ahead of the server: it takes each state, repeats its own inputs the server had not seen, and
  so shows everything as it will be when those inputs count. Your ship and your shots react at once,
  and you aim at where ships really are, so no hits need rewinding.
- In that forecast nothing is hurt, broken or created except by your own trigger. Damage, hits and
  explosions come from the server.
- Corrections are not shown as jumps: the old error fades out within about a fifth of a second.
- The server keeps a small reserve of inputs against jitter, and works off any lasting surplus.
- A client that falls behind skips states instead of building up a queue.

Measured with 8 ships, `net_tests lines`: 27-34 kB/s down and 0.5 kB/s up per player before packet
overhead. The own ship is corrected by 0.04 units on average at 100 ms round trip with jitter, 0.11
with stalls of 0.3 s on top, and 0.16 at 250 ms. 64 full matches take about 0.6 ms of each 16.7 ms
tick on one core.

### Robustness

Versioned binary protocol, with a clear "please reload" on mismatch. Size, rate and range checks on
everything received. (An origin check was planned but would protect nothing: there are no accounts or
cookies to misuse.) A bot takes over a dropped player, who can
reconnect within 60 s.

### Lobby

1. Pick a nickname.
2. See open rooms, or create one: mode, rounds, slots, bots and difficulty, arena
   centre, comets, password.
3. Share an invite link that opens the room directly.
4. Choose team and colour, chat, mark ready; the host starts.
5. After the match everyone returns to the room for a rematch.

If the host leaves, the next player becomes host. Rooms live in memory only.

### Running it

```
airbomb2-server --port 8080 --web-root dist/web
```

For internet play, put it behind a reverse proxy such as Caddy for HTTPS; an example configuration
will be included. Desktop players join the same rooms by server address.

## 8. Phases

Each phase ends in something you can run. The web build is kept working from phase 1 on.

### Phase 0: foundation
Restructure as in section 3; desktop, web, server and test builds; port the measurements in
section 2 into `tools/`.
**Done when** all builds succeed and the old behaviour is recorded as a baseline.

### Phase 1: make it fun (simulation, simple graphics)
Wrap-around, flight, weapons, modules, comets, AI and match rules, drawn with plain filled shapes.
**Done when:**
- unit tests pass for wrapping, collisions across edges, momentum in comet splits, and mass and
  thrust after module loss
- every bullet hit does damage
- normal AI fires at least 2 missiles per minute on average against the moving target that got 0
- hard beats easy in at least 70% of 200 games, and at least 95% of AI games finish within 3 min
- sanitizer builds are clean
- **you have played it and we have tuned the feel.** This matters most; the rest builds on it.

### Phase 2: real graphics
GL layer, material buffers, generated ships, comets and debris, particles, bloom, text, HUD.
Measured at 1920x1080 with 8 ships: 0.4 ms per frame on the RTX 3090, 6.3 ms on the integrated AMD GPU.
Desktop and browser differ in 0.002% of pixels when built with the same compiler. All shading reads
one light field texture, which phase 3 will fill with radiance cascades.
**Done when** desktop and browser screenshots match within tolerance, on NVIDIA and AMD.

### Phase 3: global illumination
Measure a minimal version first, then the full method, wrapping, small lights, shading and bounces.
Measured (`build/light_check`, `airbomb2 --bench`): typical local error 1.6-2.4% against a brute-force
tracer with the game's dust, up to 3.9% with dust four times thinner; no visible seam; small moving
lamps uneven by at most 0.2%. Whole frame at 1920x1080 with 8 ships, median: RTX 3090 0.8 / 1.0 /
2.4 ms at low / medium / high; integrated AMD 10.4 ms at low, where its slowest 1% reach 18 ms, and
24 ms at medium. Automatic quality starts low, steps up on fast cards, and lowers the resolution
on slow ones.
**Done when:**
- it matches a brute-force reference tracer within an agreed error on the test scenes
- the shift test shows no seam
- a full 1080p frame takes under 8 ms on the RTX 3090 and under 16 ms on the integrated AMD GPU at
  an automatically chosen quality

### Phase 4: server, lobby and network play
Protocol, server, rooms, prediction, lobby screens, invite links, reconnect. *Done 2026-12-24.*
**Done when:**
- an automated match with 2 browsers, 1 desktop client and bots runs from lobby to rematch
- play stays correct with 100 ms simulated round trip, 20 ms jitter and brief stalls
- the message decoder survives fuzzing under sanitizers
- traffic and server load are measured with 8 players and with several rooms at once

### Phase 5: audio
Synth, effects, adaptive music, mixing. *A first version was brought forward to phase 1; it needs
Björn's ear.*
**Done when** automated checks find no clipping, silence or invalid samples, audio stays within its
time budget in the browser, and you like how it sounds.

### Phase 6: finish
Gamepads, key rebinding, settings, accessibility options, balance with full matches, README with
hosting guide, packaged web build and server.
**Done when** a fresh checkout can be built, hosted and joined by following the README alone.

Phases 3, 4 and 5 depend on 1-2 but not on each other, so their order can change.

## 9. Main risks

| Risk | Response |
|---|---|
| Lighting too slow in browsers or on weak GPUs | Measured first in phase 3; smaller grid, then a lower update rate |
| Wrapped lighting shows a seam | Extra cascade level and shift test; if still visible, light fades with distance through the dust |
| Flickering from small moving lights | Widened lights, plain glows, slight smoothing over time |
| Ships too small to read with 8 players | Check in phase 1; adjust ship size, outlines and markers |
| Breaking apart feels frustrating | Trim assistance and module health are tunable; playtest in phase 1 |
| Stalls on poor connections | Skipped states and local prediction; WebRTC if needed |

## 10. Confirmed defaults

- Bombs become timed mines, chaff becomes flares, and roll is removed.
- Two players on one keyboard stays available offline.
- The name stays "airbomb2".
