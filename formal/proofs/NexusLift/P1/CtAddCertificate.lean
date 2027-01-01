import NexusLift.P1.CtAddValidation

/-!
# M3-3 `ct_add` loop certificate and totality

This module records the completed source-side loop results for the real
hand-written `ct_add` `for` loop and its reachable invariant:

* `ctAddLoopCertificate` uses the reachable invariant `CtAddReady`, preserves it
  across every real semantic loop backedge, and carries the guarded contract
  loop-measure termination obligation;
* `ctAddLoopCertificate_valid`, `ctAddLoopCertificate_wellFounded` and
  `ctAddLoopCertificate_complete` are all proved for this certificate;
* `CtAddBodyProgress` is the strong ready-invariant body-progress obligation:
  every ready loop head with a true guard has a finite normal body execution
  ending at a ready loop head; `ctAddBodyProgress` proves it;
* `ctAddLoopTotal` proves finite source loop totality on every ready loop head.

The loop certificate is a source-side result.  It is used by
`ctAddTranslationValid` in `CtAddValidation`.  The canonical counterpart
(`NexusLift.P1.Canon.ctAddLoopCertificate`, body progress and totality) is in
the canonical proof stack.  Both use explicitly labeled reference shallow models;
the lifter does not yet generate a loop-bearing model, so tool acceptance remains
a later step.  This reference stack is not an official L2 assertion.
-/

namespace NexusLift.P1

set_option maxHeartbeats 2000000

theorem ctAddStepProgress {s : RuntimeState} (hInv : CtAddLoopInvariant s) :
    ∃ s2 : RuntimeState, ExecOptionalStep ctAddCtx (some ctAddStepStmt) s
      (.ok (s2, .normal)) := by
  rcases hInv with ⟨iw, cw, hAt⟩
  rcases hAt with ⟨hi, hc, hiname, hcname⟩
  let s2 : RuntimeState :=
    s.setLocal? "ct_add.i"
      { type := .scalar .uint64,
        value := .scalar (ScalarValue.cast .uint64 (.word .w64 (iw + 1))),
        isConst := false, isParameter := false }
  refine ⟨s2, ?_⟩
  apply ExecOptionalStep.some
  apply ExecStmt.incDec
  · have hread := readLValue?_ctaI s iw hi
    have hinc : execIncDec? ctAddCtx.exprCtx s ctAddITarget .increment = some (.ok s2) := by
      unfold execIncDec?
      rw [hread]
      dsimp only
      rw [incDecValue?_increment_w64 iw]
      dsimp only
      unfold writeLValue?
      simp [ctAddITarget, NameBinding.asLocalId?]
      unfold writeLocalValue?
      rw [show s.getLocal? "ct_add.i" = some (ctAddIBinding iw) by
        simpa [RuntimeState.getLocal?] using hi]
      simp [ctAddIBinding, RValue.coerceAssign?, ScalarValue.cast, wordCast, RuntimeState.setLocal?, s2]
    change liftStateOutcome? (execIncDec? ctAddCtx.exprCtx s ctAddITarget .increment) =
      some (.ok (s2, .normal))
    rw [hinc]
    rfl
  · trivial

end NexusLift.P1

namespace NexusLift.P1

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

theorem ctAddLoopConditionTotal {s : RuntimeState} (hInv : CtAddLoopInvariant s) :
    ∃ b : Bool,
      evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok b) := by
  rcases hInv with ⟨iw, cw, hAt⟩
  refine ⟨decide (iw.toNat < cw.toNat), ?_⟩
  simp [evalLoopCondition?, evalCondition?_onCtAddLoopInvAt s iw cw hAt]

/-- Strong ready-invariant body-progress obligation for the real `ct_add`
loop: every reachable loop head with a true guard has a finite normal body
execution ending at another ready loop head. -/
def CtAddBodyProgress : Prop :=
  ∀ s : RuntimeState, CtAddReady s → ctAddLoopConditionGuard s →
    ∃ s1 : RuntimeState,
      ExecSeq ctAddCtx s ctAddLoopBody.statements (.ok (s1, .normal)) ∧
      CtAddReady s1

theorem ctAddBodyProgress : CtAddBodyProgress := by
  intro s hready hcond
  exact ctAddReadyBodyProgress hready hcond

/-- Every ready loop head has a finite source `ExecLoop` derivation. -/
theorem ctAddLoopTotal :
    Source.LoopTotal ctAddCtx (some ctAddCondition) ctAddLoopBody
      (some ctAddStepStmt) true CtAddReady := by
  intro s hready
  rcases ctAddReadyLoopTotal hready with ⟨s', hloop, _hready'⟩
  exact ⟨_, hloop⟩

/-- The ready loop certificate is complete. -/
theorem ctAddLoopCertificate_complete : ctAddLoopCertificate.complete := by
  intro s hready
  rcases ctAddReadyLoopTotal hready with ⟨s', hloop, _hready'⟩
  exact ⟨_, hloop⟩

end NexusLift.P1

