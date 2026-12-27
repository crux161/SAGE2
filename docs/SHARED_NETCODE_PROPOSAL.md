# Tubular Net · reusable multiplayer for SAGE and SAGE2

[NET roadmap and gates](ROADMAP.md#net--shared-multiplayer) · [NOISE COMPLAINT pilot](../projects/NoiseComplaint/ROADMAP.md)

**NET.0 and NET.1 delivered locally.** Tubular supplies the opt-in C99 module `tubular::net` (with simulation helpers in `net_sync.h`), the separately linked deterministic simulated link provider (`providers/sim_link`), and separate SAGE v1 C and SAGE2 .NET 10 bindings. The following profiles describe the longer-term design. Give game developers one session API for a local test, a LAN game, an Internet game hosted by a player and a dedicated server. Keep network providers independently replaceable. Crunch can reduce payload sizes. Developers still need discovery, connection management, delivery, clocks and recovery when compression saves zero bytes.

## Upstream boundary

Reviewed the sibling `../tubular` checkout at `00c3859bd70ae36624e451a1f1c5fe8d2e1f74dc`. These are source findings from that revision.

| Source | Consequence |
| --- | --- |
| [README](https://github.com/crux161/tubular/blob/509d110a8c463191ddf4ab109bd3c42dc1f9ae52/README.md) and [Core header](https://github.com/crux161/tubular/blob/509d110a8c463191ddf4ab109bd3c42dc1f9ae52/modules/tubular_core/include/tubular/core.h) | T0 supplies C99 allocation, IO, jobs, logging and ABI conventions. T1 supplies Forge manifests and CMake generation. The checkout has no implemented Crunch encoder or decoder to bind today. |
| [SAGE adapter](https://github.com/crux161/tubular/blob/509d110a8c463191ddf4ab109bd3c42dc1f9ae52/adapters/sage/tubular_sage.h) | The adapter includes `sage/sage_platform.h` and accepts `SageAllocator`, `SageVfs` and `SageJobPool`. Those are v1 types. Keep that adapter intact and use caller-owned scratch space and plain byte buffers in the new integration. |
| [Roadmap §8, TC1–TC4 and scope exclusions](https://github.com/crux161/tubular/blob/509d110a8c463191ddf4ab109bd3c42dc1f9ae52/ROADMAP.md) | TC3 plans LZ4 and dictionary Zstd datagrams with a Sankaku pilot. TC2 targets structured compression and TC4 targets SAGEPAK2. Neither is a prerequisite for live play. D11 allows separately linked connection providers. Platform sockets stay outside runtime modules. |

**NET.0 and NET.1 scope.** [D11](https://github.com/crux161/tubular/blob/00c3859bd70ae36624e451a1f1c5fe8d2e1f74dc/docs/decisions/D11-net-providers.md) amends §17. [`tubular/net.h`](https://github.com/crux161/tubular/blob/00c3859bd70ae36624e451a1f1c5fe8d2e1f74dc/modules/tubular_net/include/tubular/net.h) and [`tubular/net_sync.h`](https://github.com/crux161/tubular/blob/00c3859bd70ae36624e451a1f1c5fe8d2e1f74dc/modules/tubular_net/include/tubular/net_sync.h) define the portable C99 session and simulation helpers; [`providers/sim_link`](https://github.com/crux161/tubular/blob/00c3859bd70ae36624e451a1f1c5fe8d2e1f74dc/providers/sim_link/include/tubular/net_sim_link.h) supplies the deterministic in-memory provider; `adapters/sage` and `adapters/sage2` supply the SAGE v1 C and SAGE2 .NET 10 bindings. See [NET.0 evidence](evidence/NET.0-2026-12-26.md), [NET.1 evidence](evidence/NET.1-2026-12-26.md) and the [upstream track](https://github.com/crux161/tubular/blob/00c3859bd70ae36624e451a1f1c5fe8d2e1f74dc/ROADMAP.md#8a-net--reusable-multiplayer).

1. Choose client, listen host or dedicated role and a nonzero game protocol ID with `tubular_net_config`. Default to direct only, one peer, 1,024 application bytes and control/input/snapshot channels.
2. Call `tubular_net_open` with a Core allocator, provider table and opaque endpoint bytes. Open checks local capabilities. The provider validates remote compatibility before reporting a connected peer.
3. Call `tubular_net_poll` once per event with nondecreasing microseconds and a caller buffer. Bound work per tick. Use the returned slot and generation in `tubular_net_send`. Handle BUSY without blocking. The provider controls delivery and queue limits.
4. Read local application-byte, pressure and invalid-event counters via `tubular_net_stats`. Call `tubular_net_close` before releasing callback state.

## The developer experience planned for NET.1–NET.4

Choose a preset, supply the game's message schema and tick rate, then open or join a session. Expose the resolved configuration and cost policy before connecting. Keep synchronous game code on the tick thread. No game owns a socket loop, retransmission timer, discovery cache or separate protocol for each hosting model.

| Preset | Find a game | Route | Who simulates and decides | Cost and failure policy |
| --- | --- | --- | --- | --- |
| Offline test | Injected peers | In-memory simulated link | Same host rules as online | No network access. Reproduce loss from a seed. |
| LAN host | Opt-in DNS-SD over mDNS, or direct address | Local unicast | Player host with a local client | No Internet service. Offer manual join if multicast fails. |
| Friends | Private invite through a configured rendezvous service | Direct peer connection preferred | Player host by default | No dedicated simulation fleet. Signaling and traversal still have costs. If relay is disabled, explain an unreachable peer and stop. |
| Friends with relay | Same invite | Direct if possible, otherwise authorized relay | Same player host | Meter relay bytes and enforce a budget. Relay-only policy is available when exposing a peer address is unacceptable. |
| Dedicated | Direct address, directory or allocation ticket | Each client connects to a server | Headless referee | Budget compute, bandwidth and allocation lifetime. No player owns the result. |
| Peer simulation, later | Invite or LAN | Small peer mesh | Game supplies deterministic lockstep or rollback rules | Explicit opt-in. Require reproducible simulation, bounded history and a divergence policy before offering this preset. |

**Discovery, connection and authority are independent.** A dedicated server can advertise on the LAN. Peer-to-peer describes how packets travel and permits a single authoritative player. A relay forwards traffic and cannot decide a result. A listen host runs the referee and a local participant through the same command checks as remote players. Host loss initially ends the match with a typed reason. Never elect a new authority on a transient timeout. Authority migration needs a separate checkpoint and ownership protocol.

Proposed high-level wrapper over the C99 API

```text
profile = Friends(host = Player, relay = Disabled)
session = open(profile, schema, limits, providers)
session.host()                         # joining clients call join(invite)
for each fixed tick:
    session.poll(monotonicTime, eventBudget)
    consume peer events, accepted inputs and snapshots
    if session.isAuthority: validate commands and step game rules
    submit local input or authoritative snapshot for this tick
    session.flush(byteBudget)
session.close(reason)
```

The host can advertise only after the listener is ready. Browse returns expiring descriptors. Join returns a pending operation. Events report connected, rejected, route changed, degraded, resynchronizing and closed with stable reasons. Expose cancellation, deadlines, negotiated limits and route statistics. One explicit pump drives the session. Background providers post bounded events and never call game code directly.

## Modules and dependency direction

| Proposed component | Contract |
| --- | --- |
| `tubular::net` | Versioned C99 session handles, peer IDs and generations, capabilities, connection state, tick and sequence arithmetic, channel policy, event queues, monotonic clock injection and statistics. Use Core allocation/logging conventions. No engine, socket, cloud, codec or UI dependency in this target. |
| Provider interfaces | Discovery publishes and browses. Rendezvous exchanges connection data. A connection provider opens paths, reports delivery guarantees, sends, receives and closes. Identity verifies who may join. A server allocator is optional. Select only the providers required by a profile. Missing capabilities fail at configuration time. |
| Optional simulation helpers | Ring buffers for ticked commands, redundant recent input, snapshot baselines and interpolation, prediction history and reconciliation callbacks. Require acknowledged baselines and periodic complete state for deltas. A game may use full snapshots or its own replication. |
| Optional codec | Raw by default. A future TC3 adapter operates on one bounded payload at a time. Choose the profile before decoding and reset per connection. No mandatory native codec load. |
| Consumers | SAGE v1 uses a thin C adapter. SAGE2 games consume the C table through a separate .NET 10 package and generated `LibraryImport` declarations. The headless server consumes the same package. Neither engine depends on the other. |
| Game | Owns message meaning, allowed commands, validation, simulation, persistence and scoring. NOISE COMPLAINT owns its road, referee and car model. No race-specific code enters Tubular. |

Use explicit API version and struct sizes, caller-provided buffers, fixed-width values, clear ownership and stable error codes. Keep v1 types in its adapter. Avoid managed pinning across calls. Do not serialize pointers, structs by memory layout, engine handles or EnTT IDs. Map compact connection-scoped object IDs to game identity at the boundary. Hold authoritative gameplay separate from effects per [ADR 0002](decisions/0002-hybrid-gpu-driven-architecture.md). Close peers and join provider work before unloading scripts. Offline projects must build, open and play with the module absent.

## Provider contracts

**Local discovery.** Use an OS service browser where possible. Advertise a short game-specific service type, instance, target port, compatible protocol major and open slots. Use PTR, SRV, TXT and address records according to [DNS-SD](https://www.rfc-editor.org/rfc/rfc6763.html) on the [mDNS local link](https://www.rfc-editor.org/rfc/rfc6762.html). Scope records to the selected interface, expire stale results, handle duplicate names and withdraw on close. Do not publish player identity, secrets or tickets. A discovered service is an untrusted hint. Perform compatibility and admission checks on the actual connection.

**Internet peers.** Start with one maintained provider offering [WebRTC data channels](https://www.rfc-editor.org/rfc/rfc8831.html) and the [WebRTC security architecture](https://www.rfc-editor.org/rfc/rfc8827.html). Allow platform networking alternatives behind the same capability contract. Use a separate signaling adapter to exchange authenticated invitations and connection descriptions. [ICE](https://www.rfc-editor.org/rfc/rfc8445.html) checks candidate connectivity. STUN can help discover addresses. [TURN](https://www.rfc-editor.org/rfc/rfc8656.html) offers a relayed route. Each project specifies direct-only, direct with bounded relay fallback or relay-only. Require explicit authorization for paid routes. Enforce quotas at the service too. No silent paid fallback, hidden telemetry or embedded service credentials.

**Dedicated host.** Run the authoritative game loop without graphics, editor or local player. Accept a configured endpoint or allocation ticket. Reuse the same handshake, player limits, command validation and event stream as the listen host. Support ready, accepting, draining and stopped states. A draining host refuses new games and allows active games to finish within a deadline. Switching hosting profiles between matches does not imply migrating a live match.

**Deployment boundary.** Controlled test fixtures may use simple UDP on explicitly selected interfaces. Before public play require a maintained authenticated and encrypted connection provider, authenticated signaling where used, admission and rate limits, address privacy policy, abuse handling and a platform review. Derive connection identity from the selected provider. Avoid custom cryptography. Bound queues and apply congestion feedback and pacing consistent with [UDP usage guidance](https://www.rfc-editor.org/rfc/rfc8085.html). An invite code, LAN advertisement or accessible socket alone grants no player authority.

## Delivery and recovery

| Traffic | Default | Under pressure |
| --- | --- | --- |
| Join, ready, ownership and results | Reliable ordered control with transition IDs and idempotent application acknowledgments | Reserve capacity, bound retries and return explicit failure on timeout. Keep independent of bulk transfers. |
| Input | Ticked, sequenced, recent frames repeated within budget | Ignore duplicates and old generations. Game decides what to substitute when a tick is missing. |
| State | Latest useful snapshot, sequenced, replaceable | Drop superseded state. Request full state when a delta base or history is missing. |
| Bulk / replay | Optional reliable channel with a separate quota | Pause first or use an external file service. Keep it off the control queue. |

Map guarantees to provider capabilities once. Avoid a second reliability loop over reliable streams. Keep application acknowledgment of a result distinct from delivery of bytes. Negotiate protocol, game build, content identity, tick rate, message limits, optional codecs and channel capabilities before joining simulation. Reject incompatible peers with actionable reasons.

A session tracks time, RTT, jitter, loss, queue age and pressure. A reconnect establishes a fresh generation and requires a current snapshot before input resumes. Discard late traffic from the previous generation. A title may disable reconnect for a competitive heat. Record application decisions separately from link traces so a replay can distinguish a game disagreement from delivery delay.

## Optional Crunch trial

Supply TC3 with a permitted, anonymized corpus of commands up to 64 B, snapshots up to 256 B, control packets and stress payloads near 1,200 B. Split training and evaluation by race. Measure real packet frequencies and include every byte of framing. Do not inherit Sankaku's envelope or send replay files through the live command channel.

Negotiate a codec profile and local dictionary digest. Use raw negotiation and inputs. Only compress eligible packets if smaller after metadata. Keep each packet independently decodable. Reject unknown encodings, lengths over negotiated limits and output size mismatches before delivery. Match failure at negotiation selects raw. Corrupt compressed packets never become raw input. Compare raw, LZ4 and trained Zstd in an offline tool before game packaging.

Reproduce TC3's 1.2 KB targets of p99 encode ≤20 µs and decode ≤10 µs on recorded hardware. Require ≥15% total traffic reduction on the eligible held-out workload, bit-exact decoding under reorder and loss, unchanged replay outcomes and no correction regression. Keep any losing message class raw. A failed codec trial leaves the session library usable.

## Performance and failure tests

Use a game-independent fixture with two endpoints at 60 ticks/s, one 64-byte input per tick and a 256-byte snapshot every third tick. Repeat with eight peers and a deliberately slow receiver. Publish the exact build, CPU, provider and queue budgets. These are proposed targets for NET.1, measured after warm-up on a named reference machine.

- Run 36,000 ticks with a fixed seed. Target p99 ≤0.5 ms per endpoint for session polling and flushing in the two-endpoint simulated fixture, excluding gameplay and any simulated network wait. Require no steady-state per-tick allocation in the core pump or managed binding. Measure provider threads separately.
- Inject 80 ms RTT, ±15 ms one-way jitter, 2% independent loss and 1% duplicates. Repeat with a 500 ms interruption. Require exactly one application transition per accepted control ID, recovery to a full snapshot within one second of restoring delivery, and zero acceptance of a prior generation's commands.
- Saturate a single peer's outbound queue. Enforce configured byte and message limits, surface backpressure and preserve the other peers' control traffic. Drop stale state before retrying a newer update. Run the same conformance cases through the C and managed adapters. Save the seed and first divergent tick on failure.

## Evidence to retain

Use [NET.0–NET.5](ROADMAP.md#net--shared-multiplayer) as the adoption gates. For each profile record module, provider and game versions, host, peers, topology, seed, CPU time, allocations, high-water bytes, p50/p95/p99 pump latency, late inputs, correction distance, join time, direct success rate, relay minutes and transferred bytes. Show both player-host and dedicated runs from the same accepted command log. The first release can support a subset of profiles. Report exactly which ones were qualified.
