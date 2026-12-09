# Developer walkthrough: how to understand and reproduce the solution

This guide is for an engineer or AI agent arriving without the original research chats. Start with [Architecture](ARCHITECTURE.md), then read the actual source paths below. This implementation **adapts UA's existing native macOS software**; it is not a second DSP allocator, console, or virtual Core Audio device.

## 1. Understand the five runtime layers

| Layer | Responsibility | Primary source |
|---|---|---|
| FX3 boot | Identify bootloader PIDs, hash-validate authentic firmware, load **volatile** RAM, observe re-enumeration | `native-provider/startup/boot.c`, `startup/plan.py` |
| Physical board registration | Read real USB identity and DSP memory pools; attach objects to stock UA manager/allocator | `kernel_usb.cpp`, `usb_device.c`, `octo_service.cpp`, `octo_board.cpp`, `stock_provider.cpp` |
| UAD-2 DSP transport | Adapt stock UA DMA descriptor queues to per-board bulk OUT/IN; preserve callback and failure ownership | `octo_transport.cpp`, `stock_transport.cpp`, `stock_receive.cpp` |
| Twin Core Audio | Provide UA audio-extension ABI, clock/rate/channel mapping, capture-first ISO duplex and notification support | `twin_audio.cpp`, `twin_audio_usb.cpp`, `twin_duplex.cpp`, `twin_duplex_pair.inc` |
| Twin mixer and Console | Apply UA's physical mixer register protocol and admit USB Twin in the original Armstrong Mixer Engine | `twin_mixer.cpp`, `research/stage_twin_mixer.py`, `packaging/` |

USB modes: Twin loader `2b5a:0001` → operational `0002`; OCTO loader `0004` → operational `0006`. Both need a genuine **SuperSpeed USB 3** link. Do not interpret a bootloader as an unexpected device or assume a USB 2.0 link can supply working PCM interfaces.

## 2. Get genuine source inputs

You need official UA UAD2System **12.0.0 build 464**, compatible Mixer Engine **11.9.0** and Console **1.3.2 build 1173**, plus the two original Windows UAD firmware images **ApolloTwin.bin** and **Satellite.bin**. Their expected SHA-256 hashes and staged source location appear in [Installation](INSTALL.md). **These files are intentionally absent** from this repo; do not try to derive or fake licensing data or redistribute them. The exact reference macOS is **26.3 build 25D125** on Mac mini M4. To rebuild arm64e kernel objects from source, use the appropriate Xcode SDK and kernel developer kit / pinned kernel collection. For Package B **installation**, those developer tools are not necessary.

Several original offline DSP replay tests rely on private Windows-recorded USB payload fixtures; a clean clone does not contain them. A maintainer may independently capture legally owned hardware, or write synthetic fixtures for the parser. The historical 0.5.8 release-authoring process also references a private source revision. [Build](BUILD.md) documents the limitation rather than pretending a new checkout can reproduce every archived byte without these inputs.

## 3. Trace actual board discovery

`usb_device.c` reads physical board identity, resources, DSP counts and properties. `octo_board.cpp` assembles genuine stock-UA board and DSP objects; `stock_provider.cpp` registers them with stock `CDeviceManager` and validates the stock allocator's per-core resources. The real hardware and UA's normal authorisation logic determine entitlements. After registration **check both DSP inventory and allocation enabled**: the 0.5.6 OCTO incident registered eight DSPs, but its failed transport disabled allocation.

The system launchd firmware helper is independent of GUI login. It validates originals and attempts one RAM entry per physical attachment to avoid unsafe duplicate loading. The user Aqua launch agent handles the Twin-aware mixer after device arrival. No Codex, local research checkout or manual firmware command is required after installation.

## 4. Follow the native DSP command path

