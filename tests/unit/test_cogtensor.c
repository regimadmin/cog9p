/*
 * tests/unit/test_cogtensor.c
 *
 * Unit tests for the portable ISO C99 Cognitive Tensor Logic Engine
 * (include/plan9cog/cogtensor.h, src/cogtensor.c).
 *
 * Covers tensor lifecycle, reference counting, reshape, typed accessors,
 * all 8 Einstein summation contractions, softmax, 1D/2D scaled dot-product
 * attention, differentiable PLN tensor truth-value rules, Q8_0 quantized
 * round-trip accuracy, deterministic symbol embeddings, and AtomSpace bridges.
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "../test_macros.h"
#include <plan9cog/cogtensor.h>

#include <math.h>
#include <string.h>

#define ASSERT_EQ(a, b) ASSERT((a) == (b))
#define ASSERT_DOUBLE_EQ(a, b, eps) \
    ASSERT(fabs((double)(a) - (double)(b)) <= (eps))

static void test_lifecycle_and_accessors(void)
{
    int dims[2] = {2, 3};
    int new_dims[2] = {3, 2};
    int bad_dims[2] = {2, 2};
    int idx[2];
    cog_tensor_t *t;
    cog_tensor_t *c;
    truth_value_t tv;

    TEST_CASE("Tensor lifecycle, refcounting, reshape, and accessors");

    /* Invalid shape rejections */
    ASSERT(cog_tensor_create(COG_TENSOR_F32, 0, dims) == NULL);
    ASSERT(cog_tensor_create(COG_TENSOR_F32, COG_TENSOR_MAX_DIMS + 1, dims) == NULL);
    {
        int zero_d[1] = {0};
        ASSERT(cog_tensor_create(COG_TENSOR_F32, 1, zero_d) == NULL);
    }

    t = cog_tensor_create(COG_TENSOR_F32, 2, dims);
    ASSERT(t != NULL);
    ASSERT_EQ(t->ndims, 2);
    ASSERT_EQ((int)t->nelem, 6);
    ASSERT_EQ(t->strides[0], 3);
    ASSERT_EQ(t->strides[1], 1);
    ASSERT_EQ(t->refcount, 1);

    ASSERT_EQ(cog_tensor_fill_f32(t, 2.5f), 0);
    idx[0] = 1; idx[1] = 2;
    ASSERT_DOUBLE_EQ(cog_tensor_get_f32(t, idx), 2.5, 1e-6);
    ASSERT_EQ(cog_tensor_set_f32(t, idx, 7.25f), 0);
    ASSERT_DOUBLE_EQ(cog_tensor_get_f32(t, idx), 7.25, 1e-6);

    /* Out-of-bounds index check */
    idx[0] = 2; idx[1] = 0;
    ASSERT_EQ((int)cog_tensor_index(t, idx), -1);
    ASSERT_EQ(cog_tensor_set_f32(t, idx, 1.0f), -1);

    /* Clone preserves contents */
    c = cog_tensor_clone(t);
    ASSERT(c != NULL);
    idx[0] = 1; idx[1] = 2;
    ASSERT_DOUBLE_EQ(cog_tensor_get_f32(c, idx), 7.25, 1e-6);

    /* Reshape valid vs invalid element count */
    ASSERT_EQ(cog_tensor_reshape(c, 2, bad_dims), -1);
    ASSERT_EQ(cog_tensor_reshape(c, 2, new_dims), 0);
    ASSERT_EQ(c->dims[0], 3);
    ASSERT_EQ(c->dims[1], 2);
    idx[0] = 2; idx[1] = 1;
    ASSERT_DOUBLE_EQ(cog_tensor_get_f32(c, idx), 7.25, 1e-6);

    /* Reference counting */
    ASSERT(cog_tensor_retain(t) == t);
    ASSERT_EQ(t->refcount, 2);
    cog_tensor_release(t);
    ASSERT_EQ(t->refcount, 1);
    cog_tensor_release(t);
    cog_tensor_release(c);

    /* Typed TV tensor + export */
    {
        int d1[1] = {2};
        int i0[1] = {0};
        cog_tensor_t *tvt = cog_tensor_create(COG_TENSOR_TV, 1, d1);
        ASSERT(tvt != NULL);
        ASSERT_EQ(cog_tensor_set_tv(tvt, i0, 0.82, 0.91), 0);
        ASSERT_EQ(cog_tensor_get_tv(tvt, i0, &tv), 0);
        ASSERT_DOUBLE_EQ(tv.strength, 0.82, 1e-5);
        ASSERT_DOUBLE_EQ(tv.confidence, 0.91, 1e-5);
        ASSERT_EQ(cog_tensor_to_tv(tvt, &tv), 0);
        ASSERT_DOUBLE_EQ(tv.strength, 0.82, 1e-5);
        cog_tensor_release(tvt);
    }
}

