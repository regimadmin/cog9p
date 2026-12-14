/*
 * tests/unit/test_cogvm.c
 *
 * Unit tests for the portable ISO C99 Cognitive Virtual Machine (CogVM):
 * covers all 12 cognitive opcodes, PLN reasoning and Hebbian learning,
 * ECAN attention spreading, attention-based priority scheduling, STI decay,
 * process fork/merge, quantum preemption, and error handling.
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <plan9cog/cogvm.h>
#include "test_macros.h"

#include <math.h>
#include <stdlib.h>

static int near(double a, double b, double eps)
{
    return fabs(a - b) <= eps;
}

static void test_lifecycle_and_basic_ops(void)
{
    atomspace_t *as;
    cog_vm_t *vm;
    cog_vm_proc_t *p;
    cog_vm_stats_t st;
    cog_vm_instr_t prog[6];
    atom_t *cat, *mammal, *lnk;

    TEST_CASE("CogVM lifecycle, CREATE, LINK, QUERY, HALT");

    ASSERT(cog_vm_create(NULL, 10) == NULL);

    as = atomspace_create();
    ASSERT(as != NULL);
    vm = cog_vm_create(as, 10);
    ASSERT(vm != NULL);
    ASSERT(vm->quantum == 10);

    p = cog_vm_proc_create(vm, 120, 40);
    ASSERT(p != NULL);
    ASSERT(p->pid == 1);
    ASSERT(p->state == COG_PROC_IDLE);
    ASSERT(cog_vm_priority(p) == 140);

    memset(prog, 0, sizeof(prog));
    /* 0: NOP */
    prog[0].op = COG_OP_NOP;
    prog[0].dst_reg = -1;
    /* 1: CREATE ConceptNode "cat" (TV 0.9, 0.8) -> r0 */
    prog[1].op = COG_OP_CREATE;
    prog[1].dst_reg = 0;
    prog[1].arg1 = CONCEPT_NODE;
    prog[1].param_a = 0.9;
    prog[1].param_b = 0.8;
    prog[1].name = "cat";
    /* 2: CREATE ConceptNode "mammal" (TV 0.95, 0.9) -> r1 */
    prog[2].op = COG_OP_CREATE;
    prog[2].dst_reg = 1;
    prog[2].arg1 = CONCEPT_NODE;
    prog[2].param_a = 0.95;
    prog[2].param_b = 0.9;
    prog[2].name = "mammal";
    /* 3: LINK InheritanceLink(r0, r1) (TV 0.92, 0.85) -> r2 */
    prog[3].op = COG_OP_LINK;
    prog[3].dst_reg = 2;
    prog[3].arg1 = 0;
    prog[3].arg2 = 1;
    prog[3].arg3 = INHERITANCE_LINK;
    prog[3].param_a = 0.92;
    prog[3].param_b = 0.85;
    /* 4: QUERY all CONCEPT_NODE -> count in r3, first id in r4 */
    prog[4].op = COG_OP_QUERY;
    prog[4].dst_reg = 3;
    prog[4].arg1 = CONCEPT_NODE;
    prog[4].arg2 = 4;
    /* 5: HALT */
    prog[5].op = COG_OP_HALT;
    prog[5].dst_reg = -1;

    ASSERT(cog_vm_proc_load(p, prog, 6) == 0);
    ASSERT(p->state == COG_PROC_READY);
    ASSERT(cog_vm_run_quantum(vm, p) == 1);
    ASSERT(p->state == COG_PROC_HALTED);
    ASSERT(p->cycles == 6);
    ASSERT(p->regs[3] == 2);
    ASSERT(p->regs[4] == p->regs[0]);

    cat = atomspace_find(as, p->regs[0]);
    mammal = atomspace_find(as, p->regs[1]);
    lnk = atomspace_find(as, p->regs[2]);
    ASSERT(cat != NULL && cat->type == CONCEPT_NODE);
    ASSERT_STR_EQ(cat->name, "cat");
    ASSERT(mammal != NULL && near(mammal->tv->strength, 0.95, 1e-6));
    ASSERT(lnk != NULL && lnk->type == INHERITANCE_LINK);
    ASSERT(lnk->outgoing_set_size == 2);
    ASSERT(lnk->outgoing_set[0] == cat && lnk->outgoing_set[1] == mammal);

    cog_vm_get_stats(vm, &st);
    ASSERT(st.total_cycles == 6);
    ASSERT(st.nprocs == 1);
    ASSERT(st.halted_procs == 1);
    ASSERT(st.ready_procs == 0);

    cog_vm_free(vm);
    cog_vm_atomspace_free(as);
}

