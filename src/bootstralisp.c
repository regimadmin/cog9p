/*
 * src/bootstralisp.c — Bootstrapping Lisp from Pure Parentheses
 *
 * Implements the four layers of .github/agents/bootstralisp.agent.md in
 * strict ISO C99 with zero external dependencies beyond the C standard library
 * and Plan9Cog's AtomSpace header.
 */

#include <plan9cog/bootstralisp.h>

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BL_MAX_EVAL_STEPS 100000
#define BL_MAX_RECURSION  512

typedef enum bl_builtin_id {
    BL_BI_ATOM_P = 1,
    BL_BI_NULL_P,
    BL_BI_EQ,
    BL_BI_CONS,
    BL_BI_CAR,
    BL_BI_CDR,
    BL_BI_CADR,
    BL_BI_CADDR,
    BL_BI_LIST,
    BL_BI_MAP,
    BL_BI_SUCC,
    BL_BI_PRED,
    BL_BI_ZERO_P,
    BL_BI_LOF_REDUCE,
    BL_BI_COMB_I,
    BL_BI_COMB_K,
    BL_BI_COMB_K1,
    BL_BI_COMB_S,
    BL_BI_COMB_S1,
    BL_BI_COMB_S2
} bl_builtin_id_t;

struct bl_form {
    bl_kind_t kind;
    union {
        char *sym;
        struct {
            bl_form_t *car;
            bl_form_t *cdr;
        } pair;
        struct {
            bl_form_t *params;
            bl_form_t *body;
            bl_env_t  *env;
        } closure;
        struct {
            bl_builtin_id_t id;
            const char     *name;
            bl_form_t      *arg1;
            bl_form_t      *arg2;
        } builtin;
    } u;
    bl_form_t *arena_next;
};

typedef struct bl_binding {
    char              *name;
    bl_form_t         *value;
    struct bl_binding *next;
} bl_binding_t;

struct bl_env {
    bl_binding_t *bindings;
    bl_env_t     *parent;
    bl_env_t     *arena_next;
};

struct bl_vm {
    bl_form_t *nil_singleton;
    bl_form_t *true_singleton;
    bl_form_t *forms_head;
    bl_env_t  *envs_head;
    bl_env_t  *global_env;
    size_t     object_count;
    int        steps_remaining;
    int        depth;
};

/* ── Utilities ───────────────────────────────────────────────────── */

static char *bl_strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *copy = (char *)malloc(n);
    if (copy) {
        memcpy(copy, s, n);
    }
    return copy;
}

static void bl_set_err(char *errbuf, size_t errlen, const char *fmt, ...) {
    va_list ap;
    if (!errbuf || errlen == 0) {
        return;
    }
    va_start(ap, fmt);
    vsnprintf(errbuf, errlen, fmt, ap);
    va_end(ap);
}

static bl_form_t *bl_alloc_form(bl_vm_t *vm, bl_kind_t kind) {
    bl_form_t *f = (bl_form_t *)calloc(1, sizeof(bl_form_t));
    if (!f) {
        return NULL;
    }
    f->kind = kind;
    f->arena_next = vm->forms_head;
    vm->forms_head = f;
    vm->object_count++;
    return f;
}

static bl_form_t *bl_make_symbol(bl_vm_t *vm, const char *name) {
    bl_form_t *f = bl_alloc_form(vm, BL_SYMBOL);
    if (!f) {
        return NULL;
    }
    f->u.sym = bl_strdup(name);
    if (!f->u.sym) {
        return NULL;
    }
    return f;
}

static bl_form_t *bl_cons(bl_vm_t *vm, bl_form_t *car, bl_form_t *cdr) {
    bl_form_t *f = bl_alloc_form(vm, BL_PAIR);
    if (!f) {
        return NULL;
    }
    f->u.pair.car = car;
    f->u.pair.cdr = cdr;
    return f;
}

static bl_form_t *bl_make_closure(bl_vm_t *vm, bl_form_t *params, bl_form_t *body, bl_env_t *env) {
    bl_form_t *f = bl_alloc_form(vm, BL_CLOSURE);
    if (!f) {
        return NULL;
    }
    f->u.closure.params = params;
    f->u.closure.body = body;
    f->u.closure.env = env;
    return f;
}

static bl_form_t *bl_make_builtin(bl_vm_t *vm, bl_builtin_id_t id, const char *name,
                                  bl_form_t *arg1, bl_form_t *arg2) {
    bl_form_t *f = bl_alloc_form(vm, BL_BUILTIN);
    if (!f) {
        return NULL;
    }
    f->u.builtin.id = id;
    f->u.builtin.name = name;
    f->u.builtin.arg1 = arg1;
    f->u.builtin.arg2 = arg2;
    return f;
}

static bl_env_t *bl_env_create(bl_vm_t *vm, bl_env_t *parent) {
    bl_env_t *env = (bl_env_t *)calloc(1, sizeof(bl_env_t));
    if (!env) {
        return NULL;
    }
    env->parent = parent;
    env->arena_next = vm->envs_head;
    vm->envs_head = env;
    return env;
}

static int bl_env_define(bl_env_t *env, const char *name, bl_form_t *value) {
    for (bl_binding_t *b = env->bindings; b != NULL; b = b->next) {
        if (strcmp(b->name, name) == 0) {
            b->value = value;
            return 0;
        }
    }
    bl_binding_t *b = (bl_binding_t *)calloc(1, sizeof(bl_binding_t));
    if (!b) {
        return -1;
    }
    b->name = bl_strdup(name);
    if (!b->name) {
        free(b);
        return -1;
    }
    b->value = value;
    b->next = env->bindings;
    env->bindings = b;
    return 0;
}

