# Release 0.5.8 — Package B

**Reference provider UUID** `94C5F6BF-7664-3D49-BCC7-38601A66531E`

**Original provider source identity:** `c4b3315a98d0384997fc0974b6f69053b40abf6c` (private research history; this publication snapshot intentionally does not include its parent history).

**Package B:** `ApolloUSB-0.5.8-B-Patching.pkg` — SHA-256 `dd4a6c5c7559e5c038e2b2071a4da97b2f5fa92c56eae95cd5de92b783046828`

The Package B artifact contains our provider, boot helper, exact locally applied vendor patches, installer state machinery and verifier. It contains **no** UA official binaries or FX3 firmware. It requires an authentic pinned UA Mac installation and verified original Windows FX3 images.

This release's private Package A, patched UA binaries and firmware images are deliberately excluded. Published *source* and *installable package* are separate deliverables. Full byte-identical reproduction of the historical release-authoring pipeline from an independently cloned publication snapshot is not yet demonstrated; see [BUILD](BUILD.md).

The package is **unsigned and unnotarised**. Do not install it on unsupported systems or bypass pinned binary checks.
