# Source provenance and publication boundary

This repository was assembled as a **clean publication snapshot**, not pushed from the full local ApolloUSB-macOS research Git history.

Included:
- Original implementation and tests for the USB-backed UA device provider, Twin audio extension, mixer, DSP queue transport and startup.
- Original Package B patching/deployment/validation code and its pinned **hash-only** release manifest.
- Human/AI development and installation documentation; the 0.5.8 Package B binary (which contains **no** bundled UA proprietary payloads).
- Synthetic, non-identifying test examples where appropriate.

Excluded:
- The private Package A installer (contains modified original UA files and firmware).
- Stock or modified UA kexts, Mixer Engine executable, framework binaries, DSP firmware/programs, authorisation/licence records.
- Raw USBPcap/APLO2 captures, private proprietary test payloads, user session files, hardware serials and personal device IDs.
- Historical per-machine deployment scripts embedding user-specific paths; current Package B uses runtime-resolved locations.

A public source tree may legitimately contain *names, constants and observed ABI definitions* derived from hardware analysis; this does not grant permission to reproduce proprietary vendor software, nor does it guarantee legal redistribution of all derivative material.

For the exact release boundary consult `native-provider/packaging/manifest.json` and `docs/STATUS.md`. Any new release must repeat this audit; clearing Git working-tree secrets after a commit is insufficient.
