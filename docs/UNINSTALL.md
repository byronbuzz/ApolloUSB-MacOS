# Uninstall ApolloUSB-MacOS v0.5.8

**Restore the official UA driver and remove the managed ApolloUSB-MacOS compatibility layer.** Use the package's saved rollback, not manual deletion of kernel extensions.

This is for **ApolloUSB-MacOS v0.5.8 installations created by the published installer**. It does not claim to remove earlier research builds installed manually or any other version. There is no need to uninstall the official UAD software.

## 1. Download the uninstall script

**[Download ApolloUSB-MacOS-v0.5.8-Uninstall.sh](https://github.com/byronbuzz/ApolloUSB-MacOS/releases/download/v0.5.8/ApolloUSB-MacOS-v0.5.8-Uninstall.sh)**

The full readable [script source](../scripts/ApolloUSB-MacOS-v0.5.8-Uninstall.sh) is also in this repository. Download it to a local folder, open it in a text editor, and verify the SHA-256 checksum against the release notes before running it. **Do not pipe an internet script directly into sudo.**

In Terminal, switch to your download directory, for example:

```sh
cd ~/Downloads
shasum -a 256 ApolloUSB-MacOS-v0.5.8-Uninstall.sh
```

## 2. Check that rollback is available

Quit **Logic Pro, UAD Console and other DAWs**. Run the read-only verification:

```sh
sudo sh ./ApolloUSB-MacOS-v0.5.8-Uninstall.sh --check
```

A successfully managed, complete installation should report that the original-driver backup and installed component identities passed verification. If the installation is marked incomplete, the package's recorded rollback may still be usable, but investigate before proceeding. If the script reports an unrecognised or missing managed installation, **stop**; do not delete `/Library/Extensions` files by hand.

## 3. Uninstall the compatibility layer

Still using the same macOS login account under which you installed it:

```sh
sudo sh ./ApolloUSB-MacOS-v0.5.8-Uninstall.sh
```

Review the confirmation and type `UNINSTALL`. The wrapper invokes the installed, pinned `release.rb rollback` routine. That routine checks its backed-up official UA driver and the installed component contents before changes; refuses independently modified files; stops the ApolloUSB startup jobs; restores the original `UAD2System.kext` and stock Mixer Engine login policy; and removes the package-managed component files, rollback state and package receipts.

**If it fails:** retain the rollback state and do not force-delete kexts or launch services. Save the first error and consult [Troubleshooting](TROUBLESHOOTING.md) or file a [sanitised issue](https://github.com/byronbuzz/ApolloUSB-MacOS/issues). The script does not blindly clean up a different or incomplete installation.

## 4. Activate the restored official UA driver

Rollback restores the original files **on disk**; a kernel extension currently loaded in memory may remain active until an approval cycle and reboot. Following the package's existing restoration instructions, run:

```sh
sudo kmutil unload -b local.research.UADUSBProvider
sudo kmutil load -p /Library/Extensions/UAD2System.kext
```

If the research provider is already unloaded, an unload error may simply indicate it is absent. If macOS reports that an extension is busy or refuses removal, **do not force it**; proceed using a normal controlled restart or Safe Mode/Recovery as appropriate. Follow any macOS approval prompts, then **restart**.

Check the restored bundle and the post-restart loaded modules:

```sh
sudo codesign --verify --deep --strict /Library/Extensions/UAD2System.kext
kmutil showloaded | grep -E 'UADUSBProvider|UAD2System'
```

There should be **no loaded** `local.research.UADUSBProvider` after successful removal. The stock UA system kext should have its official signature. Your previously unsupported USB devices will no longer function via ApolloUSB-MacOS; this is expected.

If normal startup is blocked, use Apple Silicon Safe Mode or Recovery and the preserved official UA installation. Do not attempt ad-hoc replacement of a live kernel extension.

## 5. Optional: restore macOS security and retain your files

If you enabled Reduced Security or disabled SIP for this project, record your present settings and restore your preferred policy using **macOS Recovery**, after confirming stock UA software is intact. Consider other third-party kernel extensions you may have installed; changing these settings can affect them.

The uninstall intentionally leaves **official UA applications, UAD-2 plug-ins, installed Audio Units, UA Connect, UADx, DAW sessions and projects, your original FX3 firmware input files in `/Library/Application Support/ApolloUSB-Firmware`, and user-owned private preferences** untouched. Those files belong to you or to unrelated official software.

**Not an official Universal Audio uninstall utility.** This procedure only removes the version-pinned ApolloUSB-MacOS compatibility layer.
