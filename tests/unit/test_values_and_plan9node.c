/*
 * tests/unit/test_values_and_plan9node.c
 *
 * Tests Phase 1-2 of the TruthValue -> Value migration (aligned with
 * opencog/atomspace #3145-#3165) and standalone Plan9Node + AtomFs synthetic
 * tree projection (aligned with opencog/cogserver/9p/AtomFs.h and #71-#76).
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <plan9cog/plan9cog.h>
#include "../test_macros.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static int approx(double a, double b)
{
    return fabs(a - b) < 1e-6;
}

/* Sample StreamValue producer for cogserver#75 testing */
typedef struct counter_ctx {
    int count;
} counter_ctx_t;

static cog_value_t *counter_next(void *ctx)
{
    counter_ctx_t *c = (counter_ctx_t *)ctx;
    c->count++;
    return cog_float_value_scalar((double)c->count * 0.25);
}

static void test_value_types_and_serialization(void)
{
    cog_value_t *bv, *fv, *sv, *lv, *uv, *clone;
    cog_value_t *items[2];
    char *s;
    int b = 0;
    double d0 = 0.0, d1 = 0.0;

    TEST_CASE("Value constructors, accessors, cloning, and Atomese rendering");

    bv = cog_bool_value_scalar(1);
    ASSERT(bv != NULL);
    ASSERT(bv->type == COG_VAL_BOOL);
    ASSERT(cog_value_as_bool(bv, &b) == 0 && b == 1);
    s = cog_value_to_string(bv);
    ASSERT(s != NULL);
    ASSERT_STR_EQ(s, "(BoolValue 1)");
    free(s);

    fv = cog_float_value_pair(0.85, 0.9);
    ASSERT(fv != NULL);
    ASSERT(cog_value_as_tv_pair(fv, &d0, &d1) == 0);
    ASSERT(approx(d0, 0.85) && approx(d1, 0.9));
    s = cog_value_to_string(fv);
    ASSERT_STR_EQ(s, "(FloatValue 0.85 0.9)");
    free(s);

    sv = cog_string_value_scalar("127.0.0.1");
    ASSERT(sv != NULL);
    ASSERT_STR_EQ(cog_value_as_string(sv, 0), "127.0.0.1");
    s = cog_value_to_string(sv);
    ASSERT_STR_EQ(s, "(StringValue \"127.0.0.1\")");
    free(s);

    items[0] = cog_value_clone(bv);
    items[1] = cog_value_clone(sv);
    lv = cog_link_value_create(items, 2);
    ASSERT(lv != NULL);
    clone = cog_value_clone(lv);
    ASSERT(cog_value_equal(lv, clone) == 1);
    s = cog_value_to_string(lv);
    ASSERT_STR_EQ(s, "(LinkValue (BoolValue 1) (StringValue \"127.0.0.1\"))");
    free(s);

    uv = cog_uniset_value_create(cog_value_clone(fv));
    ASSERT(uv != NULL);
    s = cog_value_to_string(uv);
    ASSERT_STR_EQ(s, "(UnisetValue (FloatValue 0.85 0.9))");
    free(s);

    cog_value_free(bv);
    cog_value_free(fv);
    cog_value_free(sv);
    cog_value_free(lv);
    cog_value_free(clone);
    cog_value_free(uv);
}

static void test_atom_value_map_and_tv_sync(void)
{
    atom_t *cat;
    double s = 0.0, c = 0.0;
    const cog_value_t *v;
    const char *keys[8];
    int nkeys;

    TEST_CASE("Atom PredicateNode-keyed Value map & legacy TruthValue sync");

    cat = atom_create_node_typed("Cat", CONCEPT_NODE);
    ASSERT(cat != NULL);

    /* Setting via atom_set_truth_value populates both COG_KEY_TRUTH_VALUE and legacy a->tv */
    ASSERT(atom_set_truth_value(cat, 0.92, 0.80) == 0);
    v = atom_get_value(cat, COG_KEY_TRUTH_VALUE);
    ASSERT(v != NULL && v->type == COG_VAL_FLOAT);
    ASSERT(cat->tv != NULL);
    ASSERT(approx(cat->tv->strength, 0.92) && approx(cat->tv->confidence, 0.80));
    ASSERT(atom_get_truth_value(cat, &s, &c) == 0);
    ASSERT(approx(s, 0.92) && approx(c, 0.80));

    /* Attaching a second arbitrary Value under another PredicateNode key */
    ASSERT(atom_set_value(cat, COG_KEY_SALIENCE, cog_float_value_scalar(0.75)) == 0);
    nkeys = atom_list_value_keys(cat, keys, 8);
    ASSERT(nkeys == 2);

    /* Updating COG_KEY_TRUTH_VALUE directly updates legacy a->tv automatically */
    ASSERT(atom_set_value(cat, COG_KEY_TRUTH_VALUE, cog_float_value_pair(0.65, 0.50)) == 0);
    ASSERT(approx(cat->tv->strength, 0.65) && approx(cat->tv->confidence, 0.50));

    /* Removing COG_KEY_TRUTH_VALUE clears legacy a->tv as well */
    ASSERT(atom_remove_value(cat, COG_KEY_TRUTH_VALUE) == 0);
    ASSERT(atom_get_value(cat, COG_KEY_TRUTH_VALUE) == NULL);
    ASSERT(cat->tv == NULL);

    /* Legacy direct mutation fallback still works */
    cat->tv = tv_create(0.40, 0.30);
    ASSERT(atom_get_truth_value(cat, &s, &c) == 0);
    ASSERT(approx(s, 0.40) && approx(c, 0.30));

    atom_free(cat);
}

