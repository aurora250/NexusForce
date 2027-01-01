import NexusLift.P1.CtAddLoop

/-!
# `ct_add` entry-to-loop-head reachability

This module constructs the loop-head invariant from the actual entry binding and
the two statements that precede the real `for` loop:

* `bindEntry?` binds the single by-value parameter `count` into local
  `ct_add.count`, with the parameter name index `"count"`;
* the real `uint64_t carry = 0` declaration adds the `ct_add.carry` local;
* the real for-init `size_t i = 0` adds the `ct_add.i` local and name index
  `"i"`.

The result is `CtAddLoopInvAt 0 cw` at the loop head for every input whose
runtime entry binding succeeds.  Together with `CtAddLoop.lean`, this makes the
invariant premise of the loop measure obligation an established fact rather
than an assumption for actual entry executions.

The module also packages the actual loop guard/backedge and proves the
invariant-scoped contract termination obligation and its `LoopTermination`
well-foundedness.  The completed body progress, finite loop totality/exit and
entry/validity proofs are in the later `CtAdd*` modules.
-/

namespace NexusLift.P1

set_option maxHeartbeats 2000000

/-- A runtime unsigned-64 check extracts a `Word .w64` scalar. -/
theorem RValue.hasType_u64_word {v : RValue} (h : v.hasType (.scalar .uint64) = true) :
    ∃ cw : Word .w64, v = .scalar (.word .w64 cw) := by
  cases v with
  | scalar sv =>
      cases sv with
      | bool b => simp [RValue.hasType, ScalarValue.type] at h
      | word w a =>
          cases w with
          | w8 => simp [RValue.hasType, ScalarValue.type, WordWidth.toScalarType] at h
          | w16 => simp [RValue.hasType, ScalarValue.type, WordWidth.toScalarType] at h
          | w32 => simp [RValue.hasType, ScalarValue.type, WordWidth.toScalarType] at h
          | w64 => exact ⟨a, rfl⟩
  | void => simp [RValue.hasType] at h
  | array a arr => simp [RValue.hasType] at h
  | struct s fields => simp [RValue.hasType] at h

/-- A successful entry binding for `ct_add` exposes the count local and the
source-name mapping used by the loop measure. -/
theorem ctAddBindEntry_countBinding {inputs : EntryInputs} {s : RuntimeState}
    (h : bindEntry? ctAddContract ctAddFunction inputs = some s) :
    ∃ cw : Word .w64,
      s.locals "ct_add.count" = some (ctAddCBinding cw) ∧
      s.localNames "count" = some "ct_add.count" := by
  rcases bindEntry?_locals_of_singleton_byValue ctAddContract ctAddFunction inputs s
    ctAddCountParam (by rfl) h with
    ⟨value, _hvalue, htype, hlocals, hnames⟩
  rcases RValue.hasType_u64_word htype with ⟨cw, rfl⟩
  refine ⟨cw, ?_, hnames⟩
  simpa [ctAddCountParam, ctAddCBinding] using hlocals

private theorem ctAddCarryPure (s : RuntimeState) :
    declareLocalPure? ctAddCtx.exprCtx s ctAddCarryDecl =
      some (.ok (s.addLocal? "ct_add.carry" "carry" (ctAddIBinding (0 : Word .w64)))) := by
  rfl

private theorem ctAddInitPure (s : RuntimeState) :
    declareLocalPure? ctAddCtx.exprCtx s ctAddIDecl =
      some (.ok (s.addLocal? "ct_add.i" "i" (ctAddIBinding (0 : Word .w64)))) := by
  rfl

private theorem ctAddCarryExec (s : RuntimeState) :
    ExecStmt ctAddCtx s ctAddCarryDeclStmt
      (.ok (s.addLocal? "ct_add.carry" "carry" (ctAddIBinding (0 : Word .w64)), .normal)) := by
  apply ExecStmt.varDecl
  apply ExecDecls.cons
  · exact ExecDecl.pure (ctAddCarryPure s) trivial
  · exact ExecDecls.nil

private theorem ctAddInitExec (s : RuntimeState) :
    ExecStmt ctAddCtx s ctAddInit.toStmt
      (.ok (s.addLocal? "ct_add.i" "i" (ctAddIBinding (0 : Word .w64)), .normal)) := by
  apply ExecStmt.varDecl
  apply ExecDecls.cons
  · exact ExecDecl.pure (ctAddInitPure s) trivial
  · exact ExecDecls.nil

