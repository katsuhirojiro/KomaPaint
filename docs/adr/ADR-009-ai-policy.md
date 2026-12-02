# ADR-009 — AI Policy for KomaPaint and OneKoma

**Status:** Accepted (product-owner decision, 2026-12-02)
**Context:** KomaPaint is for artists who do not want AI involved in making artwork. OneKoma may consider AI for non-artistic technical tasks, but deterministic methods are preferred and AI must not become mandatory or cloud-dependent.

## Decision

**KomaPaint:** no generative AI, no AI image generation, no AI-assisted drawing/painting, no AI-generated artistic content, no AI participation in artistic creation. No exceptions in the creative path.

**OneKoma:** AI may be evaluated only for non-artistic technical tasks (e.g. technical 3D asset analysis/optimization, identifying unnecessary technical complexity). Requirements:

- Deterministic, inspectable algorithms are preferred and are the default.
- AI is optional, off by default unless the user enables a specific technical feature, and never required for a workflow.
- No cloud dependency; any model must run locally and be explicitly installed.
- No generative artwork features and no backdoor into KomaPaint.
- Model/checkpoint licences must be reviewed individually; research code licences (e.g. GPL) do not automatically permit proprietary distribution.
- Outputs are presented as technical suggestions with measurable evidence, not artistic decisions.

## Consequences

- Auto-rigging research (RigNet/UniRig/RigAnything) is deferred and, if ever proposed, must pass this policy, licensing review, and a separate feasibility gate.
- Marketing and documentation must not imply AI involvement in KomaPaint artwork.
- Any future "smart" feature must state whether it is deterministic or model-based and how to disable it.

## Alternatives rejected

- Generative fill/in-between/colourisation in KomaPaint: violates product identity.
- Mandatory cloud AI services: violates offline/no-account requirements.
- Hidden model-based assistance: violates inspectability and artist control.