static void test_einsum_contractions(void)
{
    int d3[1] = {3};
    int d23[2] = {2, 3};
    int d32[2] = {3, 2};
    int d22[2] = {2, 2};
    int d222[3] = {2, 2, 2};
    int i;
    int idx2[2];
    int idx1[1];
    cog_tensor_t *v1;
    cog_tensor_t *v2;
    cog_tensor_t *m1;
    cog_tensor_t *m2;
    cog_tensor_t *out;
    const cog_tensor_t *pair[2];
    const cog_tensor_t *single[1];

    TEST_CASE("Einstein summation contractions (8 patterns)");

    /* 1. Dot product i,i-> */
    v1 = cog_tensor_create(COG_TENSOR_F32, 1, d3);
    v2 = cog_tensor_create(COG_TENSOR_F32, 1, d3);
    for (i = 0; i < 3; i++) {
        idx1[0] = i;
        cog_tensor_set_f32(v1, idx1, (float)(i + 1));       /* [1, 2, 3] */
        cog_tensor_set_f32(v2, idx1, (float)(10 * (i + 1))); /* [10, 20, 30] */
    }
    pair[0] = v1; pair[1] = v2;
    out = cog_tensor_einsum("i,i->", pair, 2);
    ASSERT(out != NULL);
    idx1[0] = 0;
    ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx1), 140.0, 1e-5);
    cog_tensor_release(out);

    /* 2. Outer product i,j->ij */
    out = cog_tensor_einsum("i,j->ij", pair, 2);
    ASSERT(out != NULL);
    ASSERT_EQ(out->dims[0], 3);
    ASSERT_EQ(out->dims[1], 3);
    idx2[0] = 2; idx2[1] = 1; /* 3 * 20 = 60 */
    ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 60.0, 1e-5);
    cog_tensor_release(out);

    /* 3. Matrix-vector ij,j->i */
    m1 = cog_tensor_create(COG_TENSOR_F32, 2, d23);
    /* [[1,2,3],[4,5,6]] */
    for (i = 0; i < 6; i++) {
        ((float *)m1->data)[i] = (float)(i + 1);
    }
    pair[0] = m1; pair[1] = v1;
    out = cog_tensor_einsum("ij,j->i", pair, 2);
    ASSERT(out != NULL);
    ASSERT_EQ(out->ndims, 1);
    idx1[0] = 0; ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx1), 14.0, 1e-5);
    idx1[0] = 1; ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx1), 32.0, 1e-5);
    cog_tensor_release(out);

    /* 4. Matrix multiply ij,jk->ik */
    m2 = cog_tensor_create(COG_TENSOR_F32, 2, d32);
    /* [[7,8],[9,10],[11,12]] */
    for (i = 0; i < 6; i++) {
        ((float *)m2->data)[i] = (float)(i + 7);
    }
    pair[0] = m1; pair[1] = m2;
    out = cog_tensor_einsum("ij,jk->ik", pair, 2);
    ASSERT(out != NULL);
    ASSERT_EQ(out->dims[0], 2);
    ASSERT_EQ(out->dims[1], 2);
    idx2[0] = 0; idx2[1] = 0; ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 58.0, 1e-4);
    idx2[0] = 0; idx2[1] = 1; ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 64.0, 1e-4);
    idx2[0] = 1; idx2[1] = 0; ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 139.0, 1e-4);
    idx2[0] = 1; idx2[1] = 1; ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 154.0, 1e-4);

    /* 5. Trace ii-> on the 2x2 product (58 + 154 = 212) */
    single[0] = out;
    {
        cog_tensor_t *tr = cog_tensor_einsum("ii->", single, 1);
        ASSERT(tr != NULL);
        idx1[0] = 0;
        ASSERT_DOUBLE_EQ(cog_tensor_get_f32(tr, idx1), 212.0, 1e-4);
        cog_tensor_release(tr);
    }
    cog_tensor_release(out);

    /* 6. Transpose ij->ji */
    single[0] = m1;
    out = cog_tensor_einsum("ij->ji", single, 1);
    ASSERT(out != NULL);
    ASSERT_EQ(out->dims[0], 3);
    ASSERT_EQ(out->dims[1], 2);
    idx2[0] = 2; idx2[1] = 1;
    ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 6.0, 1e-5);
    cog_tensor_release(out);

    /* 7. Hadamard ij,ij->ij */
    {
        cog_tensor_t *h1 = cog_tensor_create(COG_TENSOR_F32, 2, d22);
        cog_tensor_t *h2 = cog_tensor_create(COG_TENSOR_F32, 2, d22);
        cog_tensor_fill_f32(h1, 3.0f);
        cog_tensor_fill_f32(h2, 4.0f);
        pair[0] = h1; pair[1] = h2;
        out = cog_tensor_einsum("ij,ij->ij", pair, 2);
        ASSERT(out != NULL);
        idx2[0] = 1; idx2[1] = 1;
        ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 12.0, 1e-5);
        cog_tensor_release(out);
        cog_tensor_release(h1);
        cog_tensor_release(h2);
    }

    /* 8. Batched matmul bij,bjk->bik */
    {
        cog_tensor_t *ba = cog_tensor_create(COG_TENSOR_F32, 3, d222);
        cog_tensor_t *bb = cog_tensor_create(COG_TENSOR_F32, 3, d222);
        int idx3[3];
        /* Batch 0: I * 2I = 2I; Batch 1: 3*ones * ones = 6*ones */
        ((float *)ba->data)[0] = 1.0f; ((float *)ba->data)[3] = 1.0f;
        ((float *)bb->data)[0] = 2.0f; ((float *)bb->data)[3] = 2.0f;
        for (i = 4; i < 8; i++) {
            ((float *)ba->data)[i] = 3.0f;
            ((float *)bb->data)[i] = 1.0f;
        }
        pair[0] = ba; pair[1] = bb;
        out = cog_tensor_einsum("bij,bjk->bik", pair, 2);
        ASSERT(out != NULL);
        idx3[0] = 0; idx3[1] = 0; idx3[2] = 0;
        ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx3), 2.0, 1e-5);
        idx3[0] = 1; idx3[1] = 1; idx3[2] = 0;
        ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx3), 6.0, 1e-5);
        cog_tensor_release(out);
        cog_tensor_release(ba);
        cog_tensor_release(bb);
    }

    /* Unknown notation rejected cleanly */
    pair[0] = v1; pair[1] = v2;
    ASSERT(cog_tensor_einsum("xyz->z", pair, 2) == NULL);

    cog_tensor_release(v1);
    cog_tensor_release(v2);
    cog_tensor_release(m1);
    cog_tensor_release(m2);
}

