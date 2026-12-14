/*
 * include/plan9cog/cogvm.h
 *
 * Portable ISO C99 Cognitive Virtual Machine (CogVM) API for cog9p.
 *
 * Implements the Inferno Dis-inspired cognitive instruction set,
 * attention-based cognitive process scheduler (STI/LTI priority, decay,
 * fork, and merge), and executable AtomSpace/PLN/ECAN instruction
 * handlers matching INFERNO_COG_ARCHITECTURE.md and sys/src/9/port/cogvm.c.
 *
 * Copyright (c) 2026 OpenCog Foundation
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef PLAN9COG_COGVM_H
#define PLAN9COG_COGVM_H

#include <plan9cog/atomspace.h>
#include <plan9cog/pln.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COG_VM_NREGS           16
#define COG_VM_DEFAULT_QUANTUM 10

/* ── Cognitive VM instruction opcodes ───────────────────────────── */
typedef enum cog_vm_op {
    COG_OP_NOP     = 0,  /* No operation */
    COG_OP_CREATE  = 1,  /* Create node (arg1=type, name=label) -> regs[dst_reg] */
    COG_OP_LINK    = 2,  /* Link regs[arg1] & regs[arg2] (arg3=type) -> regs[dst_reg] */
    COG_OP_QUERY   = 3,  /* Count atoms matching type=arg1, substr=name -> regs[dst_reg] */
    COG_OP_INFER   = 4,  /* PLN formula=arg3 on regs[arg1], regs[arg2] -> regs[dst_reg] */
    COG_OP_FOCUS   = 5,  /* Update atom regs[arg1] AV: sti+=arg2, lti+=arg3 */
    COG_OP_SPREAD  = 6,  /* Spread STI amount=arg2 from atom regs[arg1] -> count in regs[dst_reg] */
    COG_OP_PATTERN = 7,  /* Count atoms of type=arg1 with tv->strength >= param_a -> regs[dst_reg] */
    COG_OP_MINE    = 8,  /* Count atoms with av.sti >= arg1 -> regs[dst_reg] */
    COG_OP_REASON  = 9,  /* Transitive deduction on links regs[arg1](A->B), regs[arg2](B->C) -> regs[dst_reg] */
    COG_OP_LEARN   = 10, /* Revise TV of regs[arg1] with (param_a, param_b) & boost STI by arg2 */
    COG_OP_HALT    = 11  /* Halt process execution */
} cog_vm_op_t;

/* ── Cognitive process states ───────────────────────────────────── */
typedef enum cog_vm_state {
    COG_PROC_IDLE    = 0,
    COG_PROC_READY   = 1,
    COG_PROC_RUNNING = 2,
    COG_PROC_WAITING = 3,
    COG_PROC_HALTED  = 4
} cog_vm_state_t;

/* ── Cognitive instruction ──────────────────────────────────────── */
typedef struct cog_vm_instr {
    cog_vm_op_t op;
    int         dst_reg;  /* Destination register index [0..COG_VM_NREGS-1], or -1 */
    int         arg1;     /* Primary operand (register index, atom type, or threshold) */
    int         arg2;     /* Secondary operand (register index or delta) */
    int         arg3;     /* Tertiary operand (link type, PLN formula, or LTI delta) */
    double      param_a;  /* Optional strength / threshold parameter */
    double      param_b;  /* Optional confidence parameter */
    char       *name;     /* Optional node name or query substring (owned by program) */
} cog_vm_instr_t;

/* ── Cognitive process ──────────────────────────────────────────── */
typedef struct cog_vm_proc {
    unsigned long    pid;
    cog_vm_state_t   state;
    short            sti;
    short            lti;
    unsigned long    cycles;
    unsigned long    inferences;
    unsigned long    regs[COG_VM_NREGS];
    cog_vm_instr_t  *instrs;
    int              ninstr;
    int              pc;
} cog_vm_proc_t;

/* ── Cognitive VM statistics ────────────────────────────────────── */
typedef struct cog_vm_stats {
    unsigned long total_cycles;
    unsigned long total_inferences;
    int           nprocs;
    int           ready_procs;
    int           halted_procs;
} cog_vm_stats_t;

/* ── Cognitive VM instance ──────────────────────────────────────── */
typedef struct cog_vm {
    atomspace_t    *as;        /* Non-owning pointer to shared AtomSpace */
    cog_vm_proc_t **procs;
    int             nprocs;
    int             capacity;
    int             quantum;
    unsigned long   total_cycles;
    unsigned long   total_inferences;
    unsigned long   next_pid;
} cog_vm_t;

/* ── VM lifecycle ───────────────────────────────────────────────── */
cog_vm_t *cog_vm_create(atomspace_t *as, int quantum);
void      cog_vm_free(cog_vm_t *vm);

/*
 * Safely free an AtomSpace containing links whose outgoing targets are also
 * registered as top-level atoms (preventing double-free in atomspace_free()).
 */
void      cog_vm_atomspace_free(atomspace_t *as);

/* ── Process lifecycle ──────────────────────────────────────────── */
cog_vm_proc_t *cog_vm_proc_create(cog_vm_t *vm, short initial_sti, short initial_lti);
void           cog_vm_proc_free(cog_vm_t *vm, cog_vm_proc_t *proc);

/*
 * Deep-copy an instruction sequence into proc, resetting pc to 0 and
 * transitioning proc->state to COG_PROC_READY (or COG_PROC_IDLE if ninstr == 0).
 * Returns 0 on success, -1 on error.
 */
int cog_vm_proc_load(cog_vm_proc_t *proc, const cog_vm_instr_t *instrs, int ninstr);

/* ── Execution & attention-based scheduling ─────────────────────── */

/* Execute a single instruction on proc; returns 0 on success, 1 if halted, -1 on error. */
int cog_vm_step(cog_vm_t *vm, cog_vm_proc_t *proc);

/*
 * Execute up to vm->quantum instructions on proc.
 * Returns 0 if more instructions remain, 1 if completed or halted, -1 on error.
 */
int cog_vm_run_quantum(cog_vm_t *vm, cog_vm_proc_t *proc);

/* Compute attention-based scheduling priority: sti + lti / 2. */
int cog_vm_priority(const cog_vm_proc_t *proc);

/* Select the highest-priority COG_PROC_READY process (NULL if none runnable). */
cog_vm_proc_t *cog_vm_schedule(cog_vm_t *vm);

/*
 * Run the attention-based scheduler for up to max_quanta quanta.
 * Returns number of quanta executed, or -1 on invalid arguments.
 */
int cog_vm_run_scheduler(cog_vm_t *vm, int max_quanta);

/* ── Attention management & process fork/merge ──────────────────── */
void           cog_vm_allocate(cog_vm_proc_t *proc, short sti, short lti);
void           cog_vm_decay(cog_vm_t *vm, double rate);
cog_vm_proc_t *cog_vm_fork(cog_vm_t *vm, cog_vm_proc_t *parent);
int            cog_vm_merge(cog_vm_t *vm, cog_vm_proc_t *dst, cog_vm_proc_t *src);

/* ── Telemetry ──────────────────────────────────────────────────── */
void cog_vm_get_stats(const cog_vm_t *vm, cog_vm_stats_t *out);

#ifdef __cplusplus
}
#endif

#endif /* PLAN9COG_COGVM_H */