static bl_form_t *bl_env_lookup(bl_env_t *env, const char *name) {
    for (bl_env_t *e = env; e != NULL; e = e->parent) {
        for (bl_binding_t *b = e->bindings; b != NULL; b = b->next) {
            if (strcmp(b->name, name) == 0) {
                return b->value;
            }
        }
    }
    return NULL;
}

static int bl_is_sym(const bl_form_t *f, const char *name) {
    return f && f->kind == BL_SYMBOL && strcmp(f->u.sym, name) == 0;
}

static int bl_is_lambda_sym(const bl_form_t *f) {
    return bl_is_sym(f, "lambda") || bl_is_sym(f, "\xCE\xBB"); /* UTF-8 λ */
}

static int bl_is_truthy(const bl_form_t *f) {
    return f != NULL && f->kind != BL_NIL;
}

static int bl_list_length(const bl_form_t *f) {
    int n = 0;
    while (f && f->kind == BL_PAIR) {
        n++;
        f = f->u.pair.cdr;
    }
    if (f && f->kind != BL_NIL) {
        return -1;
    }
    return n;
}

static int bl_forms_equal(const bl_form_t *a, const bl_form_t *b) {
    if (a == b) {
        return 1;
    }
    if (!a || !b || a->kind != b->kind) {
        return 0;
    }
    switch (a->kind) {
    case BL_NIL:
        return 1;
    case BL_SYMBOL:
        return strcmp(a->u.sym, b->u.sym) == 0;
    case BL_PAIR:
        return bl_forms_equal(a->u.pair.car, b->u.pair.car) &&
               bl_forms_equal(a->u.pair.cdr, b->u.pair.cdr);
    case BL_BUILTIN:
        return a->u.builtin.id == b->u.builtin.id &&
               bl_forms_equal(a->u.builtin.arg1, b->u.builtin.arg1) &&
               bl_forms_equal(a->u.builtin.arg2, b->u.builtin.arg2);
    case BL_CLOSURE:
        return a == b;
    }
    return 0;
}

/* ── VM lifecycle ────────────────────────────────────────────────── */

bl_vm_t *bl_vm_create(void) {
    bl_vm_t *vm = (bl_vm_t *)calloc(1, sizeof(bl_vm_t));
    if (!vm) {
        return NULL;
    }

    vm->nil_singleton = bl_alloc_form(vm, BL_NIL);
    vm->true_singleton = bl_make_symbol(vm, "t");
    vm->global_env = bl_env_create(vm, NULL);
    if (!vm->nil_singleton || !vm->true_singleton || !vm->global_env) {
        bl_vm_destroy(vm);
        return NULL;
    }

    bl_env_define(vm->global_env, "t", vm->true_singleton);
    bl_env_define(vm->global_env, "nil", vm->nil_singleton);
    bl_env_define(vm->global_env, "atom?", bl_make_builtin(vm, BL_BI_ATOM_P, "atom?", NULL, NULL));
    bl_env_define(vm->global_env, "null?", bl_make_builtin(vm, BL_BI_NULL_P, "null?", NULL, NULL));
    bl_env_define(vm->global_env, "eq", bl_make_builtin(vm, BL_BI_EQ, "eq", NULL, NULL));
    bl_env_define(vm->global_env, "cons", bl_make_builtin(vm, BL_BI_CONS, "cons", NULL, NULL));
    bl_env_define(vm->global_env, "car", bl_make_builtin(vm, BL_BI_CAR, "car", NULL, NULL));
    bl_env_define(vm->global_env, "cdr", bl_make_builtin(vm, BL_BI_CDR, "cdr", NULL, NULL));
    bl_env_define(vm->global_env, "cadr", bl_make_builtin(vm, BL_BI_CADR, "cadr", NULL, NULL));
    bl_env_define(vm->global_env, "caddr", bl_make_builtin(vm, BL_BI_CADDR, "caddr", NULL, NULL));
    bl_env_define(vm->global_env, "list", bl_make_builtin(vm, BL_BI_LIST, "list", NULL, NULL));
    bl_env_define(vm->global_env, "map", bl_make_builtin(vm, BL_BI_MAP, "map", NULL, NULL));
    bl_env_define(vm->global_env, "succ", bl_make_builtin(vm, BL_BI_SUCC, "succ", NULL, NULL));
    bl_env_define(vm->global_env, "SUCC", bl_make_builtin(vm, BL_BI_SUCC, "SUCC", NULL, NULL));
    bl_env_define(vm->global_env, "pred", bl_make_builtin(vm, BL_BI_PRED, "pred", NULL, NULL));
    bl_env_define(vm->global_env, "zero?", bl_make_builtin(vm, BL_BI_ZERO_P, "zero?", NULL, NULL));
    bl_env_define(vm->global_env, "lof-reduce", bl_make_builtin(vm, BL_BI_LOF_REDUCE, "lof-reduce", NULL, NULL));
    bl_env_define(vm->global_env, "I", bl_make_builtin(vm, BL_BI_COMB_I, "I", NULL, NULL));
    bl_env_define(vm->global_env, "K", bl_make_builtin(vm, BL_BI_COMB_K, "K", NULL, NULL));
    bl_env_define(vm->global_env, "S", bl_make_builtin(vm, BL_BI_COMB_S, "S", NULL, NULL));

    return vm;
}

