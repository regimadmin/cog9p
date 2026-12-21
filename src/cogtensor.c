/*
 * src/cogtensor.c
 *
 * Portable ISO C99 Cognitive Tensor Logic Engine implementation.
 *
 * Implements multi-dimensional tensors, Einstein summation contractions,
 * numerically stable softmax, 1D and 2D scaled dot-product attention,
 * differentiable PLN tensor truth-value rules, Q8_0 quantized block
 * encoding/decoding, deterministic L2-normalized symbol embeddings, and
 * AtomSpace truth-value / ECAN STI synchronization.
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <plan9cog/cogtensor.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

static unsigned long g_next_tensor_id = 1UL;

/* ── Internal helpers ───────────────────────────────────────────── */

static char *cog_tensor_strdup(const char *s)
{
    size_t len;
    char *copy;

    if (!s) {
        return NULL;
    }
    len = strlen(s) + 1U;
    copy = (char *)malloc(len);
    if (!copy) {
        return NULL;
    }
    memcpy(copy, s, len);
    return copy;
}

static size_t cog_tensor_elem_size(cog_tensor_type_t type)
{
    switch (type) {
    case COG_TENSOR_F32:  return sizeof(float);
    case COG_TENSOR_F64:  return sizeof(double);
    case COG_TENSOR_I32:  return sizeof(int32_t);
    case COG_TENSOR_BOOL: return sizeof(uint8_t);
    case COG_TENSOR_TV:   return 2U * sizeof(float);
    default:              return 0U;
    }
}

static double clamp01(double v)
{
    if (v < 0.0) {
        return 0.0;
    }
    if (v > 1.0) {
        return 1.0;
    }
    return v;
}

static int8_t round_to_i8(double v)
{
    long r;
    if (v >= 0.0) {
        r = (long)floor(v + 0.5);
    } else {
        r = (long)ceil(v - 0.5);
    }
    if (r > 127L) {
        r = 127L;
    } else if (r < -127L) {
        r = -127L;
    }
    return (int8_t)r;
}

static int compute_shape(int ndims, const int *dims, int *out_dims,
                         int *out_strides, size_t *out_nelem)
{
    size_t nelem = 1U;
    int i;

    if (ndims < 1 || ndims > COG_TENSOR_MAX_DIMS || !dims) {
        return -1;
    }
    for (i = ndims - 1; i >= 0; i--) {
        if (dims[i] <= 0) {
            return -1;
        }
        if ((size_t)dims[i] > COG_TENSOR_MAX_ELEM / nelem) {
            return -1;
        }
        out_dims[i] = dims[i];
        out_strides[i] = (int)nelem;
        nelem *= (size_t)dims[i];
    }
    if (nelem == 0U || nelem > COG_TENSOR_MAX_ELEM) {
        return -1;
    }
    *out_nelem = nelem;
    return 0;
}

static void softmax_row_f32(float *row, int n)
{
    double max_val;
    double sum = 0.0;
    int i;

    if (!row || n <= 0) {
        return;
    }
    max_val = (double)row[0];
    for (i = 1; i < n; i++) {
        if ((double)row[i] > max_val) {
            max_val = (double)row[i];
        }
    }
    for (i = 0; i < n; i++) {
        double e = exp((double)row[i] - max_val);
        row[i] = (float)e;
        sum += e;
    }
    if (sum > 1e-12) {
        for (i = 0; i < n; i++) {
            row[i] = (float)((double)row[i] / sum);
        }
    }
}

/* ── Tensor lifecycle & indexing ────────────────────────────────── */

cog_tensor_t *cog_tensor_create(cog_tensor_type_t type, int ndims, const int *dims)
{
    size_t elemsz = cog_tensor_elem_size(type);
    cog_tensor_t *t;
    int d[COG_TENSOR_MAX_DIMS];
    int s[COG_TENSOR_MAX_DIMS];
    size_t nelem = 0U;

    if (elemsz == 0U) {
        return NULL;
    }
    if (compute_shape(ndims, dims, d, s, &nelem) != 0) {
        return NULL;
    }

    t = (cog_tensor_t *)calloc(1U, sizeof(cog_tensor_t));
    if (!t) {
        return NULL;
    }
    t->data = calloc(nelem, elemsz);
    if (!t->data) {
        free(t);
        return NULL;
    }

    t->id = g_next_tensor_id++;
    t->type = type;
    t->ndims = ndims;
    memcpy(t->dims, d, (size_t)ndims * sizeof(int));
    memcpy(t->strides, s, (size_t)ndims * sizeof(int));
    t->nelem = nelem;
    t->refcount = 1;
    return t;
}

cog_tensor_t *cog_tensor_retain(cog_tensor_t *t)
{
    if (!t) {
        return NULL;
    }
    t->refcount++;
    return t;
}

void cog_tensor_release(cog_tensor_t *t)
{
    if (!t) {
        return;
    }
    t->refcount--;
    if (t->refcount > 0) {
        return;
    }
    free(t->data);
    t->data = NULL;
    free(t);
}

