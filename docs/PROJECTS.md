# Standalone SAGE2 projects

A project is a folder of its own, outside this repository. It holds scenes, C# scripts, and the two SAGE2 packages the scripts are compiled against.

## Create, build and run

`cmake --build --preset m03` also makes `build/m03/sdk`, the folder new projects are created from.

```sh
build/m03/editor/project/sage2_cli new ~/Games/Orbit --name Orbit --sdk build/m03/sdk
build/m03/editor/project/sage2_cli check ~/Games/Orbit
build/m03/editor/project/sage2_cli meta ~/Games/Orbit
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
| `.sage2/` | Build output and SAGE·Lab's asset database. Safe to delete, not committed |
| `.sage2/project.meta.json` | The one exception: names of assets and scenes for the scripts, see below. Commit it, so that a fresh copy compiles |

A project keeps the SAGE2 packages it was created with. There is no upgrade command yet.

## Assets and scenes in scripts

A Blender import into an open project is copied to `Assets/<name>/`. Its meshes and materials, and every scene in `Scenes/`, then have names in C#:

```csharp
ulong leaves = Sage2Assets.Tree_Mesh_Leaves;   // GUID for asset_find
string cave = Sage2Scenes.Caves_Deep;          // "Scenes/Caves/Deep.sage2scene"
bool jump = (input.buttons & Sage2Inputs.Jump) != 0;
uint coast = Sage2Biomes.Coast;
```

In a `[Sage2Script]` class, a field can also be filled in by `SyncFromEngine`:

```csharp
[Sage2AssetRef("Tree/Mesh/Leaves")] public ulong Leaves;
[Sage2SceneRef("Caves/Deep")] public string Next = "";
```

**After a rename or removal, every use stops compiling.** If a `const` uses an old name, the C# compiler reports that first and the other uses in the next build. Editors show all of them at once.

- The names come from `.sage2/project.meta.json`. SAGE·Lab rewrites it when files in `Assets/` or `Scenes/` change; `sage2_cli build` and `sage2_cli meta` do too. A plain `dotnet build` uses the file as it is.
- A GUID follows from the folder's place in the project and the asset's position in `scene.gltf`. Renaming the folder changes the GUIDs. So does importing the model again after adding or removing materials or meshes; scripts pick up the new ones when they are built.
- Two assets with one name are told apart by a number, `Bark#1` and `Bark#3`.
- Input actions and biomes are the engine's own fixed lists until M10.1 brings an input map.
- Only imported scenes are listed. The built-in shapes are in `Sage2.Bindings.BuiltIn`. Other files in `Assets/` have no GUID yet.

If the folder of an import is missing, the scene opens without it. Saving keeps the entry, and it returns once the folder is back.

**Projects created before LAB.2** keep their older packages and do not have this.

## Messages from the compiler

| Number | Meaning | Quick fix |
| --- | --- | --- |
| `SAGE2001` | A script class is not `public partial`, or is generic | Make it `public partial` |
| `SAGE2002` | `[Sage2Inspect]`, `[Sage2AssetRef]` or `[Sage2SceneRef]` on a member of the wrong type | — |
| `SAGE2003` | `Min` is greater than `Max` | Swap them |
| `SAGE2004` | The project has no such asset or scene, or the metadata file is missing or damaged | Up to three similar names |
| `CS0117` | `Sage2Assets` or its siblings have no such constant | Up to three similar names |
| `SAGE2005` | Reflection or `dynamic`: code looked up at run time, which Native AOT removes | — |
| `SAGE2006` | `FixedUpdate` reads the keyboard, mouse or another device itself, also through methods it calls. Use `input_get` | — |

`SAGE2005` and `SAGE2006` are warnings, and projects treat warnings as errors. For a deliberate exception, use `#pragma warning disable`.
`SAGE2006` knows `Console` and native functions whose name mentions an input device; it cannot recognise every way to read one.

Quick fixes appear in editors that load them from NuGet packages. SAGE·Lab's own code editor comes with LAB.4.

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

Text, one entry per line: `CAMERA`, `ENTITY`, `MATERIAL`, `SCRIPT_PROP`, and `BUNDLE` for imported scenes, whose folder is written relative to the project. Meshes and materials are named by asset GUID.
A file is checked completely before the open scene is replaced, and a project whose start scene cannot be read does not open. Versions 1 and 2 still open, but only move entities that already exist.
