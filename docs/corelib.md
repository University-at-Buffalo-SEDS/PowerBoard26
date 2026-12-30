# SEDS CoreLib on the Power Board

PowerBoard26 is the first board on [SEDS CoreLib](https://github.com/University-at-Buffalo-SEDS/seds-corelib),
the shared application code of the SEDS boards. It takes CoreLib v0.1.1,
pinned by commit `19e854fc985ec19355682ad91b678d36b40530c6` in
`cmake/seds_corelib_fetch.cmake`, the same way as LaunchCore: the checkout is
cached in `.deps/seds-corelib-<commit>/` (it survives `build.py clean`, and with
that commit there no network is needed), and a cached checkout at any other
commit is fetched again. `-DFETCHCONTENT_SOURCE_DIR_SEDS_CORELIB=/path` builds
against a local CoreLib checkout instead.

CoreLib is built with the board's toolchain and flags (it is added after
SEDSnet and `TELEMETRY_ENABLED`), only with the modules below, and with
`SEDS_CORE_FAIL_REPORT=OFF` (a failure is the returned status; no text tables).
The release link is LTO, so the static library is archived with `gcc-ar`
(CMake's IPO property on `seds_corelib`); everything CoreLib contributes is
inlined into the board's functions. Without telemetry (`--no-telemetry`) only
CoreLib's include path is used.

## Where the code lives now

| was in this repository | now | this board's name for it |
|---|---|---|
| `network_stamp.h` (48-bit stamp key, 0 = none) | CoreLib STAMP `seds/core/stamp.h` | `network_stamp.h` keeps `network_stamp_key/epoch/ms`, `NETWORK_STAMP_OF`, `NETWORK_STAMP_MS_MASK` as macros |
| `board_temperature_math.h` | CoreLib HEALTH `seds_core_temperature_convert()` / `seds_core_temperature_pack()` | `board_temperature_math.h` keeps `board_temperature_convert/pack` as macros |
| BOARD_HEALTH words 0..4 and the TLSF words 7..10 with flag bit 0 in `board_health_poll()` | CoreLib HEALTH `seds_core_health_begin()`, `seds_core_health_put_tlsf()` | word 6 (watchdog mask, service faults, time-sync health), words 11..23 and the temperature flags stay in `board_health.c` |

## Not moved yet

- **SAFETY** (the urgent declaration of the safety types and the SEDSnet
  tuning) and **LOG** (`log_error_*`, `print_telemetry_error`): next, each in
  its own change.
- **ROUTER**: not identical. `log_telemetry_asynchronous()` here sends with
  `seds_router_log_typed()`, CoreLib's queued variant with
  `seds_router_log_queue_typed()`, and `log_telemetry_asynchronous_at()` has no
  CoreLib counterpart.
- **CRC32**: CoreLib's unit stays off the fast path until its self-test passes
  and drops the board's split-call test; a behaviour change, so it is its own
  later step.
- **PERSIST**: new in CoreLib; the board's `persistent_store` records are not
  replaced by CoreLib 0.1.1.

## Tests

`tests/corelib_src.py` finds the pinned CoreLib checkout (or
`SEDS_CORELIB_DIR` / `FETCHCONTENT_SOURCE_DIR_SEDS_CORELIB`) and clones the
pinned commit into `.deps/` when no build has fetched it yet. Host tests that
compile board sources take `-I corelib_include()`; tests that read moved code
read it with `corelib_src(<file>)`.