cog_tensor_t *cog_tensor_clone(const cog_tensor_t *t)
{
    cog_tensor_t *copy;
    size_t elemsz;

    if (!t) {
        return NULL;
    }
    copy = cog_tensor_create(t->type, t->ndims, t->dims);
    if (!copy) {
        return NULL;
    }
    elemsz = cog_tensor_elem_size(t->type);
    memcpy(copy->data, t->data, t->nelem * elemsz);
    return copy;
}

int cog_tensor_fill_f32(cog_tensor_t *t, float val)
{
    size_t i;

    if (!t || !t->data) {
        return -1;
    }
    switch (t->type) {
    case COG_TENSOR_F32: {
        float *fp = (float *)t->data;
        for (i = 0U; i < t->nelem; i++) {
            fp[i] = val;
        }
        return 0;
    }
    case COG_TENSOR_F64: {
        double *dp = (double *)t->data;
        for (i = 0U; i < t->nelem; i++) {
            dp[i] = (double)val;
        }
        return 0;
    }
    case COG_TENSOR_I32: {
        int32_t *ip = (int32_t *)t->data;
        for (i = 0U; i < t->nelem; i++) {
            ip[i] = (int32_t)val;
        }
        return 0;
    }
    case COG_TENSOR_BOOL: {
        uint8_t *bp = (uint8_t *)t->data;
        uint8_t b = (val != 0.0f) ? 1U : 0U;
        for (i = 0U; i < t->nelem; i++) {
            bp[i] = b;
        }
        return 0;
    }
    default:
        return -1;
    }
}

int cog_tensor_reshape(cog_tensor_t *t, int new_ndims, const int *new_dims)
{
    int d[COG_TENSOR_MAX_DIMS];
    int s[COG_TENSOR_MAX_DIMS];
    size_t nelem = 0U;

    if (!t) {
        return -1;
    }
    if (compute_shape(new_ndims, new_dims, d, s, &nelem) != 0) {
        return -1;
    }
    if (nelem != t->nelem) {
        return -1;
    }
    memset(t->dims, 0, sizeof(t->dims));
    memset(t->strides, 0, sizeof(t->strides));
    t->ndims = new_ndims;
    memcpy(t->dims, d, (size_t)new_ndims * sizeof(int));
    memcpy(t->strides, s, (size_t)new_ndims * sizeof(int));
    return 0;
}

long cog_tensor_index(const cog_tensor_t *t, const int *indices)
{
    long idx = 0L;
    int i;

    if (!t || !indices) {
        return -1L;
    }
    for (i = 0; i < t->ndims; i++) {
        if (indices[i] < 0 || indices[i] >= t->dims[i]) {
            return -1L;
        }
        idx += (long)indices[i] * (long)t->strides[i];
    }
    return idx;
}

float cog_tensor_get_f32(const cog_tensor_t *t, const int *indices)
{
    long idx = cog_tensor_index(t, indices);
    if (idx < 0L) {
        return 0.0f;
    }
    switch (t->type) {
    case COG_TENSOR_F32:  return ((const float *)t->data)[idx];
    case COG_TENSOR_F64:  return (float)((const double *)t->data)[idx];
    case COG_TENSOR_I32:  return (float)((const int32_t *)t->data)[idx];
    case COG_TENSOR_BOOL: return (float)((const uint8_t *)t->data)[idx];
    case COG_TENSOR_TV:   return ((const float *)t->data)[idx * 2L];
    default:              return 0.0f;
    }
}

int cog_tensor_set_f32(cog_tensor_t *t, const int *indices, float val)
{
    long idx = cog_tensor_index(t, indices);
    if (idx < 0L) {
        return -1;
    }
    switch (t->type) {
    case COG_TENSOR_F32:
        ((float *)t->data)[idx] = val;
        return 0;
    case COG_TENSOR_F64:
        ((double *)t->data)[idx] = (double)val;
        return 0;
    case COG_TENSOR_I32:
        ((int32_t *)t->data)[idx] = (int32_t)val;
        return 0;
    case COG_TENSOR_BOOL:
        ((uint8_t *)t->data)[idx] = (val != 0.0f) ? 1U : 0U;
        return 0;
    case COG_TENSOR_TV:
        ((float *)t->data)[idx * 2L] = (float)clamp01((double)val);
        return 0;
    default:
        return -1;
    }
}

int cog_tensor_get_tv(const cog_tensor_t *t, const int *indices, truth_value_t *out)
{
    long idx;
    const float *fp;

    if (!t || !out || t->type != COG_TENSOR_TV) {
        return -1;
    }
    idx = cog_tensor_index(t, indices);
    if (idx < 0L) {
        return -1;
    }
    fp = (const float *)t->data;
    out->strength = (double)fp[idx * 2L];
    out->confidence = (double)fp[idx * 2L + 1L];
    return 0;
}

