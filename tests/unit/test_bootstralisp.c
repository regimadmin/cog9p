#include "../test_macros.h"
#include <plan9cog/bootstralisp.h>

static void assert_eval_eq(bl_vm_t *vm, const char *expr, const char *expected) {
    char err[256] = {0};
    char out[256] = {0};
    bl_form_t *res = bl_eval_string(vm, expr, err, sizeof(err));
    ASSERT(res != NULL);
    if (res) {
        bl_format(res, out, sizeof(out));
        ASSERT_STR_EQ(out, expected);
    }
}

void test_section1_primordial_distinction(void) {
    TEST_CASE("Section 1: Primordial Distinction & Laws of Form");
    bl_vm_t *vm = bl_vm_create();
    ASSERT(vm != NULL);

    char err[128] = {0};
    char out[128] = {0};

    bl_form_t *void_form = bl_parse(vm, "()", err, sizeof(err));
    ASSERT(void_form != NULL);
    ASSERT(bl_is_pure_parens(void_form) == 1);
    bl_format(bl_lof_reduce(vm, void_form), out, sizeof(out));
    ASSERT_STR_EQ(out, "()");

    /* Identity / Crossing: (()) -> () */
    bl_form_t *marked = bl_parse(vm, "(())", err, sizeof(err));
    ASSERT(marked != NULL);
    ASSERT(bl_is_pure_parens(marked) == 1);
    bl_format(bl_lof_reduce(vm, marked), out, sizeof(out));
    ASSERT_STR_EQ(out, "()");

    /* Negation / Calling + Crossing: (()()) -> () */
    bl_form_t *neg = bl_parse(vm, "(()())", err, sizeof(err));
    ASSERT(neg != NULL);
    bl_format(bl_lof_reduce(vm, neg), out, sizeof(out));
    ASSERT_STR_EQ(out, "()");

    /* Via built-in lof-reduce */
    assert_eval_eq(vm, "(lof-reduce '(()()))", "()");
    assert_eval_eq(vm, "(lof-reduce '((())))", "()");

    /* Malformed input must fail cleanly */
    ASSERT(bl_parse(vm, "((()", err, sizeof(err)) == NULL);
    ASSERT(bl_parse(vm, ")", err, sizeof(err)) == NULL);

    bl_vm_destroy(vm);
}

void test_section2_recursive_loops_and_combinators(void) {
    TEST_CASE("Section 2: Self-Referential Evaluation & SKI Combinators");
    bl_vm_t *vm = bl_vm_create();
    ASSERT(vm != NULL);

    /* Section 2A: Pure-parenthesis self-referential identity */
    assert_eval_eq(vm, "((() ()))", "()");
    assert_eval_eq(vm, "((() (())))", "(())");

    /* Section 2B: I, K, S combinators (both uncurried and curried) */
    assert_eval_eq(vm, "(I '(()))", "(())");
    assert_eval_eq(vm, "(K 'a 'b)", "a");
    assert_eval_eq(vm, "((K '(())) '((())))", "(())");

    /* S K K x -> ((K x) (K x)) -> x (identity derived purely from S and K) */
    assert_eval_eq(vm, "(S K K '(()))", "(())");
    assert_eval_eq(vm, "(((S K) K) '((())))", "((()))");

    bl_vm_destroy(vm);
}

