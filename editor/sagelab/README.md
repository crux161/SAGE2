# SAGE·Lab — M0.3 onward

Planned MPL-2.0 Qt6 Widgets editor. No executable exists yet. Use dynamically
linked `Qt6::Core`, `Qt6::Gui`, `Qt6::Widgets` only. M0.3 must fail CMake
configuration if `Qt6::Widgets` is not a `SHARED_LIBRARY`; no QML or Qt Quick.

The editor may include only the public engine C11 ABI and a narrow C11 viewport
extension, never private C++ engine headers. Adopt the engine instance into
`QVulkanInstance` and use `surfaceForWindow()` rather than a raw `winId()`.
SQLite persistence/cooking and the real Asset Browser begin in M2.

All original files in this directory are MPL-2.0 unless otherwise identified.
See [LICENSE](LICENSE) and the [architecture decision](../../docs/decisions/0001-sage2-architecture.md).
