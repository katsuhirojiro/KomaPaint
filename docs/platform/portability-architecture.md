# Portability architecture

## Shape of the port

KomaPaint keeps one Qt Quick shell, one document format and one painting
engine. Platform differences are pushed to a small number of edges:

```
QML (one UI)
   │
KomaPaintApp (lifecycle, QML boot, Finder/desktop open events)
   │
WorkspaceState (documents, recovery, session) ─── PlatformFileAccess
   │                                              ├─ plain paths / file://
BrushStudioModel / SubToolLibrary                 ├─ content:// materialize
   │                                              └─ content:// publish
core/canvas/drawing/layers/history (no platform branches)
```

The rules are:

1. **Document identity is the location the user chose.** On Android that is the
   SAF `content://` URI, not the cache copy used for decoding. This is what
   makes Save return to the same provider document and session restore possible.
2. **Never run `QFileInfo` or `QSaveFile` on a `content://` URI.** `QFileInfo`
   would turn it into a meaningless local path, and SAF has no atomic replace.
   Save serializes a complete `.koma` in a `QTemporaryDir`, then publishes it.
3. **Reads may stage, writes may stage, but errors must be explicit.** A
   provider failure becomes a user-facing message; KomaPaint does not silently
   fall back to a different document.
4. **No remote schemes.** `normalizedPath()` returns empty for `http`, cloud
   and other remote schemes, preserving the no-network/no-account rule.
5. **Core code stays platform-free.** `src/canvas`, `src/drawing`, `src/layers`,
   `src/history`, `src/color`, `src/transform` contain no Android/macOS
   branches and do not know about file pickers.

## Adapter inventory

| File | Responsibility | Platforms |
| --- | --- | --- |
| `src/app/PlatformFileAccess.h/.cpp` | Normalize plain paths, `file://` and `content://`; materialize SAF reads into the cache; publish staged saves; read Android provider display name/MIME; take persistable URI grants. | All; JNI section is Android-only |
| `src/app/WorkspaceState.cpp` | Apply the file boundary to open/save/import/drop/recovery; keep SAF URI identity; commit work on background. | All |
| `src/app/KomaPaintApp.cpp/.h` | `QGuiApplication` boot; `QEvent::FileOpen` (macOS Finder); `applicationStateChanged` lifecycle hook; portable in-app smoke verification. | All; Finder path is macOS-specific |
| `src/core/ApplicationConfig.h/.cpp` | Expose platform facts (`isWindows`, `isMacOS`, `isAndroid`, `isLinux`, `isMobile`, `compactUi`) to QML. These are layout/diagnostic facts, not graphics-backend selectors. | All |
| `src/canvas/MemoryAvailability.cpp` | Ask the OS about available memory before large allocations. | Windows / macOS / Linux+Android |
| `apps/desktop/main.cpp` | Thin `QGuiApplication` entry point; headless `--associate` remains Windows-only. | Desktop; Android reuses the same entry point |
| `ui/workspaces/MainWindow.qml` | Full desktop shell at wide widths; compact shell with command menu and collapsed docks when `width < 900` or on mobile. | All |
| `ui/components/MainToolbar.qml` | Compact-only command menu (File, Panels, Fit/Actual) in addition to the desktop menu band. | All |
| `packaging/android/` | Manifest, SAF-only intent model, no network/storage permissions, app label and debug packaging source. | Android |
| `packaging/macos/Info.plist.in` | Bundle identity, minimum macOS version, `.koma` document type and exported UTI. | macOS |
| `.github/workflows/platform-builds.yml` | macOS arm64/x86_64 build + package + smoke; Android arm64 package; optional x86_64 emulator smoke. | macOS / Android |

## File-flow detail

### Open

1. QML `FileDialog` returns a URL string.
2. `FileAccess::normalizedPath()` keeps Windows drive/UNC paths untouched,
   decodes `file://`, and keeps `content://` fully encoded.
3. For `content://`, `FileAccess::preserveAccess()` asks Android to keep the
   read grant across restarts.
4. `openPath()` classifies by the provider display name (`OpenableColumns.DISPLAY_NAME`)
   and, as a fallback, by MIME type. The provider name is queried through JNI
   because a SAF URI often contains a numeric document id rather than the
   filename.
5. `openFromPath()` copies the bytes into `CacheLocation/saf-read/<uuid>.<ext>`
   and opens that local copy. The tab stores the original URI.
6. Image imports go through `ImageImportService` using the same staged copy;
   the displayed layer/title name is the provider name, never the UUID.

### Save

1. `saveToPath()` refuses to save during a live stroke.
2. A local path is saved with the existing atomic `DocumentFile::save`.
3. A `content://` target is serialized into `QTemporaryDir/project.koma` first.
4. Only after serialization succeeds is the staged file streamed into the
   provider document with `QIODevice::WriteOnly | QIODevice::Truncate`.
5. The workspace then keeps the URI, re-reads its digest for recovery, and
   keeps the tab's title based on the provider name.

The Android path is **not** presented as atomic replacement: a provider can
fail after truncation. That limitation is explicit in the save code and in the
matrix.

## Lifecycle

`KomaPaintApp` connects `QGuiApplication::applicationStateChanged`. On
`ApplicationInactive` or `ApplicationSuspended` it calls
`WorkspaceState::prepareForBackground()`, which:

* commits an in-flight stroke so already-delivered samples remain artwork;
* writes recovery snapshots if the recovery lock is held;
* saves the session (open tabs, per-project view, window layout).

Failures only produce warnings; they never mutate or discard the authoritative
document. A normal shutdown still uses `finishShutdown()`.

## Qt version

CMake requires Qt **6.5 or newer**. CI pins **6.8.3**, the same version as the
existing Windows job, because that is the tested build environment and because
Android document-picker and content-URI behaviour must be exercised against a
known Qt. There is no Qt-driven engine fork or backend-selection UI; Qt Quick's
RHI chooses Metal on macOS and OpenGL/Vulkan through Android's platform
integration.

## What is deliberately not here

* no accounts, cloud sync, network access or telemetry;
* no separate Vulkan/OpenGL/Metal builds;
* no user-visible renderer selector;
* no Android file association or VIEW-intent claim;
* no invented app icon or universal macOS claim;
* no silent image downscaling or device-specific pixel limits.