The stock UA host calls `CDMADescriptor` methods. `stock_transport.cpp` builds framed USB command words; `octo_transport.cpp` schedules requests through the actual bulk endpoints **OUT 0x01 / IN 0x81**. `stock_receive.cpp` validates reply sequence, per-core route, record boundaries and descriptor ownership across split transfers. On a failed epoch it cancels outstanding descriptors rather than accepting stale replies.

Verify real behavior in order: **registered → allocation enabled → authorized original plug-in allocation → DSP processing/parameter response → release with resource counters restored**. Meter authorisation errors after a failed transport do not prove a licence loss. Do not replace stock authorisation with simulated responses.

## 5. Follow Twin audio and mixer

Capture is **ISO EP83**, playback **ISO EP03**. Completed capture packet sizes supply implicit feedback for matching playback. `twin_duplex.cpp` owns paired USB submissions, DMA ring access, callback and clock progression; `twin_duplex_pair.inc` holds bounded late-submission recovery. The **future submission lead** is distinct from the number of outstanding one-millisecond pairs; increasing depth is not a free fix.

Native sample-position progression uses actual completed USB frames. An earlier 24,576-frame Core Audio reset was three 8,192-frame rings, but it does not establish the *different* PCIe modulo-counter issue documented by ApolloBridge. Do not copy another driver's timestamp timer without proving the same mechanism.

`twin_audio.cpp` maps actual USB channel names and alt settings to the stock UA mixer's route IDs. `twin_audio_usb.cpp` supplies sample-rate/clock/source information and avoids blocking status snapshots on the synchronous Console query path. `twin_mixer.cpp` communicates with real hardware mixer settings and readback. The stock Mixer Engine contains the USB Twin's Armstrong topology but requires a **hash-pinned, narrow admission patch** before it sees model 16.

## 6. Build and verify progressively

First inspect the [source build guide](BUILD.md) and supply its pinned original inputs. `native-provider/Makefile` defines host sanitizers, real ABI checks and offline kernel-collection validation. `make check` uses certain private historical fixtures; `make stage` is an offline build, **not** installation. Do not confuse compiling code with genuine hardware authentication or real-time performance.

After installing via [Package B](INSTALL.md), verify the *loaded* provider UUID and both board inventories. In the native original UA software, verify authorisation and resource release. Then verify Console, Core Audio duplex, clock lock, the signal path and same-rate reopen. Default sustained tests to **10 minutes**, unless a demonstrated failure requires more. [Acceptance matrix](TESTING.md).

## 7. Diagnose the first bad boundary

| Symptom | Investigate before editing |
|---|---|
| Device stays in loader mode | Original firmware hash, USB re-enumeration, daemon claim; do **not** flash or endlessly retry |
| DSP board is visible but unusable | First transport failure, allocator-enabled flag, pending descriptor ownership |
| Console reports device offline | UA audio extension, USB Twin admission patch, Mixer Engine on local TCP port 4710 and login ordering |
| Logic says sample rate mismatch | Requested/nominal hardware rate, ADAT source/lock, USB frame progression, Core Audio timeline |
| `kIOReturnIsoTooOld` | Controller vs target frame, pending/completed pairs and worker submission timing; don't reflexively widen buffers |
| Silence after reopening | Mixer readback, actual input signal and USB capture-interface alternate-state transition |
| 500 ms status read | Hardware sampler path vs native UA selector; status reads should not block audio callbacks |

Read [Troubleshooting](TROUBLESHOOTING.md) before restarting, clearing state or changing tolerances. Preserve the last known working provider and vendor rollback.

## 8. Release maintenance

Package B requires *exact* SHA-256 matches for vendor inputs, applies only the pinned patch and installs a known research provider. The private Package A embeds prepared modified vendor components; it must never be pushed here. A future version needs a separate UA ABI audit, a new manifest, independent hardware checks and installer/rollback verification. See [Provenance](PROVENANCE.md) and [Legal](LEGAL.md).

**Policy:** never modify Logic, installed AU components, UA Connect, UADx or user projects; never flash firmware; never bypass hardware authorisation; keep proprietary captures and firmware out of source and issue attachments.