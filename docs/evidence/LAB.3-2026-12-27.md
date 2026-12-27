# LAB.3: message transport and C# language server client

- **Date:** 2026-12-27. **Host:** Apple M4 Pro, macOS, Debug build, .NET SDK 10.0.405, Qt 6.12.1. Nothing here has run on Linux or Windows
- **Gate:** [LAB.3](../ROADMAP.md). **Guide:** [LANGUAGE_SERVER.md](../LANGUAGE_SERVER.md)

## Exit check: `lab.language-server`

A headless program with the pinned server, a new project from `sage2_cli new`, a folder name with a space, and the network blocked.

| The gate asks for | Result | Seconds since start |
| --- | --- | --- |
| Opens a LAB.1 project | loaded | 1.4 |
| `SAGE2001` appears and clears | at the class name; cleared by applying its own quick fix | 2.5 and 3.0 |
| Completes SDK and generated names | `buttons`, `move_x`; `Tree_Mesh_Leaves`, `Tree_Material_Bark` | 3.0 |
| Jumps into generated code | the constant in `Sage2ProjectMeta.g.cs`, whose text comes from the server; also the SDK type `Sage2InputState` | 3.1 |
| Killing the server restarts it | back with the unsaved text and its error | 7.8 |
| Leaves no process behind | none after a normal stop, nor when the client is destroyed while the server runs | 9.3 |

The same run checks hover, signature help, references, rename, and that an asset renamed in the metadata becomes an error in an open file.
Separately, by hand: with the client's own process killed, the server was gone 0.4 s later.

## Which server

Both ran through the same script on the same project, with .NET 10 and no network. `csharp-ls` is 0.28.0, because 0.29 and later need .NET 11.

| | `Microsoft.CodeAnalysis.LanguageServer` 5.13.0-1.26514.10 | `csharp-ls` 0.28.0 |
| --- | --- | --- |
| Completion, hover, signatures, references, rename | yes | yes |
| `SAGE2001` appears and clears | yes | only with its `analyzersEnabled` setting |
| Our quick fixes | yes | **not offered** |
| Generated code | standard request | request of its own |
| Notices a renamed asset | after 0.4 s | **not within 25 s** |
| Ready | 1.8 s | 1.8 s |
| Memory | about 410 MiB with the setting we use, 475–575 MiB without | about 300–330 MiB |
| Download | 60–67 MB for each platform | 22 MB for all |

**Microsoft's server is pinned.** It is MIT-licensed and published on nuget.org as `roslyn-language-server`, only as prerelease versions. The SHA-512 of the macOS arm64 package was compared with the downloaded file; the other five are nuget.org's own figures and have not been downloaded.
The reasons for the two failures of `csharp-ls` were not investigated.

## Transport and client: `lab.json-rpc`, `lab.lsp-client`

Both run against small Python programs that misbehave on purpose.

- **Frames:** a stream cut into pieces of every size, ten kinds of damaged header, and 50,000 randomly damaged streams.
- **Requests:** answers in another order, 5,000 messages at once, timeouts, late answers, cancellation, and questions from the server.
- **Ends:** crash, kill, damaged output, text that is not the protocol, a missing program, one that ignores being asked to leave, and helper processes. Restarts stop after the set number.
- **Debug adapter dialect** for LAB.9: request, failure, event and a request from the adapter.
- **Text:** after 400 random edits with emoji and all three kinds of line end, the server holds the same text, with whole-text and with partial updates.

## Do the tests notice mistakes?

Six faults were planted, one at a time: helper processes not ended, answers for old text accepted, either half of an emoji cut off (two faults), files sent before the project is loaded, and open files not sent again. Two were missed at first. The tests were extended, and now all six are caught.

## Whole suites

| Suite | Result |
| --- | --- |
| Debug build, `m03` | 120 of 123. The 39 graphics and timing tests ran apart from the rest |
| ASan/UBSan | 29 of 30 |
| ThreadSanitizer | 29 of 30, no data race |

- `bootstrap.legacy-provenance` fails in each, because the worktree used for this work has no copy of `legacy/sage`. The same check passes in the main checkout.
- `m4.player-showcase` and `m4.editor-showcase` fail in `m03` because their font is gone: they read it from `reference/Text-Rendering`, which is outside Git and no longer in the main checkout. With a system font in its place both pass. **Fixed later the same day:** the font is now Inter, kept in `vendor/Inter`, and both pass without `reference/`.
- The sanitizer presets contain no editor. `lab.json-rpc` and `lab.lsp-client` were therefore built and run separately with ASan/UBSan and with ThreadSanitizer: no report.
- After these runs the client was changed once more, so that a start right after a failure is not lost. The three new tests and the sanitizer runs of the client were repeated with the final code.

## Found on the way

- **The LAB.2 quick fixes did not work in an editor.** `Sage2.CodeFixes` asked for the .NET SDK's version of `System.Composition`. Both servers bring an older one and dropped the fixes without a message. The assembly no longer refers to it, and `lab.script-tools` checks that.
- A file opened before its project has loaded is treated as a loose file. In the first trial its generated names were missing for a minute. The client therefore holds files back until the server reports that the project is ready.
- Results of a failing diagnostics provider stayed on screen for text that had changed. They are now removed.

## Not done

- SAGE·Lab does not use the client yet. The code editor, the Problems page and asking for trust before the server starts are LAB.4.
- Windows needs a job object to end helper processes together with the server.
- Quick fixes that open a second menu, such as "Fix all", are left out of the list.
- The server does not restore packages. A project has to be built once first.
- Projects created before this gate keep their older packages, whose quick fixes do not appear.
