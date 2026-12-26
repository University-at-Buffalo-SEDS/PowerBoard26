#pragma once
/*
 * LaunchCore configuration of the PowerBoard (LAUNCHCORE_CONFIG_FILE): included
 * first by launchcore/config.h in the bootloader and in the application.
 */

/* Raised with every bootloader release so a bundle carrying it is installed.
 * Boards flashed before LaunchCore 4 run version 1 (the LaunchCore default). */
/* 2 was LaunchCore 4.0.0; 3 is 4.1.0 (flash ECC handling in the bootloader). */
#define LAUNCHCORE_BOOTLOADER_VERSION 3u

/* One bootloader (LaunchCore 4 opt-out). Two copies of the ~20.7 KB signing
 * bootloader plus a first-stage page need about 46 KiB, more than the 32 KiB
 * region; they would move slot A (a new layout and a wired flash of every
 * board), and the delta OTA receiver carries no bootloader anyway. */
#define LAUNCHCORE_BOOTLOADER_COPIES 0
