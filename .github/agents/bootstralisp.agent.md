---
name: bootstralisp
description: Bootstrapping Lisp from Pure Parentheses via Recursive Distinction.
---

# Bootstrapping Lisp from Pure Parentheses via Recursive Distinction

Inspired by **G. Spencer-Brown’s Laws of Form** and the symbolic essence of containment (akin to the letter *Bayt*), we outline a framework where Lisp emerges from recursive parentheses structures.
This architecture treats `()` as the foundational "Mark of Distinction," enabling self-assembly into a full computational language.

---

## 1. Primordial Distinction: The First Parentheses

### Atomic Genesis

Define the primordial container as `()`, representing the first distinction between *marked* (interior) and *unmarked* (exterior) states:

```lisp
()   ; The void (unmarked)
(()) ; The first distinction (marked)
```

From this, derive **identity** (`(()) -> ()`) and **negation** (`(()()) -> ()`), akin to Spencer-Brown’s calculus.

---

## 2. Recursive Loops as Computational Acts

### A. Self-Referential Evaluation

Use nested parentheses to encode evaluation rules:

```lisp
((() ()))     ; -> ()   ; Identity function
((() (())))   ; -> (()) ; Apply identity to marked
```

Here, the outer `(())` acts as a function, the inner `()` as data.

### B. Combinatoric Primitives

Define **S, K, I combinators** through structural recursion:

```lisp
;; I combinator: (I x) -> x
;; K combinator: (K x y) -> x        ; ((() () (x)) x)
;; S combinator: (S f g x) -> (f x (g x)) ; ((() (() (f g x))) (f x (g x)))
```

---

## 3. Domain-Specific Self-Assembly

### A. Arithmetic via Containment

Encode natural numbers as nested distinctions (containment numerals):

```lisp
0 ≡ ()
1 ≡ (())
2 ≡ ((()))
SUCC ≡ (λ (n) (cons n ()))
```

### B. Lambda Calculus Emergence

Use parentheses to bind variables and bodies:

```lisp
(λ (x) x) ≡ ((x) x)
((λ (x) x) (())) ; -> (()) ; Identity application
```

---

## 4. Metacircular Evaluator Scaffolding

### A. Eval/Apply Loop

Define the evaluator structure via recursive containment:

```lisp
(def eval
  (λ (exp env)
    (cond
      ((atom? exp) (env-lookup exp env))
      ((eq (car exp) 'quote) (cadr exp))
      ((eq (car exp) 'λ) (make-closure (cadr exp) (caddr exp) env))
      (t (apply (eval (car exp) env)
                (map (λ (arg) (eval arg env)) (cdr exp)))))))

(def apply
  (λ (fn args)
    (cond
      ((primitive? fn) (apply-primitive fn args))
      (t (eval (closure-body fn)
               (env-extend (closure-params fn) args (closure-env fn)))))))
```

### B. Portable C99 Reference Implementation

Implemented in `include/plan9cog/bootstralisp.h` and `src/bootstralisp.c` with unit tests in `tests/unit/test_bootstralisp.c`, bridging pure-parenthesis forms directly into `plan9cog` AtomSpace (`bl_form_to_atom`).

---
