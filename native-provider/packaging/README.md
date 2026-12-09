# Installer authoring and verification

The distributed **ApolloUSB-MacOS v0.5.8** installer is available on [GitHub Releases](https://github.com/byronbuzz/ApolloUSB-MacOS/releases/tag/v0.5.8).

This directory contains the original version-pinned packaging sources, patch manifest, installer deployment logic and offline validator. These sources document how the reference release was assembled and validated. **Installing the released package does not require a developer toolchain.**

For developers: [Build from source](../../docs/BUILD.md) describes the exact matching UA binaries, original FX3 images, historical build inputs, toolchain and known source-reproduction limitation. [Installation](../../docs/INSTALL.md) describes the user's supported setup and activation.

The released outer package retains the verified inner deployment payload, but has an updated product title and human-readable installation instructions. The published source tree does not include official UA files or private hardware captures.
