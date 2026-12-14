/*
 * src/cogvm.c
 *
 * Portable ISO C99 Cognitive Virtual Machine (CogVM) implementation.
 *
 * Provides executable cognitive bytecode semantics backed by the portable
 * AtomSpace and PLN libraries, along with an ECAN attention-based process
 * scheduler, STI/LTI decay, and cognitive process fork/merge primitives.
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <plan9cog/cogvm.h>

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static char *cogvm_dupstr(const char *s)
{
    size_t len;
    char *copy;

    if (!s)
        return NULL;
    len = strlen(s) + 1;
    copy = (char *)malloc(len);
    if (!copy)
        return NULL;
    memcpy(copy, s, len);
    return copy;
}

static short clamp_short(long v)
{
    if (v > SHRT_MAX)
        return SHRT_MAX;
    if (v < SHRT_MIN)
        return SHRT_MIN;
    return (short)v;
}

static int valid_reg(int r)
{
    return r >= 0 && r < COG_VM_NREGS;
}

static void proc_clear_program(cog_vm_proc_t *proc)
{
    int i;

    if (!proc || !proc->instrs)
        return;
    for (i = 0; i < proc->ninstr; i++) {
        free(proc->instrs[i].name);
    }
    free(proc->instrs);
    proc->instrs = NULL;
    proc->ninstr = 0;
    proc->pc = 0;
}

/* ── VM lifecycle ───────────────────────────────────────────────── */

cog_vm_t *cog_vm_create(atomspace_t *as, int quantum)
{
    cog_vm_t *vm;

    if (!as)
        return NULL;
    vm = (cog_vm_t *)calloc(1, sizeof(cog_vm_t));
    if (!vm)
        return NULL;

    vm->capacity = 16;
    vm->procs = (cog_vm_proc_t **)calloc((size_t)vm->capacity,
                                         sizeof(cog_vm_proc_t *));
    if (!vm->procs) {
        free(vm);
        return NULL;
    }

    vm->as = as;
    vm->quantum = quantum > 0 ? quantum : COG_VM_DEFAULT_QUANTUM;
    vm->next_pid = 1;
    return vm;
}

void cog_vm_free(cog_vm_t *vm)
{
    int i;

    if (!vm)
        return;
    for (i = 0; i < vm->nprocs; i++) {
        if (vm->procs[i]) {
            proc_clear_program(vm->procs[i]);
            free(vm->procs[i]);
        }
    }
    free(vm->procs);
    free(vm);
}

static int atomspace_contains_ptr(const atomspace_t *as, const atom_t *target)
{
    int i;

    for (i = 0; i < as->natoms; i++) {
        if (as->atoms[i] == target)
            return 1;
    }
    return 0;
}

void cog_vm_atomspace_free(atomspace_t *as)
{
    int i, j;

    if (!as)
        return;
    /*
     * Detach outgoing_set pointers that also appear as top-level atoms in
     * as->atoms[], because atomspace_free() invokes recursive atom_free() on
     * every slot and would otherwise double-free shared hypergraph nodes.
     */
    for (i = 0; i < as->natoms; i++) {
        atom_t *a = as->atoms[i];
        if (!a || !a->outgoing_set)
            continue;
        for (j = 0; j < a->outgoing_set_size; j++) {
            if (a->outgoing_set[j] &&
                atomspace_contains_ptr(as, a->outgoing_set[j])) {
                a->outgoing_set[j] = NULL;
            }
        }
    }
    atomspace_free(as);
}

/* ── Process lifecycle ──────────────────────────────────────────── */

cog_vm_proc_t *cog_vm_proc_create(cog_vm_t *vm, short initial_sti, short initial_lti)
{
    cog_vm_proc_t *proc;

    if (!vm)
        return NULL;

    if (vm->nprocs >= vm->capacity) {
        int new_cap = vm->capacity * 2;
        cog_vm_proc_t **grown = (cog_vm_proc_t **)realloc(
            vm->procs, (size_t)new_cap * sizeof(cog_vm_proc_t *));
        if (!grown)
            return NULL;
        vm->procs = grown;
        vm->capacity = new_cap;
    }

    proc = (cog_vm_proc_t *)calloc(1, sizeof(cog_vm_proc_t));
    if (!proc)
        return NULL;

    proc->pid = vm->next_pid++;
    proc->state = COG_PROC_IDLE;
    proc->sti = initial_sti;
    proc->lti = initial_lti;

    vm->procs[vm->nprocs++] = proc;
    return proc;
}

