# Public C11 waist — ABI v1

[sage2_abi.h](sage2_abi.h) is the only native consumer header needed for M0.1.
It declares versioned/sized Cdecl tables, fixed-width POD records, opaque
numeric handles and C11/C++ size/offset/alignment assertions. Shared-library
exports are `sage2_get_engine_api` and `sage2_validate_game_api`.

Read the [ABI ownership, threading and lifetime contract](../../docs/ABI.md)
before binding it. Native C and C++ consumers are tested now; generated C#
layout parity and managed hosting remain M0.2 work.
