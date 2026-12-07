/*
 * libplan9cog/plan9node.c
 *
 * Standalone Plan9Node and synthetic Plan 9 AtomSpace directory projection
 * aligned with opencog/cogserver/9p/AtomFs.h and opencog/cogserver#71-#76.
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <plan9cog/plan9node.h>
#include <plan9cog/oscompat.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

/* ── Multiline /new Atomese write buffer (cogserver#74) ─────────── */

void plan9_new_buf_init(plan9_new_buf_t *buf)
{
    if (!buf) return;
    memset(buf, 0, sizeof(*buf));
}

void plan9_new_buf_reset(plan9_new_buf_t *buf)
{
    if (!buf) return;
    buf->len         = 0;
    buf->paren_depth = 0;
    buf->in_string   = 0;
    buf->escaped     = 0;
    if (buf->data) buf->data[0] = '\0';
}

void plan9_new_buf_free(plan9_new_buf_t *buf)
{
    if (!buf) return;
    free(buf->data);
    memset(buf, 0, sizeof(*buf));
}

int plan9_new_buf_feed(plan9_new_buf_t *buf, const char *chunk, size_t len,
                       char **expr_out)
{
    size_t i;
    int saw_open = 0;

    if (expr_out) *expr_out = NULL;
    if (!buf || (!chunk && len > 0)) return -1;

    if (buf->len + len + 1 > buf->cap) {
        size_t ncap = buf->cap ? buf->cap * 2 : 256;
        char *ndata;
        while (ncap < buf->len + len + 1) ncap *= 2;
        ndata = (char *)realloc(buf->data, ncap);
        if (!ndata) return -1;
        buf->data = ndata;
        buf->cap  = ncap;
    }

    /* Track if buffer already contained an opening paren */
    for (i = 0; i < buf->len; i++) {
        if (buf->data[i] == '(') { saw_open = 1; break; }
    }

    for (i = 0; i < len; i++) {
        char c = chunk[i];
        buf->data[buf->len++] = c;

        if (buf->in_string) {
            if (buf->escaped) {
                buf->escaped = 0;
            } else if (c == '\\') {
                buf->escaped = 1;
            } else if (c == '"') {
                buf->in_string = 0;
            }
            continue;
        }

        if (c == '"') {
            buf->in_string = 1;
        } else if (c == '(') {
            buf->paren_depth++;
            saw_open = 1;
        } else if (c == ')') {
            buf->paren_depth--;
            if (buf->paren_depth < 0) {
                plan9_new_buf_reset(buf);
                return -1;
            }
        }
    }
    buf->data[buf->len] = '\0';

    if (saw_open && buf->paren_depth == 0 && !buf->in_string) {
        if (expr_out) {
            *expr_out = cog_strdup(buf->data);
            if (!*expr_out) return -1;
        }
        plan9_new_buf_reset(buf);
        return 1;
    }

    return 0;
}

/* ── Standalone Plan9Node API (cogserver#76) ────────────────────── */

atom_t *plan9_node_create(atomspace_t *as, const char *name,
                          const char *bind_addr, int port,
                          const char *root_path, int readonly)
{
    atom_t *node;
    const char *eff_name = (name && *name) ? name : "default";
    const char *eff_bind = (bind_addr && *bind_addr) ? bind_addr : "127.0.0.1";
    const char *eff_root = (root_path && *root_path) ? root_path : "/";
    int eff_port = (port > 0) ? port : 5640;

    if (as) {
        node = atomspace_find_node(as, PLAN9_NODE, eff_name);
        if (node) return node;
    }

    node = atom_create_node_typed(eff_name, PLAN9_NODE);
    if (!node) return NULL;

    atom_set_value(node, COG_KEY_NINE_PORT,     cog_float_value_scalar((double)eff_port));
    atom_set_value(node, COG_KEY_NINE_BIND,     cog_string_value_scalar(eff_bind));
    atom_set_value(node, COG_KEY_NINE_ROOT,     cog_string_value_scalar(eff_root));
    atom_set_value(node, COG_KEY_NINE_READONLY, cog_bool_value_scalar(readonly ? 1 : 0));
    atom_set_value(node, COG_KEY_NINE_RUNNING,  cog_bool_value_scalar(0));
    atom_set_value(node, COG_KEY_NINE_CLIENTS,  cog_float_value_scalar(0.0));

    if (as) {
        if (atomspace_add(as, node) != 0) {
            atom_free(node);
            return NULL;
        }
    }
    return node;
}

cog_value_t *plan9_node_trigger(atomspace_t *as, atom_t *node)
{
    char uri[256];
    const char *bind_addr;
    const char *root_path;
    int port;

    (void)as;
    if (!node || node->type != PLAN9_NODE) return NULL;

    bind_addr = plan9_node_get_bind(node);
    root_path = plan9_node_get_root(node);
    port      = plan9_node_get_port(node);

    if (atom_set_value(node, COG_KEY_NINE_RUNNING, cog_bool_value_scalar(1)) != 0)
        return NULL;

    snprintf(uri, sizeof(uri), "9p://%s:%d%s",
             bind_addr ? bind_addr : "127.0.0.1",
             port > 0 ? port : 5640,
             root_path ? root_path : "/");

    return cog_uniset_value_create(cog_string_value_scalar(uri));
}

cog_value_t *plan9_node_stop(atom_t *node)
{
    if (!node || node->type != PLAN9_NODE) return NULL;
    if (atom_set_value(node, COG_KEY_NINE_RUNNING, cog_bool_value_scalar(0)) != 0)
        return NULL;
    return cog_uniset_value_create(cog_bool_value_scalar(1));
}