static void test_softmax_and_attention(void)
{
    int d3[1] = {3};
    int d22[2] = {2, 2};
    cog_tensor_t *sm;
    cog_tensor_t *q;
    cog_tensor_t *k;
    cog_tensor_t *v;
    cog_tensor_t *out;
    double sum = 0.0;
    int i;
    int idx1[1];
    int idx2[2];

    TEST_CASE("Softmax, cosine similarity TV, and 1D/2D scaled dot-product attention");

    /* Softmax sums to 1.0 and preserves ordering even for large shifted logits */
    sm = cog_tensor_create(COG_TENSOR_F32, 1, d3);
    ((float *)sm->data)[0] = 100.0f;
    ((float *)sm->data)[1] = 101.0f;
    ((float *)sm->data)[2] = 102.0f;
    ASSERT_EQ(cog_tensor_softmax(sm), 0);
    for (i = 0; i < 3; i++) {
        idx1[0] = i;
        sum += (double)cog_tensor_get_f32(sm, idx1);
    }
    ASSERT_DOUBLE_EQ(sum, 1.0, 1e-5);
    ASSERT(((float *)sm->data)[2] > ((float *)sm->data)[1]);
    ASSERT(((float *)sm->data)[1] > ((float *)sm->data)[0]);
    cog_tensor_release(sm);

    /* 1D attention */
    q = cog_tensor_create(COG_TENSOR_F32, 1, d3);
    k = cog_tensor_create(COG_TENSOR_F32, 1, d3);
    v = cog_tensor_create(COG_TENSOR_F32, 1, d3);
    cog_tensor_fill_f32(q, 1.0f);
    cog_tensor_fill_f32(k, 1.0f);
    cog_tensor_fill_f32(v, 2.0f);
    out = cog_tensor_attention_1d(q, k, v);
    ASSERT(out != NULL);
    /* score = 3 / sqrt(3) = sqrt(3); sigmoid(sqrt(3)) ~= 0.849674; *2 ~= 1.699348 */
    idx1[0] = 0;
    ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx1), 1.699348, 1e-3);
    cog_tensor_release(out);

    /* Cosine similarity & similarity TV */
    ASSERT_DOUBLE_EQ(cog_tensor_cosine_sim(q, k), 1.0, 1e-5);
    {
        truth_value_t stv = cog_tensor_similarity_tv(q, k);
        ASSERT_DOUBLE_EQ(stv.strength, 1.0, 1e-5);
        ASSERT(stv.confidence > 0.2);
    }
    cog_tensor_release(q);
    cog_tensor_release(k);
    cog_tensor_release(v);

    /* 2D Scaled Dot-Product Attention: Q=[[10,0],[0,10]], K=[[10,0],[0,10]], V=[[1,2],[3,4]] */
    q = cog_tensor_create(COG_TENSOR_F32, 2, d22);
    k = cog_tensor_create(COG_TENSOR_F32, 2, d22);
    v = cog_tensor_create(COG_TENSOR_F32, 2, d22);
    ((float *)q->data)[0] = 10.0f; ((float *)q->data)[3] = 10.0f;
    ((float *)k->data)[0] = 10.0f; ((float *)k->data)[3] = 10.0f;
    ((float *)v->data)[0] = 1.0f;  ((float *)v->data)[1] = 2.0f;
    ((float *)v->data)[2] = 3.0f;  ((float *)v->data)[3] = 4.0f;
    out = cog_tensor_scaled_dot_attention(q, k, v);
    ASSERT(out != NULL);
    /* Sharp attention selects row 0 -> [1,2], row 1 -> [3,4] */
    idx2[0] = 0; idx2[1] = 0; ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 1.0, 1e-4);
    idx2[0] = 0; idx2[1] = 1; ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 2.0, 1e-4);
    idx2[0] = 1; idx2[1] = 0; ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 3.0, 1e-4);
    idx2[0] = 1; idx2[1] = 1; ASSERT_DOUBLE_EQ(cog_tensor_get_f32(out, idx2), 4.0, 1e-4);
    cog_tensor_release(out);
    cog_tensor_release(q);
    cog_tensor_release(k);
    cog_tensor_release(v);
}

