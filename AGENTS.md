# Notes for human and AI engineers

## Core objective
Support physical Apollo Twin USB DUO and UAD-2 Satellite USB OCTO natively on macOS using the genuine installed UA UAD-2 applications, original allocator, licensing/hardware authorisation and DSP plug-ins. Keep Console for Twin, OCTO for additional DAW DSP; OCTO is not a Console-insert accelerator.

## Architecture to preserve
- `UAD2System.kext` (pinned vendor version) + `local.research.UADUSBProvider` for physical USB board registration, DMA descriptors and DSP transport.
- Twin `IUAD2AudioExtension`/mixer implementation, isochronous USB duplex and implicit feedback from EP83 to EP03.
- Pinned, locally patched UA Mixer Engine for the USB Twin's Armstrong topology.
- Volatile original UA FX3 firmware loading on IOKit arrival, and launchd-managed Console mixer integration.
- ApolloUSB-MacOS v0.5.8 obtains and verifies vendor bytes locally. The repo carries no actual vendor binary or firmware.

## Engineering discipline
1. Read `docs/ARCHITECTURE.md`, `docs/STATUS.md` and release manifest before proposing changes.
2. Determine the observed defect and whether the implementation already resolves it. “No change required” is a valid result.
3. Prefer read-only evidence, existing Windows USBPcap analyses, local device traces, targeted offline tests and narrow corrections over broad redesign.
4. Preserve the working 0.5.8 baseline, source control and rollback; never silently mutate a running kernel extension.
5. Test session / USB ownership, descriptor lifetime and Core Audio sample time carefully. Frame scheduling lead is not the same as outstanding slot depth.
6. Avoid changing audio buffer depth, clock tolerance, kernel concurrency, restart behaviour or installer policy without concrete evidence.
7. Default to approximately **10-minute** sustained tests when necessary; do not run long audio tests or unplug active devices without coordinating with the operator.

## Non-negotiable boundaries
- Do not modify **Logic Pro, user projects, installed Audio Units/AU components, UA Connect, UADx or their shared dependencies**.
- No license bypass or synthetic entitlement responses. Only genuine original UA hardware authorisation.
- No flash/EEPROM firmware writes. Only original verified volatile RAM images when authorised.
- No proprietary UA binaries, FX3 firmware, DSP payloads, licence/auth blocks, raw captures, user-specific hardware IDs or private session data in Git history, issues, logs or releases.
- Do not hard-code users, private homes, device serials or one Mac's physical hardware identity.
- Require exact pinned SHA-256 identities for any patch of vendor software.
- Changes to a working driver require explicit test plan, rollback and coordinated activation.

## Release and code review
Keep ApolloUSB-MacOS v0.5.8 and the public source independent of developer-machine paths. Publish source/build instructions sufficient for a developer unfamiliar with the original research. Do not claim wider hardware support or signed/Apple-notarised packages without verification. Be precise about tested behaviours and known limitations.
