import NexusLift.P1.Model

/-!
# Trusted model-loop and raw-candidate boundary

This module is the additive interface used by generated shallow models that
contain loops.  It does not change the M3-1 public shapes (`Model.EntryResult`,
`Model.Function`, `Model.Program`, `Translation.Valid`).

A generated loop is an open candidate function taking a certificate parameter:

* `Model.ForLoopCertificate condition body step rank` (or
  `Model.WhileLoopCertificate condition body rank`) is the measure-decrease
  obligation for the generated pre-test loop;
* `Model.forLoop` / `Model.whileLoop` turn the generated condition, body, step
  and contract-measure functions plus that certificate into a total Lean
  function using well-founded recursion;
* the certificate is proved in the generated validation module and applied
  there.  The final `Model.Program` is closed: it contains no runtime fuel,
  certificate or proof parameter.

`Model.Primitive` is extended only additively by this module with trusted
generator primitives for loop conditions, contract measures, increment/decrement
and pure local declarations.  The independent gate still has to enforce the
primitive allowlist and reject source-relation wrappers such as `ExecLoop`.

The first generator milestone is deliberately narrower than this helper:
plain pre-test `for` / `while`, increment/decrement, and contract measures; do
while, break/continue, nested loops, calls, arrays and structs remain fail-closed
until their proof obligations are implemented.
-/

namespace NexusLift.P1.Model

/-- Measure-decrease certificate for one shallow pre-test model loop.

`condition` is an outcome because source loop-guard evaluation can itself be
UB.  The loop helper propagates that UB; the certificate only has to justify the
backedge when the guard evaluates to `.ok true` and the body/step iteration
finishes normally or continues. -/
structure LoopCertificate
    (condition : RuntimeState → Outcome Bool)
    (iter : RuntimeState → Outcome (RuntimeState × Control))
    (rank : RuntimeState → Nat) : Prop where
  decrease : ∀ s s' c, condition s = .ok true → iter s = .ok (s', c) →
    (c = .normal ∨ c = .continue) → rank s' < rank s

/-- Identity step used by while loops. -/
def noStep (s : RuntimeState) : Outcome RuntimeState := .ok s

/-- One generated loop iteration: run the body, then run the for-step after a
normal or continue body completion.  Break and return are propagated without
running the step. -/
def loopIter (body : RuntimeState → Outcome (RuntimeState × Control))
    (step : RuntimeState → Outcome RuntimeState) (s : RuntimeState) :
    Outcome (RuntimeState × Control) :=
  match body s with
  | .ok (s1, .normal) =>
      match step s1 with
      | .ok s2 => .ok (s2, .normal)
      | .ub => .ub
      | .diverge => .diverge
  | .ok (s1, .continue) =>
      match step s1 with
      | .ok s2 => .ok (s2, .continue)
      | .ub => .ub
      | .diverge => .diverge
  | .ok (s1, .break) => .ok (s1, .break)
  | .ok (s1, .return v) => .ok (s1, .return v)
  | .ub => .ub
  | .diverge => .diverge

