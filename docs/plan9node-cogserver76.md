# Standalone `Plan9Node` Design Specification (`opencog/cogserver#76`)

**Status:** Draft specification & reference implementation (aligned with `opencog/cogserver/9p/AtomFs.h`, `opencog/cogserver` issues `#71`, `#73`, `#74`, `#75`, `#76`, and `opencog/atomspace` TruthValue removal `#3145`–`#3165` / commit `195373c7df`).  
**Companion artifacts:**
- Upstream C++ draft header: [`docs/cogserver76/Plan9Node.h`](cogserver76/Plan9Node.h)
- Upstream C++ draft implementation: [`docs/cogserver76/Plan9Node.cc`](cogserver76/Plan9Node.cc)
- Portable ISO C99 implementation in `cog9fern`/`cog9p`: `include/plan9cog/plan9node.h`, `libplan9cog/plan9node.c`, `include/plan9cog/value.h`, `libplan9cog/value.c`

---

## 1. Motivation & Alignment with OpenCog Issues `#71`–`#76`

Historically, OpenCog's 9P server (`cogserver/9p/`) lived inside the monolithic `CogServer` singleton and exposed a legacy `./tv` virtual file on every Atom directory. Upstream work in `opencog/cogserver/9p/AtomFs.h` and `opencog/atomspace` established five architectural shifts that this specification unifies:

1. **Decouple 9P from `CogServer` (`cogserver#76`):**  
   A `Plan9Node` (`opencog::plan9::Plan9Node : public Node`) owns its own `AtomFsIndex` and 9P listener/session handle. An AtomSpace can expose zero, one, or multiple independent 9P namespaces on distinct bind addresses, ports, or root prefixes without instantiating `CogServer`.
2. **Value-only configuration & runtime telemetry (post-`TruthValue` removal, `atomspace#3145`–`#3165`):**  
   `TruthValue` and `truth_key()` have been removed in favor of typed `Value`s (`BoolValue`, `FloatValue`, `StringValue`, `LinkValue`, `StreamValue`, `UnisetValue`) stored under `PredicateNode` keys. `Plan9Node` stores all configuration and status strictly as attached `Value`s.
3. **Synthetic Plan 9 tree aligned with `AtomFs.h` (`cogserver#71`, `#73`):**  
   Top-level entries are `/by-type/<TYPE_NAME>/<atom>/`, `/by-handle/<id>/`, and `/new`. Every atom directory exposes exactly `name`, `type`, `to_string`, `outgoing/`, `incoming/`, and `values/<key>` — with **no legacy `tv` file** and genuine Plan 9 hard-link semantics (shared `NineNode` / identical Qids derived from `Handle::value()` content hashes).
4. **Declarative `(Trigger (Plan9Node "name"))` lifecycle & multiline `/new` (`cogserver#74`, `#76`):**  
   Starting a 9P endpoint is an Atomese execution: `(Trigger (Plan9Node "default"))`, returning a `UnisetValue` containing the bound endpoint URI (`StringValue`). Writes to `/new` buffer across multiple `Twrite` calls until S-expression parentheses balance, and `TriggerLink`/`DeleteLink` return a `UnisetValue` (never raw truth values).
5. **Streaming & structured `Value` I/O (`cogserver#75`):**  
   Reads from `values/<key>` serialize `BoolValue`, `FloatValue`, `StringValue`, `LinkValue`, and sample demand-driven `StreamValue` producers on each 9P `Tread`.

---

## 2. Canonical `PredicateNode` Keys for `Plan9Node`

| PredicateNode Key | Value Type | Default | Semantics |
|---|---|---|---|
| `(PredicateNode "*-nine-port-*")` | `FloatValue` | `(FloatValue 5640)` | TCP listen port (valid integer in `1..65535`). |
| `(PredicateNode "*-nine-bind-*")` | `StringValue` | `(StringValue "127.0.0.1")` | Bind IPv4/IPv6 address or Unix socket path. |
| `(PredicateNode "*-nine-root-*")` | `StringValue` | `(StringValue "/")` | Exported 9P root prefix (e.g., `/n/atomspace`). |
| `(PredicateNode "*-nine-readonly-*")` | `BoolValue` | `(BoolValue 0)` | When `1`, rejects writes to `/new`, `values/*`, and `DeleteLink`. |
| `(PredicateNode "*-nine-running-*")` | `BoolValue` | `(BoolValue 0)` | Runtime state maintained by `Plan9Node::execute()` / `stop()`. |
| `(PredicateNode "*-nine-clients-*")` | `FloatValue` | `(FloatValue 0)` | Live count of attached 9P client sessions. |

