# PowerBoard26 firmware

**Firmware design** · [SDD (PDF)](docs/PowerBoard26-SDD.pdf) · [Editable source](docs/sdd/README.md) · [Overleaf ZIP](docs/PowerBoard26-SDD-Overleaf.zip)

PowerBoard26 targets the STM32G491 and participates in the avionics SEDSNet
CAN-FD network. It uses rolling SEDSNet `main`, SEDS LaunchCore 4.2 (pinned commit; one bootloader copy, see [docs/launchcore-security.md](docs/launchcore-security.md))
and SEDS CoreLib 0.1.1 (pinned commit; the safety-type declaration, the error log, SEDSnet
tuning, network stamp keys and shared BOARD_HEALTH words, see
[docs/corelib.md](docs/corelib.md)), fetched by CMake without submodules. Linker scripts, bootloader placement, firmware slot,
OTA delta storage, and persistent-data storage are derived from
`Bootloader/board_config.h`.

The bootloader is a LaunchCore 3.0 signing bootloader: it runs only images
signed with the team key (`keys/seds-signing.pub`), so `./build.py build`
signs the image and asks for the key passphrase; `--no-sign` builds a bench
bootloader instead. The 32 KiB bootloader region moved slot A to `0x08008000`:
boards on the old layout need one wired factory flash. See
[docs/launchcore-security.md](docs/launchcore-security.md).

## Build, flash, and OTA

```sh
./build.py build --release
./build.py flash --release --method stm32prog-cli
./build.py clean
```

A factory flash (the default `--image factory`) also erases the board's
LaunchCore persistent store, so records from an older flash layout cannot
survive into the new image and block the store. It wipes the cached flight
state, boot identity, recovery floor, commissioning record and the underglow
setting. With `stm32prog-cli` and `st-flash` (1.8.0 or newer) only the store
pages are erased. `dfu` cannot erase a page range, so it mass-erases the whole
chip (including the OTA delta region) before writing the factory image. `st-
util` and `stlink-gdbserver` cannot erase and refuse unless you pass `--keep-
persist`. Pass `--keep-persist` to keep the store, or `--erase-persist` to erase
it with an app-only flash.

The normal flash command writes the combined `.factory.bin` at `0x08000000`.
Use `./build.py flash --help` for the methods available on the host. OTA output
uses `.seds`: it contains a delta when the board layout and previous packaged
image allow one, otherwise it uses LaunchCore recovery for a full image.

The SEDSNet runtime schema is `config/sedsnet.json`. Managed underglow and
flight-state values are restored from the LaunchCore-approved persistent region
before network synchronization; later network updates replace the local value
and are persisted without using the firmware or OTA slots.

### Power loss during a store write

A power loss during a store write does not need the store erase a factory
flash does. During the boot
phase (from `persistent_store_boot_begin` until `persistent_store_runtime_start`,
while MAIN is the only store user) every `persistent_store_init()` first undoes
a store write that a power loss cut off
(`launchcore_persist_repair_interrupted_strict` in `Core/Src/persistent_store.c`):
an interrupted provisioning, an interrupted compaction or a torn last record.
The first call is in `persistent_store_boot_begin`, before the boot identity
and the controls are checked; later boot-time callers run it again, which
changes nothing on a healthy store. After the boot phase
`persistent_store_init()` only checks (strict probe). Every value a write
reported as stored stays; the value being written is the old or the new one.
Before this the board refused its store after such a power loss until the
store was erased. The Flight Computer and the Valve and Actuator boards do the
same.

A bank that holds no journal commit (an interrupted provisioning, or bytes an
older layout left there) is erased without being refused. With no committed
bank left the store is VIRGIN, and the boot provisions boot identity 1 exactly
like a new part: there is no stored value to keep, and none is invented. A
boot-time store write that fails without a power loss can also leave a torn
record; the failed write already turned the controls off for that boot, and the
next boot-phase `persistent_store_init()` undoes the record.

Damage no interrupted write leaves (a damaged record followed by more data, a
damaged header, equal generations, read errors) is not changed and is still
refused: the controls stay off and `g_persistent_store_errors` counts it. The
reason is kept in RAM for the debugger: `g_persistent_store_boot_health` is the
LaunchCore strict health after the repair of the last boot-phase
`persistent_store_init()` (1 virgin, 2 healthy, 3 corrupt, 4 ambiguous,
0 unknown/read error), and `g_persistent_store_repairs` is 1 once any
boot-phase call repaired the store (until the next restart). Nothing reports
these over the network yet.

A record that was written completely but later fails its CRC, with only erased
flash after it, looks exactly like a torn append, so the repair drops it and
the key reads its previous value. On the STM32G4 a changed flash double word
fails the ECC check instead of reading back as a valid but wrong value, so
this is practically unreachable.