/-- For every entry-input binding that succeeds, the actual `carry = 0`
declaration and the actual `for`-init `i = 0` reach a loop-head state satisfying
`CtAddLoopInvAt 0 cw`, and the loop measure is defined there. -/
theorem ctAddEntryToLoopHead
    (inputs : EntryInputs) (s0 : RuntimeState)
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s0) :
    ∃ cw : Word .w64, ∃ s1 s2 : RuntimeState,
      ExecStmt ctAddCtx s0 ctAddCarryDeclStmt (.ok (s1, .normal)) ∧
      ExecStmt ctAddCtx s1 ctAddInit.toStmt (.ok (s2, .normal)) ∧
      CtAddLoopInvAt (0 : Word .w64) cw s2 ∧
      LoopMeasureDefined ctAddCtx s2 "loop-1" := by
  rcases ctAddBindEntry_countBinding hbind with ⟨cw, hcount, hname⟩
  let s1 : RuntimeState := s0.addLocal? "ct_add.carry" "carry" (ctAddIBinding 0)
  have hcarry : ExecStmt ctAddCtx s0 ctAddCarryDeclStmt (.ok (s1, .normal)) := by
    simpa [s1] using ctAddCarryExec s0
  have hcount1 : s1.locals "ct_add.count" = some (ctAddCBinding cw) := by
    simp [s1, RuntimeState.addLocal?, hcount]
  have hname1 : s1.localNames "count" = some "ct_add.count" := by
    simp [s1, RuntimeState.addLocal?, hname]
  let s2 : RuntimeState := s1.addLocal? "ct_add.i" "i" (ctAddIBinding 0)
  have hinit : ExecStmt ctAddCtx s1 ctAddInit.toStmt (.ok (s2, .normal)) := by
    simpa [s2] using ctAddInitExec s1
  have hcount2 : s2.locals "ct_add.count" = some (ctAddCBinding cw) := by
    simp [s2, RuntimeState.addLocal?, hcount1]
  have hname2 : s2.localNames "count" = some "ct_add.count" := by
    simp [s2, RuntimeState.addLocal?, hname1]
  have hi2 : s2.locals "ct_add.i" = some (ctAddIBinding 0) := by
    simp [s2, RuntimeState.addLocal?, ctAddIBinding]
  have hiname2 : s2.localNames "i" = some "ct_add.i" := by
    simp [s2, RuntimeState.addLocal?]
  have hInv : CtAddLoopInvAt (0 : Word .w64) cw s2 := ⟨hi2, hcount2, hiname2, hname2⟩
  refine ⟨cw, s1, s2, hcarry, hinit, hInv, ?_⟩
  exact ⟨cw.toNat - (0 : Word .w64).toNat,
    loopMeasure?_onCtAddLoopInvAt s2 (0 : Word .w64) cw hInv⟩

/-- Once a finite `ExecLoop` derivation is available from the loop head, the
actual `for` statement executes using the established for-init and measure. -/
theorem ctAddForStmt_exec_of_loop {s1 s2 : RuntimeState} {o : Outcome StateControl}
    (hinit : ExecStmt ctAddCtx s1 ctAddInit.toStmt (.ok (s2, .normal)))
    (hmeasure : LoopMeasureDefined ctAddCtx s2 "loop-1")
    (hloop : ExecLoop ctAddCtx (some ctAddCondition) ctAddLoopBody
      (some ctAddStepStmt) true s2 o) :
    ExecStmt ctAddCtx s1 ctAddForStmt o := by
  apply ExecStmt.forSome
  · exact hinit
  · exact hmeasure
  · exact hloop

end NexusLift.P1

namespace NexusLift.P1

/-! ## Actual loop termination obligation -/

/-- Guard used for the pre-test termination interface: the loop-head invariant
plus the actual `ct_add` loop guard being true. -/
def ctAddLoopGuard (s : RuntimeState) : Prop :=
  CtAddLoopInvariant s ∧
    evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true)

/-- The actual body/step backedge relation of the `ct_add` loop. -/
def ctAddLoopBackedge (s s' : RuntimeState) : Prop :=
  LoopBackedge ctAddCtx (some ctAddCondition) ctAddLoopBody
    (some ctAddStepStmt) true s s'

/-- The real `ct_add` loop satisfies the contract termination obligation on the
guard `CtAddLoopInvariant ∧ guard is true`.  Positivity of the measure follows
from the guard and the condition lemma; strict decrease follows from the
invariant-restricted `LoopMeasureObligationOn`.  This is the measure/termination
obligation for the actual loop step; an `ExecLoop` exit/totality derivation in
the finite relation still needs a separate body/condition progress and no-UB
proof. -/
theorem ctAddContractLoopTerminationObligation :
    ContractLoopTerminationObligation ctAddCtx "loop-1" ctAddLoopGuard ctAddLoopBackedge := by
  constructor
  · intro s hs
    rcases hs with ⟨hInv, hcond⟩
    rcases hInv with ⟨iw, cw, hAt⟩
    have hlt := ctAddLoopConditionTrue hAt hcond
    have hm := loopMeasure?_onCtAddLoopInvAt s iw cw hAt
    change 0 < (ctAddCtx.contract.loopMeasure? s "loop-1").getD 0
    rw [hm]
    simp
    exact Nat.sub_pos_of_lt hlt
  · intro s s' hs hback
    rcases hs with ⟨hInv, _hcond⟩
    have hdec := ctAddLoopMeasureDecreaseOnInvariant hInv hback
    rcases hdec with ⟨m, n, hm, hn, hlt⟩
    refine ⟨?_, ?_⟩
    · simp [hn]
    · simp [hm, hn]
      exact hlt

/-- Concrete `LoopTermination` instance for the actual `ct_add` loop. -/
def ctAddLoopTerminationOnInvariant : LoopTermination RuntimeState :=
  contractLoopTermination ctAddCtx "loop-1" ctAddLoopGuard ctAddLoopBackedge

theorem ctAddLoopTerminationOnInvariant_valid :
    ctAddLoopTerminationOnInvariant.Valid :=
  contractLoopTermination_valid ctAddCtx "loop-1" ctAddLoopGuard ctAddLoopBackedge
    ctAddContractLoopTerminationObligation

theorem ctAddLoopTerminationOnInvariant_wellFounded :
    WellFounded (fun a b => ctAddLoopTerminationOnInvariant.Step b a) :=
  LoopTermination.wellFounded_of_valid ctAddLoopTerminationOnInvariant
    ctAddLoopTerminationOnInvariant_valid

end NexusLift.P1
