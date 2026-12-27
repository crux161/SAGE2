# C# language server

SAGE·Lab gets completion, errors, quick fixes and code navigation from a language server: a separate program that may crash without taking the editor with it. The client exists since LAB.3; the code editor that shows its answers comes with LAB.4.

## Install

```sh
python3 tools/install_lsp.py
```

This downloads one package of about 65 MB from nuget.org, checks its size and SHA-512 against [`sdk/lsp-tool.json`](../sdk/lsp-tool.json), and unpacks it to `.cache/lsp`. `--archive FILE` uses a package you already have; it must match the same pin. Configure the build again afterwards so that CTest registers `lab.language-server`.

The server is Microsoft's Roslyn language server (MIT), the one behind the C# extension of VS Code. It runs on the pinned .NET SDK. Its telemetry is switched off, and it does not restore packages by itself, so **build a project once before the first use**.

## Trust

A language server runs the project's build files and analyzers, just as a build does. Start one only for a project the user trusts. Never read a `server.json` from a project.

## Use another server

`LanguageServer::read` takes any `server.json`:

```json
{
  "name": "My server", "version": "1.0", "language": "csharp",
  "command": ["{dotnet}", "{here}/server.dll", "--log", "{logs}"],
  "environment": {"NAME": "value"},
  "configuration": {"section": {"setting": true}},
  "open": {"method": "solution/open", "params": {"solution": "{solutionUri}"}},
  "ready": "workspace/projectInitializationComplete"
}
```

| Placeholder | Becomes |
| --- | --- |
| `{here}` | the folder of `server.json` |
| `{dotnet}`, `{project}`, `{logs}` | the `dotnet` program, the project folder, a folder for logs |
| `{solution}`, `{solutionUri}` | the solution, as a path and as a URI |

Only `name`, `language` and `command` are required. `configuration` answers the server's questions by section. `open` is sent once after start-up. With `ready`, files are held back until the server sends that notification: one that arrives before its project would be treated as a loose file without the SDK.

## The code

| Part | Library | Knows about |
| --- | --- | --- |
| `JsonRpcStdioTransport`, `editor/sagelab/rpc/` | `sagelab_rpc` | processes, message frames, requests. Also speaks the debug adapter dialect for LAB.9 |
| `LspClient`, `editor/sagelab/lsp/` | `sagelab_lsp` | the language server protocol. Nothing about C# or SAGE2 |

Both need Qt Core only. SAGE·Lab does not link them yet.

- **Text:** give `change()` the whole text; it sends only the part that differs. Positions are UTF-16 units, as in `QString`.
- **Answers:** every request answers exactly once, after the call has returned, or not at all once cancelled. An answer about text that has changed meanwhile arrives as an error.
- **Changes:** renames and quick fixes return edits and change no file. The server cannot change files through the client.
- **Generated code** has no file. `definition()` returns its URI and `text()` its contents.
- **Crashes:** the client restarts the server after 0.5 s, then waits longer each time, and gives up after five in a row. Open files, with unsaved text, are sent again.
- **Leftovers:** on macOS and Linux the server gets a process group of its own, which ends with it. Windows still needs a job object.
- **Files on disk:** the server watches the project itself, so renamed assets are noticed without a message from the editor.
