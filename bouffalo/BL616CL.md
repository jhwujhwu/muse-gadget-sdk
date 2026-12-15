# BL616CL target

## Scope

The BL616CL port is a core Muse endpoint based on the `bl616cl_ave_v10` board in the
Bouffalo SDK. It includes BLE community pairing, Wi-Fi provisioning, cloud
registration, Noise transport, reconnect handling and `device.health`.

## Target-specific choices

- RF parameters are initialized with the SDK `rfparam_init()` entry point.
  The BL618DG-specific RF preparation adapter is not used.
- The SDK combo RF path is used. `COEX_DUAL_ANT_VALIDATION` must remain `OFF`.
- The SDK `m2s1` Bluetooth controller library is selected.
- The SDK default BL616CL memory and linker layout is retained. BL618DG PSRAM
  sizing and AP/NP settings are not copied to this target.
- The AVE V10 profile enables SW1 (BOOT), active-high GPIO36, as the
  physical pairing input. The BL616CL-AVB-10 schematic connects SW1 to 3.3 V
  through R14 and pulls BOOT down through R29. SW2 is reset. Release SW1
  after a pairing prompt, then press it to confirm. The generic BL616CLDK
  profile keeps confirmation disabled until its own wiring is verified.
- Remove the U19 DTR-to-BOOT jumper when using SW1 for confirmation while
  a USB UART monitor is open. Otherwise the CH343 DTR output can hold BOOT
  high or oppose a physical press. Keep U18 for automatic reset; reinstall
  U19 only when automatic download entry is needed.
- Registration identity uses platform `bl616cl`, the selected SDK board name
  as its model, firmware version `0.1.0-bl616cl`, and a BL616CL registration ID.

## Build and artifact validation

From `bouffalo/`, run:

```sh
make CHIP=bl616cl BOARD=bl616cl_ave_v10 \
  DEFCONFIG=configs/bl616cl-ave-core.defconfig BUILD_DIR=build_bl616cl_core \
  COEX_DUAL_ANT_VALIDATION=OFF \
  BL_SDK_BASE=/path/to/bouffalo_sdk \
  CROSS_COMPILE=/path/to/riscv64-zephyr-elf-
python3 tools/validate_core_build.py \
  --build-dir build_bl616cl_core --chip bl616cl
```

The core artifact must contain no media sources, decoder, local TTS service or
development command. Host regression tests also cover BL616CL identity and the
unconfigured pairing input behavior.

## Pairing and cloud use

Configure the Muse SDK token in ignored `private_config.h`, then add the
MAC-derived `MuseGadget` device in Muse App. Release SW1 after the confirmation
prompt and press it once to authorize pairing. Select a 2.4 GHz network and
submit its password. BL616CL does not support 5 GHz Wi-Fi.

To repeat pairing from the App's add-device flow, first disconnect the existing
device entry. Reopening add-device while that entry remains connected can
produce a device-ID-in-use message. Disconnecting the App entry does not require
erasing the board's saved credentials. Then reconnect the same advertised device
and confirm with a fresh SW1 press when prompted.

The network must provide usable DNS, time synchronization and direct access
to the Muse HTTPS/WSS services. If router DNS is unusable, set the optional
`MUSE_DNS_SERVER` in private configuration to a reachable DNS server appropriate
for that network. No personal DNS, Wi-Fi or account configuration is bundled.

After registration, `device.health` reports the BL616CL identity, uptime,
Wi-Fi state and free heap. Saved credentials allow automatic startup reconnect.
See [README.md](README.md)
for the common flashing and connection workflow.

## RAM policy

The SDK linker layout uses 4 MiB PSRAM for runtime code, constants, application
buffers and task stacks. BLE application reassembly and saved credentials use
explicitly initialized PSRAM storage. Cloud session workspaces and control
buffers also use PSRAM. BL616CL TLS allocations of at least 4 KiB explicitly
request cache-aligned, zeroed PSRAM; smaller allocations retain the SDK policy.
RTOS, radio and other internal-only resources still need OCRAM headroom.

Use `muse_status` for free OCRAM/PSRAM and `mm_info` for allocated/free totals
and the largest contiguous block. Total free heap alone does not describe
whether a large internal allocation can succeed. Runtime logs, measurements
and hardware acceptance records belong in ignored local documentation.