int cog_tensor_set_tv(cog_tensor_t *t, const int *indices,
                      double strength, double confidence)
{
    long idx;
    float *fp;

    if (!t || t->type != COG_TENSOR_TV) {
        return -1;
    }
    idx = cog_tensor_index(t, indices);
    if (idx < 0L) {
        return -1;
    }
    fp = (float *)t->data;
    fp[idx * 2L] = (float)clamp01(strength);
    fp[idx * 2L + 1L] = (float)clamp01(confidence);
    return 0;
}

/* ── Einstein summation ─────────────────────────────────────────── */

cog_tensor_t *cog_tensor_einsum(const char *notation,
                                const cog_tensor_t *const *inputs,
                                int ninputs)
{
    int outdims[COG_TENSOR_MAX_DIMS];
    cog_tensor_t *out;
    int b, i, j, k;

    if (!notation || !inputs || ninputs < 1 || ninputs > 2) {
        return NULL;
    }
    for (i = 0; i < ninputs; i++) {
        if (!inputs[i] || inputs[i]->type != COG_TENSOR_F32) {
            return NULL;
        }
    }

    if (strcmp(notation, "i,i->") == 0) {
        const float *a;
        const float *bv;
        double sum = 0.0;
        if (ninputs != 2 || inputs[0]->ndims != 1 || inputs[1]->ndims != 1) {
            return NULL;
        }
        if (inputs[0]->dims[0] != inputs[1]->dims[0]) {
            return NULL;
        }
        outdims[0] = 1;
        out = cog_tensor_create(COG_TENSOR_F32, 1, outdims);
        if (!out) {
            return NULL;
        }
        a = (const float *)inputs[0]->data;
        bv = (const float *)inputs[1]->data;
        for (i = 0; i < inputs[0]->dims[0]; i++) {
            sum += (double)a[i] * (double)bv[i];
        }
        ((float *)out->data)[0] = (float)sum;
        return out;
    }

    if (strcmp(notation, "i,j->ij") == 0) {
        const float *a;
        const float *bv;
        float *op;
        if (ninputs != 2 || inputs[0]->ndims != 1 || inputs[1]->ndims != 1) {
            return NULL;
        }
        outdims[0] = inputs[0]->dims[0];
        outdims[1] = inputs[1]->dims[0];
        out = cog_tensor_create(COG_TENSOR_F32, 2, outdims);
        if (!out) {
            return NULL;
        }
        a = (const float *)inputs[0]->data;
        bv = (const float *)inputs[1]->data;
        op = (float *)out->data;
        for (i = 0; i < outdims[0]; i++) {
            for (j = 0; j < outdims[1]; j++) {
                op[i * outdims[1] + j] = (float)((double)a[i] * (double)bv[j]);
            }
        }
        return out;
    }

    if (strcmp(notation, "ij,j->i") == 0) {
        const float *m;
        const float *v;
        float *op;
        if (ninputs != 2 || inputs[0]->ndims != 2 || inputs[1]->ndims != 1) {
            return NULL;
        }
        if (inputs[0]->dims[1] != inputs[1]->dims[0]) {
            return NULL;
        }
        outdims[0] = inputs[0]->dims[0];
        out = cog_tensor_create(COG_TENSOR_F32, 1, outdims);
        if (!out) {
            return NULL;
        }
        m = (const float *)inputs[0]->data;
        v = (const float *)inputs[1]->data;
        op = (float *)out->data;
        for (i = 0; i < outdims[0]; i++) {
            double sum = 0.0;
            for (j = 0; j < inputs[0]->dims[1]; j++) {
                sum += (double)m[i * inputs[0]->dims[1] + j] * (double)v[j];
            }
            op[i] = (float)sum;
        }
        return out;
    }

    if (strcmp(notation, "ij,jk->ik") == 0) {
        const float *a;
        const float *bv;
        float *op;
        int m, n, p;
        if (ninputs != 2 || inputs[0]->ndims != 2 || inputs[1]->ndims != 2) {
            return NULL;
        }
        if (inputs[0]->dims[1] != inputs[1]->dims[0]) {
            return NULL;
        }
        m = inputs[0]->dims[0];
        n = inputs[0]->dims[1];
        p = inputs[1]->dims[1];
        outdims[0] = m;
        outdims[1] = p;
        out = cog_tensor_create(COG_TENSOR_F32, 2, outdims);
        if (!out) {
            return NULL;
        }
        a = (const float *)inputs[0]->data;
        bv = (const float *)inputs[1]->data;
        op = (float *)out->data;
        for (i = 0; i < m; i++) {
            for (k = 0; k < p; k++) {
                double sum = 0.0;
                for (j = 0; j < n; j++) {
                    sum += (double)a[i * n + j] * (double)bv[j * p + k];
                }
                op[i * p + k] = (float)sum;
            }
        }
        return out;
    }

    if (strcmp(notation, "ij->ji") == 0) {
        const float *a;
        float *op;
        int rows, cols;
        if (ninputs != 1 || inputs[0]->ndims != 2) {
            return NULL;
        }
        rows = inputs[0]->dims[0];
        cols = inputs[0]->dims[1];
        outdims[0] = cols;
        outdims[1] = rows;
        out = cog_tensor_create(COG_TENSOR_F32, 2, outdims);
        if (!out) {
            return NULL;
        }
        a = (const float *)inputs[0]->data;
        op = (float *)out->data;
        for (i = 0; i < rows; i++) {
            for (j = 0; j < cols; j++) {
                op[j * rows + i] = a[i * cols + j];
            }
        }
        return out;
    }

    if (strcmp(notation, "ii->") == 0) {
        const float *a;
        double sum = 0.0;
        int n;
        if (ninputs != 1 || inputs[0]->ndims != 2) {
            return NULL;
        }
        if (inputs[0]->dims[0] != inputs[0]->dims[1]) {
            return NULL;
        }
        n = inputs[0]->dims[0];
        outdims[0] = 1;
        out = cog_tensor_create(COG_TENSOR_F32, 1, outdims);
        if (!out) {
            return NULL;
        }
        a = (const float *)inputs[0]->data;
        for (i = 0; i < n; i++) {
            sum += (double)a[i * n + i];
        }
        ((float *)out->data)[0] = (float)sum;
        return out;
    }

    if (strcmp(notation, "ij,ij->ij") == 0) {
        const float *a;
        const float *bv;
        float *op;
        size_t idx;
        if (ninputs != 2 || inputs[0]->ndims != 2 || inputs[1]->ndims != 2) {
            return NULL;
        }
        if (inputs[0]->dims[0] != inputs[1]->dims[0] ||
            inputs[0]->dims[1] != inputs[1]->dims[1]) {
            return NULL;
        }
        outdims[0] = inputs[0]->dims[0];
        outdims[1] = inputs[0]->dims[1];
        out = cog_tensor_create(COG_TENSOR_F32, 2, outdims);
        if (!out) {
            return NULL;
        }
        a = (const float *)inputs[0]->data;
        bv = (const float *)inputs[1]->data;
        op = (float *)out->data;
        for (idx = 0U; idx < out->nelem; idx++) {
            op[idx] = (float)((double)a[idx] * (double)bv[idx]);
        }
        return out;
    }

    if (strcmp(notation, "bij,bjk->bik") == 0) {
        const float *a;
        const float *bv;
        float *op;
        int batches, m, n, p;
        if (ninputs != 2 || inputs[0]->ndims != 3 || inputs[1]->ndims != 3) {
            return NULL;
        }
        if (inputs[0]->dims[0] != inputs[1]->dims[0] ||
            inputs[0]->dims[2] != inputs[1]->dims[1]) {
            return NULL;
        }
        batches = inputs[0]->dims[0];
        m = inputs[0]->dims[1];
        n = inputs[0]->dims[2];
        p = inputs[1]->dims[2];
        outdims[0] = batches;
        outdims[1] = m;
        outdims[2] = p;
        out = cog_tensor_create(COG_TENSOR_F32, 3, outdims);
        if (!out) {
            return NULL;
        }
        a = (const float *)inputs[0]->data;
        bv = (const float *)inputs[1]->data;
        op = (float *)out->data;
        for (b = 0; b < batches; b++) {
            const float *ab = a + (size_t)b * (size_t)(m * n);
            const float *bb = bv + (size_t)b * (size_t)(n * p);
            float *ob = op + (size_t)b * (size_t)(m * p);
            for (i = 0; i < m; i++) {
                for (k = 0; k < p; k++) {
                    double sum = 0.0;
                    for (j = 0; j < n; j++) {
                        sum += (double)ab[i * n + j] * (double)bb[j * p + k];
                    }
                    ob[i * p + k] = (float)sum;
                }
            }
        }
        return out;
    }

    return NULL;
}

