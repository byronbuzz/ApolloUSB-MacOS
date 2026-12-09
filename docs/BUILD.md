# Developer build guide

This project is intentionally **two layers**: (1) the released, unsigned, *already-built* ApolloUSB-MacOS v0.5.8 that patches verified UA originals **on a target Mac**, and (2) reproduction of the underlying ARM64e kernel provider and installer from original source and pinned local vendor inputs. Installing ApolloUSB-MacOS v0.5.8 does **not** require compiling a kernel extension.

## Checkout and layout

```sh
git clone https://github.com/byronbuzz/ApolloUSB-MacOS.git
cd ApolloUSB-MacOS
```

- `native-provider/*.cpp,*.c,*.h,*.hpp,*.inc`: USB device model, DSP queues, isochronous audio, mixer, native client and tests.
- `native-provider/startup/`: FX3 volatile RAM loader source, launchd job and original-image parser.
- `native-provider/research/`: pinned UA binary compatibility/patching routines; read `stage_twin_mixer.py` before any update.
- `native-provider/packaging/`: ApolloUSB-MacOS v0.5.8 generator, shared installation logic, release manifest and offline validator.
- `native-provider/link-test/`: kernel collection ABI/link checker.
- `native-provider/deployment/`: selected original reference build/verifier utilities.
- `releases/0.5.8/`: independently installable ApolloUSB-MacOS v0.5.8. 

## Prerequisites to *compile the provider*

A suitably configured Apple Silicon Mac, Xcode/Command Line Tools and the correct macOS SDK and Kernel Debug Kit for the pinned kernel collection; installed official UA UAD-2 12.0.0 build 464, original pinned `UAD2System.kext`, reference M4 boot collection, and legally obtained original Windows `ApolloTwin.bin` and `Satellite.bin`. Some offline tests additionally use retained **private/sanitised test fixtures** from the development workspace. Those proprietary captures are *not part of this repository*.

The kernel provider binds to exact UA private ABI classes and memory layouts, so simply recompiling against a newer SDK or UA version is unsafe. The `Makefile` and `deployment/rebuild-local.sh` describe the native build and validation commands, but **do not claim that an arbitrary clean Mac has the pinned KDK/boot collection and private regression fixtures**.

### Compile and verify

After supplying required originals and the recorded developer test fixtures in the documented paths, inspect:

```sh
cd native-provider
make check
make check-link
make stage
```

These compile host-regression tests with sanitizers, check ABI expectations, verify original vendor hashes and try the offline kernel collection linker. **`make stage` produces research artifacts; it does not install a live driver**.

## Reproduce the two-package release

`native-provider/packaging/build.py` represents the pinned **release-authoring** path. It is separate from ApolloUSB-MacOS v0.5.8's runtime patcher and requires the prebuilt 0.5.8 provider archive and bootstrap executable, valid vendor originals and prepared reference Mixer Engine. The packaging manifest pins their expected hashes. It is not a standalone SDK installer.

With the complete pinned reference inputs available, the original production commands are:

```sh
python3 native-provider/packaging/build.py
python3 native-provider/packaging/validate.py
(cd releases/0.5.8 && shasum -a 256 -c SHA256SUMS)
```

**Reproducibility caveat:** this historical release-authoring script also requests original source commit `c4b3315a98d0384997fc0974b6f69053b40abf6c` through `git show` as a patch provenance check. The clean publication history deliberately does not include the unreviewed development history. Therefore *building a fresh, byte-identical 0.5.8 installer solely from a clean checkout is not yet independently demonstrated*. The distributed ApolloUSB-MacOS v0.5.8 still contains its complete pinned on-target patch and installation payload; it is not dependent on that developer checkout. Do not remove this provenance check silently to make a build appear successful.

This documented gap should be closed with a narrowly scoped source-only validation mechanism in a subsequent reviewed release; it does not justify copying private source history, UA originals, captures or authorisation material into Git.

## Source review and updating the pinned release

To support a new macOS/UA version: capture the genuine reference behaviour, identify ABI/layout changes, add narrow tested patches, verify unit/kernel link/real hardware behaviour and create a **new** manifest/version. Never apply a 0.5.8 patch to unknown binaries by searching for vaguely similar instructions.

For independent installation, use [INSTALL](INSTALL.md). For existing evidence, see [STATUS](STATUS.md). For failure analysis, see [TROUBLESHOOTING](TROUBLESHOOTING.md).
