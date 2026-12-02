# ADR-006 — 3D Renderer Choice Is Blocked on the Project Licence Decision

**Status:** Proposed (blocker)
**Context:** KomaPaint and OneKoma need 3D preview/consumption. Qt Quick 3D is the natural Qt technology, but it is licensed **GPLv3 or commercial**, not LGPLv3. Qt Essentials (Core/Gui/Qml/Quick) is LGPLv3. The repository's current `LICENSE` is a draft proprietary source-available licence, already in tension with Qt LGPL obligations.

## Decision

Do not add Qt Quick 3D (or any GPL-only dependency) to either application until the project licence is explicitly decided (ADR-001 context, Phase B legal gate).

Evaluate three paths at that gate:

1. **Remain proprietary/permissively licensed:** use a custom QRhi/OpenGL/Metal/Vulkan viewport or a permissively licensed renderer. Higher effort, preserves licensing intent.
2. **Adopt GPLv3 for the affected application(s):** Qt Quick 3D becomes viable; accept source/copyleft obligations for the combined work.
3. **Commercial Qt licence:** Qt Quick 3D under commercial terms; cost and distribution implications must be accepted by the product owner.

Qt 3D (LGPL) is not a safe alternative: it is deprecated and reported absent from Qt 6.8+ distributions.

## Consequences

- Positive: avoids an accidental licence violation; makes the 3D cost explicit.
- Negative: 3D preview work cannot start until the legal gate; a custom renderer may be expensive.
- Interim: OneKoma 3D inspection/optimization can be designed and prototyped without a real-time renderer (metrics + offline-rendered previews), but shipping UI requires this decision.

## Alternatives rejected

- Assuming Qt Quick 3D is LGPL like Qt Essentials: factually incorrect.
- Ignoring licensing until release: creates a rewrite/blocker at the worst time.