void bl_vm_destroy(bl_vm_t *vm) {
    if (!vm) {
        return;
    }
    bl_form_t *f = vm->forms_head;
    while (f) {
        bl_form_t *next = f->arena_next;
        if (f->kind == BL_SYMBOL) {
            free(f->u.sym);
        }
        free(f);
        f = next;
    }
    bl_env_t *e = vm->envs_head;
    while (e) {
        bl_env_t *enext = e->arena_next;
        bl_binding_t *b = e->bindings;
        while (b) {
            bl_binding_t *bnext = b->next;
            free(b->name);
            free(b);
            b = bnext;
        }
        free(e);
        e = enext;
    }
    free(vm);
}

size_t bl_vm_object_count(const bl_vm_t *vm) {
    return vm ? vm->object_count : 0;
}

/* ── Parser ──────────────────────────────────────────────────────── */

typedef struct bl_parser {
    bl_vm_t    *vm;
    const char *src;
    size_t      pos;
    char       *errbuf;
    size_t      errlen;
} bl_parser_t;

static void bl_skip_ws(bl_parser_t *p) {
    while (p->src[p->pos] != '\0') {
        unsigned char c = (unsigned char)p->src[p->pos];
        if (isspace(c)) {
            p->pos++;
        } else if (c == ';') {
            while (p->src[p->pos] != '\0' && p->src[p->pos] != '\n') {
                p->pos++;
            }
        } else {
            break;
        }
    }
}

static bl_form_t *bl_parse_expr(bl_parser_t *p, int depth);

static bl_form_t *bl_parse_list(bl_parser_t *p, int depth) {
    p->pos++; /* consume '(' */
    bl_skip_ws(p);

    if (p->src[p->pos] == ')') {
        p->pos++;
        return p->vm->nil_singleton;
    }

    bl_form_t *head = NULL;
    bl_form_t *tail = NULL;

    while (1) {
        bl_skip_ws(p);
        if (p->src[p->pos] == '\0') {
            bl_set_err(p->errbuf, p->errlen, "unterminated list: missing ')'");
            return NULL;
        }
        if (p->src[p->pos] == ')') {
            p->pos++;
            break;
        }

        bl_form_t *elem = bl_parse_expr(p, depth + 1);
        if (!elem) {
            return NULL;
        }

        bl_form_t *cell = bl_cons(p->vm, elem, p->vm->nil_singleton);
        if (!cell) {
            bl_set_err(p->errbuf, p->errlen, "out of memory");
            return NULL;
        }
        if (!head) {
            head = cell;
            tail = cell;
        } else {
            tail->u.pair.cdr = cell;
            tail = cell;
        }
    }

    return head ? head : p->vm->nil_singleton;
}

static bl_form_t *bl_parse_expr(bl_parser_t *p, int depth) {
    if (depth > BL_MAX_RECURSION) {
        bl_set_err(p->errbuf, p->errlen, "maximum nesting depth exceeded");
        return NULL;
    }
    bl_skip_ws(p);
    char c = p->src[p->pos];
    if (c == '\0') {
        bl_set_err(p->errbuf, p->errlen, "unexpected end of input");
        return NULL;
    }
    if (c == '(') {
        return bl_parse_list(p, depth);
    }
    if (c == ')') {
        bl_set_err(p->errbuf, p->errlen, "unexpected ')'");
        return NULL;
    }
    if (c == '\'') {
        p->pos++;
        bl_form_t *quoted = bl_parse_expr(p, depth + 1);
        if (!quoted) {
            return NULL;
        }
        bl_form_t *qsym = bl_make_symbol(p->vm, "quote");
        return bl_cons(p->vm, qsym, bl_cons(p->vm, quoted, p->vm->nil_singleton));
    }

    size_t start = p->pos;
    while (p->src[p->pos] != '\0') {
        unsigned char ch = (unsigned char)p->src[p->pos];
        if (isspace(ch) || ch == '(' || ch == ')' || ch == ';') {
            break;
        }
        p->pos++;
    }
    size_t len = p->pos - start;
    char *tok = (char *)malloc(len + 1);
    if (!tok) {
        bl_set_err(p->errbuf, p->errlen, "out of memory");
        return NULL;
    }
    memcpy(tok, p->src + start, len);
    tok[len] = '\0';
    bl_form_t *sym = bl_make_symbol(p->vm, tok);
    free(tok);
    return sym;
}

bl_form_t *bl_parse(bl_vm_t *vm, const char *src, char *errbuf, size_t errlen) {
    if (!vm || !src) {
        bl_set_err(errbuf, errlen, "invalid arguments to bl_parse");
        return NULL;
    }
    if (errbuf && errlen > 0) {
        errbuf[0] = '\0';
    }
    bl_parser_t p;
    p.vm = vm;
    p.src = src;
    p.pos = 0;
    p.errbuf = errbuf;
    p.errlen = errlen;

    bl_form_t *res = bl_parse_expr(&p, 0);
    if (!res) {
        return NULL;
    }
    bl_skip_ws(&p);
    if (p.src[p.pos] != '\0') {
        bl_set_err(errbuf, errlen, "trailing unexpected token at offset %zu", p.pos);
        return NULL;
    }
    return res;
}

/* ── Formatter ───────────────────────────────────────────────────── */

typedef struct bl_writer {
    char  *buf;
    size_t cap;
    size_t len;
} bl_writer_t;

static void bl_write_str(bl_writer_t *w, const char *s) {
    while (*s) {
        if (w->buf && w->len + 1 < w->cap) {
            w->buf[w->len] = *s;
        }
        w->len++;
        s++;
    }
}

