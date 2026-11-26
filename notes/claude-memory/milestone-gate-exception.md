---
name: milestone-gate-exception
description: Cumadh — user allows starting the next milestone when only hands-on hardware checks remain open
metadata:
  node_type: memory
  type: feedback
  originSessionId: c790e5c8-2350-44f5-b238-a1e7964a467c
  modified: 2026-09-29T20:54:22.901Z
---

When a Cumadh milestone's remaining acceptance items need hardware only the user has (a real Mac, a Wacom pen, a Mudbox side-by-side feel check), the user has twice said to start the next milestone anyway (M0→M1 on 2026-09-27, M1→M2 on 2026-09-29).

**Why:** the gaps are missing hardware, not missing code; the user batches hands-on checks and doesn't want overnight work blocked on them.

**How to apply:** start the next milestone on its own branch stacked on the previous one, record the exception in docs/STATUS.md, never merge to main without the user. Still ask if an unverified item is a code gap rather than a hardware check. Related: [[cumadh-project-setup]]
