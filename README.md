# PowerBoard26 firmware

**Firmware design** · [SDD (PDF)](docs/PowerBoard26-SDD.pdf) · [Editable source](docs/sdd/README.md) · [Overleaf ZIP](docs/PowerBoard26-SDD-Overleaf.zip)

PowerBoard26 targets the STM32G491 and participates in the avionics SEDSNet
CAN-FD network. It uses rolling SEDSNet `main` and SEDS LaunchCore 4.0 (pinned commit; one bootloader copy, see [docs/launchcore-security.md](docs/launchcore-security.md)), fetched by
CMake without submodules. Linker scripts, bootloader placement, firmware slot,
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

## Tests

```sh
./build.py test
./build.py test --all --release
./build.py test --all --release --ultra-soak
```

On Docker hosts that cannot create bridge interfaces (including the Jupiter
validation host), prefix the command with
`SEDS_FIRMWARE_SIM_DOCKER_NETWORK=host`. The linked test requires GroundStation
to label all seven graph nodes, attribute real payload traffic to each board,
and correlate a routed valve command with its returned state ACK.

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