static void test_inference_reason_learn_and_attention(void)
{
    atomspace_t *as;
    cog_vm_t *vm;
    cog_vm_proc_t *p;
    cog_vm_instr_t prog[13];
    atom_t *cat, *mammal, *animal, *ac, *inf;
    cog_vm_stats_t st;

    TEST_CASE("CogVM INFER, REASON, FOCUS, SPREAD, PATTERN, MINE, LEARN");

    as = atomspace_create();
    vm = cog_vm_create(as, 20);
    p = cog_vm_proc_create(vm, 100, 50);

    memset(prog, 0, sizeof(prog));
    /* r0 = cat, r1 = mammal, r2 = animal */
    prog[0].op = COG_OP_CREATE; prog[0].dst_reg = 0; prog[0].arg1 = CONCEPT_NODE;
    prog[0].param_a = 0.9; prog[0].param_b = 0.8; prog[0].name = "cat";

    prog[1].op = COG_OP_CREATE; prog[1].dst_reg = 1; prog[1].arg1 = CONCEPT_NODE;
    prog[1].param_a = 0.85; prog[1].param_b = 0.8; prog[1].name = "mammal";

    prog[2].op = COG_OP_CREATE; prog[2].dst_reg = 2; prog[2].arg1 = CONCEPT_NODE;
    prog[2].param_a = 0.8; prog[2].param_b = 0.7; prog[2].name = "animal";

    /* r3 = Inheritance(cat -> mammal) (0.95, 0.9) */
    prog[3].op = COG_OP_LINK; prog[3].dst_reg = 3; prog[3].arg1 = 0; prog[3].arg2 = 1;
    prog[3].arg3 = INHERITANCE_LINK; prog[3].param_a = 0.95; prog[3].param_b = 0.9;

    /* r4 = Inheritance(mammal -> animal) (0.90, 0.85) */
    prog[4].op = COG_OP_LINK; prog[4].dst_reg = 4; prog[4].arg1 = 1; prog[4].arg2 = 2;
    prog[4].arg3 = INHERITANCE_LINK; prog[4].param_a = 0.90; prog[4].param_b = 0.85;

    /* r5 = REASON(r3, r4) => Inheritance(cat -> animal) */
    prog[5].op = COG_OP_REASON; prog[5].dst_reg = 5; prog[5].arg1 = 3; prog[5].arg2 = 4;

    /* r6 = INFER(PLN_DEDUCTION on r3, r0) */
    prog[6].op = COG_OP_INFER; prog[6].dst_reg = 6; prog[6].arg1 = 3; prog[6].arg2 = 0;
    prog[6].arg3 = PLN_DEDUCTION;

    /* FOCUS on r3 (cat->mammal): +120 STI, +30 LTI */
    prog[7].op = COG_OP_FOCUS; prog[7].dst_reg = -1; prog[7].arg1 = 3;
    prog[7].arg2 = 120; prog[7].arg3 = 30;

    /* SPREAD +25 STI from r3 to neighbors (outgoing cat, mammal + incoming r6) -> count in r7 */
    prog[8].op = COG_OP_SPREAD; prog[8].dst_reg = 7; prog[8].arg1 = 3; prog[8].arg2 = 25;

    /* PATTERN: count CONCEPT_NODE with strength >= 0.85 -> r8 (cat=0.9, mammal=0.85 => 2) */
    prog[9].op = COG_OP_PATTERN; prog[9].dst_reg = 8; prog[9].arg1 = CONCEPT_NODE;
    prog[9].param_a = 0.85;

    /* MINE: count atoms with STI >= 25 -> r9 (r3=95, cat=25, mammal=25, r6=25 => 4) */
    prog[10].op = COG_OP_MINE; prog[10].dst_reg = 9; prog[10].arg1 = 25;

    /* LEARN: revise r2 (animal) with (0.95, 0.9) and boost STI +40, LTI +10 */
    prog[11].op = COG_OP_LEARN; prog[11].dst_reg = -1; prog[11].arg1 = 2;
    prog[11].arg2 = 40; prog[11].arg3 = 10; prog[11].param_a = 0.95; prog[11].param_b = 0.9;

    prog[12].op = COG_OP_HALT; prog[12].dst_reg = -1;

    ASSERT(cog_vm_proc_load(p, prog, 13) == 0);
    ASSERT(cog_vm_run_quantum(vm, p) == 1);

    cat = atomspace_find(as, p->regs[0]);
    mammal = atomspace_find(as, p->regs[1]);
    animal = atomspace_find(as, p->regs[2]);
    ac = atomspace_find(as, p->regs[5]);
    inf = atomspace_find(as, p->regs[6]);

    ASSERT(ac != NULL && ac->type == INHERITANCE_LINK);
    ASSERT(ac->outgoing_set[0] == cat && ac->outgoing_set[1] == animal);
    ASSERT(ac->tv != NULL && near(ac->tv->strength, 0.95 * 0.90, 1e-6));

    ASSERT(inf != NULL && inf->type == IMPLICATION_LINK);
    ASSERT(inf->tv != NULL && near(inf->tv->strength, 0.95 * 0.90, 1e-6));

    /* Check ECAN spreading results */
    ASSERT(p->regs[7] == 3);
    ASSERT(cat->av.sti == 25);
    ASSERT(mammal->av.sti == 25);
    ASSERT(inf->av.sti == 25);
    ASSERT(atomspace_find(as, p->regs[3])->av.sti == 95);
    ASSERT(atomspace_find(as, p->regs[3])->av.lti == 30);

    /* Check PATTERN and MINE counts */
    ASSERT(p->regs[8] == 2);
    ASSERT(p->regs[9] == 4);

    /* Check LEARN revised animal's TV and boosted STI/LTI */
    ASSERT(animal->tv->strength > 0.85);
    ASSERT(animal->tv->confidence > 0.7);
    ASSERT(animal->av.sti == 40);
    ASSERT(animal->av.lti == 10);

    cog_vm_get_stats(vm, &st);
    ASSERT(st.total_inferences == 2);
    ASSERT(st.total_cycles == 13);

    cog_vm_free(vm);
    cog_vm_atomspace_free(as);
}

