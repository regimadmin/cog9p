/*
 * plan9cog/bootstralisp.h — Bootstrapping Lisp from Pure Parentheses
 *
 * Portable ISO C99 implementation grounded in .github/agents/bootstralisp.agent.md:
 *   1. Primordial Distinction (Spencer-Brown Laws of Form reduction)
 *   2. Recursive evaluation & S, K, I combinatoric primitives
 *   3. Containment arithmetic (Church/Peano nesting numerals) & lambda calculus
 *   4. Metacircular eval/apply loop with lexical environments
 *   5. Bridge to Plan9Cog AtomSpace (bl_form_to_atom)
 */

#ifndef PLAN9COG_BOOTSTRALISP_H
#define PLAN9COG_BOOTSTRALISP_H

#include <stddef.h>
#include <plan9cog/atomspace.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bl_kind {
    BL_NIL = 0,       /* () — unmarked void / empty list */
    BL_SYMBOL,        /* symbolic atom (e.g., x, I, K, S, λ) */
    BL_PAIR,          /* cons cell (car . cdr) */
    BL_CLOSURE,       /* lexical lambda closure */
    BL_BUILTIN        /* built-in primitive operator */
} bl_kind_t;

typedef struct bl_form bl_form_t;
typedef struct bl_env bl_env_t;
typedef struct bl_vm bl_vm_t;

/* Create and destroy a BootstraLisp VM (owns all allocated forms & environments). */
bl_vm_t *bl_vm_create(void);
void     bl_vm_destroy(bl_vm_t *vm);

/* Parse a single S-expression / pure-parentheses form from text. Returns NULL on error. */
bl_form_t *bl_parse(bl_vm_t *vm, const char *src, char *errbuf, size_t errlen);

/* Format a form as canonical Lisp / parenthesis text into buf. Returns bytes written (excluding NUL). */
size_t bl_format(const bl_form_t *form, char *buf, size_t buflen);

/* Return 1 if form contains only pure parentheses (nested lists and ()), 0 otherwise. */
int bl_is_pure_parens(const bl_form_t *form);

/*
 * Section 1: Spencer-Brown Laws of Form primary arithmetic reduction on pure forms.
 * Applies:
 *   - Crossing / identity:  (()) -> ()
 *   - Calling / negation:   (()()) -> ()  (adjacent identical marks condense, then cross)
 * Non-pure forms are returned unchanged.
 */
bl_form_t *bl_lof_reduce(bl_vm_t *vm, const bl_form_t *form);

/*
 * Section 3A: Arithmetic via containment.
 *   0 == ()
 *   1 == (())
 *   2 == ((()))
 *   succ(n) == (n)
 */
bl_form_t *bl_numeral_encode(bl_vm_t *vm, unsigned long n);
int        bl_numeral_decode(const bl_form_t *form, unsigned long *out_n);
bl_form_t *bl_numeral_succ(bl_vm_t *vm, const bl_form_t *form);

/*
 * Sections 2–4: Evaluate an expression in the VM's top-level environment.
 * Supports:
 *   - Pure-parenthesis self-referential identity: ((() ())) -> (), ((() (()))) -> (())
 *   - SKI combinators: I, K, S (both curried and multi-argument applications)
 *   - Containment numerals: succ, pred, zero?
 *   - Lambda calculus & lexical closures: (lambda (params...) body) and (λ (params...) body)
 *   - Metacircular forms: quote, def, define, cond, if, let, atom?, null?, eq, cons, car, cdr, cadr, caddr, list, map, lof-reduce
 * Returns NULL and populates errbuf on error or step-limit exhaustion.
 */
bl_form_t *bl_eval(bl_vm_t *vm, const bl_form_t *expr, char *errbuf, size_t errlen);

/* Convenience: parse and evaluate source text in one call. */
bl_form_t *bl_eval_string(bl_vm_t *vm, const char *src, char *errbuf, size_t errlen);

/*
 * Bridge to Plan9Cog AtomSpace: converts a BootstraLisp form into an atom_t tree
 * ("VoidNode" for (), "SymbolNode:<name>" for symbols, "DistinctionLink" for lists).
 * Caller owns the returned atom_t* and must free it with atom_free().
 */
atom_t *bl_form_to_atom(const bl_form_t *form);

/* Diagnostic helper: total forms currently tracked by the VM arena. */
size_t bl_vm_object_count(const bl_vm_t *vm);

#ifdef __cplusplus
}
#endif

#endif /* PLAN9COG_BOOTSTRALISP_H */
