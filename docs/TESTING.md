# Verification matrix

Tests are observational unless specifically marked as changing hardware state. **Never run disruptive fault injection during a production session.** Default sustained checks are approximately ten minutes.

| Layer | Minimal evidence |
|---|---|
| Package | B contains no official UA binaries/firmware; manifest and SHA-256 checked |
| Patching | Every source binary hash matches; locally patched output matches pinned A reference identity |
| Installation | Correct permissions, configuration, launchd jobs, restoration files; no development workspace paths |
| Kernel | `kmutil showloaded` shows expected provider UUID and genuine UA system bundle |
| USB | Cold/hotplug FX3 bootloader → operational PID; 5 Gbps link |
| DSP | Genuine Twin (2)/OCTO (8) discovery; authorised original UAD-2 allocation, processing and complete release |
| Console | Original Console sees Twin, mixer takes port 4710; monitor, mic and headphone controls |
| Audio | Core Audio endpoint, correct current rate/source/lock, duplex transfer, real virtual or analog loopback |
| Reopen | Same-rate stop/reopen keeps physical routing and mixer state |
| Late USB failure | If it occurs naturally, record first refusal, controller/target frame, outstanding slots, drain, recovery and continued callback/clock progress |
| Restoration | Vendor kext and stock login policy can be recovered; ordinary UA environment preserved |

## 0.5.8 empirical reference

The 44.1 kHz ten-minute run completed **26,544,640 frames**, zero buffer/timestamp errors, **601/601** VIRTUAL 1 signal windows and **115** locked physical-clock readbacks at 44,100 Hz. LA-2A Legacy processing on the OCTO ran during Twin playback, and DSP resource counters returned to baseline after release. Both L22 analog inputs remained audible in their respective monitor returns after normal same-rate reopen.

These results do **not** certify uninterrupted audible output during a rare late-transfer recovery. That physical recovery was observed in the 0.5.7 reference hour, but monitor outputs were muted.

## Source-only testing

- Host regression tests live in `native-provider/test_*.cpp`/`.c` and `native-provider/Makefile`.
- The actual ApolloUSB-MacOS v0.5.8 `native-provider/packaging/validate.py` performs sandboxed offline package expansion and installed-component equivalence where the required original reference inputs are present.
- The local clean-builder requires pinned UA input images and SDK/KDK/boot-collection resources; do not confuse a successful host sanitizer with a loaded, approved kernel driver.
- No test should alter UA Connect, UADx, Logic projects or installed Audio Units.

For source provenance and publication exclusions, see [PROVENANCE](PROVENANCE.md).
