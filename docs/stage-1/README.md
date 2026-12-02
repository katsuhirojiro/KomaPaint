# Stage 1: offline evidence and release safety

This is an operational foundation, **not release qualification**. Stage definition: [K01](../audit/02-komapaint-roadmap.md#k01--reproducible-evidence-and-release-safety); the older roadmap's S1 refers to the different OneKoma phase. KomaPaint remains independently usable on Windows, macOS and Android. No cloud service is introduced or required to use this process. Existing hosted CI is optional supplemental evidence, not a local-build prerequisite. Installing a toolchain or transferring an artifact may require a network unless done from offline media; after prerequisites are available these instructions work offline.

## Documents

- [Evidence recorder and local build commands](evidence-and-builds.md): collect logs, exact Git source state, declared toolchain, per-case results, skip reasons and artifact SHA-256.
- [Platform matrix and hands-on checks](platform-verification.md): concrete Windows/Android instructions and macOS evidence requirements without asking the owner to obtain a Mac.
- [Resource measurements and fault testing](resource-safety.md): tiered, non-destructive measurement protocol; no new creative limits.
- [Workflow assessment, release gaps and status](release-register.md): actual CI scope, release gates, owners, unresolved blockers and current evidence.

## Truth rules

Evidence levels: source inspection → compilation → automated unit tests → integration → package/deploy → emulator/simulator → physical device → manual artist workflow → release qualification. They are **separate categories**, not an automatic promotion ladder. A packaged smoke is a narrow integration test, not broad artist or stylus coverage; an emulator pass is not a physical tablet pass. Record `passed`, `failed`, `skipped` and `not-run` for each named scenario. A successful command with no test report means command success only; it is not evidence that any particular test ran. A release claim needs exact revision, environment, artifact hashes, executed-case reports, manual records and signed-off blocker decisions. Do not report unavailable results as skipped unless there was an actual skip; if no run was attempted use `not-run`.

**Current gate:** Stage 1's tooling and procedures are provided, but the full exit gate is not satisfied: current-revision physical Windows/Android checks and cross-platform measurements are uncollected, macOS physical tester remains needed before release, and the Android SAF destination-truncation data-loss risk remains unresolved and unqualified. The latter belongs to Stage 2; Stage 1 records it as a release blocker and does not implement a persistence fix. Do not market or release as qualified based on the current evidence.
