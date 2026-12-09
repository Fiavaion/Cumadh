# Fix requests

Requests from other projects' sessions (the fix-loop skill). Newest first. The requester keeps
the full text of each request in its own record.

| ID | From | Date | Title | Status |
|---|---|---|---|---|
| C-005 | FiavaionTuts | 2026-12-06 | Remesh (Beta) tears the Head starter (eyes, cheek, neck) | waiting for owner: the tears reproduce (Head level 0, 4 000 quads: 87 folded edges, crumpled mouth, neck crease) and belong to the analysis-first Remesh phase. Run-to-run part withdrawn by the requester (a screenshot taken before the redraw; the library gave 7 of 7 identical runs) |
| pin | FiavaionTuts | 2026-12-07 | Pin 2b9a2bf (e159151 before the 2026-12-09 re-authoring; same tree) for the re-planned series 001 + 301-321 (Remesh, Guide Curves, Auto UV left out; filming 2026-12-07 night) | MSI confirmed as 2b9a2bf's build (written 25 s after the commit; no source changes in the tree); no known problems in the filmed areas. Filmed 2026-12-07/08 on that MSI, no new fix requests. The films rely on: Tab cycles only Sculpt Tools and Paint Tools; Paint Tools tiles disabled until P; P turns lit shading on, L toggles it (tell FiavaionTuts before changing any). Full gate 2026-12-08 (owner's `/release`): 804 of 805 on 2b9a2bf's code plus the gate fixes, the one failure the stale guides golden, rebuilt with sign-off in 919afbd (smoke_guides 1 of 1). Done |
| C-004 | FiavaionTuts | 2026-12-02 | Auto UV cuts tutorial_head into 8 charts; one piece with minimal seams expected | done at 13b4d9f (local): few seams is the default (ADR-034): tutorial_head is 1 chart, seam 3.9 (front 0.4) against 8 charts and 23.9; painted Density; limbed models fall back to charts (TD-093) |
| C-003 | FiavaionTuts | 2026-12-02 | Starter models: primitives plus open-source heads, bodies and animals | done at 36a3959 (local): primitives 3bd8747, CC0 humans bbc95ae and 36a3959, Cumadh's own animals 36a3959 |
| C-002 | FiavaionTuts | 2026-12-02 | Remesh creases tutorial_head's left eye hollow; the right one comes through clean | done at 95399d8 (pushed); follow-up d373db0 (local): folds past 90 degrees, after CI's macOS run |
