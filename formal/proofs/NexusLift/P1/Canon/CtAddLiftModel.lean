import NexusLift.Ast
import NexusLift.P1.ModelLoop
import NexusLift.P1.Canon.CtAddModel

/-!
# Reference raw `ct_add` lift candidate

This module is the formal reference for the looped raw candidate shape.  It is
not the C++ lifter output and it is not the accepted model proof by itself.  It
demonstrates the exact protocol used by generated files:

* a generated `LoopCertificates` structure with one
  `Model.ForLoopCertificate` per loop;
* an open `rawModel : LoopCertificates → Model.Program` builder;
* a kernel-checked decrease proof for the `ct_add` loop (`loop-1`).

The trusted target is the canonical artifact imported below.  The reference
reuses the canonical hand-written precondition/body/step/measure functions so
that the loop-certificate integration can be isolated from the already-proved
source/model correspondence.  A generated raw model must emit its own functions
from the AST and use `Model.Primitive` for guard evaluation, the contract loop
measure and increment/decrement.
-/

namespace NexusLift.P1.Canon.CtAddLift

open NexusLift.P1

set_option maxHeartbeats 2000000

/-- The canonical `ct_add` artifact target. -/
def sourceProgram : NexusLift.P1.Program :=
  NexusLift.Ast.«neforce::inner::ct_add».program

/-- The canonical `ct_add` entry contract. -/
def entryContract : NexusLift.P1.Contract :=
  NexusLift.Ast.«neforce::inner::ct_add».entryContract

/-- The frozen single-entry contract environment for this artifact. -/
def contracts : NexusLift.P1.ContractEnv :=
  Model.singleEntryContractEnv sourceProgram entryContract

theorem sourceProgram_eq : sourceProgram = ctAddProgram :=
  ctAddProgram_eq.symm

theorem entryContract_eq : entryContract = ctAddContract :=
  ctAddContract_eq.symm

theorem contracts_eq : contracts = ctAddContracts := by
  have hentry : sourceProgram.entryFunction = "neforce::inner::ct_add" := by
    rw [sourceProgram_eq]
    rfl
  funext q
  simp [contracts, ctAddContracts, Model.singleEntryContractEnv, hentry,
    entryContract_eq]

/-- Reference guard.  Generated loop models obtain the same `Outcome Bool` shape
through `Model.Primitive.loopGuard`; this reference uses the canonical
hand-written condition to reuse its existing proofs. -/
def ctAddLiftGuard (s : RuntimeState) : Outcome Bool :=
  .ok (ctAddModelCondition s)

/-- Reference body-plus-step iterator for the generated for-loop protocol. -/
abbrev ctAddLiftIter : RuntimeState → Outcome (RuntimeState × Control) :=
  Model.loopIter ctAddModelBody ctAddModelStep

theorem ctAddLiftIter_eq : ctAddLiftIter = ctAddModelLoopIter := by
  rfl

/-- Reference decrease proof for the loop certificate. -/
theorem ctAddLiftDecrease :
    ∀ s s' c, ctAddLiftGuard s = .ok true → ctAddLiftIter s = .ok (s', c) →
      (c = .normal ∨ c = .continue) →
        ctAddModelMeasure s' < ctAddModelMeasure s := by
  intro s s' c hguard hiter hctrl
  have hcond : ctAddModelCondition s = true := by
    simpa [ctAddLiftGuard] using hguard
  have hiter' : ctAddModelLoopIter s = .ok (s', c) := by
    rw [← ctAddLiftIter_eq]
    exact hiter
  exact ctAddModelMeasureDecrease s s' c hcond hiter' hctrl

/-- One certificate per generated loop.  `loop-1` is the only source loop in
`ct_add`; the generated module has the same structure with its own sanitized
loop id field names. -/
structure LoopCertificates : Type where
  loop_1 : Model.ForLoopCertificate ctAddLiftGuard ctAddModelBody ctAddModelStep
    ctAddModelMeasure

