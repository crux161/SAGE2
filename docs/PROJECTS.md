# Standalone SAGE2 projects

A project is a folder of its own, outside this repository. It holds scenes, C# scripts, and the two SAGE2 packages the scripts are compiled against.

## Create, build and run

`cmake --build --preset m03` also makes `build/m03/sdk`, the folder new projects are created from.

```sh
build/m03/editor/project/sage2_cli new ~/Games/Orbit --name Orbit --sdk build/m03/sdk
build/m03/editor/project/sage2_cli check ~/Games/Orbit
build/m03/editor/project/sage2_cli build ~/Games/Orbit --dotnet .cache/dotnet/dotnet
build/m03/editor/project/sage2_cli build ~/Games/Orbit --dotnet .cache/dotnet/dotnet --aot osx-arm64
```

The name starts with a capital letter and holds letters, digits and `_`. It becomes the C# namespace.
The first build fetches Microsoft's packages from nuget.org unless they are already on the computer; later builds need no network.
`sage2_cli` returns 0 for success, 1 for a problem with the project, and 2 for a wrong command line.

## In SAGE·Lab

| File menu | |
| --- | --- |
| Open Project | Choose `sage2.project.json`. The start scene and the scripts load |
| Recent Projects | The last ten, newest first |
| Build Project Scripts | Also happens on opening. During Play the new scripts replace the running ones |
| Close Project | Back to the showcase scene |

**Trust.** Building a project runs code from it. SAGE·Lab asks once for each folder and builds nothing before you agree. Without scripts you can still view and edit the scene.

- A failed build lists its errors in the Console, and the last good scripts keep running.
- Save writes the open scene, including the values of script fields. Saving is refused during Play.
- `sagelab --project FOLDER` opens a project at start.

## What is in the folder

| Path | Contents |
| --- | --- |
| `sage2.project.json` | The manifest, described below |
| `Scenes/`, `Assets/` | Scenes; your own files |
| `Scripts/` | C# project, scripts and package locks |
| `Packages/` | `Sage2.Bindings` and `Sage2.SourceGen`. Keep them in version control: the locks name their exact contents |
| `Directory.Build.props` | Warnings as errors, AOT and trim analyzers, locked restore |
| `.sage2/` | Build output and SAGE·Lab's asset database. Safe to delete, never committed |

A project keeps the SAGE2 packages it was created with. There is no upgrade command yet.

## `sage2.project.json`

| Field | Meaning |
| --- | --- |
| `schemaVersion` | 1 |
| `name`, `category` | Project name; the template it came from |
| `engineAbiVersion` | C ABI version the scripts need |
| `renderMode` | `REFERENCE_PT`, `RASTER_PREVIEW`, `HYBRID_RT_OFF` or `HYBRID_RT_ON` |
| `entryScene` | Scene opened first |
| `scriptSolution`, `scriptProject`, `scriptAssembly` | The C# solution, project and assembly name |
| `publishAotRidDefaults` | Platforms to publish for |
| `export`, `installer` | Optional objects reserved for M11.6 and M11.7. Kept, not interpreted |

Paths use forward slashes and cannot leave the folder. Unknown fields give a warning; wrong types and repeated fields are errors.

## Scene files, version 3

Text, one entry per line: `CAMERA`, `ENTITY`, `MATERIAL`, `SCRIPT_PROP`, and `BUNDLE` for imported scenes. Meshes and materials are named by asset GUID.
A file is checked completely before the open scene is replaced, and a project whose start scene cannot be read does not open. Versions 1 and 2 still open, but only move entities that already exist.
