# C# SDK — M0.2

Planned projects (not implemented):

| Project | Responsibility |
| --- | --- |
| `Sage2.Bindings` | Exact unmanaged C11 mirrors and explicit Cdecl pointers |
| `Sage2.Host` | CoreCLR-only bootstrapper; collectible game ALC and verified unload |
| `Sage2.SourceGen` | Stub in M0; source-generated registration in M2 |
| `Sage2.SampleGame` | One gameplay source shared by CoreCLR and Native AOT modes |

Target .NET 10. Put AOT/trim analyzers on bindings and gameplay from day one;
the dynamic-loading host is a development tool, not part of the AOT image.
Follow the [reload handshake and ABI rules](../../docs/decisions/0001-sage2-architecture.md).
