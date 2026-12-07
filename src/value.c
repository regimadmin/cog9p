/*
 * libplan9cog/value.c
 *
 * Portable ISO C99 implementation of the OpenCog-aligned Value algebra
 * (BoolValue, FloatValue, StringValue, LinkValue, StreamValue, UnisetValue)
 * and its Atomese s-expression serializer.
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <plan9cog/value.h>
#include <plan9cog/oscompat.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>

/* ── Constructors ───────────────────────────────────────────────── */

cog_value_t *cog_bool_value_create(const int *vals, size_t len)
{
    size_t i;
    cog_value_t *v = (cog_value_t *)calloc(1, sizeof(cog_value_t));
    if (!v) return NULL;
    v->type = COG_VAL_BOOL;
    if (len > 0) {
        v->u.b.data = (int *)malloc(len * sizeof(int));
        if (!v->u.b.data) { free(v); return NULL; }
        for (i = 0; i < len; i++)
            v->u.b.data[i] = (vals && vals[i]) ? 1 : 0;
        v->u.b.len = len;
    }
    return v;
}

cog_value_t *cog_bool_value_scalar(int b)
{
    int x = b ? 1 : 0;
    return cog_bool_value_create(&x, 1);
}

cog_value_t *cog_float_value_create(const double *vals, size_t len)
{
    cog_value_t *v = (cog_value_t *)calloc(1, sizeof(cog_value_t));
    if (!v) return NULL;
    v->type = COG_VAL_FLOAT;
    if (len > 0) {
        v->u.f.data = (double *)malloc(len * sizeof(double));
        if (!v->u.f.data) { free(v); return NULL; }
        if (vals)
            memcpy(v->u.f.data, vals, len * sizeof(double));
        else
            memset(v->u.f.data, 0, len * sizeof(double));
        v->u.f.len = len;
    }
    return v;
}

cog_value_t *cog_float_value_scalar(double x)
{
    return cog_float_value_create(&x, 1);
}

cog_value_t *cog_float_value_pair(double a, double b)
{
    double pair[2];
    pair[0] = a;
    pair[1] = b;
    return cog_float_value_create(pair, 2);
}

cog_value_t *cog_string_value_create(const char *const *strs, size_t len)
{
    size_t i;
    cog_value_t *v = (cog_value_t *)calloc(1, sizeof(cog_value_t));
    if (!v) return NULL;
    v->type = COG_VAL_STRING;
    if (len > 0) {
        v->u.s.data = (char **)calloc(len, sizeof(char *));
        if (!v->u.s.data) { free(v); return NULL; }
        for (i = 0; i < len; i++) {
            const char *src = (strs && strs[i]) ? strs[i] : "";
            v->u.s.data[i] = cog_strdup(src);
            if (!v->u.s.data[i]) {
                v->u.s.len = i;
                cog_value_free(v);
                return NULL;
            }
        }
        v->u.s.len = len;
    }
    return v;
}

cog_value_t *cog_string_value_scalar(const char *str)
{
    const char *s = str ? str : "";
    return cog_string_value_create(&s, 1);
}

cog_value_t *cog_link_value_create(cog_value_t **items, size_t len)
{
    cog_value_t *v = (cog_value_t *)calloc(1, sizeof(cog_value_t));
    if (!v) return NULL;
    v->type = COG_VAL_LINK;
    if (len > 0 && items) {
        v->u.l.items = (cog_value_t **)malloc(len * sizeof(cog_value_t *));
        if (!v->u.l.items) { free(v); return NULL; }
        memcpy(v->u.l.items, items, len * sizeof(cog_value_t *));
        v->u.l.len = len;
    }
    return v;
}

