# NOISE COMPLAINT roadmap · a two-driver hill sprint

**Standalone subproject · design stage · next gate R0**

This document owns the game backlog and acceptance criteria. Track game evidence in the game project. The engine and Tubular have separate release gates. This directory holds the plan so it can be reviewed alongside the SDK. Create the playable project outside the engine tree using the R0 commands below.

Two players join the same start line, see the same countdown, drive a wet cedar pass and compare split times. They can race again immediately with sides swapped. The first multiplayer proof is a completed heat across **two independently rendered SAGE2 processes and a headless referee**, first on loopback, then on two computers. A recording of yesterday's drive is useful for practice but cannot pass the multiplayer gate.

[Reference survey](../../docs/REFERENCE_PROJECTS_PROPOSAL.md) · [Shared netcode](../../docs/SHARED_NETCODE_PROPOSAL.md) · [SAGE2 roadmap](../../docs/ROADMAP.md) · [Standalone project format](../../docs/PROJECTS.md)

## The game

- **One 800 m climb, one car, two liveries, about a minute.** Start abreast on a wide stone causeway. Two fast bends lead through cedar shade to a tightening uphill hairpin. The last sector opens onto a coast road, with a bright finish arch visible across the water. Use roadside chevrons and contrasting split gates so drivers can read braking points through the rain.
- **One decision worth practising.** Brake early to keep speed on the wet racing line or risk running wide onto a gravel shoulder. Both cars can occupy the same space. Fade the near rival when it obscures the player's car. No body contact, weapons, damage, traffic, pit lane or upgrades.
- **Controls.** W/S accelerate and brake, A/D steer, R requests a reset to the last valid gate. Arrow keys mirror WASD. Automatic drive, chase camera, steering return and gentle low-speed assistance. Use cyan and amber with distinct number plates and HUD symbols. Show speed, sector, gap at the last shared split, resets, connection status and final time.
- **First version (R0–R4).** Solo practice with a local ghost and direct two-player races. One fixed weather preset and a fully resident course. No account, ranking service, voice, matchmaking, NAT traversal or public server. Joining a known LAN address is sufficient. Keep a fresh heat one Ready press away for each driver.

## What comes from RallyBench