void test_section3_containment_arithmetic_and_lambda(void) {
    TEST_CASE("Section 3: Containment Arithmetic & Lambda Calculus");
    bl_vm_t *vm = bl_vm_create();
    ASSERT(vm != NULL);

    char out[128] = {0};
    unsigned long n = 999;

    bl_form_t *zero = bl_numeral_encode(vm, 0);
    bl_form_t *one = bl_numeral_encode(vm, 1);
    bl_form_t *two = bl_numeral_encode(vm, 2);
    bl_format(zero, out, sizeof(out));
    ASSERT_STR_EQ(out, "()");
    bl_format(one, out, sizeof(out));
    ASSERT_STR_EQ(out, "(())");
    bl_format(two, out, sizeof(out));
    ASSERT_STR_EQ(out, "((()))");

    ASSERT(bl_numeral_decode(two, &n) == 0 && n == 2);
    ASSERT(bl_numeral_decode(bl_numeral_succ(vm, two), &n) == 0 && n == 3);

    /* Evaluator arithmetic via SUCC / pred / zero? */
    assert_eval_eq(vm, "(SUCC ())", "(())");
    assert_eval_eq(vm, "(SUCC (SUCC ()))", "((()))");
    assert_eval_eq(vm, "(pred ((())))", "(())");
    assert_eval_eq(vm, "(zero? ())", "t");
    assert_eval_eq(vm, "(zero? (()))", "()");

    /* Section 3B: Lambda calculus emergence (both UTF-8 λ and ASCII lambda) */
    assert_eval_eq(vm, "((\xCE\xBB (x) x) (()))", "(())");
    assert_eval_eq(vm, "((lambda (x) (succ x)) (()))", "((()))");

    bl_vm_destroy(vm);
}

void test_section4_metacircular_eval_apply(void) {
    TEST_CASE("Section 4: Metacircular Eval/Apply & Lexical Closures");
    bl_vm_t *vm = bl_vm_create();
    ASSERT(vm != NULL);

    /* Define recursive containment addition using def, λ, cond, zero?, succ, pred */
    assert_eval_eq(vm,
        "(def add (\xCE\xBB (a b) "
        "  (cond ((zero? a) b) "
        "        (t (add (pred a) (succ b))))))",
        "#<closure>");
    /* 2 + 3 = 5 */
    assert_eval_eq(vm, "(add ((())) (((()))))", "(((((())))))");

    /* Higher-order map + list primitives (atom?, eq, car, cdr, cadr, caddr) */
    assert_eval_eq(vm, "(map succ (list () (()) ((()))))", "((()) ((())) (((()))))");
    assert_eval_eq(vm, "(atom? 'x)", "t");
    assert_eval_eq(vm, "(atom? '(x y))", "()");
    assert_eval_eq(vm, "(eq (car '(a b c)) 'a)", "t");
    assert_eval_eq(vm, "(cadr '(a b c))", "b");
    assert_eval_eq(vm, "(caddr '(a b c))", "c");

    /* Lexical closure capture via let */
    assert_eval_eq(vm,
        "(let ((make-adder (lambda (k) (lambda (x) (add k x))))) "
        "  ((make-adder ((()))) (())))",
        "(((())))");

    bl_vm_destroy(vm);
}

void test_atomspace_bridge(void) {
    TEST_CASE("Section 5: Plan9Cog AtomSpace Bridge");
    bl_vm_t *vm = bl_vm_create();
    ASSERT(vm != NULL);

    char err[128] = {0};
    bl_form_t *two = bl_parse(vm, "((()))", err, sizeof(err));
    ASSERT(two != NULL);

    atom_t *atom = bl_form_to_atom(two);
    ASSERT(atom != NULL);
    ASSERT(atom->type == LINK);
    ASSERT_STR_EQ(atom->name, "DistinctionLink");
    ASSERT(atom->outgoing_set_size == 1);
    ASSERT(atom->outgoing_set[0]->type == LINK);
    ASSERT(atom->outgoing_set[0]->outgoing_set[0]->type == NODE);
    ASSERT_STR_EQ(atom->outgoing_set[0]->outgoing_set[0]->name, "VoidNode");

    atom_free(atom);
    bl_vm_destroy(vm);
}

int main(void) {
    test_section1_primordial_distinction();
    test_section2_recursive_loops_and_combinators();
    test_section3_containment_arithmetic_and_lambda();
    test_section4_metacircular_eval_apply();
    test_atomspace_bridge();
    return TEST_SUMMARY();
}
