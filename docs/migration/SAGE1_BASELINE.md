# Frozen SAGE v1 baseline

The bootstrap fetched `https://github.com/crux161/sage.git` directly, using a
fresh shallow clone of live `main` on 2026-12-15. It did not copy `../sage`,
reuse its Git objects, or change that sibling checkout. The remote branch tip
was checked again after import and still matched the pinned commit.

| Field | Value |
| --- | --- |
| Checkout | [`legacy/sage/`](../../legacy/sage/) |
| Branch at import | `main` |
| Commit | `4bd0caded62919652bfb0170b7072fcf8f91c7a4` |
| Tree | `f3c893cdff562a1d94d533d42f85286d12bc09cf` |
| Commit subject | Merge pull request #4 from crux161/origin/claude/marble-course-slice1 |
| Commit timestamp | 2026-12-14 20:22:00 -0800 |
| Jolt submodule | `879106b09be5a88bc68a6316ee5acabd5d28934b` |
| raylib examples submodule | `914034f1880b53e8c861a7dc68762e7655f2192d` |

The original source, licenses, documentation, resources, shaders, tests,
qualification files and MarbleCourse are available in that checkout. Both
upstream submodules are initialized at their recorded revisions. The parent
repository tracks a pinned Git submodule rather than duplicating v1's full
source/history or compiling it into the new engine. The checkout is detached
to prevent an ordinary pull from moving the reference silently.

The machine-readable [baseline record](sage1-baseline.json) includes SHA256
hashes of the original roadmap and key migration references. Verify offline:

```sh
git submodule update --init --recursive --depth 1
python3 tools/check_bootstrap.py
```

The v1 roadmap's historical M31–M60 and Meiro status statements should be read
alongside newer milestone notes and qualification reports. In particular,
[M37's implemented slice](../../legacy/sage/docs/M37_HOST_AND_MARBLE_SLICE.md)
postdates the roadmap's planned-M37 statement. The import preserves this
history rather than editing it into an artificial single status.

The sibling checkout also has a `docs/MATERIALS_ROADMAP.md` file that is **not
tracked in the fetched live-main tree**. Some old roadmap links refer to that
missing companion. It was not silently copied into the frozen reference.
The live roadmap itself contains the v1 M14–M20 plan and implementation notes;
those are the material/fluids source used for the SAGE2 migration table.

No v1 build or old test suite was run in this task. Its checked-in execution
records remain historical evidence scoped to their own revisions, not fresh
verification of this machine or of SAGE2. To reproduce v1, use its own build
instructions in a separate build directory, with its pinned submodules.

SAGE2 is not API, ABI, serialization or script-source compatible with v1 by
default. Port selected algorithms/tests with provenance; design any later
content converter as an offline, versioned tool. The new
[roadmap migration map](../ROADMAP.md#transition-from-sage-v1) owns those choices.