static void bl_format_rec(const bl_form_t *f, bl_writer_t *w, int depth) {
    if (!f || depth > BL_MAX_RECURSION) {
        bl_write_str(w, "...");
        return;
    }
    switch (f->kind) {
    case BL_NIL:
        bl_write_str(w, "()");
        break;
    case BL_SYMBOL:
        bl_write_str(w, f->u.sym);
        break;
    case BL_CLOSURE:
        bl_write_str(w, "#<closure>");
        break;
    case BL_BUILTIN:
        bl_write_str(w, "#<builtin:");
        bl_write_str(w, f->u.builtin.name ? f->u.builtin.name : "?");
        bl_write_str(w, ">");
        break;
    case BL_PAIR: {
        bl_write_str(w, "(");
        const bl_form_t *cur = f;
        int first = 1;
        while (cur && cur->kind == BL_PAIR) {
            if (!first) {
                bl_write_str(w, " ");
            }
            bl_format_rec(cur->u.pair.car, w, depth + 1);
            first = 0;
            cur = cur->u.pair.cdr;
        }
        if (cur && cur->kind != BL_NIL) {
            bl_write_str(w, " . ");
            bl_format_rec(cur, w, depth + 1);
        }
        bl_write_str(w, ")");
        break;
    }
    }
}

size_t bl_format(const bl_form_t *form, char *buf, size_t buflen) {
    bl_writer_t w;
    w.buf = buf;
    w.cap = buflen;
    w.len = 0;
    bl_format_rec(form, &w, 0);
    if (buf && buflen > 0) {
        size_t term = (w.len < buflen) ? w.len : (buflen - 1);
        buf[term] = '\0';
    }
    return w.len;
}

/* ── Pure Parentheses & Section 1: Laws of Form Reduction ────────── */

int bl_is_pure_parens(const bl_form_t *form) {
    if (!form) {
        return 0;
    }
    if (form->kind == BL_NIL) {
        return 1;
    }
    if (form->kind != BL_PAIR) {
        return 0;
    }
    const bl_form_t *cur = form;
    while (cur && cur->kind == BL_PAIR) {
        if (!bl_is_pure_parens(cur->u.pair.car)) {
            return 0;
        }
        cur = cur->u.pair.cdr;
    }
    return cur && cur->kind == BL_NIL;
}

/*
 * Spencer-Brown Primary Arithmetic on pure-parenthesis trees.
 * Each list represents a marked space containing zero or more sub-forms:
 *   - () is the unmarked void (value 0).
 *   - (()) is the crossing of void (in bootstralisp.agent.md Sec 1: (()) -> ()).
 *   - (()()) is two adjacent empty distinctions (Sec 1: (()()) -> ()).
 * More generally, in standard Laws of Form / bootstralisp Sec 1 calculus:
 *   - Calling:      M M -> M (condense duplicate adjacent subforms)
 *   - Crossing:     ((X)) -> X (double mark cancels)
 *   - Void identity:(()) -> () and (()()) -> ()
 */
static bl_form_t *bl_lof_reduce_rec(bl_vm_t *vm, const bl_form_t *form) {
    if (!form || form->kind == BL_NIL) {
        return vm->nil_singleton;
    }
    if (form->kind != BL_PAIR) {
        return (bl_form_t *)form;
    }

    /* Reduce all child elements first, keeping unique non-duplicate reduced marks */
    int n = bl_list_length(form);
    if (n <= 0) {
        return vm->nil_singleton;
    }

    bl_form_t **children = (bl_form_t **)malloc((size_t)n * sizeof(bl_form_t *));
    if (!children) {
        return vm->nil_singleton;
    }
    int count = 0;
    const bl_form_t *cur = form;
    while (cur && cur->kind == BL_PAIR) {
        bl_form_t *rc = bl_lof_reduce_rec(vm, cur->u.pair.car);
        /* Law of Calling: condense identical forms inside the same enclosure */
        int dup = 0;
        for (int i = 0; i < count; i++) {
            if (bl_forms_equal(children[i], rc)) {
                dup = 1;
                break;
            }
        }
        if (!dup) {
            children[count++] = rc;
        }
        cur = cur->u.pair.cdr;
    }

    /*
     * Law of Crossing / bootstralisp Section 1:
     *   - (())  -> ()  (single void inside mark reduces to void)
     *   - (()()) -> condensed to (()) -> ()
     *   - ((X)) -> X   (double enclosure cancels)
     */
    bl_form_t *result = NULL;
    if (count == 1) {
        if (children[0]->kind == BL_NIL) {
            result = vm->nil_singleton;
        } else if (children[0]->kind == BL_PAIR &&
                   children[0]->u.pair.cdr->kind == BL_NIL) {
            /* ((X)) -> X */
            result = children[0]->u.pair.car;
        }
    }

    if (!result) {
        result = vm->nil_singleton;
        for (int i = count - 1; i >= 0; i--) {
            result = bl_cons(vm, children[i], result);
        }
    }

    free(children);
    return result;
}

bl_form_t *bl_lof_reduce(bl_vm_t *vm, const bl_form_t *form) {
    if (!vm || !form) {
        return NULL;
    }
    if (!bl_is_pure_parens(form)) {
        return (bl_form_t *)form;
    }
    return bl_lof_reduce_rec(vm, form);
}

/* ── Section 3A: Containment Numerals ────────────────────────────── */

