# Contributing

Contributions should improve evidence-backed correctness, native interoperability, packaging portability or clear documentation—not introduce new infrastructure without a demonstrated gap.

1. Start from an issue describing **the observed symptom**, hardware, macOS and exact UA build. Include first-failure time and sanitised logs where possible.
2. Identify the smallest relevant subsystem in [ARCHITECTURE](ARCHITECTURE.md); reproduce using existing test fixtures or a bounded read-only diagnostic first.
3. Make a narrow change and show what would fail without it. “No change required” is an acceptable investigation outcome.
4. Run relevant host tests; for kernel changes provide ABI/link checks and a controlled activation/rollback plan. Do **not** assume an offline synthetic replay establishes real-time audio reliability.
5. Use `docs/TESTING.md` for acceptance, and do not silently broaden the supported Mac/UA versions.
6. Do not commit official UA files, licence/auth records, firmware blobs, Windows captures, user projects, serial numbers, private paths or device identities. Use synthetic fixtures or hashes where appropriate.
7. Keep driver development and packaging changes reviewable and separate when possible.

See [AGENTS.md](../AGENTS.md) for project guardrails. Public release licensing has not yet been selected; do not assume a project-wide permission to reuse or redistribute source or patched vendor binaries.