void cog_vm_proc_free(cog_vm_t *vm, cog_vm_proc_t *proc)
{
    int i;

    if (!proc)
        return;
    if (vm) {
        for (i = 0; i < vm->nprocs; i++) {
            if (vm->procs[i] == proc) {
                vm->procs[i] = vm->procs[--vm->nprocs];
                vm->procs[vm->nprocs] = NULL;
                break;
            }
        }
    }
    proc_clear_program(proc);
    free(proc);
}

int cog_vm_proc_load(cog_vm_proc_t *proc, const cog_vm_instr_t *instrs, int ninstr)
{
    int i;

    if (!proc || ninstr < 0 || (ninstr > 0 && !instrs))
        return -1;

    proc_clear_program(proc);

    if (ninstr == 0) {
        proc->state = COG_PROC_IDLE;
        return 0;
    }

    proc->instrs = (cog_vm_instr_t *)calloc((size_t)ninstr, sizeof(cog_vm_instr_t));
    if (!proc->instrs)
        return -1;

    for (i = 0; i < ninstr; i++) {
        proc->instrs[i] = instrs[i];
        proc->instrs[i].name = NULL;
        if (instrs[i].name) {
            proc->instrs[i].name = cogvm_dupstr(instrs[i].name);
            if (!proc->instrs[i].name) {
                proc->ninstr = i + 1;
                proc_clear_program(proc);
                return -1;
            }
        }
    }

    proc->ninstr = ninstr;
    proc->pc = 0;
    proc->state = COG_PROC_READY;
    return 0;
}

/* ── Query / pattern / mining predicates ────────────────────────── */

typedef struct query_ctx {
    int         type;
    const char *substr;
} query_ctx_t;

static int pred_query(const atom_t *a, void *arg)
{
    const query_ctx_t *ctx = (const query_ctx_t *)arg;

    if (!a)
        return 0;
    if (ctx->type != 0 && a->type != ctx->type)
        return 0;
    if (ctx->substr && ctx->substr[0] != '\0') {
        if (!a->name || !strstr(a->name, ctx->substr))
            return 0;
    }
    return 1;
}

typedef struct pattern_ctx {
    int    type;
    double min_strength;
} pattern_ctx_t;

static int pred_pattern(const atom_t *a, void *arg)
{
    const pattern_ctx_t *ctx = (const pattern_ctx_t *)arg;

    if (!a)
        return 0;
    if (ctx->type != 0 && a->type != ctx->type)
        return 0;
    if (!a->tv || a->tv->strength < ctx->min_strength)
        return 0;
    return 1;
}

static int pred_mine(const atom_t *a, void *arg)
{
    int min_sti = *(const int *)arg;

    if (!a)
        return 0;
    return (int)a->av.sti >= min_sti;
}

/* ── Single-instruction execution ───────────────────────────────── */

