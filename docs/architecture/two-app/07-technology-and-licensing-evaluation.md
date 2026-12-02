# Technology and Licensing Evaluation

**Status:** Research findings + recommendations. No dependency has been added to the build.
**Research date:** 2026-12-02.

---

## 1. Current licensing reality (VERIFIED-EXISTING)

- `LICENSE` is a **draft proprietary source-available** licence.
- The application links **Qt 6** (Essentials under LGPLv3; some add-ons differ).
- `THIRD_PARTY_NOTICES.md` exists and must be kept accurate.
- The previous audit already identified a conflict between the draft proprietary licence and Qt LGPL obligations. This is a release blocker independent of OneKoma.

**Implication:** every new dependency must be evaluated against the licence the project actually chooses. The two-app split does not solve this; it adds a second executable that must also comply.

## 2. Qt licensing (RESEARCH)

| Qt component | Open-source licence | Consequence |
|---|---|---|
| Qt Core/Gui/Qml/Quick/QuickControls2 (Essentials) | LGPLv3 (also GPL/commercial) | Usable in proprietary apps with LGPL compliance (relinkable libs, notices, source offer for Qt) |
| Qt Widgets | LGPLv3 | Desktop tests/tools only; not Android app |
| **Qt Quick 3D** | **GPLv3 or commercial only** | Cannot be combined with the current proprietary-draft distribution; forces GPLv3 or commercial Qt |
| Qt 3D | LGPLv3 | Deprecated; reported not shipped in Qt 6.8+; not a safe new foundation |
| Qt Shader Tools | LGPLv3 | Usable under LGPL |

**Recommendation:** do not add Qt Quick 3D until the project licence is decided. If KomaPaint remains proprietary, use a custom QRhi/OpenGL/Metal/Vulkan viewport or a permissively licensed renderer. If the project adopts GPLv3, Qt Quick 3D becomes viable. This is ADR-006.

## 3. Candidate dependencies

| Library | Purpose | Licence | Static/dynamic notes | Recommendation |
|---|---|---|---|---|
| SQLite | OneKoma registry | Public domain | Amalgamation; trivial | **Adopt** for OneKoma only |
| meshoptimizer | Mesh simplify/LOD/optimization | MIT | Header/source; attribution | **Adopt** for OneKoma 3D |
| Assimp | 3D import/conversion | BSD-3-Clause | Static allowed; include licence | **Adopt** for OneKoma import, with fidelity reports |
| glTF 2.0 | Runtime asset format | Royalty-free spec | n/a | **Adopt** as canonical |
| Draco | Mesh compression | Apache-2.0 | Optional | Defer |
| xatlas | UV atlas generation | MIT | Optional | Defer |
| Qt Quick 3D | 3D preview/render | GPLv3/commercial | Incompatible with current draft | **Blocked pending ADR-006** |
| RigNet | Auto-rigging research | GPLv3 or commercial | Research code | **Defer**; optional technical assistant only |
| UniRig | Auto-rigging research | Code MIT; checkpoints/data separate terms | Model/runtime heavy | **Defer**; verify every checkpoint licence |
| zlib/minizip/libzip | Package archives | zlib/BSD-style | Choose one | Evaluate for `.pkoma`; Qt has `QZipReader` privately but not a stable public API — decide under ADR-004 |
| Qt SQL (QSQLITE) | SQLite access from Qt | Qt Essentials licensing | Uses system/bundled SQLite | Acceptable; verify deployment |

## 4. Licensing obligations to plan for

- Qt LGPL: dynamic linking or relinkable objects, licence texts, copyright notices, and corresponding-source obligations for Qt modifications (none planned).
- MIT/BSD/Apache: preserve copyright and licence notices in `THIRD_PARTY_NOTICES.md` and an in-app credits screen.
- Public domain SQLite: no licence obligation, but keep provenance.
- If GPLv3 is chosen for OneKoma or KomaPaint: source availability and copyleft apply to the combined work; this must be a deliberate product decision, not a side effect of a 3D module.
- Assets created by users remain theirs. OneKoma must not impose a licence on imported assets; store user-provided licence notes only.

## 5. Build and packaging implications

- OneKoma is a second `qt_add_executable` with its own bundle ID (`app.komapaint.oneKoma` proposed) and installer entries.
- Shared libraries are static by default (consistent with current `src/` modules), avoiding DLL/SO version conflicts between the apps.
- 3D dependencies belong only to OneKoma (and later, a KomaPaint runtime loader if approved), never to KomaPaint's core painting path.
- Android builds must exclude OneKoma, Assimp, meshoptimizer, and any desktop 3D dependency.

## 6. Research sources

- Qt Quick 3D licensing and module docs: https://doc.qt.io/qt-6/qtquick3d-index.html
- Qt 3D deprecation / Qt Quick 3D GPL discussion: https://somcosoftware.com/en/blog/exploring-3d-in-qt
- Qt licensing overview (Essentials LGPL, Quick 3D GPL/commercial): https://www.smallstepsystems.com/using-qt-5-15-and-qt-6-under-lgplv3/
- meshoptimizer (MIT): https://github.com/zeux/meshoptimizer
- Assimp (BSD-3-Clause): https://github.com/assimp/assimp
- glTF 2.0 specification: https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html
- SQLite public domain / WAL: https://www.sqlite.org/ and https://freebsdsoftware.org/blog/sqlite-freebsd-review.html
- RigNet (GPLv3/commercial): https://zhan-xu.github.io/rig-net/
- UniRig (code MIT; checkpoint/data terms vary): https://github.com/VAST-AI-Research/UniRig
- RigAnything (research): https://arxiv.org/html/2502.09615v1