int plan9_node_is_running(const atom_t *node)
{
    int running = 0;
    const cog_value_t *v;
    if (!node || node->type != PLAN9_NODE) return 0;
    v = atom_get_value(node, COG_KEY_NINE_RUNNING);
    if (cog_value_as_bool(v, &running) == 0) return running;
    return 0;
}

int plan9_node_get_port(const atom_t *node)
{
    double p = 5640.0;
    const cog_value_t *v;
    if (!node || node->type != PLAN9_NODE) return 5640;
    v = atom_get_value(node, COG_KEY_NINE_PORT);
    if (cog_value_as_float(v, 0, &p) == 0 && p > 0.0) return (int)p;
    return 5640;
}

const char *plan9_node_get_bind(const atom_t *node)
{
    const cog_value_t *v;
    const char *s;
    if (!node || node->type != PLAN9_NODE) return "127.0.0.1";
    v = atom_get_value(node, COG_KEY_NINE_BIND);
    s = cog_value_as_string(v, 0);
    return s ? s : "127.0.0.1";
}

const char *plan9_node_get_root(const atom_t *node)
{
    const cog_value_t *v;
    const char *s;
    if (!node || node->type != PLAN9_NODE) return "/";
    v = atom_get_value(node, COG_KEY_NINE_ROOT);
    s = cog_value_as_string(v, 0);
    return s ? s : "/";
}

int plan9_node_is_readonly(const atom_t *node)
{
    int ro = 0;
    const cog_value_t *v;
    if (!node || node->type != PLAN9_NODE) return 0;
    v = atom_get_value(node, COG_KEY_NINE_READONLY);
    if (cog_value_as_bool(v, &ro) == 0) return ro;
    return 0;
}

/* ── 9P Virtual Directory Projection (cogserver#71/#73/#75) ─────── */

char *plan9_format_atom_dir(const atom_t *a)
{
    if (!a) return NULL;
    /*
     * Exact per-atom directory entries from opencog/cogserver/9p/AtomFs.h
     * (deliberately omits legacy "tv" file per opencog/cogserver#71 & #73).
     */
    return cog_strdup("name\ntype\nto_string\noutgoing/\nincoming/\nvalues/\n");
}

char *plan9_read_atom_value(const atom_t *a, const char *key)
{
    const cog_value_t *v;
    if (!a || !key) return NULL;
    v = atom_get_value(a, key);
    if (v) return cog_value_to_string(v);

    /* Backward compatibility: if legacy a->tv was written directly without atom_set_truth_value */
    if (strcmp(key, COG_KEY_TRUTH_VALUE) == 0 && a->tv) {
        cog_value_t *tmp = cog_float_value_pair(a->tv->strength, a->tv->confidence);
        char *out = cog_value_to_string(tmp);
        cog_value_free(tmp);
        return out;
    }
    return NULL;
}

/* ── Minimal /new Trigger & Delete expression evaluator (#74/#76) ─ */

static int extract_quoted(const char *s, char *out, size_t out_sz)
{
    const char *q1, *q2;
    size_t len;
    if (!s || !out || out_sz == 0) return -1;
    q1 = strchr(s, '"');
    if (!q1) return -1;
    q1++;
    q2 = strchr(q1, '"');
    if (!q2) return -1;
    len = (size_t)(q2 - q1);
    if (len >= out_sz) len = out_sz - 1;
    memcpy(out, q1, len);
    out[len] = '\0';
    return 0;
}

cog_value_t *plan9_eval_control_expr(atomspace_t *as, const char *expr)
{
    const char *p;
    char name[128];

    if (!as || !expr) return NULL;
    p = expr;
    while (*p && isspace((unsigned char)*p)) p++;

    /* (Trigger (Plan9Node "name")) */
    if (strncmp(p, "(Trigger", 8) == 0 && strstr(p, "Plan9Node") != NULL) {
        atom_t *node;
        if (extract_quoted(strstr(p, "Plan9Node"), name, sizeof(name)) != 0)
            return NULL;
        node = atomspace_find_node(as, PLAN9_NODE, name);
        if (!node) {
            node = plan9_node_create(as, name, NULL, 0, NULL, 0);
        }
        return plan9_node_trigger(as, node);
    }

    /* (Delete (ConceptNode "name")) or (Delete (Plan9Node "name")) */
    if (strncmp(p, "(Delete", 7) == 0) {
        int target_type = CONCEPT_NODE;
        const char *inner = NULL;
        atom_t *found;
        if ((inner = strstr(p, "Plan9Node")) != NULL) {
            target_type = PLAN9_NODE;
        } else if ((inner = strstr(p, "ConceptNode")) != NULL) {
            target_type = CONCEPT_NODE;
        } else if ((inner = strstr(p, "PredicateNode")) != NULL) {
            target_type = PREDICATE_NODE;
        } else if ((inner = strstr(p, "Node")) != NULL) {
            target_type = NODE;
        } else {
            return NULL;
        }
        if (extract_quoted(inner, name, sizeof(name)) != 0)
            return NULL;
        found = atomspace_find_node(as, target_type, name);
        if (!found) return cog_uniset_value_create(cog_bool_value_scalar(0));
        if (atomspace_remove(as, found->id) == 0)
            return cog_uniset_value_create(cog_bool_value_scalar(1));
        return cog_uniset_value_create(cog_bool_value_scalar(0));
    }

    return NULL;
}
