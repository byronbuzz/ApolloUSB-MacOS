# Troubleshooting

Work from the **first failing layer** rather than restarting services and hoping a later symptom disappears.

## Neither board appears in UAD Meter after restart

1. Verify both are plugged into functioning **USB 3 SuperSpeed** ports.
2. Inspect `launchctl print system/local.research.ApolloUSBBoot` and its unified log; original FX3 bootloader PIDs are Twin `2b5a:0001`, OCTO `2b5a:0004`. Their operational PIDs are `0002` and `0006`.
3. Check `kmutil showloaded | grep -E 'UADUSBProvider|UAD2System'` and any approval notice. An installed kext is not necessarily *loaded*.
4. The bootstrap checks exact firmware hashes and deliberately makes one RAM-entry attempt per USB attachment. A partial failure should not prompt uncontrolled repeat uploads.
5. Confirm actual IOKit registration status and compatible source files before making changes.

## Both DSP devices appear but plug-ins cannot allocate

Registration and allocation are distinct. Check provider transport state, the **first** failure transition and board-specific DSP state. Historical 0.5.6 had the OCTO registered but allocation error-disabled after transport entered state 3. Do not interpret the subsequent 232 rejected submissions as 232 independent USB failures. A failed transport may produce an invalid-looking authorisation response without changed UA entitlements. Genuine licensing/authorisation remains UA's responsibility; do not bypass it.

## Console does not see Twin / starts wrong Mixer Engine

The stock UA Mixer Engine's supported-model list excludes this USB Twin. ApolloUSB-MacOS v0.5.8 stages a pinned modified copy, while preserving the genuine installed vendor binary. Check that the Aqua launch agent runs in the current login session, the prepared engine owns **TCP 4710**, and Console connects. Boot/login ordering and the original stock agent can otherwise race. Avoid hard-coded user account paths; package-managed agent should discover the current account.

## Device appears as “Universal Audio Thunderbolt” / “PCI Device”

Expected cosmetic inheritance from UA's original macOS audio infrastructure, not evidence of a Thunderbolt transport. The actual hardware is USB 3. No change is needed to make sound work.

## Logic sample-rate mismatch or silence

Correlate **Core Audio nominal rate, Console rate/source/lock, physical Twin clock and USB sample-position progression** at the time of failure. Do not infer that a raw hardware frequency field (e.g. historical 48,025 Hz) is proof of audible clock drift: the measured callbacks and external clock can disagree with that estimate while remaining locked.

Separate cases:
- Project requests 44.1 kHz while OctoPre/ADAT remains near 48 kHz → real external-clock unlock until clock sources agree.
- Late USB isochronous submission (`kIOReturnIsoTooOld`) → a scheduling problem; 0.5.7 recovered one physical event without losing transport progression.
- Core Audio re-anchors an 8,192-frame ring timeline → examine audio-engine pause/resume and first post-resume timestamps, not an assumed ApolloBridge wrap-count bug.
- Slow 160-byte mixer-status USB read (~500 ms) → 0.4.14 separated polling from native status queries; don't reintroduce synchronous read into Console's critical path.
- A 48 kHz overload reported for `com.p5sys.jump.audio.driver_v001` belongs to Jump Desktop virtual audio, **not** the 44.1 kHz Twin.

## Analog routing silent after stream reopen

On the reference Twin, same-rate capture close/reopen at 44.1 kHz preserved Sphere L22 returns (correlations 0.986 L / 0.980 R). If a different machine fails, compare physical audio and mixer readback before and after the exact close, then examine USB Interface 3 alternate-zero behaviour. Open Apollo's documented routing loss occurred on Solo USB and does not prove our Twin shares the same failure.

## Safe evidence capture

Record times, loaded provider UUID, macOS/UA versions, hardware PIDs, transport/clock readbacks and errors. Remove usernames, serials, authorised plug-in payloads and account references before publishing. Report the first failing operation, not only accumulated downstream errors.

## Restore

See [INSTALL](INSTALL.md) for the package-managed rollback and Apple's kernel approval/restart process. Do not delete installed UA frameworks, Logic projects, AU components, UA Connect or UADx. If kext activation blocks normal boot, use Safe Mode/Recovery and the preserved vendor bundle.
