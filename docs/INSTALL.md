# Install ApolloUSB-MacOS v0.5.8

This is for experienced macOS users. The project currently requires **Reduced Security, third-party kext approval and disabled SIP** on the reference Apple Silicon Mac. These settings lower host security and are **not** a bypass of UA licensing. A package can install files but cannot silently approve a kernel extension or change the boot security policy.

## Supported baseline

| Component | Verified reference |
|---|---|
| Computer | Mac mini M4, Mac16,10; Apple Silicon arm64 |
| macOS | 26.3, build 25D125 |
| UA UAD-2 System | 12.0.0 build 464 (pinned UAD2System binary) |
| UA Mixer Engine / UAD Meter | 11.9.0 |
| UAD Console | 1.3.2 build 1173 |
| Hardware | Apollo Twin USB DUO (2B5A:0001 → 0002) and/or UAD-2 Satellite USB OCTO (2B5A:0004 → 0006), via SuperSpeed USB 3 |
| Research provider | 0.5.8, UUID `94C5F6BF-7664-3D49-BCC7-38601A66531E` |

A matching release version number is *insufficient* without exact compatible vendor file hashes. **Do not attempt to patch a different UA release.** A newer Mac/OS/Console release is unsupported until independently checked.

## Prerequisites

1. Install **official UAD DSP Software and Console for Mac**, from Universal Audio, *normally*. Do not uninstall or replace your existing UA Connect/UADx/AU software.
2. Use a **SuperSpeed USB 3** port and working hardware. USB 2.0 enumeration is not proof that the Twin can stream.
3. Obtain the original FX3 RAM images **ApolloTwin.bin** and **Satellite.bin** from an authentic *Windows UAD 12.0* installation you control. They are not included in this repository or ApolloUSB-MacOS v0.5.8. Both verified images are required by this two-model release even when only one board is connected.
4. Check the original files before installing. Expected SHA-256:
   - `ApolloTwin.bin`: `80ad9882af817d574a9fb5df2ac27f70e2d3b4e6947d738e08f8446367614da1`
   - `Satellite.bin`: `49a8ff175e9e4bafbc29dfd84fe0b7dbbdcac4c4d8d06687ae0f29f1f0e7bf3a`
5. Obtain the reviewed [ApolloUSB-MacOS v0.5.8 archive](../releases/0.5.8/) and validate its checksum against `SHA256SUMS`. Keep downloaded unsigned packages under your own control; do not treat a third-party mirror as trustworthy.

### Install the two original firmware images

From the folder that contains the genuine Windows `.bin` files:

```sh
shasum -a 256 ApolloTwin.bin Satellite.bin
sudo install -d -m 0755 "/Library/Application Support/ApolloUSB-Firmware"
sudo install -m 0600 ApolloTwin.bin Satellite.bin "/Library/Application Support/ApolloUSB-Firmware/"
```

The installer checks their contents. It does **not** flash either device; the installed bootstrap helper loads these images to volatile FX3 RAM after each fresh attachment.

## Security-policy preparation

Back up important files and note your current `csrutil status` and `sudo bputil -d` settings. On Apple Silicon, enter macOS Recovery using the startup options (hold the power button). In Startup Security Utility, select the relevant startup volume, **Reduced Security**, and allow user management of kernel extensions from identified developers. The verified research build additionally uses disabled SIP; run `csrutil disable` from Recovery Terminal if you choose to adopt that configuration. Restart to macOS. These are deliberate security trade-offs.

**Do not disable protections on a security-sensitive machine without understanding the consequences.** The public package is not Developer-ID-signed or notarised.

## Package installation and kernel approval

Quit Logic, Console and other audio clients. Install only one of A or B, not both:

```sh
sudo installer -pkg "./releases/0.5.8/ApolloUSB-MacOS-v0.5.8.pkg" -target /
```

The package verifies the installed UA binary hashes, patches the matching vendor components locally, installs our USB provider, firmware loader and launchd jobs, and records rollback state. A stock installation or one managed by the same release is expected. The original historical research installation is **not** an installable starting point and may need its own documented restoration first.

When the installer has prepared the files, **submit the two kexts for approval**:

```sh
sudo kmutil load -p /Library/Extensions/UAD2System.kext -p /Library/Extensions/UADUSBProvider.kext
```

Follow macOS System Settings approval and restart when prompted. Not-approved output requesting approval is expected; resolve other errors before restarting. No Codex, research workspace, Ghidra or KDK is required to *install* ApolloUSB-MacOS v0.5.8.

## Verify after login

```sh
sudo /usr/bin/ruby --disable-gems "/Library/Application Support/ApolloUSB-0.5.8/release.rb" verify
kmutil showloaded | grep -E 'UADUSBProvider|UAD2System'
launchctl print system/local.research.ApolloUSBBoot
launchctl print "gui/$(id -u)/local.research.UADTwinMixer"
"/Library/Application Support/ApolloUSBResearch/system-inventory" --resource-usage
```

Expected provider UUID: `94C5F6BF-7664-3D49-BCC7-38601A66531E`. Both connected boards should appear in original UAD Meter (2 + 8 DSPs when both are present). Console should report the Twin online; Core Audio should present one compatible Apollo endpoint. Verify real output at a **safe monitor level** before increasing volume.

## Restore / remove the compatibility layer

Quit audio clients. From the same login account:

```sh
sudo /usr/bin/ruby --disable-gems "/Library/Application Support/ApolloUSB-0.5.8/release.rb" rollback
```

The rollback checks the saved originals and refuses to overwrite independently changed components without reconciliation. If normal login fails, use Apple Silicon Safe Mode or Recovery to repair or restore the saved official UA components before retrying. Then deactivate the research provider / resubmit the restored UA driver using the supported `kmutil` workflow and restart. Consult the bundled `INSTALL.txt` for full steps. Restore your original SIP/boot policy after verifying the stock installation. ApolloUSB-MacOS v0.5.8 does not delete user sessions, Logic projects, installed AUs or UA Connect/UADx.

**No vendor endorsement and no compatibility guarantee.**