And for general Atom truth/attention storage (Phase 1–2 `TruthValue` → `Value` migration):

| Legacy Concept | Replacement Key | Value Type |
|---|---|---|
| `SimpleTruthValue(s, c)` | `(PredicateNode "*-TruthValueKey-*")` | `(FloatValue s c)` |
| Boolean assertion | `(PredicateNode "*-TruthValueKey-*")` | `(BoolValue 0\|1)` |
| `AttentionValue(sti, lti, vlti)` | `(PredicateNode "*-AttentionValueKey-*")` | `(FloatValue sti lti vlti)` |
| Salience / relevance weight | `(PredicateNode "*-SalienceKey-*")` | `(FloatValue w)` |

---

## 3. Atomese Lifecycle Example

```scheme
;; 1. Declare a standalone Plan9Node
(define p9 (Plan9Node "cog9p-main"))

;; 2. Configure strictly via PredicateNode-keyed Values
(cog-set-value! p9 (PredicateNode "*-nine-bind-*")     (StringValue "0.0.0.0"))
(cog-set-value! p9 (PredicateNode "*-nine-port-*")     (FloatValue 5640))
(cog-set-value! p9 (PredicateNode "*-nine-root-*")     (StringValue "/n/atomspace"))
(cog-set-value! p9 (PredicateNode "*-nine-readonly-*") (BoolValue 0))

;; 3. Start the 9P endpoint declaratively via TriggerLink
;; Returns: (UnisetValue (StringValue "9p://0.0.0.0:5640/n/atomspace"))
(cog-execute! (Trigger (Plan9Node "cog9p-main")))

;; 4. Inspect live state via Value lookup
(cog-value p9 (PredicateNode "*-nine-running-*"))   ; => (BoolValue 1)
(cog-value p9 (PredicateNode "*-nine-clients-*"))   ; => (FloatValue 0)
```

---

## 4. Synthetic Plan 9 Filesystem Layout (Aligned with `AtomFs.h`)

```text
/
├── by-type/
│   └── ConceptNode/
│       └── (ConceptNode "Cat")/         # Shared NineNode (hard-link to /by-handle/<id>)
│           ├── name                     # "Cat" (empty for Links)
│           ├── type                     # "ConceptNode"
│           ├── to_string                # Full to_string() rendering
│           ├── outgoing/                # Positional hard-links: 0, 1, ...
│           ├── incoming/                # Hard-links named by incoming atom s-expr / id
│           └── values/                  # Keyed Value files (no legacy tv file)
│               ├── (PredicateNode "*-TruthValueKey-*")   # "(FloatValue 0.92 0.8)"
│               └── (PredicateNode "*-SalienceKey-*")     # "(FloatValue 0.75)"
├── by-handle/
│   └── <content-hash-hex>/              # Identical shared NineNode & Qid
└── new                                  # Control file: multiline balanced-paren Atomese (#74)
```

---

## 5. Contribution File Header Convention

All new source and header files contributed to `opencog/cogserver` (and mirrored C99/Limbo/kernel modules in `cog9fern`/`cog9p`) follow the `opencog/cogserver/9p/AtomFs.h` file-header layout, placing the copyright and SPDX identifier **after** the file path and prose description block using the file's actual creation year:

```c
/*
 * <repo-relative/path/to/File.h>
 *
 * <File description, synthetic filesystem layout or API contract...>
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
```

For Limbo (`module/*.m`) and shell/build files that use `#` comments, use the same ordering (repo-relative path, blank comment line, description, blank comment line, `Copyright (c) <creation-year> OpenCog Foundation`, `SPDX-License-Identifier: AGPL-3.0-or-later`).

---

## 6. Upstream `opencog/cogserver` Integration Checklist

1. Register `PLAN9_NODE` in `opencog/cogserver/9p/atom_types.script` (inheriting `NODE`).
2. Add `Plan9Node.h` and `Plan9Node.cc` under `opencog/cogserver/9p/` in `namespace opencog::plan9`, linking them into `libninep` (independent of `libcogserver`).
3. Ensure `AtomFsIndex` outlives every `NineSession` owned by `NinePListener`, tearing down sessions before resetting `_index` in `Plan9Node::stop()` and `~Plan9Node()`.
4. Wrap `/new` `Twrite` buffers in a per-fid balanced-parenthesis accumulator (`#74`), returning serialized `UnisetValue` on `TriggerLink` and `DeleteLink`.
5. Bind `StreamValue` `Tread` requests under `values/<key>` to `StreamValue::value()` (`#75`) with non-blocking EOF framing.
