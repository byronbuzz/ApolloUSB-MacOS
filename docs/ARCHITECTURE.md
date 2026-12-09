# Architecture — how the genuine UA software reaches USB hardware

## Objective

Use the original macOS UAD-2 stack with a **physical** Apollo Twin USB DUO and UAD-2 Satellite USB OCTO. UA's user-mode host, DSP allocator, original plug-in programs, hardware authorisation, Console and Meter remain the owners of their normal functionality.

```text
Logic / Cubase / original UAD-2 DSP plug-ins       Original UA Console / Meter
                |                                              |
        UA plug-in host framework                        UA Mixer Engine*
                |                                              |
            UA native UAD2System user clients / audio engine / allocator
                                |
                  modified pinned UAD2System.kext*
                                |
                    local.research.UADUSBProvider
                     /                        \
       Twin USB device + audio extension      OCTO USB DSP transport
          |          |                        |
     vendor DSP   USB ISO EP83/EP03       8 physical SHARC DSPs
     interface    + EP86 notifications
          |           |
    2 physical     Console mixer /
    SHARC DSPs     Core Audio 20-in/10-out at 44.1/48k reference
```
`*` Modified copies of **verified original UA components**, prepared by Package B from the user's genuine installed UA software. They are never embedded in this repository.

## Kernel board registration and DSP processing

- `octo_service.cpp`, `octo_board.cpp`, `stock_provider.cpp`: create real UA board/DSP objects and register them with the existing `CDeviceManager` and `CAllocator`. The Twin registers two DSPs; OCTO eight.
- `kernel_usb.cpp` + `usb_device.c`: identify the board via actual vendor request responses, read DSP resources and use bulk endpoints 0x01/0x81.
- `octo_transport.cpp`, `stock_transport.cpp`, `stock_receive.cpp`: translate the existing UA descriptor lifecycle to USB DSP command batches, parse responses with per-board/per-core sequencing, preserve ownership and cancel failed epochs.
- Genuine UA hardware authorisation and the normal plug-in allocator remain in charge. No licence emulation, DSP program reimplementation or custom VST/AU is required.

## Twin audio and mixer

- `twin_audio.cpp` and `twin_audio_usb.cpp`: audio-extension ABI, clock, UAC2 descriptor/channel/route mapping and hardware-status snapshot.
- `twin_duplex.cpp`, `twin_duplex_pair.inc`: USB isochronous capture on EP83 and playback on EP03. Capture's completed packet sizes provide implicit playback feedback. USB controller frame numbers, paired completion ownership, ring cursor and UA notifications all matter.
- `twin_mixer.cpp`: hardware mixer setting batches with the original mailbox/readback interface.
- The pinned UA Mixer Engine includes the real **Armstrong Twin topology** but excludes the USB Twin's model in its stock admission path. Package B applies a narrow, version-checked local patch and runs a private prepared engine.

The Core Audio device inherits the vendor transport name **“Universal Audio Thunderbolt”** and PCIe classification from its reused UA host path. The actual Twin remains a **USB 3** device. Changing the cosmetic name is not required for operation.

## Startup and integration

- `startup/boot.c` listens for FX3 bootloader arrivals, checks original UA firmware SHA-256, loads it **only to volatile RAM**, then observes operational re-enumeration.
- System launchd starts the helper; an Aqua launch agent starts the prepared Mixer Engine and coordinates with Console. Neither needs Codex or the source checkout after installation.
- The program validates source binaries and installer inputs against `packaging/manifest.json`; Package A provides prepared proprietary files privately, while Package B patches local verified originals.

## Timing and safety design

- Host / USB submission lead and the number of outstanding isochronous transfer slots are different constraints. An observed `kIOReturnIsoTooOld` led to an ordered, bounded late-pair recovery in 0.5.7; 0.5.8 retains it.
- The driver tracks completed USB sample counts rather than inferring ring wraps from periodic polling of a modulo-position counter. ApolloBridge's Thunderbolt wrap-counter bug is therefore not an established defect here.
- Slow 160-byte mixer status reads (occasionally ~500 ms) are kept off the Console synchronous inventory path using a separate status sampler. Do not reintroduce blocking USB requests on an audio-critical path.
- A failed DSP epoch disables allocation instead of continuing with potentially stale replies. The first failure must be diagnosed before changing retry/recovery policy.

## Boundaries

No modifications to Logic, installed Audio Units, UA Connect, UADx, user projects, hardware flash or authorisation. This project is not affiliated with UA.

For exact version-pinned offsets, resource layouts, original hashes and installed paths, consult `native-provider/packaging/manifest.json` and `native-provider/research/stage_twin_mixer.py`.
