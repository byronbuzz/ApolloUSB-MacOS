# Known source-reproduction limitation

The 0.5.8 ApolloUSB-MacOS v0.5.8 binary was produced and offline-verified on the reference Mac. The public source snapshot deliberately excludes the private development Git history and proprietary UA inputs; an independently cloned repository has not yet been used to reproduce the archive byte-for-byte.

**Privacy-only publication adjustment:** the public `native-provider/packaging/validate.py` replaces a hard-coded developer-home sentinel with a general `/Users/` detection. The 0.5.8 historical manifest records the original test-source hash, so this publication file is not byte-identical to that archived test. It does not change the already-built ApolloUSB-MacOS v0.5.8 or installed provider. A future release should regenerate its manifest against the reviewed source and independently demonstrate the complete release-authoring pipeline.

For practical installation, use [INSTALL](INSTALL.md) and the published ApolloUSB-MacOS v0.5.8. For source work, use [BUILD](BUILD.md) and supply the exact authenticated UA and Apple developer inputs. Never bypass source checks merely to claim success.