bl_form_t *bl_numeral_encode(bl_vm_t *vm, unsigned long n) {
    if (!vm) {
        return NULL;
    }
    bl_form_t *cur = vm->nil_singleton;
    for (unsigned long i = 0; i < n; i++) {
        cur = bl_cons(vm, cur, vm->nil_singleton);
        if (!cur) {
            return NULL;
        }
    }
    return cur;
}

int bl_numeral_decode(const bl_form_t *form, unsigned long *out_n) {
    if (!form) {
        return -1;
    }
    unsigned long n = 0;
    const bl_form_t *cur = form;
    while (cur->kind == BL_PAIR) {
        if (cur->u.pair.cdr->kind != BL_NIL) {
            return -1; /* not a pure unary containment chain */
        }
        n++;
        cur = cur->u.pair.car;
    }
    if (cur->kind != BL_NIL) {
        return -1;
    }
    if (out_n) {
        *out_n = n;
    }
    return 0;
}

bl_form_t *bl_numeral_succ(bl_vm_t *vm, const bl_form_t *form) {
    if (!vm || !form) {
        return NULL;
    }
    return bl_cons(vm, (bl_form_t *)form, vm->nil_singleton);
}

/* ── Sections 2–4: Metacircular Eval / Apply Loop ────────────────── */

static bl_form_t *bl_eval_env(bl_vm_t *vm, const bl_form_t *expr, bl_env_t *env,
                              char *errbuf, size_t errlen);
static bl_form_t *bl_apply(bl_vm_t *vm, bl_form_t *fn, bl_form_t *args,
                           char *errbuf, size_t errlen);

static bl_form_t *bl_eval_list(bl_vm_t *vm, const bl_form_t *list, bl_env_t *env,
                               char *errbuf, size_t errlen) {
    if (!list || list->kind == BL_NIL) {
        return vm->nil_singleton;
    }
    bl_form_t *head = NULL;
    bl_form_t *tail = NULL;
    const bl_form_t *cur = list;
    while (cur && cur->kind == BL_PAIR) {
        bl_form_t *val = bl_eval_env(vm, cur->u.pair.car, env, errbuf, errlen);
        if (!val) {
            return NULL;
        }
        bl_form_t *cell = bl_cons(vm, val, vm->nil_singleton);
        if (!head) {
            head = cell;
            tail = cell;
        } else {
            tail->u.pair.cdr = cell;
            tail = cell;
        }
        cur = cur->u.pair.cdr;
    }
    return head ? head : vm->nil_singleton;
}

/*
 * Section 2A: Pure-parenthesis self-referential identity rule.
 *   ((() X)) -> X   (e.g. ((() ())) -> (), ((() (()))) -> (()))
 * Outer (() X) wrapped in one application layer acts as the identity function on X.
 */
static int bl_is_pure_identity_app(const bl_form_t *expr, const bl_form_t **out_arg) {
    if (!expr || expr->kind != BL_PAIR || expr->u.pair.cdr->kind != BL_NIL) {
        return 0;
    }
    const bl_form_t *inner = expr->u.pair.car;
    if (!inner || inner->kind != BL_PAIR) {
        return 0;
    }
    if (inner->u.pair.car->kind != BL_NIL) {
        return 0;
    }
    const bl_form_t *rest = inner->u.pair.cdr;
    if (!rest || rest->kind != BL_PAIR || rest->u.pair.cdr->kind != BL_NIL) {
        return 0;
    }
    if (out_arg) {
        *out_arg = rest->u.pair.car;
    }
    return 1;
}