static void test_value_native_pln(void)
{
    cog_value_t *ab, *a, *ded, *rev, *vand, *vor, *vnot, *btrue, *fwd;
    atom_t *imp, *pre, *x, *y;
    atom_t *targets[2];
    double s = 0.0, c = 0.0;

    TEST_CASE("Phase 2 Value-native PLN formulas (FloatValue & BoolValue)");

    ab = cog_float_value_pair(0.8, 0.9);
    a  = cog_float_value_pair(0.7, 0.8);
    ded = pln_val_deduction(ab, a);
    ASSERT(ded != NULL && ded->type == COG_VAL_FLOAT);
    ASSERT(cog_value_as_tv_pair(ded, &s, &c) == 0);
    ASSERT(s > 0.5 && s < 0.7 && c > 0.7);

    rev = pln_val_revision(ab, a);
    ASSERT(rev != NULL && cog_value_as_tv_pair(rev, &s, &c) == 0);
    ASSERT(c > 0.9);

    btrue = cog_bool_value_scalar(1);
    vand = pln_val_and(btrue, a);
    ASSERT(vand != NULL && cog_value_as_tv_pair(vand, &s, &c) == 0);
    ASSERT(approx(s, 0.7));

    vor = pln_val_or(ab, a);
    ASSERT(vor != NULL && cog_value_as_tv_pair(vor, &s, &c) == 0);
    ASSERT(approx(s, 0.94)); /* probabilistic union: 0.8 + 0.7 - 0.8*0.7 = 0.94 */

    /* Induction & Abduction on FloatValues */
    {
        cog_value_t *ind = pln_val_induction(ab, a);
        cog_value_t *abd = pln_val_abduction(ab, a);
        ASSERT(ind != NULL && cog_value_as_tv_pair(ind, &s, &c) == 0 && s >= 0.0 && s <= 1.0 && c > 0.0);
        ASSERT(abd != NULL && cog_value_as_tv_pair(abd, &s, &c) == 0 && s >= 0.0 && s <= 1.0 && c > 0.0);
        cog_value_free(ind);
        cog_value_free(abd);
    }

    vnot = pln_val_not(a);
    ASSERT(vnot != NULL && cog_value_as_tv_pair(vnot, &s, &c) == 0);
    ASSERT(approx(s, 0.3) && approx(c, 0.8));

    /* Value-native forward inference directly on Atoms using COG_KEY_TRUTH_VALUE */
    x = atom_create_node_typed("Rain", CONCEPT_NODE);
    y = atom_create_node_typed("Wet",  CONCEPT_NODE);
    targets[0] = x; targets[1] = y;
    imp = atom_create_link_typed(IMPLICATION_LINK, 2, targets);
    pre = atom_create_node_typed("Rain", CONCEPT_NODE);
    ASSERT(atom_set_truth_value(imp, 0.9, 0.85) == 0);
    ASSERT(atom_set_truth_value(pre, 0.8, 0.90) == 0);

    fwd = pln_val_forward_inference(imp, pre);
    ASSERT(fwd != NULL && fwd->type == COG_VAL_FLOAT);
    ASSERT(cog_value_as_tv_pair(fwd, &s, &c) == 0);
    ASSERT(s > 0.65 && s < 0.80 && c > 0.7);

    atom_free(imp);
    atom_free(pre);
    cog_value_free(ab);
    cog_value_free(a);
    cog_value_free(ded);
    cog_value_free(rev);
    cog_value_free(vand);
    cog_value_free(vor);
    cog_value_free(vnot);
    cog_value_free(btrue);
    cog_value_free(fwd);
}