/* ── Differentiable PLN & neural-symbolic operations ────────────── */

int cog_tensor_softmax(cog_tensor_t *t)
{
    float *fp;
    int r;

    if (!t || t->type != COG_TENSOR_F32) {
        return -1;
    }
    fp = (float *)t->data;
    if (t->ndims == 1) {
        softmax_row_f32(fp, t->dims[0]);
        return 0;
    }
    if (t->ndims == 2) {
        for (r = 0; r < t->dims[0]; r++) {
            softmax_row_f32(fp + (size_t)r * (size_t)t->dims[1], t->dims[1]);
        }
        return 0;
    }
    return -1;
}

float cog_tensor_cosine_sim(const cog_tensor_t *a, const cog_tensor_t *b)
{
    const float *fa;
    const float *fb;
    double dot = 0.0;
    double na = 0.0;
    double nb = 0.0;
    double sim;
    int i;

    if (!a || !b || a->type != COG_TENSOR_F32 || b->type != COG_TENSOR_F32) {
        return 0.0f;
    }
    if (a->ndims != 1 || b->ndims != 1 || a->dims[0] != b->dims[0]) {
        return 0.0f;
    }
    fa = (const float *)a->data;
    fb = (const float *)b->data;
    for (i = 0; i < a->dims[0]; i++) {
        dot += (double)fa[i] * (double)fb[i];
        na += (double)fa[i] * (double)fa[i];
        nb += (double)fb[i] * (double)fb[i];
    }
    if (na < 1e-12 || nb < 1e-12) {
        return 0.0f;
    }
    sim = dot / (sqrt(na) * sqrt(nb));
    if (sim > 1.0) {
        sim = 1.0;
    } else if (sim < -1.0) {
        sim = -1.0;
    }
    return (float)sim;
}

