# Public C11 waist — ABI v1

[sage2_abi.h](sage2_abi.h) is the only native consumer header needed for M0.1.
It declares versioned/sized Cdecl tables, fixed-width POD records, opaque
numeric handles and C11/C++ size/offset/alignment assertions. Shared-library
exports are `sage2_get_engine_api` and `sage2_validate_game_api`.

Read the [ABI ownership, threading and lifetime contract](../../docs/ABI.md)
before binding it. Native C/C++ plus CoreCLR and Native AOT C# layout parity
are tested. [sage2_host_abi.h](sage2_host_abi.h) is the separate C11 control
extension for the development host; see [SCRIPTING.md](../../docs/SCRIPTING.md).
