# ApolloUSB-MacOS

**Native macOS compatibility for Universal Audio Apollo Twin USB DUO and UAD-2 Satellite USB OCTO, using original UA applications and independently developed USB support.**

Run both USB devices using **UAD Console, UAD Meter, the original UAD-2 plug-ins, and Core Audio**. Automatic firmware loading brings the devices online after restart or reconnection—no developer tools or manual boot commands.

## Download

### [Download ApolloUSB-MacOS v0.5.8](https://github.com/byronbuzz/ApolloUSB-MacOS/releases/download/v0.5.8/ApolloUSB-MacOS-v0.5.8.pkg)

An installable macOS package that patches compatible **official UA files locally**. No UA proprietary software or firmware is included.

**Tested on:** Apple Silicon Mac mini M4 · macOS 26.3 (25D125) · UAD-2 12.0.0 build 464 · Console 1.3.2 (1173) · Twin USB DUO / Satellite USB OCTO.

![Four-step installation flow](assets/installation.svg)

**[Installation guide](docs/INSTALL.md)** · **[Uninstall / restore](docs/UNINSTALL.md)** · [Requirements and firmware files](docs/INSTALL.md#prerequisites) · [Verify installation](docs/INSTALL.md#verify-after-login) · [Troubleshooting](docs/TROUBLESHOOTING.md)

## How it works

![Native UA software to the USB hardware through the ApolloUSB-MacOS provider](assets/architecture.svg)

The project keeps UA's original DSP allocator, hardware authorisation and plug-in processing. Our native USB provider bridges its existing macOS drivers to the physical Twin and OCTO. A narrowly patched UA Mixer Engine enables the Twin's existing mixer topology.

## Verified functionality

- **Both boards recognised:** Twin's 2 DSPs and OCTO's 8 DSPs, including native plug-in allocation and release.
- **Twin audio:** Core Audio duplex, clock synchronisation, monitor and headphone routing, preamps and Console control.
- **Automatic startup:** Both devices attach after boot or reconnection.
- **0.5.8 verification:** 10 minutes at 44.1 kHz, 26.5 million audio frames with zero reported buffer/timestamp errors, and analog routing preserved through a same-rate reopen.

[Detailed status and remaining test coverage](docs/STATUS.md)

## For developers

| Goal | Guide |
|---|---|
| Understand the design | [Architecture](docs/ARCHITECTURE.md) |
| Continue implementation from source | [Developer walkthrough](docs/DEVELOPMENT_GUIDE.md) |
| Rebuild and test | [Build](docs/BUILD.md) · [Testing](docs/TESTING.md) |
| Contribute | [AGENTS.md](AGENTS.md) · [Contributing](docs/CONTRIBUTING.md) |
| Diagnose a problem | [Troubleshooting](docs/TROUBLESHOOTING.md) · [FAQ](docs/FAQ.md) |

The implementation is in [`native-provider/`](native-provider/). Installer source and its version-pinned patch manifest are in [`native-provider/packaging/`](native-provider/packaging/).

> **Security:** The tested kernel extension requires an approved reduced-security configuration with SIP disabled. [Details](docs/SECURITY.md).

**Acknowledgements:** with special thanks to [Open Apollo](https://github.com/rolotrealanis98/open-apollo), [ApolloBridge](https://github.com/euwars/apollobridge) and the broader research community. [Full credits and sources](docs/ACKNOWLEDGEMENTS.md).

*Independent research project; not affiliated with or endorsed by Universal Audio.*