truth_value_t cog_tensor_similarity_tv(const cog_tensor_t *a, const cog_tensor_t *b)
{
    truth_value_t tv;
    double sim;
    int dim;

    tv.strength = 0.0;
    tv.confidence = 0.0;
    if (!a || !b || a->type != COG_TENSOR_F32 || b->type != COG_TENSOR_F32 ||
        a->ndims != 1 || b->ndims != 1 || a->dims[0] != b->dims[0]) {
        return tv;
    }
    sim = (double)cog_tensor_cosine_sim(a, b);
    dim = a->dims[0];
    tv.strength = clamp01((sim + 1.0) * 0.5);
    /* Confidence scales smoothly with embedding dimensionality k / (k + 8) */
    tv.confidence = clamp01((double)dim / ((double)dim + 8.0));
    return tv;
}

cog_tensor_t *cog_tensor_attention_1d(const cog_tensor_t *query,
                                      const cog_tensor_t *key,
                                      const cog_tensor_t *value)
{
    const cog_tensor_t *inputs[2];
    cog_tensor_t *score_t;
    cog_tensor_t *out;
    double score;
    double weight;
    const float *vp;
    float *op;
    int i;

    if (!query || !key || !value ||
        query->type != COG_TENSOR_F32 ||
        key->type != COG_TENSOR_F32 ||
        value->type != COG_TENSOR_F32) {
        return NULL;
    }
    if (query->ndims != 1 || key->ndims != 1 || value->ndims != 1 ||
        query->dims[0] != key->dims[0]) {
        return NULL;
    }

    inputs[0] = query;
    inputs[1] = key;
    score_t = cog_tensor_einsum("i,i->", inputs, 2);
    if (!score_t) {
        return NULL;
    }
    score = (double)((const float *)score_t->data)[0] / sqrt((double)query->dims[0]);
    cog_tensor_release(score_t);
    weight = 1.0 / (1.0 + exp(-score));

    out = cog_tensor_create(COG_TENSOR_F32, 1, value->dims);
    if (!out) {
        return NULL;
    }
    vp = (const float *)value->data;
    op = (float *)out->data;
    for (i = 0; i < value->dims[0]; i++) {
        op[i] = (float)((double)vp[i] * weight);
    }
    return out;
}

cog_tensor_t *cog_tensor_scaled_dot_attention(const cog_tensor_t *q,
                                              const cog_tensor_t *k,
                                              const cog_tensor_t *v)
{
    const cog_tensor_t *single[1];
    const cog_tensor_t *pair[2];
    cog_tensor_t *kt;
    cog_tensor_t *scores;
    cog_tensor_t *out;
    double inv_sqrt_dk;
    size_t idx;
    float *sp;

    if (!q || !k || !v ||
        q->type != COG_TENSOR_F32 ||
        k->type != COG_TENSOR_F32 ||
        v->type != COG_TENSOR_F32) {
        return NULL;
    }
    if (q->ndims != 2 || k->ndims != 2 || v->ndims != 2) {
        return NULL;
    }
    if (q->dims[1] != k->dims[1] || k->dims[0] != v->dims[0]) {
        return NULL;
    }

    single[0] = k;
    kt = cog_tensor_einsum("ij->ji", single, 1);
    if (!kt) {
        return NULL;
    }

    pair[0] = q;
    pair[1] = kt;
    scores = cog_tensor_einsum("ij,jk->ik", pair, 2);
    cog_tensor_release(kt);
    if (!scores) {
        return NULL;
    }

    inv_sqrt_dk = 1.0 / sqrt((double)q->dims[1]);
    sp = (float *)scores->data;
    for (idx = 0U; idx < scores->nelem; idx++) {
        sp[idx] = (float)((double)sp[idx] * inv_sqrt_dk);
    }
    if (cog_tensor_softmax(scores) != 0) {
        cog_tensor_release(scores);
        return NULL;
    }

    pair[0] = scores;
    pair[1] = v;
    out = cog_tensor_einsum("ij,jk->ik", pair, 2);
    cog_tensor_release(scores);
    return out;
}