static void test_tensor_pln_ops(void)
{
    int d2[1] = {2};
    int i0[1] = {0};
    int i1[1] = {1};
    cog_tensor_t *ta;
    cog_tensor_t *tb;
    cog_tensor_t *ded;
    cog_tensor_t *tand;
    cog_tensor_t *tor;
    cog_tensor_t *tnot;
    truth_value_t tv;

    TEST_CASE("Differentiable tensor PLN deduction, AND, OR, NOT");

    ta = cog_tensor_create(COG_TENSOR_TV, 1, d2);
    tb = cog_tensor_create(COG_TENSOR_TV, 1, d2);
    cog_tensor_set_tv(ta, i0, 0.8, 0.9);
    cog_tensor_set_tv(ta, i1, 0.5, 0.6);
    cog_tensor_set_tv(tb, i0, 0.9, 0.8);
    cog_tensor_set_tv(tb, i1, 0.4, 0.7);

    ded = cog_tensor_pln_deduction(ta, tb);
    ASSERT(ded != NULL);
    ASSERT_EQ(cog_tensor_get_tv(ded, i0, &tv), 0);
    ASSERT_DOUBLE_EQ(tv.strength, 0.72, 1e-5);
    ASSERT(tv.confidence > 0.0 && tv.confidence <= 0.9);

    tand = cog_tensor_pln_and(ta, tb);
    ASSERT(tand != NULL);
    ASSERT_EQ(cog_tensor_get_tv(tand, i0, &tv), 0);
    ASSERT_DOUBLE_EQ(tv.strength, 0.72, 1e-5);

    tor = cog_tensor_pln_or(ta, tb);
    ASSERT(tor != NULL);
    ASSERT_EQ(cog_tensor_get_tv(tor, i0, &tv), 0);
    ASSERT_DOUBLE_EQ(tv.strength, 0.98, 1e-5);

    tnot = cog_tensor_pln_not(ta);
    ASSERT(tnot != NULL);
    ASSERT_EQ(cog_tensor_get_tv(tnot, i0, &tv), 0);
    ASSERT_DOUBLE_EQ(tv.strength, 0.2, 1e-5);
    ASSERT_DOUBLE_EQ(tv.confidence, 0.9, 1e-5);

    cog_tensor_release(ta);
    cog_tensor_release(tb);
    cog_tensor_release(ded);
    cog_tensor_release(tand);
    cog_tensor_release(tor);
    cog_tensor_release(tnot);
}

