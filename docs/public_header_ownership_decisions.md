# Installed header ownership decisions

Decisions recorded for `RINRUNTIME-PUBLIC-API-LINKAGE-COVERAGE-01`. Each header in
`include/rinruntime` is either implemented by this library, implemented by a named owner
outside it, or excluded from the install.

| Item | Decision | Status |
|---|---|---|
| `pe_loader.h` | Implementation guarded by `PE_LOADER_IMPLEMENTATION`; excluded from install (target-only). | Done |
| `rin_cursor.h`, `rin_cursor.c` | Target-only; excluded from install. The cursor source is not built by CMake or Meson. | Done |
| `wincompat_image_bmp.h` | WinCompat-owned image decoder; no runtime implementation. Excluded from install. | Done |
| `crash_service.h` | Implemented by `src/crash_service_client.c` (multi-line definition). Public. | Done |
| `rin_aes_siv.c`, `tpm2/formats.c` | RinTLS-owned crypto. Not in any build source list; they stay outside RinRuntime and must be added only with a RinTLS dependency. | Decided |
| `netif_identity.c` | Uses `__atomic_*` builtins that the Windows MSVC target does not provide. Not built on Windows until a portable atomic wrapper exists (the file is a sequence-locked identity store). | Decided (Windows-deferred) |
| cursor parser RinPNG dependency | The cursor header and source are target-only. RinPNG is not exported to the public SDK; no public dependency is added. | Decided (private) |
| `rinfs/rinfs.h` | Kernel/service-only interface (host test hooks and an engine compiled by the kernel and installer). Excluded from the install; `storage.hpp` no longer includes it. | Decided (excluded) |