static void test_scheduler_decay_fork_merge(void)
{
    atomspace_t *as;
    cog_vm_t *vm;
    cog_vm_proc_t *low, *high, *child, *picked;
    cog_vm_instr_t short_prog[3];
    cog_vm_stats_t st;

    TEST_CASE("CogVM attention scheduler, quantum preemption, decay, fork & merge");

    as = atomspace_create();
    vm = cog_vm_create(as, 2); /* 2-instruction quantum to test preemption */

    low = cog_vm_proc_create(vm, 40, 20);   /* priority 50 */
    high = cog_vm_proc_create(vm, 200, 40); /* priority 220 */

    memset(short_prog, 0, sizeof(short_prog));
    short_prog[0].op = COG_OP_NOP; short_prog[0].dst_reg = -1;
    short_prog[1].op = COG_OP_NOP; short_prog[1].dst_reg = -1;
    short_prog[2].op = COG_OP_HALT; short_prog[2].dst_reg = -1;

    ASSERT(cog_vm_proc_load(low, short_prog, 3) == 0);
    ASSERT(cog_vm_proc_load(high, short_prog, 3) == 0);

    /* Scheduler must pick highest-priority READY process first */
    picked = cog_vm_schedule(vm);
    ASSERT(picked == high);

    /* Run 1 quantum on high: executes 2 instructions (pc=2), still READY */
    ASSERT(cog_vm_run_quantum(vm, high) == 0);
    ASSERT(high->pc == 2);
    ASSERT(high->state == COG_PROC_READY);

    /* Fork high -> splits STI (200 -> 100 / 100), clones pc=2 and program */
    child = cog_vm_fork(vm, high);
    ASSERT(child != NULL);
    ASSERT(high->sti == 100 && child->sti == 100);
    ASSERT(child->pc == 2 && child->state == COG_PROC_READY);

    /* Decay STI by 20% across all processes */
    cog_vm_decay(vm, 0.20);
    ASSERT(high->sti == 80);
    ASSERT(child->sti == 80);
    ASSERT(low->sti == 32);

    /* Run scheduler to completion across all 3 processes */
    ASSERT(cog_vm_run_scheduler(vm, 20) == 4);
    ASSERT(high->state == COG_PROC_HALTED);
    ASSERT(child->state == COG_PROC_HALTED);
    ASSERT(low->state == COG_PROC_HALTED);
    ASSERT(cog_vm_schedule(vm) == NULL);

    /* Merge child back into high */
    ASSERT(cog_vm_merge(vm, high, child) == 0);
    ASSERT(high->sti == 160);
    ASSERT(high->cycles == 4); /* high(3) + child(1) */

    cog_vm_get_stats(vm, &st);
    ASSERT(st.nprocs == 2);
    ASSERT(st.halted_procs == 2);

    cog_vm_free(vm);
    cog_vm_atomspace_free(as);
}