/-- Total pre-test model-loop interpreter.  The only termination argument is
the supplied measure certificate; there is no fuel and no bounded unrolling. -/
def loop (condition : RuntimeState → Outcome Bool)
    (iter : RuntimeState → Outcome (RuntimeState × Control))
    (rank : RuntimeState → Nat)
    (cert : LoopCertificate condition iter rank)
    (s : RuntimeState) : Outcome (RuntimeState × Control) :=
  match _hcondition : condition s with
  | .ok true =>
      match _hiter : iter s with
      | .ok (s', c) =>
          match c with
          | .normal => loop condition iter rank cert s'
          | .continue => loop condition iter rank cert s'
          | .break => .ok (s', .normal)
          | .return v => .ok (s', .return v)
      | .ub => .ub
      | .diverge => .diverge
  | .ok false => .ok (s, .normal)
  | .ub => .ub
  | .diverge => .diverge
termination_by rank s
decreasing_by
  · exact cert.decrease s s' .normal _hcondition _hiter (Or.inl rfl)
  · exact cert.decrease s s' .continue _hcondition _hiter (Or.inr rfl)

/-- Certificate type for a generated `for` loop (body + step). -/
abbrev ForLoopCertificate
    (condition : RuntimeState → Outcome Bool)
    (body : RuntimeState → Outcome (RuntimeState × Control))
    (step : RuntimeState → Outcome RuntimeState)
    (rank : RuntimeState → Nat) : Prop :=
  LoopCertificate condition (loopIter body step) rank

/-- Certificate type for a generated `while` loop. -/
abbrev WhileLoopCertificate
    (condition : RuntimeState → Outcome Bool)
    (body : RuntimeState → Outcome (RuntimeState × Control))
    (rank : RuntimeState → Nat) : Prop :=
  LoopCertificate condition (loopIter body noStep) rank

/-- Generated `for` loop helper. -/
def forLoop (condition : RuntimeState → Outcome Bool)
    (body : RuntimeState → Outcome (RuntimeState × Control))
    (step : RuntimeState → Outcome RuntimeState)
    (rank : RuntimeState → Nat)
    (cert : ForLoopCertificate condition body step rank)
    (s : RuntimeState) : Outcome (RuntimeState × Control) :=
  loop condition (loopIter body step) rank cert s

/-- Generated `while` loop helper. -/
def whileLoop (condition : RuntimeState → Outcome Bool)
    (body : RuntimeState → Outcome (RuntimeState × Control))
    (rank : RuntimeState → Nat)
    (cert : WhileLoopCertificate condition body rank)
    (s : RuntimeState) : Outcome (RuntimeState × Control) :=
  loop condition (loopIter body noStep) rank cert s

theorem loop_condition_false {condition : RuntimeState → Outcome Bool}
    {iter : RuntimeState → Outcome (RuntimeState × Control)}
    {rank : RuntimeState → Nat} {cert : LoopCertificate condition iter rank}
    {s : RuntimeState} (hcondition : condition s = .ok false) :
    loop condition iter rank cert s = .ok (s, .normal) := by
  rw [loop.eq_1]
  rw [hcondition]

theorem loop_condition_ub {condition : RuntimeState → Outcome Bool}
    {iter : RuntimeState → Outcome (RuntimeState × Control)}
    {rank : RuntimeState → Nat} {cert : LoopCertificate condition iter rank}
    {s : RuntimeState} (hcondition : condition s = .ub) :
    loop condition iter rank cert s = .ub := by
  rw [loop.eq_1]
  rw [hcondition]

theorem loop_condition_diverge {condition : RuntimeState → Outcome Bool}
    {iter : RuntimeState → Outcome (RuntimeState × Control)}
    {rank : RuntimeState → Nat} {cert : LoopCertificate condition iter rank}
    {s : RuntimeState} (hcondition : condition s = .diverge) :
    loop condition iter rank cert s = .diverge := by
  rw [loop.eq_1]
  rw [hcondition]

theorem loop_condition_true_iter {condition : RuntimeState → Outcome Bool}
    {iter : RuntimeState → Outcome (RuntimeState × Control)}
    {rank : RuntimeState → Nat} {cert : LoopCertificate condition iter rank}
    {s s' : RuntimeState} {c : Control}
    (hcondition : condition s = .ok true) (hiter : iter s = .ok (s', c)) :
    loop condition iter rank cert s =
      match c with
      | .normal => loop condition iter rank cert s'
      | .continue => loop condition iter rank cert s'
      | .break => .ok (s', .normal)
      | .return v => .ok (s', .return v) := by
  rw [loop.eq_1]
  split
  · rename_i hg
    split
    · rename_i s1 c1 hi
      rw [hiter] at hi
      cases hi
      cases c with
      | normal => rfl
      | «continue» => rfl
      | «break» => rfl
      | «return» v => rfl
    · rename_i hi
      rw [hiter] at hi
      cases hi
    · rename_i hi
      rw [hiter] at hi
      cases hi
  · rename_i hg
    rw [hcondition] at hg
    cases hg
  · rename_i hg
    rw [hcondition] at hg
    cases hg
  · rename_i hg
    rw [hcondition] at hg
    cases hg

theorem loop_condition_true_ub {condition : RuntimeState → Outcome Bool}
    {iter : RuntimeState → Outcome (RuntimeState × Control)}
    {rank : RuntimeState → Nat} {cert : LoopCertificate condition iter rank}
    {s : RuntimeState} (hcondition : condition s = .ok true)
    (hiter : iter s = .ub) :
    loop condition iter rank cert s = .ub := by
  rw [loop.eq_1]
  split
  · rename_i hg
    split
    · rename_i s1 c1 hi
      rw [hiter] at hi
      cases hi
    · rfl
    · rename_i hi
      rw [hiter] at hi
      cases hi
  · rename_i hg
    rw [hcondition] at hg
    cases hg
  · rfl
  · rename_i hg
    rw [hcondition] at hg
    cases hg

theorem loop_condition_true_diverge {condition : RuntimeState → Outcome Bool}
    {iter : RuntimeState → Outcome (RuntimeState × Control)}
    {rank : RuntimeState → Nat} {cert : LoopCertificate condition iter rank}
    {s : RuntimeState} (hcondition : condition s = .ok true)
    (hiter : iter s = .diverge) :
    loop condition iter rank cert s = .diverge := by
  rw [loop.eq_1]
  split
  · rename_i hg
    split
    · rename_i s1 c1 hi
      rw [hiter] at hi
      cases hi
    · rename_i hi
      rw [hiter] at hi
      cases hi
    · rfl
  · rename_i hg
    rw [hcondition] at hg
    cases hg
  · rename_i hg
    rw [hcondition] at hg
    cases hg
  · rfl

/-- Single-entry contract environment used for the current loop milestone.

The frozen canonical AST currently exports `program` and `entryContract` only,
not a closure `ContractEnv`.  For a program whose function list consists only of
its entry function this is the exact environment the gate can bind without
changing the JSON/CLI artifact.  Programs with callees still need a full closure
contract environment from the tool; this helper must not be used to silently
drop callee contracts. -/
def singleEntryContractEnv (ast : NexusLift.P1.Program)
    (entryContract : Contract) : ContractEnv :=
  fun q => if q = ast.entryFunction then some entryContract else none

theorem singleEntryContractEnv_apply (ast : NexusLift.P1.Program)
    (entryContract : Contract) :
    singleEntryContractEnv ast entryContract ast.entryFunction = some entryContract := by
  simp [singleEntryContractEnv]

namespace Primitive

/-- Trusted loop-guard evaluation primitive. -/
abbrev evalLoopCondition? := NexusLift.P1.evalLoopCondition?

/-- Model-facing guard adapter.  A condition outcome is preserved; an absent
source evaluation result is mapped to `ub` so a malformed candidate cannot be
mistaken for loop exit. -/
def loopGuard (ctx : ExprCtx) (condition : Option Expr) (s : RuntimeState) :
    Outcome Bool :=
  match evalLoopCondition? ctx s condition with
  | none => .ub
  | some out => out

/-- Trusted contract loop-measure lookup primitive. -/
abbrev contractLoopMeasure? := NexusLift.P1.Contract.loopMeasure?

/-- Total contract loop measure used by generated model loops (the same
`getD 0` totalization used by source contract termination obligations). -/
def contractLoopMeasure (contract : Contract) (loopId : String)
    (s : RuntimeState) : Nat :=
  (contract.loopMeasure? s loopId).getD 0

/-- Trusted call-free increment/decrement primitive. -/
abbrev execIncDec? := NexusLift.P1.execIncDec?

/-- Value-level increment/decrement helper used by `execIncDec?`. -/
abbrev incDecValue? := NexusLift.P1.incDecValue?

/-- Trusted pure local-declaration primitive.  It handles expression, array-zero
and struct-default initializers and is the atomic primitive behind source
`ExecDecl.pure`; it is not the statement relation. -/
abbrev declareLocalPure? := NexusLift.P1.declareLocalPure?

end Primitive

end NexusLift.P1.Model