static int tv_shapes_match(const cog_tensor_t *a, const cog_tensor_t *b)
{
    int i;
    if (!a || !b || a->type != COG_TENSOR_TV || b->type != COG_TENSOR_TV) {
        return 0;
    }
    if (a->ndims != b->ndims) {
        return 0;
    }
    for (i = 0; i < a->ndims; i++) {
        if (a->dims[i] != b->dims[i]) {
            return 0;
        }
    }
    return 1;
}

cog_tensor_t *cog_tensor_pln_deduction(const cog_tensor_t *ab, const cog_tensor_t *a)
{
    cog_tensor_t *out;
    const float *fab;
    const float *fa;
    float *fo;
    size_t i;

    if (!tv_shapes_match(ab, a)) {
        return NULL;
    }
    out = cog_tensor_create(COG_TENSOR_TV, ab->ndims, ab->dims);
    if (!out) {
        return NULL;
    }
    fab = (const float *)ab->data;
    fa = (const float *)a->data;
    fo = (float *)out->data;
    for (i = 0U; i < out->nelem; i++) {
        truth_value_t tv_ab;
        truth_value_t tv_a;
        truth_value_t *res;
        tv_ab.strength = (double)fab[i * 2U];
        tv_ab.confidence = (double)fab[i * 2U + 1U];
        tv_a.strength = (double)fa[i * 2U];
        tv_a.confidence = (double)fa[i * 2U + 1U];
        res = pln_deduction(&tv_ab, &tv_a);
        if (!res) {
            cog_tensor_release(out);
            return NULL;
        }
        fo[i * 2U] = (float)clamp01(res->strength);
        fo[i * 2U + 1U] = (float)clamp01(res->confidence);
        pln_tv_free(res);
    }
    return out;
}

cog_tensor_t *cog_tensor_pln_and(const cog_tensor_t *a, const cog_tensor_t *b)
{
    cog_tensor_t *out;
    const float *fa;
    const float *fb;
    float *fo;
    size_t i;

    if (!tv_shapes_match(a, b)) {
        return NULL;
    }
    out = cog_tensor_create(COG_TENSOR_TV, a->ndims, a->dims);
    if (!out) {
        return NULL;
    }
    fa = (const float *)a->data;
    fb = (const float *)b->data;
    fo = (float *)out->data;
    for (i = 0U; i < out->nelem; i++) {
        truth_value_t tva;
        truth_value_t tvb;
        truth_value_t *res;
        tva.strength = (double)fa[i * 2U];
        tva.confidence = (double)fa[i * 2U + 1U];
        tvb.strength = (double)fb[i * 2U];
        tvb.confidence = (double)fb[i * 2U + 1U];
        res = pln_and(&tva, &tvb);
        if (!res) {
            cog_tensor_release(out);
            return NULL;
        }
        fo[i * 2U] = (float)clamp01(res->strength);
        fo[i * 2U + 1U] = (float)clamp01(res->confidence);
        pln_tv_free(res);
    }
    return out;
}

cog_tensor_t *cog_tensor_pln_or(const cog_tensor_t *a, const cog_tensor_t *b)
{
    cog_tensor_t *out;
    const float *fa;
    const float *fb;
    float *fo;
    size_t i;

    if (!tv_shapes_match(a, b)) {
        return NULL;
    }
    out = cog_tensor_create(COG_TENSOR_TV, a->ndims, a->dims);
    if (!out) {
        return NULL;
    }
    fa = (const float *)a->data;
    fb = (const float *)b->data;
    fo = (float *)out->data;
    for (i = 0U; i < out->nelem; i++) {
        truth_value_t tva;
        truth_value_t tvb;
        truth_value_t *res;
        tva.strength = (double)fa[i * 2U];
        tva.confidence = (double)fa[i * 2U + 1U];
        tvb.strength = (double)fb[i * 2U];
        tvb.confidence = (double)fb[i * 2U + 1U];
        res = pln_or(&tva, &tvb);
        if (!res) {
            cog_tensor_release(out);
            return NULL;
        }
        fo[i * 2U] = (float)clamp01(res->strength);
        fo[i * 2U + 1U] = (float)clamp01(res->confidence);
        pln_tv_free(res);
    }
    return out;
}

cog_tensor_t *cog_tensor_pln_not(const cog_tensor_t *a)
{
    cog_tensor_t *out;
    const float *fa;
    float *fo;
    size_t i;

    if (!a || a->type != COG_TENSOR_TV) {
        return NULL;
    }
    out = cog_tensor_create(COG_TENSOR_TV, a->ndims, a->dims);
    if (!out) {
        return NULL;
    }
    fa = (const float *)a->data;
    fo = (float *)out->data;
    for (i = 0U; i < out->nelem; i++) {
        truth_value_t tva;
        truth_value_t *res;
        tva.strength = (double)fa[i * 2U];
        tva.confidence = (double)fa[i * 2U + 1U];
        res = pln_not(&tva);
        if (!res) {
            cog_tensor_release(out);
            return NULL;
        }
        fo[i * 2U] = (float)clamp01(res->strength);
        fo[i * 2U + 1U] = (float)clamp01(res->confidence);
        pln_tv_free(res);
    }
    return out;
}

