# LAB.1: standalone projects

- **Date:** 2026-12-25. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build, .NET SDK 10.0.405. Nothing here has run on Linux or Windows
- **Gate:** [LAB.1](../ROADMAP.md). **Guide:** [PROJECTS.md](../PROJECTS.md)

![The starter project playing in SAGE·Lab: a chrome ball circles a clay pillar](lab-media/project_play.jpg)

## Exit check: `lab.standalone-project`

The test creates a project in a temporary folder whose name contains a space, starts from an empty NuGet cache, and builds with the network blocked by the macOS sandbox.
It first proves that the block works. Microsoft's packages come from the copies this repository's own build restored earlier.

| Check | Result |
| --- | --- |
| Files of the new project | 15; none names this repository or the SDK folder; the builds change none of them |
| CoreCLR and Native AOT builds | Both succeed offline |
| 60 ticks | Same position in both modes, (0.8105, 0.5, 1.2622): one second along the ball's circle |
| CoreCLR unload | Loaded, run and collected twice; no entity left behind |
| Native AOT library | Links neither CoreCLR, hostfxr, Qt nor SQLite; runs with every `DOTNET_ROOT` pointing nowhere |
| A package that differs from the lock | Refused, `NU1403` |
| A package missing from the lock | Refused, `NU1004` |
| A compiler warning | Refused, `CS0219` as an error |
| Code unfit for AOT | Refused, `IL3050` as an error |
| Building the packages again | Byte for byte the same |

## SAGE·Lab: `lab.editor-project`

One run of the real editor: refuse a missing project and one with a damaged start scene; open; build nothing before the project is trusted; build; change a script field; play;
rebuild during Play and see the new behaviour; survive a build with a mistake in it; stop; rename and move an object; save; close; reopen from the recent list and find everything as saved.
Four builds, one reload, 0 validation errors and warnings. No copies of the scripts remain afterwards.

![SAGE·Lab with the project open](lab-media/project_window.jpg)

The viewport is black in this window picture because Qt cannot photograph a Vulkan surface. The picture above it comes from the renderer.

## Files: `lab.project-files`

Manifest rules, project names, creation, build commands and scene files, plus 20,000 damaged manifests and 20,000 damaged scenes. It also runs under ASan/UBSan and ThreadSanitizer.

## Whole suites

| Suite | Result |
| --- | --- |
| Debug build, `m03` | 115 of 116. The 28 graphics and timing tests ran apart from the rest |
| ASan/UBSan | 28 of 29 |
| ThreadSanitizer | 28 of 29, no data race |

The one failure in each is `bootstrap.legacy-provenance`: the worktree used for this work has no copy of `legacy/sage`. The same check passes in the main checkout.
The sanitizer builds contain no graphics, no C# and no editor.

## Found on the way

- .NET 10's Native AOT link step fails when the **NuGet cache** folder has a space in its path. Project folders may contain spaces.
- A project with an unreadable start scene used to stay open with the previous scene on screen, so Save would have overwritten the file. It now does not open.

## Not done

- No warning about unsaved changes when a project or scene is closed.
- An object whose mesh or material is not available opens with a warning and is not drawn. Saving the scene then drops that link.
- No command to move a project to newer SAGE2 packages, and no way to create a project inside SAGE·Lab (LAB.5).
- The trust question, the menus and the message boxes were not clicked by a test; the test calls what they call.
- The application icons are in the macOS bundles and SAGE·Lab's windows. Windows and Linux programs get theirs with export, M11.6.
- The checked-in AOT package locks cover `osx-arm64` only, as in M0.2.
