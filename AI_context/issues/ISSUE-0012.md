---
id: ISSUE-0012
title: "Public headers have no C++ linkage guards"
status: open
priority: low
type: bug
owner: unassigned
created_at: 2026-10-26
updated_at: 2026-10-26
tags:
  - api
  - headers
  - host-integration
related_files:
  - include/rigel/rigel.h
  - include/rigel/
---

## What

None of the headers under `include/rigel/` wraps its declarations in
`extern "C"`. A C++ host that includes `<rigel/rigel.h>` gets C++-mangled
declarations and fails to link against `librigel.a`:

```
undefined reference to `rigel_get_intreq(RigelContext const*)'
```

Callers work around it by wrapping the include themselves, which the AROS
m68kemu host tests do.

## Fix

Add the usual guard to each public header:

```c
#ifdef __cplusplus
extern "C" {
#endif
...
#ifdef __cplusplus
}
#endif
```

A one-line C++ compile-and-link test of `rigel.h` would keep it from
regressing.