int cog_tensor_to_tv(const cog_tensor_t *t, truth_value_t *out)
{
    int zero_idx[COG_TENSOR_MAX_DIMS];

    if (!t || !out || t->nelem == 0U) {
        return -1;
    }
    memset(zero_idx, 0, sizeof(zero_idx));
    if (t->type == COG_TENSOR_TV) {
        return cog_tensor_get_tv(t, zero_idx, out);
    }
    out->strength = clamp01((double)cog_tensor_get_f32(t, zero_idx));
    out->confidence = 0.9;
    return 0;
}

/* ── Q8_0 quantized block codec ─────────────────────────────────── */

cog_q8_tensor_t *cog_tensor_q8_quantize(const cog_tensor_t *src)
{
    cog_q8_tensor_t *q;
    const float *fp;
    size_t nblocks;
    size_t b;
    int j;

    if (!src || src->type != COG_TENSOR_F32 || src->nelem == 0U) {
        return NULL;
    }
    nblocks = (src->nelem + (size_t)COG_TENSOR_Q8_BLOCK - 1U) /
              (size_t)COG_TENSOR_Q8_BLOCK;

    q = (cog_q8_tensor_t *)calloc(1U, sizeof(cog_q8_tensor_t));
    if (!q) {
        return NULL;
    }
    q->blocks = (cog_q8_block_t *)calloc(nblocks, sizeof(cog_q8_block_t));
    if (!q->blocks) {
        free(q);
        return NULL;
    }
    q->nelem = src->nelem;
    q->nblocks = nblocks;
    q->ndims = src->ndims;
    memcpy(q->dims, src->dims, (size_t)src->ndims * sizeof(int));

    fp = (const float *)src->data;
    for (b = 0U; b < nblocks; b++) {
        size_t base = b * (size_t)COG_TENSOR_Q8_BLOCK;
        double amax = 0.0;
        double inv_scale = 0.0;

        for (j = 0; j < COG_TENSOR_Q8_BLOCK && (base + (size_t)j) < src->nelem; j++) {
            double av = fabs((double)fp[base + (size_t)j]);
            if (av > amax) {
                amax = av;
            }
        }
        q->blocks[b].scale = (float)(amax / 127.0);
        if (amax > 1e-12) {
            inv_scale = 127.0 / amax;
        }
        for (j = 0; j < COG_TENSOR_Q8_BLOCK; j++) {
            if ((base + (size_t)j) < src->nelem && inv_scale > 0.0) {
                q->blocks[b].qs[j] = round_to_i8((double)fp[base + (size_t)j] * inv_scale);
            } else {
                q->blocks[b].qs[j] = 0;
            }
        }
    }
    return q;
}

cog_tensor_t *cog_tensor_q8_dequantize(const cog_q8_tensor_t *q)
{
    cog_tensor_t *dst;
    float *fp;
    size_t b;
    int j;

    if (!q || !q->blocks || q->nelem == 0U) {
        return NULL;
    }
    dst = cog_tensor_create(COG_TENSOR_F32, q->ndims, q->dims);
    if (!dst) {
        return NULL;
    }
    fp = (float *)dst->data;
    for (b = 0U; b < q->nblocks; b++) {
        size_t base = b * (size_t)COG_TENSOR_Q8_BLOCK;
        double scale = (double)q->blocks[b].scale;
        for (j = 0; j < COG_TENSOR_Q8_BLOCK && (base + (size_t)j) < q->nelem; j++) {
            fp[base + (size_t)j] = (float)(scale * (double)q->blocks[b].qs[j]);
        }
    }
    return dst;
}

void cog_tensor_q8_free(cog_q8_tensor_t *q)
{
    if (!q) {
        return;
    }
    free(q->blocks);
    q->blocks = NULL;
    free(q);
}

/* ── Symbol embedding space ─────────────────────────────────────── */

cog_embed_space_t *cog_embed_space_create(int dim)
{
    cog_embed_space_t *space;

    if (dim <= 0 || (size_t)dim > COG_TENSOR_MAX_ELEM) {
        return NULL;
    }
    space = (cog_embed_space_t *)calloc(1U, sizeof(cog_embed_space_t));
    if (!space) {
        return NULL;
    }
    space->dim = dim;
    space->capacity = 32;
    space->entries = (cog_embed_entry_t *)calloc((size_t)space->capacity,
                                                 sizeof(cog_embed_entry_t));
    if (!space->entries) {
        free(space);
        return NULL;
    }
    return space;
}

void cog_embed_space_free(cog_embed_space_t *space)
{
    int i;
    if (!space) {
        return;
    }
    for (i = 0; i < space->count; i++) {
        free(space->entries[i].symbol);
        cog_tensor_release(space->entries[i].vec);
    }
    free(space->entries);
    free(space);
}