cog_value_t *cog_stream_value_create(const char *label,
                                     cog_stream_fn_t next_fn,
                                     cog_stream_dtor_t dtor_fn,
                                     void *ctx)
{
    cog_value_t *v;
    if (!next_fn) return NULL;
    v = (cog_value_t *)calloc(1, sizeof(cog_value_t));
    if (!v) return NULL;
    v->type = COG_VAL_STREAM;
    v->u.stream.next_fn = next_fn;
    v->u.stream.dtor_fn = dtor_fn;
    v->u.stream.ctx     = ctx;
    v->u.stream.label   = cog_strdup(label ? label : "stream");
    if (!v->u.stream.label) {
        free(v);
        return NULL;
    }
    return v;
}

cog_value_t *cog_uniset_value_create(cog_value_t *item)
{
    cog_value_t *v = (cog_value_t *)calloc(1, sizeof(cog_value_t));
    if (!v) return NULL;
    v->type = COG_VAL_UNISET;
    v->u.uniset.item = item;
    return v;
}

/* ── Lifecycle ──────────────────────────────────────────────────── */

void cog_value_free(cog_value_t *v)
{
    size_t i;
    if (!v) return;
    switch (v->type) {
    case COG_VAL_BOOL:
        free(v->u.b.data);
        break;
    case COG_VAL_FLOAT:
        free(v->u.f.data);
        break;
    case COG_VAL_STRING:
        for (i = 0; i < v->u.s.len; i++)
            free(v->u.s.data[i]);
        free(v->u.s.data);
        break;
    case COG_VAL_LINK:
        for (i = 0; i < v->u.l.len; i++)
            cog_value_free(v->u.l.items[i]);
        free(v->u.l.items);
        break;
    case COG_VAL_STREAM:
        if (v->u.stream.dtor_fn)
            v->u.stream.dtor_fn(v->u.stream.ctx);
        free(v->u.stream.label);
        break;
    case COG_VAL_UNISET:
        cog_value_free(v->u.uniset.item);
        break;
    }
    free(v);
}

cog_value_t *cog_value_clone(const cog_value_t *v)
{
    size_t i;
    if (!v) return NULL;
    switch (v->type) {
    case COG_VAL_BOOL:
        return cog_bool_value_create(v->u.b.data, v->u.b.len);
    case COG_VAL_FLOAT:
        return cog_float_value_create(v->u.f.data, v->u.f.len);
    case COG_VAL_STRING:
        return cog_string_value_create((const char *const *)v->u.s.data, v->u.s.len);
    case COG_VAL_LINK: {
        cog_value_t **items = NULL;
        cog_value_t *res;
        if (v->u.l.len > 0) {
            items = (cog_value_t **)calloc(v->u.l.len, sizeof(cog_value_t *));
            if (!items) return NULL;
            for (i = 0; i < v->u.l.len; i++) {
                items[i] = cog_value_clone(v->u.l.items[i]);
                if (v->u.l.items[i] && !items[i]) {
                    size_t j;
                    for (j = 0; j < i; j++) cog_value_free(items[j]);
                    free(items);
                    return NULL;
                }
            }
        }
        res = cog_link_value_create(items, v->u.l.len);
        free(items);
        return res;
    }
    case COG_VAL_STREAM:
        /* Non-owning clone of stream producer reference (no dtor on clone) */
        return cog_stream_value_create(v->u.stream.label, v->u.stream.next_fn,
                                       NULL, v->u.stream.ctx);
    case COG_VAL_UNISET:
        return cog_uniset_value_create(v->u.uniset.item ? cog_value_clone(v->u.uniset.item) : NULL);
    }
    return NULL;
}

