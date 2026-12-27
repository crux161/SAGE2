# Shared multiplayer library and Tubular Crunch

**Proposal · first consumer [Switchback](SWITCHBACK_RACING_PROPOSAL.md) · no SAGE2 runtime dependency**

Build one small networking package shared by the .NET referee, Native AOT player and simulated clients. Give the package an optional datagram codec interface for Tubular Crunch. Run the first two-player race with raw packets. Small steering inputs may always be cheaper to send uncompressed.

## What exists in Tubular

Reviewed the sibling `../tubular` checkout at `f3b29c0075f081f1e7f955d44a5fff0bde89da8f`. These are source findings from that revision.

| Source | Consequence |
| --- | --- |
| [README](https://github.com/crux161/tubular/blob/f3b29c0075f081f1e7f955d44a5fff0bde89da8f/README.md) and [Core header](https://github.com/crux161/tubular/blob/f3b29c0075f081f1e7f955d44a5fff0bde89da8f/modules/tubular_core/include/tubular/core.h) | T0 supplies C99 allocation, IO, jobs, logging and ABI conventions. T1 supplies Forge manifests and CMake generation. The checkout has no implemented Crunch encoder or decoder to bind today. |
| [SAGE adapter](https://github.com/crux161/tubular/blob/f3b29c0075f081f1e7f955d44a5fff0bde89da8f/adapters/sage/tubular_sage.h) | The adapter includes `sage/sage_platform.h` and accepts `SageAllocator`, `SageVfs` and `SageJobPool`. Those are v1 types. Keep that adapter intact and use caller-owned scratch space and plain byte buffers in the new integration. |
| [Roadmap §8, TC1–TC4 and scope exclusions](https://github.com/crux161/tubular/blob/f3b29c0075f081f1e7f955d44a5fff0bde89da8f/ROADMAP.md) | TC3 plans LZ4 and dictionary Zstd datagrams with a Sankaku pilot. TC2 targets structured compression and TC4 targets SAGEPAK2. Neither is a prerequisite for live play. Tubular explicitly leaves sockets and transport with consumers. |

**Recommended upstream contribution.** Offer TC3 a second corpus and an interop fixture alongside Sankaku. Keep its existing envelope and pilot intact. Switchback should not inherit a frame transport's 23-byte header by accident. An extra 23 bytes on a 64-byte command would cost about 36% before compression. Provide size-class results before requesting changes in Tubular.

## Ownership

| Layer | Owns | Excludes |
| --- | --- | --- |
| `SessionNet` (working package name) | Monotonic timestamps, packet envelope, sequencing, duplicate window, control acknowledgments, retry and timeout policy, clock samples, bounded queues, latency counters, injected links and optional payload codec | Car state, engine entities, scene loading, matchmaking, persistence |
| `SessionNet.Udp` | Nonblocking datagrams and explicit bind addresses using .NET sockets. Expose the same send, receive, time and close contract as the simulated link. | Game messages, referee decisions, editor APIs |
| Switchback `RaceNet` | Versioned race messages, slot and heat semantics, input lead, join compatibility, prediction, correction and rival interpolation | Socket ownership, generic retry code, compression implementation |
| Switchback `RaceSim` | Authoritative fixed step, steering and checkpoint rules, accepted-command replay and scoring | Transport and compressed bytes |
| Optional Crunch adapter | One independent payload at a time, profile and dictionary identity, exact output length and typed failure | Connections, sequencing, reassembly and mutable cross-packet history |

Start as separately buildable `.NET 10` class libraries under Switchback with no references to SAGE2 or game assemblies. Produce a local versioned package for the client, referee and test harness. Use spans and preallocated buffers on the hot path. An independent ping and sample-state consumer should compile against the package without any game types. Extract a sibling repository when a second project actually adopts it. Keep [engine networking deferred](ROADMAP.md) through M11. Any native consumer beyond the codec boundary deserves a separate API review.

### Data path

1. The game advances on its own tick and polls the library. A simulated clock can substitute for the monotonic clock in tests. Separate reliable control transitions from disposable inputs and snapshots. Bound per-peer queues by message count and bytes. Replace superseded snapshots first. Report control saturation to the game. Never silently discard a result.
2. Serialize the game message once. Enforce the game size limit before compression. Account for the entire datagram, including the library header and optional codec metadata, against the 1,200-byte application ceiling. Keep commands and negotiation raw. Retain the original bytes for diagnostics and simulation replay.
3. At join exchange supported profile IDs and dictionary digests. Always support raw. Select a common optional profile only for a measured payload class. Include encoding, profile and decoded length in the compressed form. Use raw for that packet whenever total encoded size would grow. No dependency on the previous packet's dictionary state.
4. Reject unknown versions, invalid sizes and unnegotiated profiles before decoding. Decode into a bounded caller-owned buffer and require the exact declared output length. Reject corrupt data. Never reinterpret failed compressed input as raw. A profile change requires a new agreement. Codec negotiation solves compatibility only. Keep the first transport on cooperative test networks.
5. Deliver the validated bytes and receive tick to the game. Record accepted-command logs independently of link traces. One answers “why did I lose the race?” and the other answers “what happened to this packet?”

### Native boundary once TC3 exists

Prefer a small versioned C interface over a new engine API. Request explicit context creation and destruction, scratch size, encode and decode into caller buffers, statuses and written lengths. Keep ownership on the allocating side. Use generated `LibraryImport` signatures and a fixed-layout ABI probe for CoreCLR and Native AOT. Pin managed spans only for the duration of a synchronous call. Load vetted local dictionaries by ID. No borrowed pointers may outlive the call. No v1 VFS, job pool or Qt dependency.

Start with the codec in an **offline benchmark tool**. [LAB.11](ROADMAP.md) concerns process-isolated media tools. It does not authorize a linked runtime codec. A successful benchmark may justify an explicit opt-in dependency for the standalone game, with independent packaging, notices and an ABI test. The default game, SAGE2 player and editor stay free of Tubular. Avoid a helper-process round trip on every packet.

## Gates

| Gate | Test and decision |
| --- | --- |
| N0 · common library | Run identical envelopes through simulated and loopback links. Cover wraparound, duplicates, reorder, timeout, queue saturation and cancellation. Assert bounded memory and no game or engine imports in the package. Use raw mode to pass Switchback R2 and R3. |
| N1 · useful corpus | Capture synthetic, versioned fixtures for ≤64 B inputs, ≤256 B full snapshots, control transitions and near-1,200 B stress packets. Measure actual message frequency. Keep larger replay files separate. Split training and evaluation by whole race. Remove endpoints, names and user content. |
| N2 · codec trial | When TC3 ships, compare raw, LZ4 and trained Zstd with all framing charged. Report payload and wire bytes, p50/p95/p99 latency, CPU, scratch and allocations per packet. Check bit-exact round trips, unrecognized dictionary fallback at join, truncation and dropped packets. Run the same trace under CoreCLR and Native AOT. |
| N3 · adoption | Reproduce Tubular's proposed p99 budget of 20 µs encode and 10 µs decode at about 1.2 KB on documented hardware. Additionally require ≥15% traffic reduction on the eligible real workload, no regression in R2 correction or completion targets, and identical accepted results for identical inputs. If a class loses, keep it raw. If nothing wins, keep the library without a codec dependency. |

The first concrete deliverable is N0 plus the packet-size histogram. This can proceed before TC3, before a new engine milestone and independently of the render worker and guest runner.
