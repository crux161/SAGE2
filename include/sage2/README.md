# Public C11 waist — M0.1

Implement `sage2_abi.h` here in M0.1, with ABI version and struct-size
negotiation, Cdecl function tables, fixed-width PODs, and C11 layout tests.
The ABI is not declared or frozen by this bootstrap. Both the editor and C#
bindings must use it. See the [architecture contract](../../docs/decisions/0001-sage2-architecture.md).