int cog_value_equal(const cog_value_t *a, const cog_value_t *b)
{
    size_t i;
    if (a == b) return 1;
    if (!a || !b || a->type != b->type) return 0;
    switch (a->type) {
    case COG_VAL_BOOL:
        if (a->u.b.len != b->u.b.len) return 0;
        for (i = 0; i < a->u.b.len; i++)
            if (a->u.b.data[i] != b->u.b.data[i]) return 0;
        return 1;
    case COG_VAL_FLOAT:
        if (a->u.f.len != b->u.f.len) return 0;
        for (i = 0; i < a->u.f.len; i++)
            if (fabs(a->u.f.data[i] - b->u.f.data[i]) > 1e-12) return 0;
        return 1;
    case COG_VAL_STRING:
        if (a->u.s.len != b->u.s.len) return 0;
        for (i = 0; i < a->u.s.len; i++)
            if (strcmp(a->u.s.data[i], b->u.s.data[i]) != 0) return 0;
        return 1;
    case COG_VAL_LINK:
        if (a->u.l.len != b->u.l.len) return 0;
        for (i = 0; i < a->u.l.len; i++)
            if (!cog_value_equal(a->u.l.items[i], b->u.l.items[i])) return 0;
        return 1;
    case COG_VAL_STREAM:
        return a->u.stream.next_fn == b->u.stream.next_fn &&
               a->u.stream.ctx == b->u.stream.ctx;
    case COG_VAL_UNISET:
        return cog_value_equal(a->u.uniset.item, b->u.uniset.item);
    }
    return 0;
}

const char *cog_value_type_name(cog_value_type_t type)
{
    switch (type) {
    case COG_VAL_BOOL:   return "BoolValue";
    case COG_VAL_FLOAT:  return "FloatValue";
    case COG_VAL_STRING: return "StringValue";
    case COG_VAL_LINK:   return "LinkValue";
    case COG_VAL_STREAM: return "StreamValue";
    case COG_VAL_UNISET: return "UnisetValue";
    }
    return "UnknownValue";
}

cog_value_t *cog_stream_value_next(const cog_value_t *stream_val)
{
    if (!stream_val || stream_val->type != COG_VAL_STREAM || !stream_val->u.stream.next_fn)
        return NULL;
    return stream_val->u.stream.next_fn(stream_val->u.stream.ctx);
}

/* ── Typed accessors ────────────────────────────────────────────── */

int cog_value_as_bool(const cog_value_t *v, int *out)
{
    if (!v || !out) return -1;
    if (v->type == COG_VAL_BOOL && v->u.b.len >= 1) {
        *out = v->u.b.data[0] ? 1 : 0;
        return 0;
    }
    if (v->type == COG_VAL_FLOAT && v->u.f.len >= 1) {
        *out = (v->u.f.data[0] >= 0.5) ? 1 : 0;
        return 0;
    }
    return -1;
}

int cog_value_as_float(const cog_value_t *v, size_t index, double *out)
{
    if (!v || !out) return -1;
    if (v->type == COG_VAL_FLOAT && index < v->u.f.len) {
        *out = v->u.f.data[index];
        return 0;
    }
    if (v->type == COG_VAL_BOOL && index < v->u.b.len) {
        *out = v->u.b.data[index] ? 1.0 : 0.0;
        return 0;
    }
    return -1;
}

int cog_value_as_tv_pair(const cog_value_t *v, double *strength_out, double *confidence_out)
{
    if (!v) return -1;
    if (v->type == COG_VAL_FLOAT && v->u.f.len >= 2) {
        if (strength_out)   *strength_out   = v->u.f.data[0];
        if (confidence_out) *confidence_out = v->u.f.data[1];
        return 0;
    }
    if (v->type == COG_VAL_BOOL && v->u.b.len >= 1) {
        if (strength_out)   *strength_out   = v->u.b.data[0] ? 1.0 : 0.0;
        if (confidence_out) *confidence_out = 1.0;
        return 0;
    }
    return -1;
}

const char *cog_value_as_string(const cog_value_t *v, size_t index)
{
    if (!v || v->type != COG_VAL_STRING || index >= v->u.s.len)
        return NULL;
    return v->u.s.data[index];
}

/* ── Atomese S-expression serialization ─────────────────────────── */

typedef struct strbuf {
    char  *buf;
    size_t len;
    size_t cap;
} strbuf_t;

