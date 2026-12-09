# Security and responsible handling

This is unofficial **kernel-level research software**. Running it may require Reduced Security, enabled third-party kernel extensions and **disabled SIP**, weakening the protections of a normal Mac. Users accepting these conditions should understand that a faulty or malicious kext can affect the entire OS. Do not represent these approvals as equivalent to official UA support.

- ApolloUSB-MacOS v0.5.8 does **not** redistribute UA applications, firmware, drivers or protected DSP program bytes. It only works with verified authentic user-supplied files.
- No UAD authorisation bypass, fake hardware entitlements, licence keys or modifications to UA Connect/UADx.
- No permanent device flash/EEPROM modifications. Only original FX3 volatile RAM images.
- Patching must reject unknown vendor binaries; support is fixed to the exact audited release.
- Packages should retain recovery originals and check installed outputs before declaring success.
- Avoid publishing device serials, hardware authorisation traces, raw proprietary USB packet captures, personal home paths, session/project files, tokens and credentials.
- The ApolloUSB-MacOS v0.5.8 installer is currently unsigned and unnotarised; verify its published SHA-256 and review the installer source before execution.
- Proprietary material is excluded from **Git history as well as the current tree**. Do not commit and subsequently delete sensitive material; use a clean publication history.
- Security problems should be reported privately to the repository owner until a safe reproduction is available.

**This repository is unaffiliated with Universal Audio.** No assurance is made that its modifications are permitted under every jurisdiction or UA agreement. A separate legal review should precede wider software distribution.