static bl_form_t *bl_apply_builtin(bl_vm_t *vm, bl_form_t *fn, bl_form_t *args,
                                   char *errbuf, size_t errlen) {
    int argc = bl_list_length(args);
    bl_form_t *a0 = (argc >= 1) ? args->u.pair.car : NULL;
    bl_form_t *a1 = (argc >= 2) ? args->u.pair.cdr->u.pair.car : NULL;
    bl_form_t *a2 = (argc >= 3) ? args->u.pair.cdr->u.pair.cdr->u.pair.car : NULL;

    switch (fn->u.builtin.id) {
    case BL_BI_ATOM_P:
        if (argc != 1) {
            bl_set_err(errbuf, errlen, "atom? expects 1 argument");
            return NULL;
        }
        return (a0->kind != BL_PAIR) ? vm->true_singleton : vm->nil_singleton;

    case BL_BI_NULL_P:
        if (argc != 1) {
            bl_set_err(errbuf, errlen, "null? expects 1 argument");
            return NULL;
        }
        return (a0->kind == BL_NIL) ? vm->true_singleton : vm->nil_singleton;

    case BL_BI_EQ:
        if (argc != 2) {
            bl_set_err(errbuf, errlen, "eq expects 2 arguments");
            return NULL;
        }
        return bl_forms_equal(a0, a1) ? vm->true_singleton : vm->nil_singleton;

    case BL_BI_CONS:
        if (argc != 2) {
            bl_set_err(errbuf, errlen, "cons expects 2 arguments");
            return NULL;
        }
        return bl_cons(vm, a0, a1);

    case BL_BI_CAR:
        if (argc != 1 || a0->kind != BL_PAIR) {
            bl_set_err(errbuf, errlen, "car expects a non-empty pair");
            return NULL;
        }
        return a0->u.pair.car;

    case BL_BI_CDR:
        if (argc != 1 || a0->kind != BL_PAIR) {
            bl_set_err(errbuf, errlen, "cdr expects a non-empty pair");
            return NULL;
        }
        return a0->u.pair.cdr;

    case BL_BI_CADR:
        if (argc != 1 || a0->kind != BL_PAIR || a0->u.pair.cdr->kind != BL_PAIR) {
            bl_set_err(errbuf, errlen, "cadr expects a list of length >= 2");
            return NULL;
        }
        return a0->u.pair.cdr->u.pair.car;

    case BL_BI_CADDR:
        if (argc != 1 || a0->kind != BL_PAIR ||
            a0->u.pair.cdr->kind != BL_PAIR ||
            a0->u.pair.cdr->u.pair.cdr->kind != BL_PAIR) {
            bl_set_err(errbuf, errlen, "caddr expects a list of length >= 3");
            return NULL;
        }
        return a0->u.pair.cdr->u.pair.cdr->u.pair.car;

    case BL_BI_LIST:
        return args;

    case BL_BI_MAP: {
        if (argc != 2) {
            bl_set_err(errbuf, errlen, "map expects 2 arguments (fn list)");
            return NULL;
        }
        bl_form_t *head = NULL;
        bl_form_t *tail = NULL;
        const bl_form_t *cur = a1;
        while (cur && cur->kind == BL_PAIR) {
            bl_form_t *one = bl_cons(vm, cur->u.pair.car, vm->nil_singleton);
            bl_form_t *mapped = bl_apply(vm, a0, one, errbuf, errlen);
            if (!mapped) {
                return NULL;
            }
            bl_form_t *cell = bl_cons(vm, mapped, vm->nil_singleton);
            if (!head) {
                head = cell;
                tail = cell;
            } else {
                tail->u.pair.cdr = cell;
                tail = cell;
            }
            cur = cur->u.pair.cdr;
        }
        return head ? head : vm->nil_singleton;
    }

    case BL_BI_SUCC:
        if (argc != 1) {
            bl_set_err(errbuf, errlen, "succ expects 1 argument");
            return NULL;
        }
        return bl_numeral_succ(vm, a0);

    case BL_BI_PRED:
        if (argc != 1) {
            bl_set_err(errbuf, errlen, "pred expects 1 argument");
            return NULL;
        }
        if (a0->kind == BL_NIL) {
            return vm->nil_singleton;
        }
        if (a0->kind == BL_PAIR && a0->u.pair.cdr->kind == BL_NIL) {
            return a0->u.pair.car;
        }
        bl_set_err(errbuf, errlen, "pred expects a containment numeral");
        return NULL;

    case BL_BI_ZERO_P:
        if (argc != 1) {
            bl_set_err(errbuf, errlen, "zero? expects 1 argument");
            return NULL;
        }
        return (a0->kind == BL_NIL) ? vm->true_singleton : vm->nil_singleton;

    case BL_BI_LOF_REDUCE:
        if (argc != 1) {
            bl_set_err(errbuf, errlen, "lof-reduce expects 1 argument");
            return NULL;
        }
        return bl_lof_reduce(vm, a0);

    /* Section 2B: S, K, I combinators (both curried and uncurried) */
    case BL_BI_COMB_I:
        if (argc != 1) {
            bl_set_err(errbuf, errlen, "I combinator expects 1 argument");
            return NULL;
        }
        return a0;

    case BL_BI_COMB_K:
        if (argc == 1) {
            return bl_make_builtin(vm, BL_BI_COMB_K1, "K1", a0, NULL);
        }
        if (argc == 2) {
            return a0;
        }
        bl_set_err(errbuf, errlen, "K combinator expects 1 or 2 arguments");
        return NULL;

    case BL_BI_COMB_K1:
        if (argc != 1) {
            bl_set_err(errbuf, errlen, "(K x) expects 1 argument");
            return NULL;
        }
        return fn->u.builtin.arg1;

    case BL_BI_COMB_S:
        if (argc == 1) {
            return bl_make_builtin(vm, BL_BI_COMB_S1, "S1", a0, NULL);
        }
        if (argc == 2) {
            return bl_make_builtin(vm, BL_BI_COMB_S2, "S2", a0, a1);
        }
        if (argc == 3) {
            /* (S f g x) -> ((f x) (g x)) */
            bl_form_t *fx = bl_apply(vm, a0, bl_cons(vm, a2, vm->nil_singleton), errbuf, errlen);
            if (!fx) {
                return NULL;
            }
            bl_form_t *gx = bl_apply(vm, a1, bl_cons(vm, a2, vm->nil_singleton), errbuf, errlen);
            if (!gx) {
                return NULL;
            }
            return bl_apply(vm, fx, bl_cons(vm, gx, vm->nil_singleton), errbuf, errlen);
        }
        bl_set_err(errbuf, errlen, "S combinator expects 1 to 3 arguments");
        return NULL;

    case BL_BI_COMB_S1:
        if (argc == 1) {
            return bl_make_builtin(vm, BL_BI_COMB_S2, "S2", fn->u.builtin.arg1, a0);
        }
        if (argc == 2) {
            bl_form_t *f = fn->u.builtin.arg1;
            bl_form_t *fx = bl_apply(vm, f, bl_cons(vm, a1, vm->nil_singleton), errbuf, errlen);
            if (!fx) {
                return NULL;
            }
            bl_form_t *gx = bl_apply(vm, a0, bl_cons(vm, a1, vm->nil_singleton), errbuf, errlen);
            if (!gx) {
                return NULL;
            }
            return bl_apply(vm, fx, bl_cons(vm, gx, vm->nil_singleton), errbuf, errlen);
        }
        bl_set_err(errbuf, errlen, "(S f) expects 1 or 2 arguments");
        return NULL;

    case BL_BI_COMB_S2: {
        if (argc != 1) {
            bl_set_err(errbuf, errlen, "(S f g) expects 1 argument");
            return NULL;
        }
        bl_form_t *f = fn->u.builtin.arg1;
        bl_form_t *g = fn->u.builtin.arg2;
        bl_form_t *fx = bl_apply(vm, f, bl_cons(vm, a0, vm->nil_singleton), errbuf, errlen);
        if (!fx) {
            return NULL;
        }
        bl_form_t *gx = bl_apply(vm, g, bl_cons(vm, a0, vm->nil_singleton), errbuf, errlen);
        if (!gx) {
            return NULL;
        }
        return bl_apply(vm, fx, bl_cons(vm, gx, vm->nil_singleton), errbuf, errlen);
    }
    }

    bl_set_err(errbuf, errlen, "unknown builtin");
    return NULL;
}