static void test_q8_quantization(void)
{
    int dims[1] = {40}; /* Spans 2 Q8_0 blocks (32 + 8) */
    cog_tensor_t *src;
    cog_q8_tensor_t *q;
    cog_tensor_t *dst;
    int i;
    double max_err = 0.0;

    TEST_CASE("Q8_0 quantized tensor block round-trip");

    src = cog_tensor_create(COG_TENSOR_F32, 1, dims);
    ASSERT(src != NULL);
    for (i = 0; i < 40; i++) {
        ((float *)src->data)[i] = (float)sin((double)i * 0.25) * 3.5f;
    }

    q = cog_tensor_q8_quantize(src);
    ASSERT(q != NULL);
    ASSERT_EQ((int)q->nblocks, 2);
    ASSERT_EQ((int)q->nelem, 40);

    dst = cog_tensor_q8_dequantize(q);
    ASSERT(dst != NULL);
    for (i = 0; i < 40; i++) {
        double err = fabs((double)((float *)src->data)[i] -
                          (double)((float *)dst->data)[i]);
        if (err > max_err) {
            max_err = err;
        }
    }
    /* Q8_0 max error <= max_abs / 254 ~= 0.014 */
    ASSERT(max_err < 0.02);

    cog_tensor_release(src);
    cog_tensor_release(dst);
    cog_tensor_q8_free(q);
}