int cog_vm_step(cog_vm_t *vm, cog_vm_proc_t *proc)
{
    const cog_vm_instr_t *ins;
    int rc = 0;

    if (!vm || !vm->as || !proc)
        return -1;
    if (proc->state == COG_PROC_HALTED)
        return 1;
    if (!proc->instrs || proc->pc < 0 || proc->pc >= proc->ninstr) {
        proc->state = COG_PROC_HALTED;
        return 1;
    }

    proc->state = COG_PROC_RUNNING;
    ins = &proc->instrs[proc->pc];

    switch (ins->op) {
    case COG_OP_NOP:
        break;

    case COG_OP_CREATE: {
        int atype = ins->arg1 > 0 ? ins->arg1 : CONCEPT_NODE;
        const char *label = ins->name ? ins->name : "";
        atom_t *node = atom_create_node_typed(label, atype);
        if (!node)
            return -1;
        if (ins->param_a > 0.0 || ins->param_b > 0.0) {
            truth_value_t *tv = tv_create(ins->param_a, ins->param_b);
            if (!tv) {
                atom_free(node);
                return -1;
            }
            node->tv = tv;
        }
        if (atomspace_add(vm->as, node) != 0) {
            atom_free(node);
            return -1;
        }
        if (valid_reg(ins->dst_reg))
            proc->regs[ins->dst_reg] = node->id;
        break;
    }

    case COG_OP_LINK: {
        atom_t *targets[2];
        atom_t *link;
        int ltype;

        if (!valid_reg(ins->arg1) || !valid_reg(ins->arg2))
            return -1;
        targets[0] = atomspace_find(vm->as, proc->regs[ins->arg1]);
        targets[1] = atomspace_find(vm->as, proc->regs[ins->arg2]);
        if (!targets[0] || !targets[1])
            return -1;
        ltype = ins->arg3 > 0 ? ins->arg3 : INHERITANCE_LINK;
        link = atom_create_link_typed(ltype, 2, targets);
        if (!link)
            return -1;
        if (ins->param_a > 0.0 || ins->param_b > 0.0) {
            truth_value_t *tv = tv_create(ins->param_a, ins->param_b);
            if (!tv) {
                atom_free_shallow(link);
                return -1;
            }
            link->tv = tv;
        }
        if (atomspace_add(vm->as, link) != 0) {
            atom_free_shallow(link);
            return -1;
        }
        if (valid_reg(ins->dst_reg))
            proc->regs[ins->dst_reg] = link->id;
        break;
    }

    case COG_OP_QUERY: {
        query_ctx_t ctx;
        int count = 0;
        atom_t **matches;

        ctx.type = ins->arg1;
        ctx.substr = ins->name;
        matches = atomspace_query(vm->as, pred_query, &ctx, &count);
        if (valid_reg(ins->dst_reg))
            proc->regs[ins->dst_reg] = (unsigned long)count;
        if (valid_reg(ins->arg2))
            proc->regs[ins->arg2] = (matches && count > 0) ? matches[0]->id : 0;
        free(matches);
        break;
    }

    case COG_OP_INFER: {
        atom_t *a1, *a2, *targets[2], *inferred;
        truth_value_t *res = NULL;
        int formula = ins->arg3 > 0 ? ins->arg3 : PLN_DEDUCTION;

        if (!valid_reg(ins->arg1) || !valid_reg(ins->arg2))
            return -1;
        a1 = atomspace_find(vm->as, proc->regs[ins->arg1]);
        a2 = atomspace_find(vm->as, proc->regs[ins->arg2]);
        if (!a1 || !a2 || !a1->tv || !a2->tv)
            return -1;

        switch (formula) {
        case PLN_DEDUCTION:
            res = pln_deduction(a1->tv, a2->tv);
            break;
        case PLN_INDUCTION:
            res = pln_induction(a1->tv, a2->tv);
            break;
        case PLN_ABDUCTION:
            res = pln_abduction(a1->tv, a2->tv);
            break;
        case PLN_REVISION:
            res = pln_revision(a1->tv, a2->tv);
            break;
        default:
            return -1;
        }
        if (!res)
            return -1;

        targets[0] = a1;
        targets[1] = a2;
        inferred = atom_create_link_typed(IMPLICATION_LINK, 2, targets);
        if (!inferred) {
            tv_free(res);
            return -1;
        }
        inferred->tv = res;
        if (atomspace_add(vm->as, inferred) != 0) {
            atom_free_shallow(inferred);
            return -1;
        }
        if (valid_reg(ins->dst_reg))
            proc->regs[ins->dst_reg] = inferred->id;
        proc->inferences++;
        vm->total_inferences++;
        break;
    }

    case COG_OP_FOCUS: {
        atom_t *target;

        if (!valid_reg(ins->arg1))
            return -1;
        target = atomspace_find(vm->as, proc->regs[ins->arg1]);
        if (!target)
            return -1;
        target->av.sti = clamp_short((long)target->av.sti + (long)ins->arg2);
        target->av.lti = clamp_short((long)target->av.lti + (long)ins->arg3);
        break;
    }

    case COG_OP_SPREAD: {
        atom_t *src;
        int amount = ins->arg2;
        int energized = 0;
        int i, j;

        if (!valid_reg(ins->arg1) || amount < 0)
            return -1;
        src = atomspace_find(vm->as, proc->regs[ins->arg1]);
        if (!src)
            return -1;

        /* Spread to direct outgoing targets */
        for (i = 0; i < src->outgoing_set_size; i++) {
            atom_t *nb = src->outgoing_set[i];
            if (nb && nb != src) {
                nb->av.sti = clamp_short((long)nb->av.sti + (long)amount);
                energized++;
            }
        }
        /* Spread to incoming links that reference src */
        for (i = 0; i < vm->as->natoms; i++) {
            atom_t *cand = vm->as->atoms[i];
            if (!cand || cand == src || cand->outgoing_set_size == 0)
                continue;
            for (j = 0; j < cand->outgoing_set_size; j++) {
                if (cand->outgoing_set[j] == src) {
                    cand->av.sti = clamp_short((long)cand->av.sti + (long)amount);
                    energized++;
                    break;
                }
            }
        }
        if (energized > 0 && amount > 0) {
            src->av.sti = clamp_short((long)src->av.sti - (long)amount);
        }
        if (valid_reg(ins->dst_reg))
            proc->regs[ins->dst_reg] = (unsigned long)energized;
        break;
    }

    case COG_OP_PATTERN: {
        pattern_ctx_t ctx;
        int count = 0;
        atom_t **matches;

        ctx.type = ins->arg1;
        ctx.min_strength = ins->param_a;
        matches = atomspace_query(vm->as, pred_pattern, &ctx, &count);
        if (valid_reg(ins->dst_reg))
            proc->regs[ins->dst_reg] = (unsigned long)count;
        free(matches);
        break;
    }

    case COG_OP_MINE: {
        int min_sti = ins->arg1;
        int count = 0;
        atom_t **matches;

        matches = atomspace_query(vm->as, pred_mine, &min_sti, &count);
        if (valid_reg(ins->dst_reg))
            proc->regs[ins->dst_reg] = (unsigned long)count;
        free(matches);
        break;
    }

    case COG_OP_REASON: {
        atom_t *ab, *bc, *targets[2], *ac;
        truth_value_t *res;
        int ltype;

        if (!valid_reg(ins->arg1) || !valid_reg(ins->arg2))
            return -1;
        ab = atomspace_find(vm->as, proc->regs[ins->arg1]);
        bc = atomspace_find(vm->as, proc->regs[ins->arg2]);
        if (!ab || !bc || ab->outgoing_set_size != 2 || bc->outgoing_set_size != 2)
            return -1;
        if (!ab->tv || !bc->tv)
            return -1;
        /* Require shared middle term B: (A->B) and (B->C) */
        if (ab->outgoing_set[1] != bc->outgoing_set[0])
            return -1;

        res = pln_deduction(ab->tv, bc->tv);
        if (!res)
            return -1;

        targets[0] = ab->outgoing_set[0];
        targets[1] = bc->outgoing_set[1];
        ltype = ab->type;
        ac = atom_create_link_typed(ltype, 2, targets);
        if (!ac) {
            tv_free(res);
            return -1;
        }
        ac->tv = res;
        if (atomspace_add(vm->as, ac) != 0) {
            atom_free_shallow(ac);
            return -1;
        }
        if (valid_reg(ins->dst_reg))
            proc->regs[ins->dst_reg] = ac->id;
        proc->inferences++;
        vm->total_inferences++;
        break;
    }

    case COG_OP_LEARN: {
        atom_t *target;
        truth_value_t evidence;
        truth_value_t *updated;

        if (!valid_reg(ins->arg1))
            return -1;
        target = atomspace_find(vm->as, proc->regs[ins->arg1]);
        if (!target)
            return -1;

        evidence.strength = ins->param_a;
        evidence.confidence = ins->param_b;
        if (target->tv) {
            updated = pln_revision(target->tv, &evidence);
            if (!updated)
                return -1;
            tv_free(target->tv);
            target->tv = updated;
        } else {
            updated = tv_create(evidence.strength, evidence.confidence);
            if (!updated)
                return -1;
            target->tv = updated;
        }
        target->av.sti = clamp_short((long)target->av.sti + (long)ins->arg2);
        target->av.lti = clamp_short((long)target->av.lti + (long)ins->arg3);
        break;
    }

    case COG_OP_HALT:
        proc->state = COG_PROC_HALTED;
        rc = 1;
        break;

    default:
        return -1;
    }

    proc->cycles++;
    vm->total_cycles++;
    proc->pc++;

    if (proc->state != COG_PROC_HALTED) {
        if (proc->pc >= proc->ninstr) {
            proc->state = COG_PROC_HALTED;
            rc = 1;
        } else {
            proc->state = COG_PROC_READY;
        }
    }

    return rc;
}

