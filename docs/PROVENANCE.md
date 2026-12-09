# Source provenance and publication boundaries

This repository is a **clean publication snapshot**, not an export of the unreviewed research Git history.

**Included:** original USB kernel provider, Twin audio/mixer extension, DSP transport, volatile firmware bootstrap, host tests, version-pinned local patching/deployment source, the public installer, and practical instructions.

**Excluded:** official or modified UA executable binaries, original FX3 firmware and DSP programs, authorisation/licence data, private USB captures, personal paths, device serials/identities, user sessions and recordings.

The published release-authoring and validation source was narrowed to the public installer and had a private-home-specific check generalised. The resulting source is not byte-for-byte identical to every historical maintainer script. The distributed installer has a separately verified artifact SHA-256; [Build notes](BUILD_NOTES.md) describe its source-reproduction limitations.

Hardware-protocol constants and private-ABI observations are interoperability data, not a licence to redistribute the corresponding proprietary firmware or applications. Do not commit and later delete protected content: it persists in history.

For external research and individual contributor attribution, see [Acknowledgements and research credits](ACKNOWLEDGEMENTS.md). Research references do not imply source-code reuse or external endorsement.
