/*
 * include/plan9cog/plan9node.h
 *
 * Standalone Plan9Node and synthetic Plan 9 AtomSpace projection aligned with
 * opencog/cogserver/9p/AtomFs.h and opencog/cogserver issues #71, #73, #74,
 * #75, and #76.
 *
 * Configuration is stored strictly as Atom Values under canonical PredicateNode keys:
 *   (PredicateNode "*-nine-port-*")     -> (FloatValue 5640)
 *   (PredicateNode "*-nine-bind-*")     -> (StringValue "127.0.0.1")
 *   (PredicateNode "*-nine-root-*")     -> (StringValue "/")
 *   (PredicateNode "*-nine-readonly-*") -> (BoolValue 0)
 *   (PredicateNode "*-nine-running-*")  -> (BoolValue 0|1)
 *   (PredicateNode "*-nine-clients-*")  -> (FloatValue N)
 *
 * Starting the endpoint corresponds to:
 *   (Trigger (Plan9Node "cog9p-default"))
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef PLAN9COG_PLAN9NODE_H
#define PLAN9COG_PLAN9NODE_H

#include <plan9cog/atomspace.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Multiline /new Atomese write buffer (cogserver#74) ─────────── */
typedef struct plan9_new_buf {
    char  *data;
    size_t len;
    size_t cap;
    int    paren_depth;
    int    in_string;
    int    escaped;
} plan9_new_buf_t;

void plan9_new_buf_init(plan9_new_buf_t *buf);
void plan9_new_buf_reset(plan9_new_buf_t *buf);
void plan9_new_buf_free(plan9_new_buf_t *buf);

/*
 * Append a chunk written to /new.
 * Returns:
 *   1  if a complete, balanced Atomese expression is ready in *expr_out (caller frees)
 *   0  if more chunks are needed (incomplete multiline expression)
 *  -1  on syntax error (e.g., unmatched ')') or allocation failure
 */
int plan9_new_buf_feed(plan9_new_buf_t *buf, const char *chunk, size_t len,
                       char **expr_out);

/* ── Standalone Plan9Node API (cogserver#76) ────────────────────── */

/*
 * Create (or reuse) a Plan9Node in `as` and attach its configuration Values.
 * Uses defaults if bind_addr/root_path are NULL or port <= 0:
 *   bind_addr = "127.0.0.1", port = 5640, root_path = "/", readonly = 0
 */
atom_t *plan9_node_create(atomspace_t *as, const char *name,
                          const char *bind_addr, int port,
                          const char *root_path, int readonly);

/*
 * Trigger (start) a Plan9Node — C equivalent of (Trigger (Plan9Node "name")).
 * Sets *-nine-running-* to (BoolValue 1) and returns a UnisetValue containing
 * the endpoint URI StringValue (e.g., "9p://127.0.0.1:5640/").
 */
cog_value_t *plan9_node_trigger(atomspace_t *as, atom_t *node);

/*
 * Stop a running Plan9Node. Sets *-nine-running-* to (BoolValue 0) and
 * returns UnisetValue(BoolValue(1)).
 */
cog_value_t *plan9_node_stop(atom_t *node);

/* Query Plan9Node runtime/config Values */
int         plan9_node_is_running(const atom_t *node);
int         plan9_node_get_port(const atom_t *node);
const char *plan9_node_get_bind(const atom_t *node);
const char *plan9_node_get_root(const atom_t *node);
int         plan9_node_is_readonly(const atom_t *node);

/* ── 9P Virtual Directory Projection (cogserver#71/#73/#75) ─────── */

/*
 * Format the virtual 9P directory listing for an Atom.
 * Matches opencog/cogserver/9p/AtomFs.h (explicitly omitting any legacy "tv"
 * file per cogserver#71/#73) and exposes:
 *   name, type, to_string, outgoing/, incoming/, values/
 * Caller must free() the returned string.
 */
char *plan9_format_atom_dir(const atom_t *a);

/*
 * Read ./values/<key> for an Atom, rendering its Value (including demand-driven
 * StreamValue sampling per cogserver#75). Caller must free() returned string.
 */
char *plan9_read_atom_value(const atom_t *a, const char *key);

/*
 * Evaluate minimal Trigger / Delete Atomese expressions written to /new
 * (cogserver#74 & #76):
 *   (Trigger (Plan9Node "name"))   -> starts node, returns UnisetValue(StringValue uri)
 *   (Delete (ConceptNode "name"))  -> removes matching atom, returns UnisetValue(BoolValue 1|0)
 * Returns heap-allocated UnisetValue (caller frees via cog_value_free) or NULL if unhandled.
 */
cog_value_t *plan9_eval_control_expr(atomspace_t *as, const char *expr);

#ifdef __cplusplus
}
#endif

#endif /* PLAN9COG_PLAN9NODE_H */