Each boot-phase `persistent_store_init()` on a healthy store costs one strict
probe, as before; the repair writes only when it finds an interrupted write.
`tests/test_store_power_loss.py` runs the production store code over the
LaunchCore journal on a model of this store (4 KiB, two 2 KiB pages, 8-byte double-word programming), cutting power at every
program unit and erase.

#### A half-programmed flash word (ECC)

A power loss while a 64-bit flash word is programmed can leave one whose ECC
no longer matches. Reading it sets `FLASH_ECCR.ECCD` and raises NMI; before,
`NMI_Handler` looped forever and the board was dead (on a cold start nothing
ended that, and every boot read the same word).

- Every store read goes through `Bootloader/storage_internal_flash.c` one word
  at a time, with interrupts off for that word and the flash data cache off for
  the read. It first reads another word (so the word is not served from the
  flash read buffer), clears `ECCC` (a new error is recorded only while both
  flags are clear), then reads the word. `NMI_Handler` first asks
  `storage_ecc_fault()`: any double error while a store word is read is
  cleared and the handler returns, whatever address `FLASH_ECCR` reports (a
  wrong guess about its format must not turn a store fault into a reset loop;
  a lasting double error in code flash loops whatever the handler does). The
  word then reads as zero, so LaunchCore sees damage: a torn record or an
  uncommitted bank is repaired as above, other damage is refused.
- If the NMI has not been taken after the read's barriers, the reader counts
  the double error itself; an NMI of it that still comes before the read ends
  is recognised once (`store_late`). The flag is cleared at the start and at
  the end of every store word read, so it never swallows a later NMI.
- An erased-looking word that the ECC corrected (one programmed bit,
  `FLASH_ECCR.ECCC`) cannot be programmed either; it also reads as zero, so the
  repair removes it instead of the next write failing.
- The write readback uses the same read, so a word that fails the ECC check
  after programming is a verify error, not an NMI.
- Any other NMI resets the board at once (`NVIC_SystemReset`) unless the IWDG
  runs and the HAL tick is below 30,000 ms; then the IWDG resets it, so a
  lasting fault cannot reset the board in a fast loop. The G4 IWDG has no
  running flag. Starting it forces the LSI on and nothing else on this board
  uses the LSI, so `RCC_CSR.LSIRDY` is the hardware state: set also when the
  IWDG setup timed out (`g_watchdog_started` stays 0 then), clear on a cold
  start before `board_watchdog_start()` and in a `--no-watchdog` build. The
  32-bit tick also passes through the 30 s window on rollover.
- The bootloader never reads the store and is built without this code
  (`BOARD_STORE_ECC_READS` is set for the application only).
- Diagnostics (RAM only): `g_store_ecc_faults` counts store words read as
  damaged (every read of one counts), `g_store_ecc_detection` holds
  `FLASH_ECCR` of the last store double error.

A store read costs a second flash read and a few register accesses per 8-byte
word, with interrupts off for well under a microsecond each; the store is read
at boot and when a store value is written. `tests/test_store_flash_ecc.py`
compiles the production driver, `NMI_Handler` and the store boot over a model
of the G4 flash ECC (flags that record only while clear, a one-word read
buffer, an NMI taken at once, later, after the read or never). It does not
prove the real timing, register semantics or the data cache bypass; the bench
checks below do.

- [ ] MUST PASS BEFORE FLIGHT. Bench, debugger, no gas, no igniter: read
  `RCC->CSR` at the start of `main` after a cold power-up (all power off 10 s):
  `LSIRDY` must be 0. After `board_watchdog_start()` it must be 1, also with
  the IWDG setup timeout forced (hold the config wait past 100 ms so
  `g_watchdog_config_error` is 1). If `LSIRDY` reads 1 at cold power-up, check
  the option bytes (`IWDG_SW` = 0 selects the hardware watchdog) and whether
  anything enables the LSI: a configuration finding.
- [ ] MUST PASS BEFORE FLIGHT. Bench, debugger, no gas, no igniter: start a
  store write and cut power during it (or interrupt a double-word program with
  a reset from the debugger) until a boot shows `g_store_ecc_faults` above 0.
  The board must finish booting, the store controls must be ready after the
  repair, and `g_store_ecc_detection` must show `ECCD`.
- [ ] Bench, debugger: record `FLASH_ECCR` (`g_store_ecc_detection`) for a
  known damaged store word and confirm the G4 `ADDR_ECC` format. A correction
  (`ECCC`) is not tied to an address: one from a code fetch inside the read
  window would make an erased store word read as zero (the repair then removes
  it). Gating `ECCC` on the word's address needs this format confirmed first.
  `LSIRDY` (item above) is likewise an indirect signal of the IWDG; keep that
  item must-pass.
- [ ] Bench: with the debugger, read a damaged store word twice in a row with
  the caches on; it must read as zero both times.
- [ ] Bench: an NMI forced before the watchdog starts (`SCB->ICSR.NMIPENDSET`)
  resets the board at once; one forced within 30 s of the start with the IWDG
  running ends in an IWDG reset (`IWDGRSTF`); one forced after 30 s resets at
  once (`SFTRSTF`).

