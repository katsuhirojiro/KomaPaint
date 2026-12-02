# Resource measurement and non-destructive failure protocol

The following is a **measurement plan**, not current performance proof or a product restriction. R1 ≈ 4 GB installed RAM Android/tablet, R2 ≈ 8 GB mainstream laptop/tablet, R3 ≥ 16 GB workstation; record actual available RAM, OS, CPU/GPU, storage/free space, thermal/power mode, display/refresh, input driver, commit, build type, workload/seed and sample count. Devices may vary within tiers. Never enforce these tiers as creative caps; no work, undo history or user data may be silently discarded under pressure.

## Repeatable baseline scenarios

Use newly created disposable files only, save/verify backups first, airplane/offline mode where appropriate, and do not fill a real system drive. Three repeats minimum for exploratory baselines; record each number plus median and range, and use more samples/percentiles for future approved targets. Thresholds are a lead decision, not invented in this stage. Record failed/incomplete attempts, pressure and thermal throttling rather than excluding them silently.

| Measure | Procedure | Record / limitation |
|---|---|---|
| Startup | launch extracted Windows package or Android APK after idle; time from launch to usable blank UI; distinguish cold and warm | wall seconds, repeats, device, cache state; manual stopwatch is coarse |
| Memory | sample before launch, idle, after workload, after close | Windows Task Manager/Process Explorer working set or `Get-Process`; Android `adb shell dumpsys meminfo app.komapaint.koma` PSS/RSS; macOS Activity Monitor or `vmmap`; specify metric and peak method; samples can miss spikes |
| Open/save | use a controlled disposable `.koma` fixture of recorded byte size and SHA-256; time open and save-as to a new filename, close/reopen and compare artwork | median/range, input/output hashes, storage/provider and errors; writer currently buffers payload; no power-loss safety implied |
| Canvas rendering | pan/zoom same multilayer test image and record frame responsiveness; run `bench_compositing` / `bench_viewport` if built | p50/p95/p99 where tool emits them; benchmark CPU micro-workload is not user-perceived frame time |
| Brush response | use `bench_brush` to measure CPU stroke workload; on physical pen repeat scripted stroke at documented zoom and pressure | benchmark timing plus visible lag/pen feel; input-to-photon requires a high-speed camera/instrumented measurement, not a stopwatch or engine CPU number |
| Large document | progressively increase fixture complexity appropriate to device without choosing a hard cap; record document/layer/tile dimensions, memory and save/reopen | stop at safe resource pressure; keep verified prior copy, do not delete work; a test workload is not a maximum supported size |
| Allocation failures | run existing `TestHistoryAllocationFailure`, `TestTileAllocationFailure`, `TestDocumentMemoryBudget` and relevant import fault tests on supported desktop builds | record exact test names and assertions; controlled fault injection is not proof of actual OS out-of-memory safety |
| Disk full | only use a disposable isolated quota/loop volume or provider simulator created by a qualified tester; seed verified original and copies, simulate full at writes, reopen original and staging | record original and after hashes, error and recovery; do not fill system/NAS volume or overwrite real artwork; SAF tests require provider-specific setup |

Benchmarks can be run offline using `bench/README.md`, but full project CMake configuration still requires Qt even though these workloads are Qt-free; the manual compiler example there is an alternative. Existing benchmark loops are smoke tests and do not impose stable time gates on noisy CI. Record every benchmark executable that ran, even if other executables are missing or not run.

## Failure and recovery safety

Before each fault: use temporary test data, confirm a separately stored verified backup, document provider behavior, record free space and expected outcome. After: capture failure status and user-visible warning; hash originals and outputs, restart and inspect recovery. If an operation cannot safely maintain both old and new versions on the provider, do not assert atomicity. Android's current content URI save path opens destination with truncate, so no destructive failure drill on irreplaceable files. Fixing that path is Stage 2. Stop and escalate any suspected silent loss; don't run unsafe stress tests on a user's real artwork. No Stage 1 code introduces deletion of artwork or undo.
