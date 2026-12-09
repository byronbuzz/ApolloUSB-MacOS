# Source provenance and publication boundaries

This repository was assembled as a **clean publication snapshot**, rather than publishing an unaudited research Git history. Source files are retained byte-for-byte where possible; the public installation validator's private-home sentinel was generalised. A released binary is checked against its published hash.

**Included:** original USB device provider, Twin audio/mixer extension, DSP queue transport, volatile firmware bootstrap, host tests, version-pinned patch/deployment source, the published installer and practical instructions.

**Excluded:** original or modified UA official applications, drivers, firmware, DSP programs, authorisation/licensing blocks, raw proprietary USB captures, private sessions or recordings, machine-specific deployment files, developer user paths and personal device identities.

Hardware protocol constants and ABI observations are independent interoperability data; they do not imply that UA's actual firmware or binary implementations can be redistributed. For changes or new versions, repeat the source/security audit **before** publishing. Never commit and then delete a secret from Git history.

The historical source build relied on private pinned inputs and an original research commit. [Build](BUILD.md) distinguishes public source from a fully independently reproducible installer build.