const cog_tensor_t *cog_embed_space_get_or_create(cog_embed_space_t *space,
                                                  const char *symbol)
{
    int i;
    int dims[1];
    cog_tensor_t *vec;
    uint32_t hash = 2166136261U;
    float *fp;
    double norm_sq = 0.0;
    double inv_norm;
    char *sym_copy;

    if (!space || !symbol || symbol[0] == '\0') {
        return NULL;
    }
    for (i = 0; i < space->count; i++) {
        if (strcmp(space->entries[i].symbol, symbol) == 0) {
            return space->entries[i].vec;
        }
    }

    if (space->count >= space->capacity) {
        int new_cap = space->capacity * 2;
        cog_embed_entry_t *grown = (cog_embed_entry_t *)realloc(
            space->entries, (size_t)new_cap * sizeof(cog_embed_entry_t));
        if (!grown) {
            return NULL;
        }
        space->entries = grown;
        space->capacity = new_cap;
    }

    dims[0] = space->dim;
    vec = cog_tensor_create(COG_TENSOR_F32, 1, dims);
    if (!vec) {
        return NULL;
    }
    sym_copy = cog_tensor_strdup(symbol);
    if (!sym_copy) {
        cog_tensor_release(vec);
        return NULL;
    }

    /* Deterministic FNV-1a seed + LCG expansion, then L2-normalize */
    for (i = 0; symbol[i] != '\0'; i++) {
        hash ^= (uint32_t)(unsigned char)symbol[i];
        hash *= 16777619U;
    }
    fp = (float *)vec->data;
    for (i = 0; i < space->dim; i++) {
        double v;
        hash = hash * 1103515245U + 12345U;
        v = ((double)(hash % 10000U) / 10000.0) * 2.0 - 1.0;
        fp[i] = (float)v;
        norm_sq += v * v;
    }
    if (norm_sq > 1e-12) {
        inv_norm = 1.0 / sqrt(norm_sq);
        for (i = 0; i < space->dim; i++) {
            fp[i] = (float)((double)fp[i] * inv_norm);
        }
    }

    space->entries[space->count].symbol = sym_copy;
    space->entries[space->count].vec = vec;
    space->count++;
    return vec;
}

const char *cog_embed_space_nearest(const cog_embed_space_t *space,
                                    const cog_tensor_t *query,
                                    float *sim_out)
{
    int i;
    int best = -1;
    float best_sim = -2.0f;

    if (!space || !query || space->count == 0 ||
        query->type != COG_TENSOR_F32 || query->ndims != 1 ||
        query->dims[0] != space->dim) {
        return NULL;
    }
    for (i = 0; i < space->count; i++) {
        float s = cog_tensor_cosine_sim(query, space->entries[i].vec);
        if (s > best_sim) {
            best_sim = s;
            best = i;
        }
    }
    if (best < 0) {
        return NULL;
    }
    if (sim_out) {
        *sim_out = best_sim;
    }
    return space->entries[best].symbol;
}

/* ── AtomSpace bridge ───────────────────────────────────────────── */

cog_tensor_t *cog_tensor_atomspace_export_tv(const atomspace_t *as)
{
    cog_tensor_t *t;
    int dims[1];
    int i;

    if (!as || as->natoms <= 0) {
        return NULL;
    }
    dims[0] = as->natoms;
    t = cog_tensor_create(COG_TENSOR_TV, 1, dims);
    if (!t) {
        return NULL;
    }
    for (i = 0; i < as->natoms; i++) {
        int idx[1];
        idx[0] = i;
        if (as->atoms[i] && as->atoms[i]->tv) {
            cog_tensor_set_tv(t, idx,
                              as->atoms[i]->tv->strength,
                              as->atoms[i]->tv->confidence);
        } else {
            cog_tensor_set_tv(t, idx, 0.5, 0.0);
        }
    }
    return t;
}

int cog_tensor_atomspace_sync_sti(atomspace_t *as,
                                  const cog_tensor_t *logits,
                                  int sti_budget)
{
    cog_tensor_t *weights;
    const float *wp;
    int i;

    if (!as || !logits || as->natoms <= 0 ||
        logits->type != COG_TENSOR_F32 || logits->ndims != 1 ||
        logits->dims[0] != as->natoms) {
        return -1;
    }
    weights = cog_tensor_clone(logits);
    if (!weights) {
        return -1;
    }
    if (cog_tensor_softmax(weights) != 0) {
        cog_tensor_release(weights);
        return -1;
    }
    wp = (const float *)weights->data;
    for (i = 0; i < as->natoms; i++) {
        long updated;
        if (!as->atoms[i]) {
            continue;
        }
        updated = (long)as->atoms[i]->av.sti +
                  (long)floor((double)wp[i] * (double)sti_budget + 0.5);
        if (updated > 32767L) {
            updated = 32767L;
        } else if (updated < -32768L) {
            updated = -32768L;
        }
        as->atoms[i]->av.sti = (short)updated;
    }
    cog_tensor_release(weights);
    return as->natoms;
}
