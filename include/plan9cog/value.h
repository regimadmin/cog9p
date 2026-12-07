/*
 * include/plan9cog/value.h
 *
 * OpenCog-aligned Value algebra for Plan9Cog & Inferno Cog9Fern.
 * Implements Phase 1-2 of the TruthValue -> Value migration aligned with
 * opencog/atomspace (TruthValue removal, PRs #3145-#3165, commit 195373c7df)
 * and opencog/cogserver (#71, #73, #74, #75, #76).
 *
 * Values are typed, attachable to any Atom under a PredicateNode key string:
 *   - BoolValue    (COG_VAL_BOOL)
 *   - FloatValue   (COG_VAL_FLOAT)   — replaces SimpleTruthValue as [strength, confidence]
 *   - StringValue  (COG_VAL_STRING)
 *   - LinkValue    (COG_VAL_LINK)    — heterogeneous vector of Values
 *   - StreamValue  (COG_VAL_STREAM)  — demand-driven producer of Values (cogserver#75)
 *   - UnisetValue  (COG_VAL_UNISET)  — single-element return wrapper (cogserver#74)
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef PLAN9COG_VALUE_H
#define PLAN9COG_VALUE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Canonical PredicateNode key constants ──────────────────────── */
#define COG_KEY_TRUTH_VALUE      "*-TruthValueKey-*"
#define COG_KEY_ATTENTION_VALUE  "*-AttentionValueKey-*"
#define COG_KEY_SALIENCE         "*-SalienceKey-*"

/* Standalone Plan9Node configuration & runtime keys (cogserver#76) */
#define COG_KEY_NINE_PORT        "*-nine-port-*"
#define COG_KEY_NINE_BIND        "*-nine-bind-*"
#define COG_KEY_NINE_ROOT        "*-nine-root-*"
#define COG_KEY_NINE_READONLY    "*-nine-readonly-*"
#define COG_KEY_NINE_RUNNING     "*-nine-running-*"
#define COG_KEY_NINE_CLIENTS     "*-nine-clients-*"

/* ── Value types ────────────────────────────────────────────────── */
typedef enum cog_value_type {
    COG_VAL_BOOL   = 1,
    COG_VAL_FLOAT  = 2,
    COG_VAL_STRING = 3,
    COG_VAL_LINK   = 4,
    COG_VAL_STREAM = 5,
    COG_VAL_UNISET = 6
} cog_value_type_t;

struct cog_value;

/* Demand-driven producer callback for StreamValue (returns heap-allocated Value or NULL) */
typedef struct cog_value *(*cog_stream_fn_t)(void *ctx);
typedef void (*cog_stream_dtor_t)(void *ctx);

/* ── Polymorphic Value struct ───────────────────────────────────── */
typedef struct cog_value {
    cog_value_type_t type;
    union {
        struct {
            int   *data;
            size_t len;
        } b;
        struct {
            double *data;
            size_t  len;
        } f;
        struct {
            char **data;
            size_t len;
        } s;
        struct {
            struct cog_value **items;
            size_t             len;
        } l;
        struct {
            cog_stream_fn_t    next_fn;
            cog_stream_dtor_t  dtor_fn;
            void              *ctx;
            char              *label;
        } stream;
        struct {
            struct cog_value *item;
        } uniset;
    } u;
} cog_value_t;

/* ── Constructors ───────────────────────────────────────────────── */
cog_value_t *cog_bool_value_create(const int *vals, size_t len);
cog_value_t *cog_bool_value_scalar(int b);

cog_value_t *cog_float_value_create(const double *vals, size_t len);
cog_value_t *cog_float_value_scalar(double x);
cog_value_t *cog_float_value_pair(double a, double b);

cog_value_t *cog_string_value_create(const char *const *strs, size_t len);
cog_value_t *cog_string_value_scalar(const char *str);

/* Takes ownership of items[0..len-1] */
cog_value_t *cog_link_value_create(cog_value_t **items, size_t len);

/* StreamValue: demand-driven producer (optional destructor for ctx) */
cog_value_t *cog_stream_value_create(const char *label,
                                     cog_stream_fn_t next_fn,
                                     cog_stream_dtor_t dtor_fn,
                                     void *ctx);

/* UnisetValue: takes ownership of item (may be NULL for empty UnisetValue) */
cog_value_t *cog_uniset_value_create(cog_value_t *item);

/* ── Lifecycle, inspection & conversion ─────────────────────────── */
void         cog_value_free(cog_value_t *v);
cog_value_t *cog_value_clone(const cog_value_t *v);
int          cog_value_equal(const cog_value_t *a, const cog_value_t *b);
const char  *cog_value_type_name(cog_value_type_t type);

/* Sample next Value from a StreamValue (caller owns returned Value) */
cog_value_t *cog_stream_value_next(const cog_value_t *stream_val);

/* Accessors (return 0 on success, -1 on type/bounds mismatch) */
int cog_value_as_bool(const cog_value_t *v, int *out);
int cog_value_as_float(const cog_value_t *v, size_t index, double *out);
int cog_value_as_tv_pair(const cog_value_t *v, double *strength_out, double *confidence_out);
const char *cog_value_as_string(const cog_value_t *v, size_t index);

/* Render Value as OpenCog Atomese string (caller must free()) */
char *cog_value_to_string(const cog_value_t *v);

#ifdef __cplusplus
}
#endif

#endif /* PLAN9COG_VALUE_H */