static void test_error_handling_and_clamping(void)
{
    atomspace_t *as;
    cog_vm_t *vm;
    cog_vm_proc_t *p;
    cog_vm_instr_t bad[1];
    cog_vm_instr_t clamp_prog[2];
    atom_t *node;

    TEST_CASE("CogVM error handling & STI overflow clamping");

    as = atomspace_create();
    vm = cog_vm_create(as, 5);
    p = cog_vm_proc_create(vm, 10, 10);

    ASSERT(cog_vm_proc_load(NULL, bad, 1) == -1);
    ASSERT(cog_vm_proc_load(p, NULL, 1) == -1);
    ASSERT(cog_vm_merge(vm, p, p) == -1);

    /* Invalid opcode */
    memset(bad, 0, sizeof(bad));
    bad[0].op = (cog_vm_op_t)99;
    ASSERT(cog_vm_proc_load(p, bad, 1) == 0);
    ASSERT(cog_vm_step(vm, p) == -1);

    /* STI clamping on extreme FOCUS delta */
    memset(clamp_prog, 0, sizeof(clamp_prog));
    clamp_prog[0].op = COG_OP_CREATE; clamp_prog[0].dst_reg = 0;
    clamp_prog[0].arg1 = CONCEPT_NODE; clamp_prog[0].name = "hot";
    clamp_prog[1].op = COG_OP_FOCUS; clamp_prog[1].dst_reg = -1;
    clamp_prog[1].arg1 = 0; clamp_prog[1].arg2 = 50000; clamp_prog[1].arg3 = -50000;

    ASSERT(cog_vm_proc_load(p, clamp_prog, 2) == 0);
    ASSERT(cog_vm_run_quantum(vm, p) == 1);
    node = atomspace_find(as, p->regs[0]);
    ASSERT(node != NULL);
    ASSERT(node->av.sti == 32767);
    ASSERT(node->av.lti == -32768);

    cog_vm_free(vm);
    cog_vm_atomspace_free(as);
}

int main(void)
{
    test_lifecycle_and_basic_ops();
    test_inference_reason_learn_and_attention();
    test_scheduler_decay_fork_merge();
    test_error_handling_and_clamping();
    return TEST_SUMMARY();
}