static void test_plan9node_and_9p_projection(void)
{
    atomspace_t *as;
    atom_t *p9, *sensor;
    cog_value_t *res, *stop_res, *ctrl;
    counter_ctx_t ctx = { 0 };
    plan9_new_buf_t nbuf;
    char *dir, *valstr, *expr = NULL;
    int rc;

    TEST_CASE("Standalone Plan9Node (cogserver#76), ./values/ (#71/#73), StreamValue (#75), /new (#74)");

    as = atomspace_create();
    ASSERT(as != NULL);

    p9 = plan9_node_create(as, "cog9p-main", "0.0.0.0", 5640, "/n/atomspace", 0);
    ASSERT(p9 != NULL);
    ASSERT(p9->type == PLAN9_NODE);
    ASSERT(plan9_node_is_running(p9) == 0);
    ASSERT(plan9_node_get_port(p9) == 5640);
    ASSERT_STR_EQ(plan9_node_get_bind(p9), "0.0.0.0");
    ASSERT_STR_EQ(plan9_node_get_root(p9), "/n/atomspace");
    ASSERT(plan9_node_is_readonly(p9) == 0);

    /* Trigger starts the Plan9Node and returns UnisetValue(StringValue uri) */
    res = plan9_node_trigger(as, p9);
    ASSERT(res != NULL && res->type == COG_VAL_UNISET);
    ASSERT(plan9_node_is_running(p9) == 1);
    valstr = cog_value_to_string(res);
    ASSERT_STR_EQ(valstr, "(UnisetValue (StringValue \"9p://0.0.0.0:5640/n/atomspace\"))");
    free(valstr);
    cog_value_free(res);

    /* Virtual 9P directory listing matches AtomFs.h and omits legacy "tv" file */
    dir = plan9_format_atom_dir(p9);
    ASSERT(dir != NULL);
    ASSERT_STR_EQ(dir, "name\ntype\nto_string\noutgoing/\nincoming/\nvalues/\n");
    ASSERT(strstr(dir, "values/") != NULL);
    ASSERT(strstr(dir, "\ntv\n") == NULL && strncmp(dir, "tv\n", 3) != 0);
    free(dir);

    /* StreamValue demand-driven sampling via ./values/<key> (cogserver#75) */
    sensor = atom_create_node_typed("TempSensor", CONCEPT_NODE);
    ASSERT(atomspace_add(as, sensor) == 0);
    ASSERT(atom_set_value(sensor, "*-reading-*",
                          cog_stream_value_create("temp", counter_next, NULL, &ctx)) == 0);
    valstr = plan9_read_atom_value(sensor, "*-reading-*");
    ASSERT_STR_EQ(valstr, "(FloatValue 0.25)");
    free(valstr);
    valstr = plan9_read_atom_value(sensor, "*-reading-*");
    ASSERT_STR_EQ(valstr, "(FloatValue 0.5)");
    free(valstr);

    /* Multiline /new buffering (cogserver#74) */
    plan9_new_buf_init(&nbuf);
    rc = plan9_new_buf_feed(&nbuf, "(Trigger\n", 9, &expr);
    ASSERT(rc == 0 && expr == NULL);
    rc = plan9_new_buf_feed(&nbuf, "  (Plan9Node \"cog9p-edge\")\n", 27, &expr);
    ASSERT(rc == 0 && expr == NULL);
    rc = plan9_new_buf_feed(&nbuf, ")\n", 2, &expr);
    ASSERT(rc == 1 && expr != NULL);

    /* Evaluating (Trigger (Plan9Node "cog9p-edge")) creates & starts node */
    ctrl = plan9_eval_control_expr(as, expr);
    ASSERT(ctrl != NULL && ctrl->type == COG_VAL_UNISET);
    valstr = cog_value_to_string(ctrl);
    ASSERT_STR_EQ(valstr, "(UnisetValue (StringValue \"9p://127.0.0.1:5640/\"))");
    free(valstr);
    cog_value_free(ctrl);
    free(expr);

    /* Evaluating (Delete (ConceptNode "TempSensor")) returns UnisetValue(BoolValue 1) */
    ctrl = plan9_eval_control_expr(as, "(Delete (ConceptNode \"TempSensor\"))");
    ASSERT(ctrl != NULL && ctrl->type == COG_VAL_UNISET);
    valstr = cog_value_to_string(ctrl);
    ASSERT_STR_EQ(valstr, "(UnisetValue (BoolValue 1))");
    free(valstr);
    cog_value_free(ctrl);
    ASSERT(atomspace_find_node(as, CONCEPT_NODE, "TempSensor") == NULL);

    /* Unmatched closing paren in /new buffer returns syntax error -1 */
    rc = plan9_new_buf_feed(&nbuf, "))", 2, &expr);
    ASSERT(rc == -1);
    plan9_new_buf_free(&nbuf);

    stop_res = plan9_node_stop(p9);
    ASSERT(stop_res != NULL && plan9_node_is_running(p9) == 0);
    cog_value_free(stop_res);

    atomspace_free(as);
}

int main(void)
{
    test_value_types_and_serialization();
    test_atom_value_map_and_tv_sync();
    test_value_native_pln();
    test_plan9node_and_9p_projection();
    return TEST_SUMMARY();
}
