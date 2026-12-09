---
name: Bug report
about: Report a reproducible USB, DSP, Console, install or audio problem; no proprietary captures
title: '[Bug] '
labels: bug
assignees: []
---

## First observed failure

Which layer failed first (bootloader, UA registration, DSP allocation, Console, clock, Core Audio, audio output)? Include the **first error** and exact timestamp.

## Environment

- Mac model and macOS exact build:
- UA UAD2System, Mixer Engine, Meter and Console versions:
- Provider version / loaded UUID:
- USB device type(s) and SuperSpeed link:
- Rate and clock source:

## Reproduction

1. 
2. 
3. 

**Expected:**

**Actual:**

## Evidence, carefully sanitised

Attach small relevant excerpts with timestamps. **Never publish** personal home paths, serials/hardware IDs, account or authorisation data, UA firmware/DSP program bytes, full USB captures, private recordings or Logic project files.

## Recovery and severity

- Does Core Audio still progress?
- Does Meter show registration and allocation enabled?
- Does ordinary close/reopen resolve it?
- Did a firmware reload, restart or physical replug become necessary?

## Already completed checks

List them so maintainers don't repeat unnecessary disruptive tests. Do not disable protections or unplug hardware under a production project solely for an issue.