static int sb_append(strbuf_t *sb, const char *s)
{
    size_t slen = strlen(s);
    if (sb->len + slen + 1 > sb->cap) {
        size_t ncap = sb->cap ? sb->cap * 2 : 128;
        char *nbuf;
        while (ncap < sb->len + slen + 1) ncap *= 2;
        nbuf = (char *)realloc(sb->buf, ncap);
        if (!nbuf) return -1;
        sb->buf = nbuf;
        sb->cap = ncap;
    }
    memcpy(sb->buf + sb->len, s, slen + 1);
    sb->len += slen;
    return 0;
}

static int sb_append_escaped(strbuf_t *sb, const char *s)
{
    const char *p;
    if (sb_append(sb, "\"") != 0) return -1;
    for (p = s; *p; p++) {
        char tmp[3];
        if (*p == '"' || *p == '\\') {
            tmp[0] = '\\'; tmp[1] = *p; tmp[2] = '\0';
        } else {
            tmp[0] = *p; tmp[1] = '\0';
        }
        if (sb_append(sb, tmp) != 0) return -1;
    }
    return sb_append(sb, "\"");
}

static int sb_render_value(strbuf_t *sb, const cog_value_t *v)
{
    size_t i;
    char num[64];

    if (!v) return sb_append(sb, "(NullValue)");

    switch (v->type) {
    case COG_VAL_BOOL:
        if (sb_append(sb, "(BoolValue") != 0) return -1;
        for (i = 0; i < v->u.b.len; i++) {
            if (sb_append(sb, v->u.b.data[i] ? " 1" : " 0") != 0) return -1;
        }
        return sb_append(sb, ")");

    case COG_VAL_FLOAT:
        if (sb_append(sb, "(FloatValue") != 0) return -1;
        for (i = 0; i < v->u.f.len; i++) {
            snprintf(num, sizeof(num), " %.6g", v->u.f.data[i]);
            if (sb_append(sb, num) != 0) return -1;
        }
        return sb_append(sb, ")");

    case COG_VAL_STRING:
        if (sb_append(sb, "(StringValue") != 0) return -1;
        for (i = 0; i < v->u.s.len; i++) {
            if (sb_append(sb, " ") != 0) return -1;
            if (sb_append_escaped(sb, v->u.s.data[i]) != 0) return -1;
        }
        return sb_append(sb, ")");

    case COG_VAL_LINK:
        if (sb_append(sb, "(LinkValue") != 0) return -1;
        for (i = 0; i < v->u.l.len; i++) {
            if (sb_append(sb, " ") != 0) return -1;
            if (sb_render_value(sb, v->u.l.items[i]) != 0) return -1;
        }
        return sb_append(sb, ")");

    case COG_VAL_STREAM: {
        cog_value_t *sample = cog_stream_value_next(v);
        int rc;
        if (!sample) {
            if (sb_append(sb, "(StreamValue ") != 0) return -1;
            if (sb_append_escaped(sb, v->u.stream.label ? v->u.stream.label : "stream") != 0)
                return -1;
            return sb_append(sb, ")");
        }
        rc = sb_render_value(sb, sample);
        cog_value_free(sample);
        return rc;
    }

    case COG_VAL_UNISET:
        if (sb_append(sb, "(UnisetValue") != 0) return -1;
        if (v->u.uniset.item) {
            if (sb_append(sb, " ") != 0) return -1;
            if (sb_render_value(sb, v->u.uniset.item) != 0) return -1;
        }
        return sb_append(sb, ")");
    }
    return -1;
}

char *cog_value_to_string(const cog_value_t *v)
{
    strbuf_t sb;
    sb.buf = NULL;
    sb.len = 0;
    sb.cap = 0;
    if (sb_render_value(&sb, v) != 0) {
        free(sb.buf);
        return NULL;
    }
    return sb.buf;
}
