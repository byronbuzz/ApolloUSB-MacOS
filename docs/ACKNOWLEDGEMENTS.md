# Acknowledgements and research credits

ApolloUSB-MacOS grew out of independent experimentation with real Apollo Twin USB DUO and UAD-2 Satellite USB OCTO hardware, comparison against the functioning Windows UA driver, and extensive investigation of the genuine macOS UAD-2 software stack.

We gratefully acknowledge the people, projects, documentation and tools below. **Research credit does not imply their authors contributed code to this repository, tested our Mac build, or endorse this project.** The runtime USB provider and packaging solution were developed for this project; the linked projects represent relevant independent work and reference material.

## Independent Apollo projects — special thanks

### [Open Apollo](https://github.com/rolotrealanis98/open-apollo)

Special thanks to [@rolotrealanis98](https://github.com/rolotrealanis98) and the Open Apollo contributors for making substantial Linux Apollo reverse-engineering research openly available. Its USB hardware documentation, Windows-driver-derived register/request maps, DSP boot and command observations, mixer and routing analysis, and practical endpoint/initialisation pitfalls were valuable comparisons for our independent macOS implementation.

Particular reports worth crediting:

- [Apollo Twin USB DUO hardware report — @pjeide](https://github.com/rolotrealanis98/open-apollo/issues/69): SuperSpeed USB requirements, channel/alternate-setting layouts, genuine Twin-specific startup behaviour, and Linux-specific routing observations.
- [Cold vs warm DSP initialisation — @DanielFrankDK](https://github.com/rolotrealanis98/open-apollo/issues/62): concrete USB initialisation failures immediately after firmware loading.
- [Twin DUO cold-start follow-up — @pjeide](https://github.com/rolotrealanis98/open-apollo/issues/62#issuecomment-5413888101): reported that successful USB acknowledgements did not always establish a working plug-in chain, and compared early versus later startup.
- [Independent Twin USB playback/capture investigations](https://github.com/rolotrealanis98/open-apollo/issues/69#issuecomment-5861338465): further real-hardware community findings.

Open Apollo's demonstrated Linux issues are not automatically defects in this project. For example, we specifically tested analog routing across a normal Twin stop/reopen rather than assuming a Solo USB teardown issue applied unchanged.

### [ApolloBridge](https://github.com/euwars/apollobridge)

Thanks to [@euwars](https://github.com/euwars) for the macOS Twin X **Thunderbolt/PCIe** driver project and readable [porting notes](https://github.com/euwars/apollobridge/blob/main/PORTING-NOTES.md). Its hardware start sequencing, Core Audio/AudioDriverKit integration work and investigation of DMA sample-position / timestamp glitches helped us challenge our own timing hypotheses.

ApolloBridge uses a **different physical bus and driver architecture**. Its 8,192-frame wrap-count problem was an especially useful comparison, but did not establish an identical bug in our USB implementation. We did not transplant its PCIe driver as the solution.

## Research, diagnostic and platform tooling

- [USBPcap — Tomasz Moń / desowin](https://github.com/desowin/usbpcap): enabled recording Windows-side USB transfers from our actual Twin/OCTO hardware for protocol, command, startup and lifecycle comparisons.
- [Wireshark](https://www.wireshark.org/): interpretation and analysis of USB captures.
- [Ghidra — NSA Research Directorate](https://github.com/NationalSecurityAgency/ghidra): disassembly and decompilation of relevant native and Windows driver interfaces during interoperability research.
- [Apple Developer documentation](https://developer.apple.com/documentation/): IOKit, USB host, Core Audio, kernel-extension activation and macOS audio-development reference material. Apple's [AudioDriverKit example](https://developer.apple.com/documentation/AudioDriverKit/creating-an-audio-device-driver) was useful for cross-checking audio timing principles, not a claim that this project is an AudioDriverKit reimplementation.
- [OpenAI Codex](https://github.com/openai/codex): AI-assisted source analysis, implementation, test development and packaging carried out under human engineering direction and real-hardware verification.

## Universal Audio

The original [Universal Audio](https://www.uaudio.com/) hardware, UAD-2 DSP ecosystem, software applications, device manager, allocator, plug-in formats and original FX3 firmware are indispensable to this work. Users must obtain the required authentic components themselves; **none are bundled in this public project**.

This is **not an official UA project**; Universal Audio and the other credited organisations/maintainers have not been represented as sponsors, collaborators or endorsers.

## Source, licences and attribution

This repository publishes its own source plus documented interoperability findings, not copies of Open Apollo's GPL-licensed implementation, ApolloBridge's code, or official UA binaries. If any future contribution reuses third-party implementation code, preserve its licence and copyright notices and assess compatibility **before** merging. See [source provenance](PROVENANCE.md) and [licensing status](LEGAL.md).

Thank you to the broader Apollo, Linux audio and macOS developer communities for reporting concrete hardware behaviour and publishing reproducible findings.
