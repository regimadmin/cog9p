/*
 * include/plan9cog/cogtensor.h
 *
 * Portable ISO C99 Cognitive Tensor Logic Engine for Plan9Cog / OpenCog.
 *
 * Provides a portable counterpart to the Plan 9 kernel tensor subsystem
 * (sys/src/9/port/cogtensor.c) and the coggml-kernel agent specification,
 * unifying multi-dimensional tensors, Einstein summation contractions,
 * differentiable PLN truth-value operations, scaled dot-product attention,
 * deterministic symbol embeddings, Q8_0 quantized block codecs, and
 * AtomSpace truth/attention bridges.
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef PLAN9COG_COGTENSOR_H
#define PLAN9COG_COGTENSOR_H

#include <stddef.h>
#include <stdint.h>
#include <plan9cog/atomspace.h>
#include <plan9cog/pln.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Limits and constants ───────────────────────────────────────── */

#define COG_TENSOR_MAX_DIMS     8
#define COG_TENSOR_MAX_ELEM     65536UL
#define COG_TENSOR_EMBED_DIM    64
#define COG_TENSOR_Q8_BLOCK     32

/* ── Element types (mirrors sys/src/9/port/cogtensor.c) ─────────── */

typedef enum cog_tensor_type {
    COG_TENSOR_F32  = 0,  /* 32-bit IEEE float                        */
    COG_TENSOR_F64  = 1,  /* 64-bit IEEE double                       */
    COG_TENSOR_I32  = 2,  /* 32-bit signed integer                    */
    COG_TENSOR_BOOL = 3,  /* 8-bit boolean (0 or 1)                   */
    COG_TENSOR_TV   = 4   /* PLN truth value pair (strength, conf)    */
} cog_tensor_type_t;

/* ── Tensor object ──────────────────────────────────────────────── */

typedef struct cog_tensor {
    unsigned long     id;
    cog_tensor_type_t type;
    int               ndims;
    int               dims[COG_TENSOR_MAX_DIMS];
    int               strides[COG_TENSOR_MAX_DIMS];
    size_t            nelem;
    void             *data;
    int               refcount;
} cog_tensor_t;

/* ── Q8_0 quantized tensor block (GGML-compatible 32-element block) ─ */

typedef struct cog_q8_block {
    float  scale;
    int8_t qs[COG_TENSOR_Q8_BLOCK];
} cog_q8_block_t;

typedef struct cog_q8_tensor {
    size_t          nelem;
    size_t          nblocks;
    int             ndims;
    int             dims[COG_TENSOR_MAX_DIMS];
    cog_q8_block_t *blocks;
} cog_q8_tensor_t;

/* ── Symbol embedding space ─────────────────────────────────────── */

typedef struct cog_embed_entry {
    char         *symbol;
    cog_tensor_t *vec;
} cog_embed_entry_t;

typedef struct cog_embed_space {
    int                dim;
    cog_embed_entry_t *entries;
    int                count;
    int                capacity;
} cog_embed_space_t;

/* ── Tensor lifecycle & indexing ────────────────────────────────── */

cog_tensor_t *cog_tensor_create(cog_tensor_type_t type, int ndims, const int *dims);
cog_tensor_t *cog_tensor_retain(cog_tensor_t *t);
void          cog_tensor_release(cog_tensor_t *t);
cog_tensor_t *cog_tensor_clone(const cog_tensor_t *t);
int           cog_tensor_fill_f32(cog_tensor_t *t, float val);
int           cog_tensor_reshape(cog_tensor_t *t, int new_ndims, const int *new_dims);

/* Multi-dimensional linear index; returns -1 on invalid/out-of-bounds */
long  cog_tensor_index(const cog_tensor_t *t, const int *indices);
float cog_tensor_get_f32(const cog_tensor_t *t, const int *indices);
int   cog_tensor_set_f32(cog_tensor_t *t, const int *indices, float val);
int   cog_tensor_get_tv(const cog_tensor_t *t, const int *indices, truth_value_t *out);
int   cog_tensor_set_tv(cog_tensor_t *t, const int *indices, double strength, double confidence);

/* ── Einstein summation ─────────────────────────────────────────── */