static void test_embeddings_and_atomspace_bridge(void)
{
    cog_embed_space_t *space;
    const cog_tensor_t *e_cat;
    const cog_tensor_t *e_cat2;
    const cog_tensor_t *e_dog;
    const cog_tensor_t *e_plan9;
    float sim = 0.0f;
    const char *nearest;
    atomspace_t *as;
    atom_t *a0;
    atom_t *a1;
    atom_t *a2;
    cog_tensor_t *tv_export;
    cog_tensor_t *logits;
    truth_value_t tv;
    int idx[1];
    int d3[1] = {3};

    TEST_CASE("Symbol embedding space and AtomSpace TV/STI bridge");

    space = cog_embed_space_create(COG_TENSOR_EMBED_DIM);
    ASSERT(space != NULL);

    e_cat = cog_embed_space_get_or_create(space, "Cat");
    e_cat2 = cog_embed_space_get_or_create(space, "Cat");
    e_dog = cog_embed_space_get_or_create(space, "Dog");
    e_plan9 = cog_embed_space_get_or_create(space, "Plan9");
    ASSERT(e_cat != NULL);
    ASSERT(e_cat == e_cat2);
    ASSERT(e_dog != NULL && e_plan9 != NULL);
    ASSERT_EQ(space->count, 3);
    ASSERT_DOUBLE_EQ(cog_tensor_cosine_sim(e_cat, e_cat2), 1.0, 1e-5);
    ASSERT(fabs((double)cog_tensor_cosine_sim(e_cat, e_dog)) < 0.99);

    nearest = cog_embed_space_nearest(space, e_plan9, &sim);
    ASSERT(nearest != NULL);
    ASSERT_STR_EQ(nearest, "Plan9");
    ASSERT_DOUBLE_EQ(sim, 1.0, 1e-5);
    cog_embed_space_free(space);

    /* AtomSpace export TV and sync STI */
    as = atomspace_create();
    ASSERT(as != NULL);
    a0 = atom_create_node_typed("Socrates", CONCEPT_NODE);
    a1 = atom_create_node_typed("Human", CONCEPT_NODE);
    a2 = atom_create_node_typed("Mortal", CONCEPT_NODE);
    a0->tv = tv_create(0.95, 0.90);
    a1->tv = tv_create(0.80, 0.85);
    /* Leave a2->tv NULL to verify fallback (0.5, 0.0) */
    a0->av.sti = 10;
    a1->av.sti = 10;
    a2->av.sti = 10;
    atomspace_add(as, a0);
    atomspace_add(as, a1);
    atomspace_add(as, a2);

    tv_export = cog_tensor_atomspace_export_tv(as);
    ASSERT(tv_export != NULL);
    ASSERT_EQ((int)tv_export->nelem, 3);
    idx[0] = 0; ASSERT_EQ(cog_tensor_get_tv(tv_export, idx, &tv), 0);
    ASSERT_DOUBLE_EQ(tv.strength, 0.95, 1e-5);
    idx[0] = 2; ASSERT_EQ(cog_tensor_get_tv(tv_export, idx, &tv), 0);
    ASSERT_DOUBLE_EQ(tv.strength, 0.5, 1e-5);
    ASSERT_DOUBLE_EQ(tv.confidence, 0.0, 1e-5);
    cog_tensor_release(tv_export);

    logits = cog_tensor_create(COG_TENSOR_F32, 1, d3);
    ((float *)logits->data)[0] = 0.0f;
    ((float *)logits->data)[1] = 2.0f;
    ((float *)logits->data)[2] = 5.0f;
    ASSERT_EQ(cog_tensor_atomspace_sync_sti(as, logits, 100), 3);
    /* Highest logit atom (a2) gets largest STI boost */
    ASSERT(a2->av.sti > a1->av.sti);
    ASSERT(a1->av.sti > a0->av.sti);
    ASSERT(a2->av.sti >= 90);
    cog_tensor_release(logits);
    atomspace_free(as);
}

int main(void)
{
    printf("=== Portable ISO C99 Cognitive Tensor Logic Unit Tests ===\n");
    test_lifecycle_and_accessors();
    test_einsum_contractions();
    test_softmax_and_attention();
    test_tensor_pln_ops();
    test_q8_quantization();
    test_embeddings_and_atomspace_bridge();
    return TEST_SUMMARY();
}