-- The general loop equations for the canonical hand-written loop are repeated
-- here because the reference model module intentionally stays a reference
-- artifact and does not modify the accepted canonical proof modules.
theorem ctAddModelLoop_ub {s : RuntimeState}
    (hcond : ctAddModelCondition s = true)
    (hiter : ctAddModelLoopIter s = .ub) : ctAddModelLoop s = .ub := by
  rw [ctAddModelLoop.eq_1]
  split
  · rename_i hc
    split
    · rename_i s1 c1 heq
      rw [hiter] at heq
      cases heq
    · rfl
    · rename_i heq
      rw [hiter] at heq
      cases heq
  · rename_i hneg
    exact (hneg hcond).elim

theorem ctAddModelLoop_diverge {s : RuntimeState}
    (hcond : ctAddModelCondition s = true)
    (hiter : ctAddModelLoopIter s = .diverge) : ctAddModelLoop s = .diverge := by
  rw [ctAddModelLoop.eq_1]
  split
  · rename_i hc
    split
    · rename_i s1 c1 heq
      rw [hiter] at heq
      cases heq
    · rename_i heq
      rw [hiter] at heq
      cases heq
    · rfl
  · rename_i hneg
    exact (hneg hcond).elim

theorem ctAddModelLoop_iter {s s' : RuntimeState} {c : Control}
    (hcond : ctAddModelCondition s = true)
    (hiter : ctAddModelLoopIter s = .ok (s', c)) :
    ctAddModelLoop s =
      match c with
      | .normal => ctAddModelLoop s'
      | .continue => ctAddModelLoop s'
      | .break => .ok (s', .normal)
      | .return v => .ok (s', .return v) := by
  rw [ctAddModelLoop.eq_1]
  split
  · rename_i hc
    split
    · rename_i s1 c1 heq
      rw [hiter] at heq
      cases heq
      cases c with
      | normal => rfl
      | «continue» => rfl
      | «break» => rfl
      | «return» v => rfl
    · rename_i heq
      rw [hiter] at heq
      cases heq
    · rename_i heq
      rw [hiter] at heq
      cases heq
  · rename_i hneg
    exact (hneg hcond).elim

/-- Loop equality for any supplied certificate.  The certificate is used only
at termination time; the function value is independent of its proof term. -/
theorem ctAddLiftCore_eq
    (cert : Model.ForLoopCertificate ctAddLiftGuard ctAddModelBody ctAddModelStep
      ctAddModelMeasure) :
    Model.loop ctAddLiftGuard ctAddLiftIter ctAddModelMeasure cert = ctAddModelLoop := by
  funext s
  let m := ctAddModelMeasure
  have hmain : ∀ n : Nat, ∀ s : RuntimeState, m s = n →
      Model.loop ctAddLiftGuard ctAddLiftIter m cert s = ctAddModelLoop s := by
    intro n
    refine Nat.strongRecOn n ?_
    intro n ih s hmn
    by_cases hc : ctAddModelCondition s = true
    · have hguard : ctAddLiftGuard s = .ok true := by simp [ctAddLiftGuard, hc]
      cases hi : ctAddModelLoopIter s with
      | ok sc =>
          rcases sc with ⟨s', c⟩
          have hiLift : ctAddLiftIter s = .ok (s', c) := by
            rw [ctAddLiftIter_eq]
            exact hi
          cases c with
          | normal =>
              rw [Model.loop_condition_true_iter hguard hiLift,
                ctAddModelLoop_iter hc hi]
              exact ih (m s') (by
                rw [← hmn]
                exact ctAddModelMeasureDecrease s s' .normal hc hi (Or.inl rfl)) s' rfl
          | «continue» =>
              rw [Model.loop_condition_true_iter hguard hiLift,
                ctAddModelLoop_iter hc hi]
              exact ih (m s') (by
                rw [← hmn]
                exact ctAddModelMeasureDecrease s s' .continue hc hi (Or.inr rfl)) s' rfl
          | «break» =>
              rw [Model.loop_condition_true_iter hguard hiLift,
                ctAddModelLoop_iter hc hi]
          | «return» v =>
              rw [Model.loop_condition_true_iter hguard hiLift,
                ctAddModelLoop_iter hc hi]
      | ub =>
          rw [Model.loop_condition_true_ub hguard (by
                rw [ctAddLiftIter_eq]
                exact hi),
              ctAddModelLoop_ub hc hi]
      | diverge =>
          rw [Model.loop_condition_true_diverge hguard (by
                rw [ctAddLiftIter_eq]
                exact hi),
              ctAddModelLoop_diverge hc hi]
    · have hfalse : ctAddModelCondition s = false := by
        cases h : ctAddModelCondition s <;> simp_all
      have hguard : ctAddLiftGuard s = .ok false := by
        simp [ctAddLiftGuard, hfalse]
      rw [Model.loop_condition_false hguard, ctAddModelLoop_cond_false s hfalse]
  exact hmain (m s) s rfl

/-- The reference raw loop, totalized through the generated-style for-loop
helper and the supplied certificate. -/
def ctAddLiftLoop (certificates : LoopCertificates) (s : RuntimeState) :
    Outcome (RuntimeState × Control) :=
  Model.forLoop ctAddLiftGuard ctAddModelBody ctAddModelStep ctAddModelMeasure
    certificates.loop_1 s

theorem ctAddLiftLoop_eq (certificates : LoopCertificates) :
    ctAddLiftLoop certificates = ctAddModelLoop := by
  funext s
  unfold ctAddLiftLoop Model.forLoop
  exact congrFun (ctAddLiftCore_eq certificates.loop_1) s

/-- Reference generated-style body: the same declarations, loop and return as
the canonical model, with the loop supplied by the certificate protocol. -/
def ctAddLiftBody (certificates : LoopCertificates) (s0 : RuntimeState) :
    Outcome StateControl :=
  match ctAddModelDecl s0 ctAddCarryDecl with
  | .ok s1 =>
      match ctAddModelDecl s1 ctAddIDecl with
      | .ok s2 =>
          match ctAddLiftLoop certificates s2 with
          | .ok (s3, .normal) => ctAddModelReturn s3
          | .ok (s3, .break) => ctAddModelReturn s3
          | .ok (s3, .return v) => .ok (s3, .return v)
          | .ok (_, .continue) => .diverge
          | .ub => .ub
          | .diverge => .diverge
      | .ub => .ub
      | .diverge => .diverge
  | .ub => .ub
  | .diverge => .diverge

theorem ctAddLiftBody_eq (certificates : LoopCertificates) :
    ctAddLiftBody certificates = ctAddModelFunctionBody := by
  funext s0
  unfold ctAddLiftBody ctAddModelFunctionBody
  rw [ctAddLiftLoop_eq certificates]
  rfl

/-- Reference open raw model builder.  The final model contains no runtime
certificate, proof or fuel parameter. -/
def rawModel (certificates : LoopCertificates) : Model.Program :=
  { entryFunction := sourceProgram.entryFunction,
    functions :=
      [{ qualifiedName := ctAddFunction.qualifiedName,
         execBody := ctAddLiftBody certificates }],
    contracts := contracts,
    entryContract := entryContract,
    execEntry := Reference.referenceExecEntry entryContract ctAddFunction
      (ctAddLiftBody certificates) }

theorem rawModel_eq_ctAddModel (certificates : LoopCertificates) :
    rawModel certificates = ctAddModel := by
  have hfun : ctAddLiftBody certificates = ctAddModelFunctionBody :=
    ctAddLiftBody_eq certificates
  simp only [rawModel, ctAddModel, ctAddModelFunction, sourceProgram_eq,
    entryContract_eq, contracts_eq, hfun]

end NexusLift.P1.Canon.CtAddLift
