# Installer authoring and verification

The published **[ApolloUSB-MacOS v0.5.8 installer](https://github.com/byronbuzz/ApolloUSB-MacOS/releases/tag/v0.5.8)** patches version-verified UA components locally. Installing it requires no developer toolchain.

This directory contains the public release's version-pinned authoring source, patch manifest, deployment logic and offline validation. The source authoring script now targets the single released installer; the reference release was initially built using pinned private maintainer inputs.

For rebuilding and verifying: [Build from source](../../docs/BUILD.md) and [source-reproduction notes](../../docs/BUILD_NOTES.md). For installation and firmware prerequisites: [Installation](../../docs/INSTALL.md).

No proprietary UA firmware or executable is included.
