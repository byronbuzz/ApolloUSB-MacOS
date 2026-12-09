# Building ApolloUSB 0.5.8

Use the retained provider archive from commit `c4b3315a98d0384997fc0974b6f69053b40abf6c`. The provider UUID is `94C5F6BF-7664-3D49-BCC7-38601A66531E`. The checked-in manifest pins every installed component plus its source and deployment inputs. The native inventory client adds dynamic Twin selection to the original selector-136 gain guard. The provider and firmware daemon use the existing prebuilt executables.

On the pinned macOS build with the build toolchain and developer inputs, run from the repository root:

```sh
python3 native-provider/packaging/build.py
python3 native-provider/packaging/validate.py
(cd releases/0.5.8 && shasum -a 256 -c SHA256SUMS)
```

The build reads the original kext from `native-provider/originals`, the stock Mixer Engine and official dependencies from their installed locations, and the retained boot helper and 0.5.8 provider tar from `native-provider/build`. Supply `--private-driver`, `--private-engine` and `--firmware` to use archived copies of the two verified patched bundles and the FX3 inputs. The reference-recording mode is a separate maintainer operation. Ordinary builds reject drift against the committed manifest. Validation supports an optional `--reference-host` read-only comparison against the established Twin monitor reader.

Both product archives contain a script-only native component package. Shared deployment validates and stages every file before publishing the rollback directory, then exchanges the UA kext atomically. The management state and all target paths reside on the startup data volume. Protected originals stay outside the kext search path. A second install verifies the existing state. When rollback detects an independently modified component, preserve the changes and compare it with the manifest before restoring it to its recorded state.

The only account-specific installed setting is the target console UID. The system LaunchAgent exits successfully for other accounts. It resolves the target user's home through the password database, keeps mixer preferences private and waits for the Twin. A system daemon handles both FX3 models independently. Neither package starts a job or changes the kernel collection during file deployment. See the installation guide for activation, verification and rollback.

Private artifacts stay in `releases/0.5.8`, outside source control. The validation report and checksums cover each built pair. Compare the installed manifest when reproducing the build, as native package container metadata includes timestamps.
