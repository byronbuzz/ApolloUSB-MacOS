# Verified status and known limitations — 0.5.8

**Only the reference configuration is verified:** Mac mini M4 (Mac16,10), macOS 26.3 build 25D125; UAD2System 12.0.0 build 464; Mixer Engine and Meter 11.9.0; Console 1.3.2 build 1173; Twin USB DUO and USB Satellite OCTO.

## Confirmed on physical hardware
- Independent volatile firmware load after cold boot and hot reconnect.
- UA manager registering both boards and 2 + 8 physical DSPs.
- Original hardware-authorised UAD-2 Distressor / Teletronix LA-2A Legacy / other native DSP sessions; load, process, parameter response and resource release.
- Original Console controls, Sphere/L22 mic monitor routes, phantom/gain, headphone cues, virtual channels and monitor mute.
- Core Audio duplex at 44.1/48 kHz. 0.5.8 delivered 26,544,640 frames in a 10-minute 44.1 kHz run with **zero buffer/timestamp errors**, 601 virtual signal checks and 115 physical locked clock samples.
- Normal same-rate close/reopen preserved real analog input-to-monitor returns (L correlation 0.986, R 0.980) and unchanged Console settings.
- 0.5.7 recovered a real late USB submission and subsequently ran for an hour with advancing USB completions and callback timestamps. 0.5.8 passed the captured recovery offline; no late submission appeared during its ten-minute trial.
- Native UA DSP allocator previously processed 19 concurrent authorised plug-in instances distributed across Twin and OCTO.

## Known limitations / unverified
- Audio *audibility* through the rare late USB recovery has not been independently confirmed; one verified hour had muted MON outputs.
- Other Mac models, CPUs, macOS versions and future UA releases are not certified.
- Broad 88.2, 96, 176.4 and 192 kHz production workflows and rapid reopens need separate verification.
- Physical line outputs 3/4 and all Console operations have not been exhaustively tested.
- Hardware surprise removal under full active audio + DSP load deserves a controlled test.
- No public signing/notarisation; Apple Silicon research kext configuration requires conscious security-policy changes.
- The official UA software and original Windows FX3 images are prerequisites, not redistributed assets.
- Other Apollo USB models (including Twin X) and non-OCTO satellites are not implied by the two-device implementation.

## Regressions already investigated
- A genuine 0.5.6 OCTO transport failure disabled allocation; allocation, authorised LA-2A processing and resource return worked again in 0.5.7 and 0.5.8.
- A 503 ms mixer-status read previously blocked UA inventory queries; 0.4.14 separated hardware polling and the native query path.
- A 48 kHz Core Audio overload during a 44.1 kHz Logic test was attributed to the **Jump Desktop virtual audio device**, not the physical Twin.
- Open Apollo's alternate-zero routing-loss report was tested against the Twin's normal same-rate reopen: the 0.5.8 physical analog route remained live.
- ApolloBridge's missed ring wrap mechanism is distinct from our completed-USB-frame accounting.

## Evidence and privacy

The original research workspace retains substantial private captures/logs. This repository intentionally contains only summarised findings, source and non-sensitive manifests. Do not request publication of UA command payloads, account/device authorisation blobs or users' DAW projects.

A practical success criterion is *normal* Console and Logic use without manual firmware preparation, loss of clock lock or recurrent audible interruptions. Short dedicated test sessions should default to **10 minutes** unless a specific incident demands longer.