static bl_form_t *bl_apply(bl_vm_t *vm, bl_form_t *fn, bl_form_t *args,
                           char *errbuf, size_t errlen) {
    if (!fn) {
        bl_set_err(errbuf, errlen, "cannot apply NULL function");
        return NULL;
    }
    if (--vm->steps_remaining <= 0) {
        bl_set_err(errbuf, errlen, "evaluation step limit exceeded");
        return NULL;
    }
    if (fn->kind == BL_BUILTIN) {
        return bl_apply_builtin(vm, fn, args, errbuf, errlen);
    }
    if (fn->kind == BL_CLOSURE) {
        bl_env_t *call_env = bl_env_create(vm, fn->u.closure.env);
        if (!call_env) {
            bl_set_err(errbuf, errlen, "out of memory");
            return NULL;
        }
        const bl_form_t *p = fn->u.closure.params;
        const bl_form_t *a = args;
        while (p && p->kind == BL_PAIR) {
            if (!a || a->kind != BL_PAIR) {
                bl_set_err(errbuf, errlen, "too few arguments in lambda call");
                return NULL;
            }
            if (p->u.pair.car->kind != BL_SYMBOL) {
                bl_set_err(errbuf, errlen, "lambda parameter must be a symbol");
                return NULL;
            }
            bl_env_define(call_env, p->u.pair.car->u.sym, a->u.pair.car);
            p = p->u.pair.cdr;
            a = a->u.pair.cdr;
        }
        if (a && a->kind != BL_NIL) {
            bl_set_err(errbuf, errlen, "too many arguments in lambda call");
            return NULL;
        }
        return bl_eval_env(vm, fn->u.closure.body, call_env, errbuf, errlen);
    }

    bl_set_err(errbuf, errlen, "attempted to call non-callable form");
    return NULL;
}

