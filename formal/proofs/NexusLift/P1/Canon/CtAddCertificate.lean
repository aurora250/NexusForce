import NexusLift.P1.Canon.CtAddValidation

/-!
# Canonical `ct_add` loop certificate, body progress and totality

This module ports the completed source-side loop results to the canonical
`ct_add` proof view.  The proof view is definitionally equal to the trusted
frontend program/entry contract imported by `NexusLift.Ast.CtAdd`.

* the certificate's invariant is the reachable `CtAddReady` invariant, it is
  preserved across every real source backedge and carries the guarded contract
  loop-measure termination obligation;
* `CtAddBodyProgress` is the ready-invariant finite normal body execution
  obligation and is proved;
* `ctAddLoopTotal` and the certificate completeness proof establish finite
  source loop totality on every reachable loop head.
-/

namespace NexusLift.P1.Canon

open NexusLift.P1

set_option maxHeartbeats 2000000

def ctAddLoopConditionGuard (s : RuntimeState) : Prop :=
  evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true)

def ctAddLoopCertificate :
    Translation.LoopCertificate ctAddCtx "loop-1" (some ctAddCondition)
      ctAddLoopBody (some ctAddStepStmt) true ctAddLoopConditionGuard where
  invariant := CtAddReady
  invariantPreserved := by
    intro s s' hready hback
    exact ctAddReadyOfBackedge hready hback
  termination := by
    exact ctAddReadyTerminationObligation

theorem ctAddLoopCertificate_valid :
    ctAddLoopCertificate.toLoopTermination.Valid :=
  Translation.LoopCertificate.toLoopTermination_valid ctAddLoopCertificate

theorem ctAddLoopCertificate_wellFounded :
    WellFounded (fun a b => ctAddLoopCertificate.toLoopTermination.Step b a) :=
  Translation.LoopCertificate.toLoopTermination_wellFounded ctAddLoopCertificate

def CtAddBodyProgress : Prop :=
  ∀ s : RuntimeState, CtAddReady s → ctAddLoopConditionGuard s →
    ∃ s1 : RuntimeState,
      ExecSeq ctAddCtx s ctAddLoopBody.statements (.ok (s1, .normal)) ∧
      CtAddReady s1

theorem ctAddBodyProgress : CtAddBodyProgress := by
  intro s hready hcond
  exact ctAddReadyBodyProgress hready hcond

theorem ctAddLoopTotal :
    Source.LoopTotal ctAddCtx (some ctAddCondition) ctAddLoopBody
      (some ctAddStepStmt) true CtAddReady := by
  intro s hready
  rcases ctAddReadyLoopTotal hready with ⟨s', hloop, _hready'⟩
  exact ⟨_, hloop⟩

theorem ctAddLoopCertificate_complete : ctAddLoopCertificate.complete := by
  intro s hready
  rcases ctAddReadyLoopTotal hready with ⟨s', hloop, _hready'⟩
  exact ⟨_, hloop⟩

end NexusLift.P1.Canon