int cog_vm_run_quantum(cog_vm_t *vm, cog_vm_proc_t *proc)
{
    int i, step_rc = 0;

    if (!vm || !proc)
        return -1;
    if (proc->state == COG_PROC_HALTED)
        return 1;
    if (!proc->instrs || proc->ninstr == 0) {
        proc->state = COG_PROC_HALTED;
        return 1;
    }

    for (i = 0; i < vm->quantum; i++) {
        step_rc = cog_vm_step(vm, proc);
        if (step_rc < 0)
            return -1;
        if (step_rc == 1)
            return 1;
    }

    return (proc->pc < proc->ninstr && proc->state != COG_PROC_HALTED) ? 0 : 1;
}

/* ── Attention-based scheduler ──────────────────────────────────── */

int cog_vm_priority(const cog_vm_proc_t *proc)
{
    if (!proc)
        return INT_MIN;
    return (int)proc->sti + ((int)proc->lti / 2);
}

cog_vm_proc_t *cog_vm_schedule(cog_vm_t *vm)
{
    cog_vm_proc_t *best = NULL;
    int max_pri = INT_MIN;
    int i;

    if (!vm)
        return NULL;

    for (i = 0; i < vm->nprocs; i++) {
        cog_vm_proc_t *p = vm->procs[i];
        int pri;
        if (!p || p->state != COG_PROC_READY)
            continue;
        pri = cog_vm_priority(p);
        if (!best || pri > max_pri) {
            best = p;
            max_pri = pri;
        }
    }
    return best;
}

