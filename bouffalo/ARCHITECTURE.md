# Source architecture

The application is a Muse endpoint for Bouffalo boards.

```text
main.c                       Board startup, identity and Wi-Fi events
port/                        Muse protocol and Bouffalo platform adapters
configs/                     Optional profile definitions
tools/                       Dependency, build and serial tools
tools/tests/                 Reusable native/Python regression tests
```

## Core

muse_ble.c handles advertising, GATT, committed ATT long writes, fragment
assembly and the provisioning message entry. link_pairing.c,
pairing_transcript.c and pairing_signer_policy.c implement pairing and its
confirmation/authentication policy. muse_pairing_button.c owns the physical
BOOT confirmation input.

muse_cloud.c owns HTTP registration, persistent credentials, refresh/revocation
and reconnect scheduling; it verifies Wi-Fi credentials by rejoining before
saving them and returns to the saved network if any later provisioning step
fails. muse_noise.cpp integrates the pinned official Noise
core, registration, business heartbeat and command/result transport.
muse_control.c validates control events; muse_commands.c declares device.health and device.guide.
muse_json.c rejects malformed/trailing input and provides bounded JSON printing.

muse_connection.hpp provides the shared socket/TLS/WebSocket transport.
muse_http.cpp provides HTTP JSON operations. muse_platform.c
supplies time and randomness; MbedtlsCryptoBackend.cpp adapts cryptography to the
official core. Certificate and hostname validation require a synchronized clock.
The project TLS configuration selects muse_tls_memory.c on BL616CL to keep
large TLS allocations in PSRAM. The SDK allocator and hardware DMA policy
remain responsible for other platform resources.
