# Frequently asked questions

**Is this official UA software?** No. It is an independent interoperability project that relies on installed genuine UA applications and hardware authorisation; UA does not support or endorse it.

**Why does Core Audio show “Universal Audio Thunderbolt” or “PCI Device”?** We reuse the original UA macOS audio engine's identity while delivering transport over physical **USB 3**. The label does not turn USB into Thunderbolt.

**Does it modify Logic, installed Audio Units, UA Connect or UADx?** No. These are explicitly excluded. Only the pinned UA UAD-2 system and a private prepared Mixer Engine are adapted.

**Does the OCTO handle Console inserts?** No. Console inserts use the Twin's own DSPs; the Satellite provides additional DSP capacity to DAW plug-ins through UA's original allocator.

**Why are Windows .bin files necessary?** The USB controllers need their genuine FX3 operational firmware in **volatile memory** after boot. macOS's UA software is not guaranteed to provide these files. Package B does not bundle them. [Firmware preparation](INSTALL.md#prerequisites).

**Can I install on any Mac or UA version?** No. Package B rejects unknown official binary hashes. This release is pinned to Mac mini M4/macOS 26.3/UA 12.0.0 build 464. Other combinations require independent verification.

**Do I need Xcode or a Kernel Debug Kit?** Not to install Package B. They are needed to rebuild the native ARM64e provider; see [Build](BUILD.md).

**Is disabling SIP safe?** It lowers macOS protection and is not appropriate for every Mac. Approval is not automated or bypassed. [Security](SECURITY.md).

**What if the installer rejects my software?** Stop; verify the exact UA build, installer inputs and hashes. Do not force offsets against a different binary. [Troubleshooting](TROUBLESHOOTING.md).

**How do I uninstall?** Use the pinned release's [rollback procedure](INSTALL.md#restore--remove-the-compatibility-layer) and restore your previous kernel security settings.

**Why is Package A absent?** It contains modified UA proprietary files and original firmware for private recovery. Only source and the non-proprietary patching Package B belong in this repository.