int cog_vm_run_scheduler(cog_vm_t *vm, int max_quanta)
{
    int executed = 0;

    if (!vm || max_quanta < 0)
        return -1;

    while (executed < max_quanta) {
        cog_vm_proc_t *next = cog_vm_schedule(vm);
        if (!next)
            break;
        if (cog_vm_run_quantum(vm, next) < 0)
            return -1;
        executed++;
    }
    return executed;
}

/* ── Attention management & fork/merge ──────────────────────────── */

void cog_vm_allocate(cog_vm_proc_t *proc, short sti, short lti)
{
    if (!proc)
        return;
    proc->sti = sti;
    proc->lti = lti;
}

void cog_vm_decay(cog_vm_t *vm, double rate)
{
    int i;

    if (!vm || rate < 0.0 || rate > 1.0)
        return;

    for (i = 0; i < vm->nprocs; i++) {
        cog_vm_proc_t *p = vm->procs[i];
        if (!p)
            continue;
        p->sti = clamp_short((long)((double)p->sti * (1.0 - rate)));
    }
}

cog_vm_proc_t *cog_vm_fork(cog_vm_t *vm, cog_vm_proc_t *parent)
{
    cog_vm_proc_t *child;
    short child_sti;

    if (!vm || !parent)
        return NULL;

    child_sti = (short)(parent->sti / 2);
    child = cog_vm_proc_create(vm, child_sti, parent->lti);
    if (!child)
        return NULL;

    parent->sti = (short)(parent->sti - child_sti);
    memcpy(child->regs, parent->regs, sizeof(child->regs));

    if (parent->ninstr > 0 && parent->instrs) {
        if (cog_vm_proc_load(child, parent->instrs, parent->ninstr) != 0) {
            cog_vm_proc_free(vm, child);
            return NULL;
        }
        child->pc = parent->pc;
        child->state = parent->state;
    }

    return child;
}

int cog_vm_merge(cog_vm_t *vm, cog_vm_proc_t *dst, cog_vm_proc_t *src)
{
    if (!vm || !dst || !src || dst == src)
        return -1;

    dst->sti = clamp_short((long)dst->sti + (long)src->sti);
    dst->lti = clamp_short(((long)dst->lti + (long)src->lti) / 2);
    dst->cycles += src->cycles;
    dst->inferences += src->inferences;

    cog_vm_proc_free(vm, src);
    return 0;
}

/* ── Telemetry ──────────────────────────────────────────────────── */

void cog_vm_get_stats(const cog_vm_t *vm, cog_vm_stats_t *out)
{
    int i;

    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    if (!vm)
        return;

    out->total_cycles = vm->total_cycles;
    out->total_inferences = vm->total_inferences;
    out->nprocs = vm->nprocs;
    for (i = 0; i < vm->nprocs; i++) {
        if (!vm->procs[i])
            continue;
        if (vm->procs[i]->state == COG_PROC_READY)
            out->ready_procs++;
        else if (vm->procs[i]->state == COG_PROC_HALTED)
            out->halted_procs++;
    }
}
