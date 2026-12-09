# ApolloUSB-MacOS

**Native macOS compatibility for Universal Audio Apollo Twin USB DUO and UAD-2 Satellite USB OCTO, using original UA applications and independently developed USB support.**

> **Research release 0.5.8 · Apple Silicon · pinned UA/macOS versions.** Unofficial software requiring a kernel extension and, on the reference Mac, Reduced Security and disabled SIP. [Read the security implications](docs/SECURITY.md).

## Choose your path

| I want to… | Start here |
|---|---|
| **Install and use the devices** | **[Installation](docs/INSTALL.md)** → [Package B](releases/0.5.8/) → [Verification](docs/TESTING.md) |
| **Understand how it works** | [Architecture](docs/ARCHITECTURE.md) → [Developer walkthrough](docs/DEVELOPMENT_GUIDE.md) |
| **Rebuild or change the driver** | [Build from source](docs/BUILD.md) → [Tests](docs/TESTING.md) → [AGENTS.md](AGENTS.md) |
| **Resolve a failure** | [Troubleshooting](docs/TROUBLESHOOTING.md) → [Known limitations](docs/STATUS.md) |
| **Contribute or audit** | [Contributing](docs/CONTRIBUTING.md) → [Security](docs/SECURITY.md) |

## What it does

The **real USB hardware** is registered in UA's **existing macOS UAD-2** device manager. UA continues to own DSP allocation, plug-in lifecycle and authorisation; our independent USB provider implements the missing physical transport. The Twin uses UA's existing Armstrong mixer topology via a narrow, version-pinned Mixer Engine patch.

```text
Original UAD Console / Meter / DAWs and genuine UAD-2 plug-ins
                        |
           UA UAD2System + Mixer Engine*
                        |
          Independent native USB provider
                   /           \
           Twin USB DUO       Satellite USB OCTO
           audio + 2 DSPs        8 DSPs
```

`*` Package B creates the required modifications **from verified official UA files supplied by the user**. No official UA application, driver, firmware or DSP program is distributed here. This is not a software-emulated UAD, replacement plug-in, or virtual sound card.

## Supported reference configuration

| | Tested baseline |
|---|---|
| Hardware | Mac mini M4 (Mac16,10), Apollo Twin USB DUO and/or Satellite USB OCTO |
| macOS | 26.3 build 25D125, arm64 |
| Official UA | UAD2System 12.0.0 build 464, Mixer Engine/Meter 11.9.0, Console 1.3.2 build 1173 |
| USB provider | **0.5.8**, UUID `94C5F6BF-7664-3D49-BCC7-38601A66531E` |
| Installer | **[Package B — patching](releases/0.5.8/)**; original Windows FX3 firmware required separately |

The reference setup passed automatic boot/reconnect, **10 native DSPs**, original Console control, physical and virtual audio, and a **10-minute 44.1 kHz run** with 26,544,640 frames, no reported buffer/timestamp errors and successful same-rate analog reopen. [Detailed evidence and limitations](docs/STATUS.md).

**Not yet established:** installation on an independently fresh Mac, other UA/macOS versions, every high-rate/line-output mode, and audible continuity during every rare recovered USB submission. Do not extrapolate this experimental release to unsupported hardware.

## Get started

1. [Verify your Mac and UA versions](docs/INSTALL.md#supported-baseline). Unknown binaries are rejected, not guessed at.
2. Obtain authentic **ApolloTwin.bin** and **Satellite.bin** from your legitimate Windows UAD installation; [verify their SHA-256](docs/INSTALL.md#prerequisites). They are loaded only to **volatile RAM**, never flash.
3. Review [security/approval requirements](docs/INSTALL.md#security-policy-preparation), then install [Package B](releases/0.5.8/ApolloUSB-0.5.8-B-Patching.pkg).
4. After macOS approval and restart, [verify the live devices](docs/INSTALL.md#verify-after-login). On trouble or an unsupported configuration, [use the recovery guide](docs/TROUBLESHOOTING.md).

**Package A** is a separate private recovery installer containing prepared UA-derived components. It is intentionally **not** in this repository.

## Repository orientation

- [`native-provider/`](native-provider/) — independent kernel provider, Twin audio/mixer, USB transport, host tests and firmware helper source.
- [`native-provider/packaging/`](native-provider/packaging/) — Package B's version-pinned patcher, manifest, deployment and offline tests.
- [`releases/0.5.8/`](releases/0.5.8/) — installable Package B and checksum.
- [`docs/`](docs/) — installation, build, system design, practical debugging and status.

A clean source-publication snapshot is used instead of the private research history. [Build provenance and limitations](docs/BUILD.md) · [Privacy boundary](docs/PROVENANCE.md) · [Licensing status](docs/LEGAL.md) · [FAQ](docs/FAQ.md)

**Unaffiliated with and not endorsed by Universal Audio.** Product names are trademarks of their owners.