static bl_form_t *bl_eval_env(bl_vm_t *vm, const bl_form_t *expr, bl_env_t *env,
                              char *errbuf, size_t errlen) {
    if (!expr) {
        bl_set_err(errbuf, errlen, "cannot evaluate NULL expression");
        return NULL;
    }
    if (--vm->steps_remaining <= 0) {
        bl_set_err(errbuf, errlen, "evaluation step limit exceeded");
        return NULL;
    }
    if (vm->depth >= BL_MAX_RECURSION) {
        bl_set_err(errbuf, errlen, "maximum recursion depth exceeded");
        return NULL;
    }

    if (expr->kind == BL_NIL || expr->kind == BL_CLOSURE || expr->kind == BL_BUILTIN) {
        return (bl_form_t *)expr;
    }
    if (expr->kind == BL_SYMBOL) {
        bl_form_t *val = bl_env_lookup(env, expr->u.sym);
        if (!val) {
            bl_set_err(errbuf, errlen, "unbound symbol: %s", expr->u.sym);
            return NULL;
        }
        return val;
    }

    /* Section 2A: Pure-parenthesis self-referential identity ((() X)) -> X */
    const bl_form_t *id_arg = NULL;
    if (bl_is_pure_identity_app(expr, &id_arg)) {
        return (bl_form_t *)id_arg;
    }

    /* Section 3A: Containment numerals (()), ((())), ... self-evaluate as pure values */
    if (bl_numeral_decode(expr, NULL) == 0) {
        return (bl_form_t *)expr;
    }

    vm->depth++;
    bl_form_t *result = NULL;
    const bl_form_t *op = expr->u.pair.car;
    const bl_form_t *rest = expr->u.pair.cdr;

    if (bl_is_sym(op, "quote")) {
        if (bl_list_length(rest) != 1) {
            bl_set_err(errbuf, errlen, "quote expects 1 argument");
            goto done;
        }
        result = rest->u.pair.car;
        goto done;
    }

    if (bl_is_sym(op, "def") || bl_is_sym(op, "define")) {
        if (bl_list_length(rest) != 2 || rest->u.pair.car->kind != BL_SYMBOL) {
            bl_set_err(errbuf, errlen, "def expects (def <symbol> <expr>)");
            goto done;
        }
        const char *name = rest->u.pair.car->u.sym;
        bl_form_t *val = bl_eval_env(vm, rest->u.pair.cdr->u.pair.car, env, errbuf, errlen);
        if (!val) {
            goto done;
        }
        bl_env_define(env, name, val);
        result = val;
        goto done;
    }

    if (bl_is_lambda_sym(op)) {
        if (bl_list_length(rest) != 2) {
            bl_set_err(errbuf, errlen, "lambda expects (lambda (<params>...) <body>)");
            goto done;
        }
        bl_form_t *params = rest->u.pair.car;
        if (params->kind != BL_NIL && params->kind != BL_PAIR) {
            bl_set_err(errbuf, errlen, "lambda parameter list must be a list");
            goto done;
        }
        result = bl_make_closure(vm, params, rest->u.pair.cdr->u.pair.car, env);
        goto done;
    }

    if (bl_is_sym(op, "if")) {
        int n = bl_list_length(rest);
        if (n < 2 || n > 3) {
            bl_set_err(errbuf, errlen, "if expects 2 or 3 arguments");
            goto done;
        }
        bl_form_t *cond_val = bl_eval_env(vm, rest->u.pair.car, env, errbuf, errlen);
        if (!cond_val) {
            goto done;
        }
        if (bl_is_truthy(cond_val)) {
            result = bl_eval_env(vm, rest->u.pair.cdr->u.pair.car, env, errbuf, errlen);
        } else if (n == 3) {
            result = bl_eval_env(vm, rest->u.pair.cdr->u.pair.cdr->u.pair.car, env, errbuf, errlen);
        } else {
            result = vm->nil_singleton;
        }
        goto done;
    }

    if (bl_is_sym(op, "cond")) {
        const bl_form_t *clause = rest;
        while (clause && clause->kind == BL_PAIR) {
            const bl_form_t *c = clause->u.pair.car;
            if (bl_list_length(c) != 2) {
                bl_set_err(errbuf, errlen, "cond clause must be (<test> <expr>)");
                goto done;
            }
            bl_form_t *test_val = bl_eval_env(vm, c->u.pair.car, env, errbuf, errlen);
            if (!test_val) {
                goto done;
            }
            if (bl_is_truthy(test_val)) {
                result = bl_eval_env(vm, c->u.pair.cdr->u.pair.car, env, errbuf, errlen);
                goto done;
            }
            clause = clause->u.pair.cdr;
        }
        result = vm->nil_singleton;
        goto done;
    }

    if (bl_is_sym(op, "let")) {
        if (bl_list_length(rest) != 2) {
            bl_set_err(errbuf, errlen, "let expects (let ((<var> <val>)...) <body>)");
            goto done;
        }
        bl_env_t *let_env = bl_env_create(vm, env);
        if (!let_env) {
            bl_set_err(errbuf, errlen, "out of memory");
            goto done;
        }
        const bl_form_t *binds = rest->u.pair.car;
        while (binds && binds->kind == BL_PAIR) {
            const bl_form_t *pair = binds->u.pair.car;
            if (bl_list_length(pair) != 2 || pair->u.pair.car->kind != BL_SYMBOL) {
                bl_set_err(errbuf, errlen, "let binding must be (<symbol> <expr>)");
                goto done;
            }
            bl_form_t *val = bl_eval_env(vm, pair->u.pair.cdr->u.pair.car, env, errbuf, errlen);
            if (!val) {
                goto done;
            }
            bl_env_define(let_env, pair->u.pair.car->u.sym, val);
            binds = binds->u.pair.cdr;
        }
        result = bl_eval_env(vm, rest->u.pair.cdr->u.pair.car, let_env, errbuf, errlen);
        goto done;
    }

    /* Regular function application */
    bl_form_t *fn = bl_eval_env(vm, op, env, errbuf, errlen);
    if (!fn) {
        goto done;
    }
    bl_form_t *args = bl_eval_list(vm, rest, env, errbuf, errlen);
    if (!args) {
        goto done;
    }
    result = bl_apply(vm, fn, args, errbuf, errlen);

done:
    vm->depth--;
    return result;
}

bl_form_t *bl_eval(bl_vm_t *vm, const bl_form_t *expr, char *errbuf, size_t errlen) {
    if (!vm || !expr) {
        bl_set_err(errbuf, errlen, "invalid arguments to bl_eval");
        return NULL;
    }
    if (errbuf && errlen > 0) {
        errbuf[0] = '\0';
    }
    vm->steps_remaining = BL_MAX_EVAL_STEPS;
    vm->depth = 0;
    return bl_eval_env(vm, expr, vm->global_env, errbuf, errlen);
}

bl_form_t *bl_eval_string(bl_vm_t *vm, const char *src, char *errbuf, size_t errlen) {
    bl_form_t *parsed = bl_parse(vm, src, errbuf, errlen);
    if (!parsed) {
        return NULL;
    }
    return bl_eval(vm, parsed, errbuf, errlen);
}

/* ── AtomSpace Bridge ────────────────────────────────────────────── */

atom_t *bl_form_to_atom(const bl_form_t *form) {
    if (!form) {
        return NULL;
    }
    if (form->kind == BL_NIL) {
        return atom_create_node("VoidNode");
    }
    if (form->kind == BL_SYMBOL) {
        char buf[256];
        snprintf(buf, sizeof(buf), "SymbolNode:%s", form->u.sym);
        return atom_create_node(buf);
    }
    if (form->kind == BL_PAIR) {
        int n = bl_list_length(form);
        if (n < 0) {
            return atom_create_node("ImproperPairNode");
        }
        atom_t **targets = (atom_t **)malloc((size_t)n * sizeof(atom_t *));
        if (!targets) {
            return NULL;
        }
        const bl_form_t *cur = form;
        for (int i = 0; i < n; i++) {
            targets[i] = bl_form_to_atom(cur->u.pair.car);
            if (!targets[i]) {
                for (int j = 0; j < i; j++) {
                    atom_free(targets[j]);
                }
                free(targets);
                return NULL;
            }
            cur = cur->u.pair.cdr;
        }
        atom_t *link = atom_create_link("DistinctionLink", (size_t)n, targets);
        free(targets);
        return link;
    }
    return atom_create_node("CallableNode");
}