## Tests

```sh
./build.py test
./build.py test --all --release
./build.py test --all --release --ultra-soak
```

Bridge networking is the default and is what qualification uses. Only on Docker
hosts that cannot create bridge interfaces, prefix the command with
`SEDS_FIRMWARE_SIM_DOCKER_NETWORK=host`; the linked GroundStation then needs
permission to bind port 443, or the network stage fails. The linked test requires GroundStation
to label all seven graph nodes, attribute real payload traffic to each board,
and correlate a routed valve command with its returned state ACK.

The linked test builds every peer with `SEDS_FIRMWARE_SIM_TEST=1`. The
FlightComputer26 peer builds into and boots from its `build/Release-SimTest`
(`FC_NETWORK_SIM_BUILD_SUBDIR` in `sim/run_full.py`): FC's `build.py` builds
simulator (throwaway-key) images only into `build/*-SimTest` folders and
refuses to flash or package one, so its `build/Release` never holds one.

`--ultra-soak` keeps the normal 16-second full-network test first, then adds a
separate 600,000 ms firmware-time fault/rejoin, command/ACK, and memory-leak
qualification. Commands must execute and return an ACK throughout the soak,
including its final interval.

The full suite adds release firmware/bootloader and OTA builds, memory-limit
checks, simulated peripherals and faults, long-duration allocator probes, and
linked SEDSNet discovery, synchronization, managed-variable, and command tests.
The simulated STM32G491 limits in `sim/board.json` are distinct from the
SEDSNet pool limit and both are enforced.


## Regenerating with STM32CubeMX

Open the checked-in `.ioc` file and generate with the CMake toolchain. Keep user
code enabled. The `.ioc` is the source of truth for the ThreadX and USBX pool
sizes; unit tests compare those values with the generated Azure RTOS headers so
regeneration cannot silently shrink, grow, or repartition the pools.

The top-level CMake project is board-owned and reconnects generated STM32
sources with SEDSNet, LaunchCore, its generated linker scripts, persistence, and
the simulator probes. After generation, run
`python3 build.py test --full --release` before flashing or committing.

Telemetry publication rate is a board-local preprocessor setting:
`PB_TELEMETRY_RATE_HZ` in `Core/Inc/telemetry_rate.h`, default `1` Hz
(one update per second). Fractional rates are supported; rebuild and
reflash after changing it. It is not a network variable. Actual throughput
is limited by sensor acquisition, RTOS tick resolution and link capacity.

Power voltage and current reports use unordered reliable delivery. Accepted
low-rate health samples must survive temporary discovery and forwarding queue
pressure until their consumers acknowledge them. This leaves the five-second
source cadence and the existing memory/queue limits unchanged.

## Hardware watchdog

[Board watchdog configuration and validation](docs/watchdog.md). Build with
`./build.py build --release --watchdog`.
Watchdogs are enabled by default and require the matching bootloader.
Use `--no-watchdog` only for a diagnostic build.

## SEDSnet build configuration

Use `python3 build.py build --release --sedsnet-ref dev` to build the current
SEDSnet `dev` commit. The same option is accepted by `test` and `flash`.
Normal builds continue to select `main`. Each branch has its own source cache;
when the network is unavailable the last usable on-disk source is retained.
The selected revision is printed during configure. An explicit CMake source
override remains local and is never fetched or reset.

The firmware needs SEDSnet 11.0.0 or later: configure stops with a message
when the selected source predates it (`cmake/prepare_sedsnet.cmake`), as a
stale 10.x offline cache would. SEDSnet 11's delta batching is off on this
board: the build sets `SEDSNET_BATCH_DELTA`, `SEDSNET_BATCH_ZSTD` and
`SEDSNET_ZSTD_WORKSPACE` off (`cmake/sedsnet_fetch.cmake`) and
`Core/Src/telemetry.c` sets `batch_max_delay_ms = 0` in the runtime tuning,
which it reads from the SDK first so the fields 11.0.0 added keep their
defaults. Frames and link capability bits are those of SEDSnet 10.0.x.

### Default TLSF and compact storage

```sh
python3 build.py build --release
```

This selects the latest compatible SEDSnet `main` commit and initializes a 4096-byte,
32-handle arena before the router starts. It uses the existing allocator
pool and leaves ThreadX scheduling unchanged. Compression stays disabled.
Use `--packet-store heap` to disable the arena, including in a previously enabled build cache.
Startup fails cleanly if the reservation does not fit; router retries reuse
the arena. TLSF and compact stores are the defaults; physical hardware qualification remains separate.

`--allocator tlsf` selects the board-owned TLSF allocator for SEDSnet.
ThreadX scheduling and thread stacks retain their existing ownership. The defaults are `tlsf` and `compact`. Use `--allocator threadx --packet-store heap` for an explicit fallback.
TLSF coalesces adjacent free blocks; packet-arena compaction is a separate option.
