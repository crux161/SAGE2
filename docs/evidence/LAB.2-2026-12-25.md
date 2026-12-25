# LAB.2: asset and scene names in C#, checks and quick fixes

- **Date:** 2026-12-25. **Host:** Apple M4 Pro, macOS, MoltenVK, Debug build, .NET SDK 10.0.405. Nothing here has run on Linux or Windows
- **Gate:** [LAB.2](../ROADMAP.md). **Guide:** [PROJECTS.md](../PROJECTS.md#assets-and-scenes-in-scripts)

## Exit check

| The gate asks for | Test | Result |
| --- | --- | --- |
| Every diagnostic | `lab.script-tools` | `SAGE2001` to `SAGE2006`, each at the exact place, and valid code reports nothing. The starter project is clean |
| Every fix | `lab.script-tools` | All four give exactly the expected text, and the result compiles without a message. No fix is offered for a generic class or a range with only one bound |
| Identical output from identical input | `lab.script-tools`, `lab.metadata` | Same constants from the same metadata. Same metadata file from the same project; an unchanged file is not rewritten |
| No regeneration after an unrelated edit | `lab.script-tools` | See below |
| A renamed asset is a compile error at each use | `lab.metadata` | Real builds through `sage2_cli`: 4 of 4 uses after renaming the asset's folder. Undoing the rename restores every GUID |

### What the generators repeat

Measured with the compiler's own step tracking.

| Edit | Outputs made again |
| --- | --- |
| Another file | none |
| A comment or method in the script itself | none |
| Metadata written again with the same contents | none |
| A new default value of a script field | registration only |
| A new scene | constants only |

Before this gate the generator kept source positions and compared arrays by reference, so its results could not be reused.

### One exception to "all at once"

If a `const` declaration uses an old name, the C# compiler stops there and reports the remaining uses in the next build. `lab.metadata` checks this order with a renamed scene. No use ever compiles unnoticed.

## Metadata: `lab.project-files`, `dcc.scene-import`

- The project library works out each asset's GUID from `scene.gltf` alone. `dcc.scene-import` imports the same file into the engine and finds every mesh and material under exactly those GUIDs.
- 20,000 damaged glTF files and 3,000 damaged metadata files crash nothing. A damaged asset is a warning naming the file, and scripts that use it do not compile.
- Git keeps `.sage2/project.meta.json` and nothing else from `.sage2/`, so a fresh copy compiles.

## SAGE·Lab: `lab.editor-project`

The LAB.1 run of the real editor now also imports a scene: it is copied to `Assets/Tree`, listed in the metadata, and found in the engine under the listed GUIDs, also after closing and reopening the project.
With the folder renamed, the scene opens without the import, saving keeps its entry, and it returns when the folder does. A scene file copied into `Scenes/` is noticed without any action in the editor.
0 validation errors and warnings.

## Do the tests notice mistakes?

Four faults were put into a separate copy, one at a time. Each was caught: arrays compared by reference, `Console.KeyAvailable` not recognised, the range fix that swaps nothing, and the engine's default material left out of the numbering.

## Whole suites

| Suite | Result |
| --- | --- |
| Debug build, `m03` | 117 of 118. The 28 graphics and timing tests ran apart from the rest |
| ASan/UBSan | 28 of 29 |
| ThreadSanitizer | 28 of 29, no data race |

The one failure in each is `bootstrap.legacy-provenance`: the worktree used for this work has no copy of `legacy/sage`. The same check passes in the main checkout.
The sanitizer builds contain no graphics, no C# and no editor.

## Found on the way

- A script without inspector fields made generated code with an unused variable. Projects treat warnings as errors, so such a script could not be built.
- A scene whose import could not be restored lost that import for good at the next save.
- Imports used to stay in SAGE·Lab's own application folder, so a project was not complete on another computer.
- Deleting a C# source did not rebuild the packages, because nothing is newer than a missing file. The first full run failed on this: `lab.standalone-project` found a deleted class still inside the packages. The list of files is now a build input, and adding and deleting a file each cause one rebuild.
- The SDK already contains Roslyn's Workspaces library, as part of `dotnet format`, in exactly the compiler's version. No package had to be added.

## Not done

- Input actions and biomes are the engine's fixed lists. A project's own actions come with M10.1.
- Only imported scenes get names. Single glTF and OBJ meshes imported through the other menu entry are still not kept with a project.
- Quick fixes were tested through Roslyn's own interfaces, not by clicking in an editor. SAGE·Lab has no code editor before LAB.4.
- `SAGE2006` recognises `Console` and native functions with telling names, not every way to read a device.
- Projects created with LAB.1 do not get this: there is still no command to move a project to newer packages.
- The Blender step before the copy into the project was not part of the project test, which starts from a finished export.