/*
 * Supported notations (COG_TENSOR_F32 inputs):
 *   "i,i->"       : 1D dot product (returns 1-element 1D tensor)
 *   "i,j->ij"     : 1D outer product (returns 2D tensor)
 *   "ij,j->i"     : 2D matrix-vector product (returns 1D tensor)
 *   "ij,jk->ik"   : 2D matrix multiplication (returns 2D tensor)
 *   "ij->ji"      : 2D transpose (returns 2D tensor)
 *   "ii->"        : 2D trace of square matrix (returns 1-element 1D tensor)
 *   "ij,ij->ij"   : 2D Hadamard product (returns 2D tensor)
 *   "bij,bjk->bik": 3D batched matrix multiplication (returns 3D tensor)
 */
cog_tensor_t *cog_tensor_einsum(const char *notation,
                                const cog_tensor_t *const *inputs,
                                int ninputs);

/* ── Differentiable PLN & neural-symbolic operations ────────────── */

int           cog_tensor_softmax(cog_tensor_t *t);
float         cog_tensor_cosine_sim(const cog_tensor_t *a, const cog_tensor_t *b);
truth_value_t cog_tensor_similarity_tv(const cog_tensor_t *a, const cog_tensor_t *b);

/* Single-vector scaled attention (mirrors sys/src/9/port/cogtensor.c) */
cog_tensor_t *cog_tensor_attention_1d(const cog_tensor_t *query,
                                      const cog_tensor_t *key,
                                      const cog_tensor_t *value);

/* Full 2D scaled dot-product attention: softmax(Q K^T / sqrt(d_k)) V */
cog_tensor_t *cog_tensor_scaled_dot_attention(const cog_tensor_t *q,
                                              const cog_tensor_t *k,
                                              const cog_tensor_t *v);

/* Elementwise tensor PLN operations on COG_TENSOR_TV tensors */
cog_tensor_t *cog_tensor_pln_deduction(const cog_tensor_t *ab, const cog_tensor_t *a);
cog_tensor_t *cog_tensor_pln_and(const cog_tensor_t *a, const cog_tensor_t *b);
cog_tensor_t *cog_tensor_pln_or(const cog_tensor_t *a, const cog_tensor_t *b);
cog_tensor_t *cog_tensor_pln_not(const cog_tensor_t *a);

/* Export first element of a tensor to a truth_value_t */
int cog_tensor_to_tv(const cog_tensor_t *t, truth_value_t *out);

/* ── Q8_0 quantized block codec ─────────────────────────────────── */

cog_q8_tensor_t *cog_tensor_q8_quantize(const cog_tensor_t *src);
cog_tensor_t    *cog_tensor_q8_dequantize(const cog_q8_tensor_t *q);
void             cog_tensor_q8_free(cog_q8_tensor_t *q);

/* ── Symbol embedding space ─────────────────────────────────────── */

cog_embed_space_t *cog_embed_space_create(int dim);
void               cog_embed_space_free(cog_embed_space_t *space);

/* Deterministic, L2-normalized embedding for symbol; returns borrowed pointer */
const cog_tensor_t *cog_embed_space_get_or_create(cog_embed_space_t *space,
                                                  const char *symbol);

/* Find nearest stored symbol to query vector by cosine similarity */
const char *cog_embed_space_nearest(const cog_embed_space_t *space,
                                    const cog_tensor_t *query,
                                    float *sim_out);

/* ── AtomSpace bridge ───────────────────────────────────────────── */

/* Export all atoms' truth values into a 1D COG_TENSOR_TV tensor */
cog_tensor_t *cog_tensor_atomspace_export_tv(const atomspace_t *as);

/*
 * Distribute an integer STI attention budget across AtomSpace atoms using
 * softmax-normalized weights derived from a 1D COG_TENSOR_F32 logit vector.
 * Returns number of updated atoms, or -1 on error.
 */
int cog_tensor_atomspace_sync_sti(atomspace_t *as,
                                  const cog_tensor_t *logits,
                                  int sti_budget);

#ifdef __cplusplus
}
#endif

#endif /* PLAN9COG_COGTENSOR_H */
