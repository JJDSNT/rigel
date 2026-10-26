---
id: ISSUE-0013
title: "The repository has no license"
status: open
priority: high
type: decision
owner: unassigned
created_at: 2026-10-26
updated_at: 2026-10-26
tags:
  - licensing
  - distribution
related_files:
  - LICENSE
---

## What

There is no `LICENSE` file and no license statement anywhere in the
repository. Without one, nobody else has permission to copy, modify or
redistribute the code.

## Why it matters now

AROS carries Rigel as an optional git submodule of `m68kemu.library`
(`JJDSNT/AROS`, `feature/m68kemu-rigel`). Building and testing it locally is
fine, but the integration cannot be distributed with AROS, or offered
upstream, until Rigel has a license compatible with AROS (APL) and with
Moira (MIT), which `m68kemu.library` already links.

## Decision needed

Choose a license and add it at the repository root. A permissive license
(MIT, BSD-2-Clause, Apache-2.0) is compatible with both; AROS's own APL is
also an option. External code already vendored under `external/` keeps its
own licenses.