[RallyBench's race notes](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/docs/race.md) and [implementation](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/src/game/race.ts) show how much can be learned from one stage. The working model here is an original short hill sprint. All code, car shapes, route, signage and presentation are new. Study the following behaviors in the pinned checkout.

| RallyBench evidence | NOISE COMPLAINT choice | Reason |
| --- | --- | --- |
| [Track data](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/src/world/track.ts), [handling](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/docs/physics.md) and [480 Hz parameters](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/src/physics/params.ts) | Cook one SAGE2 spline into a compact road table. Use a 60 Hz arcade model. | A repeatable braking test and a readable line through one hairpin matter more here than tyre temperature, drivetrain or suspension fidelity. |
| [Player-owned cars](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/src/game/rival.ts), [room relay](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/tools/rooms.ts) and optional contact | A third process owns both cars. Clients send controls, predict their own car and interpolate the rival. | One clock decides false starts, resets and the finish. Without contact a delayed opponent cannot change the local trajectory. |
| [Input recording](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/src/game/record.ts), [verification](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/src/game/check.ts) and [visual tape](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/src/game/tape.ts) | Keep accepted commands separate from a sampled ghost. Save enough information to reproduce the referee's decisions. | A smooth replay alone cannot explain a missed brake command. |
| [Two-driver tests](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/test/race.test.ts) and [contact limits](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/test/race.limit.ts) | Run both drivers under controlled latency, jitter, loss and disconnection before polishing scenery. | Decide whether to invest in richer multiplayer using measured corrections and completion rates. |

Keep the upstream [code notice](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/LICENSE) and [asset credits](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/CREDITS.md) in the reference review. The [README](https://github.com/matthewthedude/rallybench/blob/1c97e5ceb38945f9bf8508d483ff9243247f8154/README.md) distinguishes MIT code from CC BY 4.0 media and third-party sources. This plan imports none of them. Start with primitive cars and original road materials. Select any existing Kaidō and Mori assets individually after visual and provenance review.

## CARLA and SummerEngine design review

Use these as behavioral references. Keep the existing 60 Hz model, one stage and two seats. Neither simulator, engine, source code nor media ships with the game.

| Reference behavior | Application and regression test |
| --- | --- |
| CARLA separates synchronous stepping, fixed delta and rendering in [episode settings](https://github.com/carla-simulator/carla/blob/8bc8bde3b344d993d2bf5d811716fb9ee3fbd057/LibCarla/source/carla/rpc/EpisodeSettings.h). Its [automatic driver](https://github.com/carla-simulator/carla/blob/8bc8bde3b344d993d2bf5d811716fb9ee3fbd057/PythonAPI/examples/automatic_control.py) steps the agent and applies controls. | **R1** Run the accepted input log without rendering as well as at three presentation rates. Compare state at every simulated second. Record the first differing tick. Keep the referee clock independent of frame callbacks. |
| CARLA exposes [nearest-road queries](https://github.com/carla-simulator/carla/blob/8bc8bde3b344d993d2bf5d811716fb9ee3fbd057/LibCarla/source/carla/road/Map.h). SummerEngine's [track generator](https://github.com/SummerEngine/template-3d-racing-game/blob/b6232d77c6ec17de9aaf8b00a3fdb16d55816027/scripts/track/track_generator.gd) exposes distance samples, lane poses and grid transforms. | **R0** Derive spawns and checkpoints from the same cooked table as the road. Probe the two arms of the hairpin where they pass closest. A reset must keep the last accepted gate and lane even when the other arm is closer in world space. |
| CARLA's [controller](https://github.com/carla-simulator/carla/blob/8bc8bde3b344d993d2bf5d811716fb9ee3fbd057/PythonAPI/carla/agents/navigation/controller.py) limits steering change relative to the last command. SummerEngine's [NPC driver](https://github.com/SummerEngine/template-3d-racing-game/blob/b6232d77c6ec17de9aaf8b00a3fdb16d55816027/scripts/vehicles/npc_driver.gd) samples a lane ahead and reduces target speed with turn angle. | **R2** Feed bots through the human input encoder. Cap steering change per tick and brake for the hairpin. Record one deliberately late braking run. Replaying accepted commands with the bot disabled must reproduce the shoulder excursion and finish. Bots never write poses or supply progress. |
| SummerEngine's [race manager](https://github.com/SummerEngine/template-3d-racing-game/blob/b6232d77c6ec17de9aaf8b00a3fdb16d55816027/scripts/race/race_manager.gd) exposes countdown, participant order, results and a UI snapshot. | **R2** Build a read-only HUD view from referee events. Replay a duplicate result while rebuilding the HUD. Assert one finish, unchanged split order and no second rematch transition. Calculate countdown from the scheduled tick. |

## Project boundary

Use **NOISE COMPLAINT** as the display title and `NoiseComplaint` as the project identifier. Create a sibling checkout such as `../NoiseComplaint/` from the [LAB.1 project format](../../docs/PROJECTS.md). Keep its build, changes and release decisions separate. The [co-op design](../../docs/decisions/0002-hybrid-gpu-driven-architecture.md) separates authoritative state and local effects. The [roadmap](../../docs/ROADMAP.md) defers an engine network stack through M11. This experiment needs no change to that commitment.

| Proposed project path | Responsibility |
| --- | --- |
| `sage2.project.json`, `Scenes/Pass.sage2scene`, `Assets/`, `Packages/` | Set `entryScene` to `Scenes/Pass.sage2scene` and `renderMode` to `HYBRID_RT_OFF` for the first driving build. Commit the local SDK package locks and generated project metadata. Keep the authored scene, course inputs and asset notices together. |
| `RaceSim/` | Pure .NET 10 library. Course reader, car step, checkpoint rules, bot, command log and result calculation. No SDL, engine handles, wall clock, sockets or graphics. |
| `Packages/` (networking) | Pin the optional [Tubular Net](../../docs/SHARED_NETCODE_PROPOSAL.md) C99 module, managed binding and selected providers for multiplayer builds. Solo builds must run without them. |
| `RaceNet/` | Defines race messages, slot and heat state, input lead, prediction and reconciliation using Tubular Net delivery and history helpers. No game-owned transport implementation. |
| `Referee/` | .NET console process. Own the monotonic tick, two slots, both cars and result history. Run on either LAN computer or a separate machine. Keep the simulation callable in-process for player hosting. Require neither Vulkan nor a display. |
| `Scripts/` | Reference RaceSim and RaceNet. Use the generated C# entry point, client prediction and reconciliation. Drive two scene entities with the public transform API. In SAGE·Lab default to offline practice. |
| `Player/` | Small project-owned SDL3/Vulkan launcher. Load the Native AOT game, collect input, run a fixed-step accumulator and present camera and HUD through SAGE2. |
| `Tools/CookPass/`, `Tests/`, `Evidence/` | Generate the road table, run replay and process tests, collect logs, frame captures and results. No dependency on the reference checkout. |

**Bootstrap for R0.** After the SAGE2 `m03` SDK build, run these existing CLI commands from the SAGE2 root. They produce and check a blank project. The launcher, race and referee are future work.

```sh
build/m03/editor/project/sage2_cli new ../NoiseComplaint --name NoiseComplaint --sdk build/m03/sdk
build/m03/editor/project/sage2_cli check ../NoiseComplaint
build/m03/editor/project/sage2_cli build ../NoiseComplaint --dotnet .cache/dotnet/dotnet --aot osx-arm64
```

**First integration risk.** The [blank entry point](../../templates/core-blank/Scripts/EntryPoint.cs) receives the engine and gameplay tables. The [current player](../../runtime/player/window.cpp) has a sample-specific Play loop. Prove launching the new AOT game and showing two moving entities before committing to content production. Start with a game-owned launcher using the public C11 tables. Keep the existing `sage2_game_get_api` contract. For launcher-only options and HUD values, use a small versioned, application-local C interface with copied plain data. Keep it out of the engine ABI and the network format. No private engine headers, Qt, SQLite, reflection or live script reload during a race. On exit, close the session and dispose socket buffers before unloading gameplay.

## SAGE2 course and car

1. **Cook once.** Author a non-looping centerline in metres. Use [Sage2SplineApi](../../include/sage2/sage2_spline_abi.h) to sample distance, position and rotation-minimizing frames every 0.5 m and at the endpoint. Use the same anchors and sampling settings for the road mesh. Store width, signed curvature, grade, surface class and ordered gates in a versioned table. Check increasing distance, consistent normals and finite values. Reject a bend if the edge radius collapses. Keep start lanes at ±1.6 m and provide at least 8 m of paved width.
2. **Keep the simulation small.** Store distance along the course, lateral offset, heading error, speed and smoothed steering. At each 1/60 s step apply throttle, braking, grade and rolling drag. Limit turning by surface grip. Advance along the tangent and across the road using heading error, accounting for centerline curvature. Clamp to the shoulder, damp outward motion and lose speed on gravel. Keep progress local to the current segment so a nearby return leg cannot steal a car at a hairpin. This game rule needs no second rigid-body library. Defer suspension, free collisions and a Jolt vehicle binding.
3. **Decide results in simulation time.** Gates at 200, 400 and 600 m precede the finish at 800 m. Count only ordered forward crossings within the allowed corridor. Interpolate crossing time from the previous and current distances. Lock controls before green. A reset consumes a rising edge once, restores the last passed gate at zero speed and adds 2 s. Show each penalty. Order finishers by elapsed time plus penalties rounded to milliseconds. Equal times tie. Allow 30 s after the first finish, with a 120 s overall cap. Classify unfinished drivers DNF. Display the gap as car 2 time minus car 1 time on both clients. A tie or DNF replaces the gap.
4. **Present locally.** Map the two poses through the sampled road frames using [engine transforms](../../include/sage2/sage2_abi.h). Use [camera controls](../../include/sage2/sage2_lookdev_abi.h), [M4 overlays](../../include/sage2/sage2_overlay_abi.h), physical atmosphere and M7 hybrid lighting. Read a fixed wet-road grip curve from the course table. Client [weather and impulses](../../include/sage2/sage2_fields_abi.h) may affect foliage and appearance only. First polish pass adds road-edge posts, mist layers where available and a clear horizon. Gate audio, spray and richer rain on the relevant M10 capabilities. Never wait for those features to test the race.

## Netcode v1

**Dependencies.** R0 and R1 are offline. R2 consumes the simulated provider from [NET.1](../../docs/ROADMAP.md#net--shared-multiplayer). R3 uses the NET.2 local unicast provider. Raw here means uncompressed. Save a packet-size histogram for the optional Crunch trial. R2 and R3 do not require TC3, mDNS, matchmaking, relay accounts or a VM. If the SDK is unavailable, continue offline work and record the missing provider instead of shipping a private network stack.

**R2–R3 use a small referee on a controlled test network.** [NET.0](../../docs/evidence/NET.0-2026-12-26.md) and [NET.1](../../docs/evidence/NET.1-2026-12-26.md) are locally qualified on macOS arm64, providing the deterministic simulated link and .NET 10 binding required by R2. R3 requires the NET.2 local unicast provider for loopback and explicitly selected LAN addresses. No public exposure, credentials or sensitive player data. The first protocol assumes cooperative participants and provides no authentication or confidentiality. An Internet deployment requires its own transport and service review.

### Race lifecycle

`Waiting → Ready → Countdown → Racing → Results → Ready`. The referee has a session ID, two assigned slots and a fresh heat number per countdown. Bind each slot to a validated session peer and generation. Reject a third driver as full. Both clients must confirm the same protocol, simulation build, course digest and rules. A mismatch names the failing field before either car can move. Keep each result immutable and keyed by heat number.

Estimate the referee tick from monotonic ping replies and the lowest observed round-trip samples. Schedule green 180 ticks ahead once both drivers are ready. Require both start acknowledgments at least 30 ticks before green or cancel the countdown. Reschedule on a new heat number. Never compare wall clocks. Repeated Ready, Start, Reset and Result messages must be harmless. Use a 500 ms idle heartbeat, a 3 s peer timeout and a 10 s result acknowledgment window. Retain the result for the next successful handshake if its acknowledgment times out. A pre-start departure frees the slot. A mid-race timeout gives the missing driver a DNF and lets the remaining driver finish. Join again between heats. Referee loss cancels the heat and returns both clients to the menu.

### Data on the wire

Tubular owns the session envelope, channel, length and sequence. RaceNet encodes a versioned message kind, heat, slot, tick and payload in explicit little-endian fields. Bound datagrams to 1,200 bytes. Reject unknown versions, wrong lengths, out-of-range values, stale heats and wrong senders before modifying state. Never serialize an EnTT ID, memory layout, asset handle or raw [Sage2InputState](../../include/sage2/sage2_gameplay_abi.h). Two logical car IDs map to independent local render entities.

| Message | Direction and cadence | Handling |
| --- | --- | --- |
| Join, Welcome, Ready, Start, Result, Leave | Both ways as applicable | Request reliable ordered control. Acknowledge game transitions once and return the original answer for duplicates. Leave transport retries and heartbeats to Tubular. |
| Clock samples | Request before Ready and once per second | Map the session clock and measured RTT to the referee tick. Adjust future scheduling gradually. |
| Input | Client → referee at 60 Hz | Target tick, signed steering byte, unsigned throttle and brake bytes, reset edge. Include the previous two frames with their original ticks. Accept the first valid command per slot and tick. Never accept poses, split times or winner claims. |
| Snapshot | Referee → each client at 20 Hz | Complete state of both cars, tick, last processed input tick per slot, gate index, splits, penalties, phase and finish flags. Include steering filter state and all other state needed to restart prediction. Discard older snapshots. No delta chain. |

**Packet budget.** Aim for at most 64 bytes per input datagram including its redundant frames, and 256 bytes per complete snapshot. At the proposed rates those cost 3,840 bytes/s upstream and 5,120 bytes/s downstream per player before transport headers. Log actual encoded sizes and control traffic. Add a codec test for maximum-size messages and reject lengths that would require fragmentation at the application limit.

**Clock and missing input.** Use a monotonic accumulator independent of rendering. Drain received messages before each simulation step. Publish snapshots after the step. Render from completed states only. The referee advances every elapsed step in order. Cap catch-up work per pump and preserve debt. Abort an overloaded heat with a diagnostic if debt exceeds 250 ms. Clients aim inputs ahead by half the measured RTT rounded up to ticks plus two ticks, clamped to 2–10. Keep controls neutral through the tick before green. Allow the first post-green command to be queued during countdown. When lead increases, fill gaps with the last continuous command. When it decreases, leave already sent ticks untouched. The referee accepts the next 12 ticks, ignores late frames and never rewinds. Hold the last continuous values for at most three missing ticks, clear one-shot edges immediately, then coast with neutral steering. Mark a driver disconnected after 3 s without valid traffic.

**Local response.** Apply commands immediately on the predicted timeline. Retain 120 ticks of commands and states. On a newer snapshot restore authoritative state at its tick, discard processed inputs and replay remaining commands in order. Smooth only the displayed correction over 100 ms. Snap on reset, history exhaustion or a correction over 2 m. Compare predicted and authoritative positions **at the same tick before correction**. Render the opponent from a 100 ms interpolation buffer. Cap extrapolation at 100 ms, then hold and mark stale. Always display referee splits and results.

**Evidence.** Record protocol and build, course and rules digests, seed, accepted commands including substitutions, control transitions, 60-tick state checkpoints and final result. Save a separate link trace for packet delay, loss, reordering and arrival tick. Log maximum tick debt, late inputs, correction percentiles, hard snaps, receive gaps and payload bytes per second per direction. Replay from the accepted log without sockets. Require identical results on the same build. Compare cross-runtime drift against a measured tolerance before making any portability claim.

## Milestones and exit tests

The [reference regression tests](#carla-and-summerengine-design-review) are part of their respective gates. All numbers below are **proposed targets**, with no test passes claimed. Stop at the first failed gate. Preserve the command log and link seed when a race diverges.

| Gate | Deliverable | Pass condition |
| --- | --- | --- |
| R0 · a runnable road | Blank sibling project, independent launcher, course cooker, two colored car bodies, chase camera and HUD. | From a clean project build, open the scene in Lab and run the AOT client without Lab. Rebuild the table twice with identical bytes. Compare 100 sampled render positions to the road within 2 cm. Capture start, hairpin and finish with zero Vulkan validation errors or warnings. |
| R1 · the driving test | One human can finish, reset and chase a saved ghost. A scripted driver supplies repeatable input. | Replay the same 60 Hz log headlessly and with presentation at 30, 60 and 144 Hz. Require identical per-second simulation checks and final milliseconds on the same build. Test a missed gate, reverse crossing, reset duplication, swapped lanes, tie and timeout. Reject an incompatible recording. |
| R2 · two drivers in a test | Headless referee and two bot clients on simulated links with independent clocks. | Run 20 seeds per link profile below, swap lanes and include a deliberate tie. Match both clients' result records to the referee and replay every accepted log. Reject third join, stale heat, mismatched course, malformed packet and duplicate reset. |
| R3 · first multiplayer | Replace the simulated link with the LAN provider. Run three processes on loopback, then one client on each of two LAN machines. | Complete five consecutive heats per setup including a rematch. Both humans can steer independently and see their rival. Capture both windows and referee logs. Verify one unplugged driver becomes DNF, a lost referee returns to menu, and a fresh heat rejects old packets. Also terminate the referee during countdown. A bot-only or single-machine run cannot close R3. |
| R4 · playable release candidate | Short art and handling pass, build instructions, compatibility report and reproduction bundle. | Two new players finish without coaching and start a rematch. On the recorded macOS arm64 baseline at 1280 × 720 target p95 frame time ≤16.67 ms over a full heat, with no validation messages. Disabling cosmetic effects leaves the accepted replay unchanged. Report hardware, settings and raw timings. |

### Optional multiplayer profiles after R3

Keep R4 shippable as a LAN game. Qualify each additional profile separately with a matching provider. Replay the same accepted command fixture on every authority. Require identical results, split order and penalties on the same build. Network impairments may legitimately change which commands get accepted.

| Optional gate | Dependency | Game acceptance |
| --- | --- | --- |
| R5 · easy LAN play | NET.2 discovery | Advertise and join from a second machine through the LAN browser. Complete a race with Internet access disabled. Block multicast and repeat via manual address. Withdraw the listing when the host leaves. |
| R6 · friends | NET.3 with the NET.2 listen host | One client hosts the referee and runs a local driver. Play by direct invite from a second network, force authorized relay fallback and repeat with relay disabled. Report route and costs. Host departure cancels the heat once. |
| R7 · dedicated | NET.4 server profile | Run the same referee without a local seat on a third machine. Join two clients, reject a third, finish, rematch and drain the server. Show identical rules and result format with no client-supplied times. An Internet run also requires NET.3 public transport qualification. |

### R2 link profiles

Inject the delay in each direction with independent seeded draws. Jitter is a uniform per-packet offset. Clamp negative delays to zero. Allow natural reordering and count deliberately duplicated packets separately. Measure the start skew against the simulated referee clock. Exclude scripted resets from correction percentiles and report their count.

| Profile | Round trip / one-way jitter / independent loss | Acceptance |
| --- | --- | --- |
| Local | 0 ms / 0 ms / 0% | No unexpected correction over 1 cm. Both drivers start on the scheduled tick. |
| Ordinary | 80 ms / ±15 ms / 2%, plus 1% duplicate delivery | Start skew ≤2 ticks, p95 local correction ≤0.5 m, zero unplanned hard snaps and average application payload ≤16 KiB/s each way per client. |
| Stressed | 180 ms / ±35 ms / 5%, plus a 500 ms blackout mid-stage | No duplicate results, permanent freeze or divergent finish order. Recover a current snapshot within 1 s of link restoration. Report corrections separately from the ordinary target. |

**Optional Lab integration.** Use the referee as the first headless Linux guest application in the [virtual device proposal](../../docs/LAB_BUILD_AND_DEVICE_PROPOSAL.md). Start with a scripted self-test and exit report. A separate opt-in isolated network profile is needed for guest LAN play. A VM test does not replace the two-machine R3 gate. A [CPU render worker](../../docs/HEADLESS_RENDER_WORKERS_PROPOSAL.md) may later produce offline replay shots from baked poses without loading server code.

**First work item.** Run R0 with two colored bodies before building a lobby or sourcing a car. If the launcher cannot present that scene using public tables, document the smallest missing call with a reproducer. Report generic delivery, clock and diagnostics issues to Tubular. Keep car simulation, race messages and scoring in NOISE COMPLAINT. Any engine networking milestone would need a separate roadmap decision.
