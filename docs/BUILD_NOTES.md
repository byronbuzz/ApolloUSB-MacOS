# Source-to-release reproducibility

The published **ApolloUSB-MacOS v0.5.8** package is the verified research installer payload with a clearer product title and installation instructions. Its download hash is pinned in [Release](RELEASE.md).

The original 0.5.8 release-authoring workflow depended on private archived UA binaries, original Windows FX3 images, a pinned macOS kernel build environment, recorded DSP test fixtures and historical Git revision `c4b3315a98d0384997fc0974b6f69053b40abf6c`. Those inputs are not included in this source-only publication.

For publication, the installer authoring and offline validation scripts were narrowed to the single distributed installer, and a developer-home-specific privacy check was generalised. Consequently, some source hashes in the **historical** release manifest differ from the public checkout. This does not change the released installer or its installed runtime files, but rebuilding a byte-identical package from a clean clone remains **unverified**.

See [Build](BUILD.md) for prerequisites and [issue #1](https://github.com/byronbuzz/ApolloUSB-MacOS/issues/1) for the precise reproducibility work remaining.
