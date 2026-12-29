# Developer mode and evidence runs

- **Status:** planned as gate [QA.2](ROADMAP.md#gate-qa2--developer-mode-and-evidence-runs), 2026-12-28. Nothing of it is built
- **Asked for by the project's owner:** long runs should not need a working session. A menu entry starts them in a debug release, on any machine and at any time, and the results are read later

## Why

Today evidence is made by self tests such as `--m9-self-test`, started by CTest in a build folder. That has three weaknesses:

- It only covers the computer that SAGE2 is built on. Windows, Linux and other GPUs have no evidence yet.
- Long runs hold up the work, so runs are short. How SAGE2 behaves after an hour is not known.
- The players hold paths of the build machine (the Vulkan loader, and the shader sources that are compiled at start). They cannot be copied to another computer.

## What it is

**A developer build.** A new preset, `dev`: optimised, with debug symbols and assertions, and with `SAGE2_DEV_MODE` on. An unoptimised Debug build would give misleading CPU times. Normal releases contain none of this, and a test proves it.

**A Developer menu** in SAGE·Lab, only in that build:

| Entry | Does |
| --- | --- |
| Collect Evidence… | Choose a run, its length, the graphics driver and the picture size, then start it |
| Driver Information | Device, driver, version, and every feature and limit that SAGE2 asks for, with what the driver offers |
| Open Evidence Folder | Shows the finished runs |
| Pack Selected Run… | One `.zip` to carry to another computer |

The run itself is a separate player process. A crash or a frozen driver does not take SAGE·Lab down, and each run can use another driver. The same run starts without SAGE·Lab: `sage2_player --collect RUN`, for machines without Qt.

**Runs** are small text files, not code, so that one can be added without a new build:

| Run | Length | Finds out |
| --- | --- | --- |
| `quick` | about 3 min | Whether everything draws: the stations of the M8 and M9 tests, with validation |
| `timing` | about 10 min | Frame and pass times at each station, without validation, after the GPU has come up to its clock |
| `soak` | 1 h, or as long as chosen | Memory that grows, stutter, lost devices, times that get worse as the machine warms up: a repeated flight through all biomes, with weather and the RT switch |
| `compare` | about 6 min | The same pictures and times on two drivers, one after the other |

## What a run leaves behind

A folder in the user's own application data, named by date, run and driver:

- `run.json`: commit and whether the source was changed, build type, hashes of player and world, operating system, GPU, driver name and version, picture size, settings, how the run ended
- `timeline.csv`: one line per second with frame times (median, 95th and 99th percentile, worst), GPU passes, memory of the process and of the GPU, streaming figures
- `log.txt`: validation messages and warnings, each once with its count
- `pictures/`: each station, always from the same place, time and weather

**It is written as the run goes on.** After a crash, a freeze or a power cut, everything up to the last second is there. The next start marks that run as broken off and names its last station.

## Rules

- **It must not freeze the computer.** On 2026-12-27 large pictures froze the Mac this is developed on. A run starts at 1280 × 720, and larger sizes have to be chosen by hand. It stops by itself after three frames in a row above 250 ms, when memory runs short, or when the device is lost, and says which.
- **Nothing is sent anywhere.** There is no upload and no automatic report. The user copies the folder.
- **No personal data.** No user or computer name, no serial numbers, and no path outside the application folder. A test searches a finished run for them.
- **A collected run is material, not a verdict.** It is judged in the repository by `tools/check_evidence.py`, with the same limits as the tests here. Only then does it go into `docs/evidence/` and count for a gate. Runs from changed source, or whose hashes do not match, are marked and never promote a gate.
- **Two runs are compared only if** world, run file and picture size are the same. Times are compared only on the same machine.

## Order of work

1. **Run and record.** `--collect` with `quick`, `timing` and `soak`, the four files, stopping by itself, and the mark on a broken-off run. The driver's name and version join `Sage2GraphicsInfo`.
2. **Judge and compare.** `tools/check_evidence.py` for one run and for two.
3. **Menu** in SAGE·Lab.
4. **To other machines.** A folder that can be copied: the Vulkan loader found at run time, shaders compiled beforehand, the driver and validation layer beside the player where the system has none, notices for both. The general player of [M11.6](ROADMAP.md#gate-m116--project-export-includes-p15) later takes this part over.

Steps 1 and 2 are useful at once on the Mac, and [MAC.2](ROADMAP.md#gate-mac2--evidence-on-both-drivers) needs only those. Windows and Linux need step 4, and first a build there.

## Overlap with other gates

- The timing format is the one of [QA.1](ROADMAP.md#gate-qa1--errors-pictures-labels-and-symbols). Whichever comes first defines it.
- The crash reporter of [M10.1](ROADMAP.md#gate-m101--crash-reporter-console-and-input-map-p1-p2) adds the native stack to a broken-off run once it exists. QA.2 does not wait for it.
