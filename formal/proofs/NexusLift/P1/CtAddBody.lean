import NexusLift.P1.CtAddDataPath
import NexusLift.P1.CtAddReady
import NexusLift.P1.LoopCertificate
import NexusLift.P1.SourceBridge

/-!
# `ct_add` body data-path execution

This module proves the statement-level data-path steps for the real `ct_add`
loop body:

* `ctAddResultAssignExec`: the `result[i] = static_cast<uint32_t>(sum)`
  assignment;
* `ctAddCarryAssignExec`: the `carry = sum >> 32` assignment;
* the auxiliary `.w32` region-write facts used by those proofs.

The sum declaration was proved in `CtAddDataPath`.  This module also proves the
ready-invariant body progress, finite loop totality and loop certificate, the
return execution and the entry-to-ready reachability used by the validation
layer.
-/

namespace NexusLift.P1

set_option maxHeartbeats 2000000

/-- Update one element of a `.w32` region state. -/
def RegionState.write32 (state : RegionState .w32) (index : Nat) (value : Word .w32) :
    RegionState .w32 :=
  { length := state.length,
    data := fun j => if j.val = index then value else state.data j,
    isNull := state.isNull }

/-- A successful `.w32` scalar write. -/
theorem RegionValue.write_w32 (state : RegionState .w32) (mode : AccessMode)
    (index : Nat) (value : Word .w32)
    (hmode : mode.canWrite = true) (hnull : state.isNull = false)
    (hidx : index < state.length) :
    ({ width := .w32, state := state } : RegionValue).write mode index (.word .w32 value) =
      some (.ok { width := .w32, state := RegionState.write32 state index value }) := by
  simp [RegionValue.write, ScalarValue.toWordOf?, RegionState.write_ok_of_lt, hmode, hnull,
    hidx, RegionState.write32]

/-- Writing a `.w32` scalar through the real pointer-element write helper. -/
theorem writePointerElement?_w32 (ctx : ExprCtx) (s : RuntimeState)
    (pointer : String) (indexExpr : Expr) (spec : RegionSpec)
    (state : RegionState .w32) (value : Word .w32) (index : Nat)
    (hspec : ctx.contract.findRegion? pointer = some spec)
    (hspecElem : spec.elementType = .w32)
    (hreg : s.getRegion? pointer = some { width := .w32, state := state })
    (hnull : state.isNull = false)
    (hidx : index < state.length)
    (hindex : evalIndexNat? ctx s indexExpr = some (.ok index))
    (haccess : spec.access.canWrite = true) :
    writePointerElement? ctx s pointer indexExpr .w32 (.scalar (.word .w32 value)) =
      some (.ok
        (s.setRegion? pointer { width := .w32, state := RegionState.write32 state index value })) := by
  unfold writePointerElement?
  have hcoerce : RValue.coerceAssign? (.scalar ScalarType.uint32)
      (.scalar (.word .w32 value)) = some (.scalar (.word .w32 value)) := by
    simp [RValue.coerceAssign?, ScalarValue.cast, wordCast_self]
  have hwrite := RegionValue.write_w32 state spec.access index value haccess hnull hidx
  simp [hspec, hspecElem, hreg, WordWidth.toScalarType, hcoerce, hindex, RValue.toScalar?,
    hwrite]

/-- A `.w64` scalar is unchanged by an assignment coercion to `uint64`.  This is
stated explicitly because rewriting inside the dependently typed `ScalarValue`
constructor is fragile in the simp engine. -/
theorem ScalarValue.word_w64_wordCast_self (x : Word .w64) :
    ScalarValue.word .w64 (wordCast .w64 x) = ScalarValue.word .w64 x := by
  rw [wordCast_self]

/-- Execution of the real `result[i] = static_cast<uint32_t>(sum)` assignment. -/
theorem ctAddResultAssignExec (s : RuntimeState) (iw : Word .w64)
    (result : RegionValue) (sum : Word .w64)
    (hi : s.locals "ct_add.i" = some (ctAddIBinding iw))
    (hsum : s.locals "ct_add.sum" = some (ctAddSumBinding sum))
    (hreg : s.getRegion? "result" = some result)
    (hwidth : result.width = .w32)
    (hidx : iw.toNat < result.state.length)
    (hnull : result.state.isNull = false) :
    ∃ result' : RegionValue,
      result'.width = .w32 ∧
      result'.state.length = result.state.length ∧
      result'.state.isNull = result.state.isNull ∧
      ExecStmt ctAddCtx s ctAddResultAssign (.ok (s.setRegion? "result" result', .normal)) := by
  rcases result with ⟨width, state⟩
  simp at hwidth
  subst width
  let value : Word .w32 := wordCast .w32 sum
  let state' : RegionState .w32 := RegionState.write32 state iw.toNat value
  have hspec : ctAddCtx.exprCtx.contract.findRegion? "result" =
      some (ctAddRegion "result" .write) := rfl
  have hindex : evalIndexNat? ctAddCtx.exprCtx s ctAddIName = some (.ok iw.toNat) :=
    evalIndexNat?_ctAddIName ctAddCtx.exprCtx s iw hi
  have hwrite : writePointerElement? ctAddCtx.exprCtx s "result" ctAddIName .w32
      (.scalar (.word .w32 value)) =
      some (.ok (s.setRegion? "result" { width := .w32, state := state' })) := by
    exact writePointerElement?_w32 ctAddCtx.exprCtx s "result" ctAddIName
      (ctAddRegion "result" .write) state value iw.toNat hspec (by rfl) hreg hnull hidx hindex
      (by rfl)
  have hwrite' : writePointerElement? ctAddCtx.exprCtx s "result" ctAddIName .w32
      (.scalar (.word .w32 (wordCast .w32 sum))) =
      some (.ok (s.setRegion? "result" { width := .w32, state := state' })) := by
    simpa [value] using hwrite
  have hsumEval := evalExpr?_ctAddSumCast ctAddCtx.exprCtx s sum hsum
  have hassignPure : assignPure? ctAddCtx.exprCtx s ctAddResultAtLValue .assign ctAddSumCast =
      some (.ok (s.setRegion? "result" { width := .w32, state := state' })) := by
    unfold assignPure?
    rw [hsumEval]
    simp [assignWithValue?, writeLValue?, ctAddResultAtLValue, hwrite']
  refine ⟨{ width := .w32, state := state' }, ?_, ?_, ?_, ?_⟩
  · rfl
  · simp [state', RegionState.write32]
  · simp [state', RegionState.write32]
  · apply ExecStmt.assignPure
    · simp [hassignPure, liftStateOutcome?]
    · trivial

/-- Execution of the real `carry = sum >> 32` assignment. -/
theorem ctAddCarryAssignExec (s : RuntimeState) (car sum : Word .w64)
    (hcarry : s.locals "ct_add.carry" = some (ctAddIBinding car))
    (hsum : s.locals "ct_add.sum" = some (ctAddSumBinding sum)) :
    ExecStmt ctAddCtx s ctAddCarryAssign
      (.ok (s.setLocal? "ct_add.carry" (ctAddIBinding (sum >>> 32)), .normal)) := by
  have hsumEval := evalExpr?_ctAddShiftExpr ctAddCtx.exprCtx s sum hsum
  have hassignPure : assignPure? ctAddCtx.exprCtx s ctAddCarryTarget .assign ctAddShiftExpr =
      some (.ok (s.setLocal? "ct_add.carry" (ctAddIBinding (sum >>> 32)))) := by
    unfold assignPure?
    rw [hsumEval]
    simp [ctAddCarryTarget, assignWithValue?, writeLValue?, NameBinding.asLocalId?,
      RuntimeState.getLocal?, hcarry, ctAddIBinding, writeLocalValue?, RValue.coerceAssign?,
      ScalarValue.cast, RuntimeState.setLocal?]
    funext n
    by_cases hn : n = "ct_add.carry"
    · simp [hn]
      exact ScalarValue.word_w64_wordCast_self (sum >>> 32)
    · simp [hn]
  apply ExecStmt.assignPure
  · simp [hassignPure, liftStateOutcome?]
  · trivial

/-- The real `++i` step writes exactly the increment binding into `ct_add.i`. -/
theorem ctAddStep_execEq (s : RuntimeState) (iw : Word .w64)
    (hi : s.locals "ct_add.i" = some (ctAddIBinding iw)) :
    execIncDec? ctAddCtx.exprCtx s ctAddITarget .increment =
      some (.ok (s.setLocal? "ct_add.i" (ctAddIBinding (iw + 1)))) := by
  unfold execIncDec?
  rw [readLValue?_ctaI s iw hi]
  dsimp only
  rw [incDecValue?_increment_w64 iw]
  dsimp only
  unfold writeLValue?
  simp [ctAddITarget, NameBinding.asLocalId?]
  unfold writeLocalValue?
  rw [show s.getLocal? "ct_add.i" = some (ctAddIBinding iw) by
    simpa [RuntimeState.getLocal?] using hi]
  simp [ctAddIBinding, RValue.coerceAssign?, ScalarValue.cast, wordCast_self,
    RuntimeState.setLocal?]

/-- Incrementing `i` preserves the strong reachable invariant. -/
theorem ctAddReadyOfStep {s : RuntimeState} {iw cw car : Word .w64}
    {result lhs rhs : RegionValue}
    (hf : CtAddReadyFacts s iw cw car result lhs rhs) :
    CtAddReady (s.setLocal? "ct_add.i" (ctAddIBinding (iw + 1))) := by
  rcases hf with ⟨hloop, hcarry, hregions⟩
  rcases hloop with ⟨hi, hc, hiname, hcname⟩
  refine ⟨iw + 1, cw, car, result, lhs, rhs, ?_⟩
  refine ⟨?_, ?_, ?_⟩
  · refine ⟨?_, ?_, ?_, ?_⟩
    · simp [RuntimeState.setLocal?, ctAddIBinding]
    · have hne : "ct_add.count" ≠ "ct_add.i" := by decide
      simp [RuntimeState.setLocal?, hne, hc]
    · simp [RuntimeState.setLocal?, hiname]
    · simp [RuntimeState.setLocal?, hcname]
  · have hne : "ct_add.carry" ≠ "ct_add.i" := by decide
    simp [RuntimeState.setLocal?, hne, hcarry]
  · simpa [ctAddRegionFacts, RuntimeState.getRegion?, RuntimeState.setLocal?] using hregions

/-- The real `++i` step has a finite normal execution and preserves `CtAddReady`. -/
theorem ctAddReadyStepProgress {s : RuntimeState} (h : CtAddReady s) :
    ∃ s2 : RuntimeState,
      ExecOptionalStep ctAddCtx (some ctAddStepStmt) s (.ok (s2, .normal)) ∧
      CtAddReady s2 := by
  rcases h with ⟨iw, cw, car, result, lhs, rhs, hf⟩
  rcases hf.loopInv with ⟨hi, _hc, _hiname, _hcname⟩
  let s2 : RuntimeState := s.setLocal? "ct_add.i" (ctAddIBinding (iw + 1))
  have hexec := ctAddStep_execEq s iw hi
  refine ⟨s2, ?_, ctAddReadyOfStep hf⟩
  apply ExecOptionalStep.some
  apply ExecStmt.incDec
  · change liftStateOutcome? (execIncDec? ctAddCtx.exprCtx s ctAddITarget .increment) =
      some (.ok (s2, .normal))
    rw [hexec]
    simp [liftStateOutcome?]
    rfl
  · trivial

/-- Adding the `sum` local (the body's first statement) preserves `CtAddReady`. -/
theorem ctAddReadyAddSum {s : RuntimeState} (h : CtAddReady s) (sum : Word .w64) :
    CtAddReady
      (s.addLocal? "ct_add.sum" "sum" (ctAddSumBinding sum)) := by
  rcases h with ⟨iw, cw, car, result, lhs, rhs, hf⟩
  rcases hf with ⟨hloop, hcarry, hregions⟩
  refine ⟨iw, cw, car, result, lhs, rhs, ?_⟩
  refine ⟨?_, ?_, ?_⟩
  · rcases hloop with ⟨hi, hc, hiname, hcname⟩
    refine ⟨?_, ?_, ?_, ?_⟩
    · have hne : "ct_add.i" ≠ "ct_add.sum" := by decide
      simp [RuntimeState.addLocal?, hne, hi]
    · have hne : "ct_add.count" ≠ "ct_add.sum" := by decide
      simp [RuntimeState.addLocal?, hne, hc]
    · have hne : "i" ≠ "sum" := by decide
      simp [RuntimeState.addLocal?, hne, hiname]
    · have hne : "count" ≠ "sum" := by decide
      simp [RuntimeState.addLocal?, hne, hcname]
  · have hne : "ct_add.carry" ≠ "ct_add.sum" := by decide
    simp [RuntimeState.addLocal?, hne, hcarry]
  · simpa [ctAddRegionFacts, RuntimeState.getRegion?, RuntimeState.addLocal?] using hregions

/-- Updating the `carry` local preserves `CtAddReady` with the new carry value. -/
theorem ctAddReadySetCarry {s : RuntimeState} (h : CtAddReady s) (newCar : Word .w64) :
    CtAddReady
      (s.setLocal? "ct_add.carry" (ctAddIBinding newCar)) := by
  rcases h with ⟨iw, cw, car, result, lhs, rhs, hf⟩
  rcases hf with ⟨hloop, hcarry, hregions⟩
  refine ⟨iw, cw, newCar, result, lhs, rhs, ?_⟩
  refine ⟨?_, ?_, ?_⟩
  · rcases hloop with ⟨hi, hc, hiname, hcname⟩
    refine ⟨?_, ?_, ?_, ?_⟩
    · have hne : "ct_add.i" ≠ "ct_add.carry" := by decide
      simp [RuntimeState.setLocal?, hne, hi]
    · have hne : "ct_add.count" ≠ "ct_add.carry" := by decide
      simp [RuntimeState.setLocal?, hne, hc]
    · simp [RuntimeState.setLocal?, hiname]
    · simp [RuntimeState.setLocal?, hcname]
  · simp [RuntimeState.setLocal?, ctAddIBinding]
  · simpa [ctAddRegionFacts, RuntimeState.getRegion?, RuntimeState.setLocal?] using hregions

/-- Replacing the `result` region with a same-width/same-length/same-null region
preserves `CtAddReady`. -/
theorem ctAddReadyOfResult {s : RuntimeState} {iw cw car : Word .w64}
    {result lhs rhs : RegionValue}
    (hf : CtAddReadyFacts s iw cw car result lhs rhs)
    (result' : RegionValue)
    (hwidth' : result'.width = .w32)
    (hlen' : result'.state.length = result.state.length)
    (hnull' : result'.state.isNull = result.state.isNull) :
    CtAddReady (s.setRegion? "result" result') := by
  rcases hf with ⟨hloop, hcarry, hregions⟩
  rcases hregions with
    ⟨hregR, hwidthR, hlenR, hnullR, hregL, hwidthL, hlenL, hnullL,
     hregH, hwidthH, hlenH, hnullH, haccessR, haccessL, haccessH⟩
  refine ⟨iw, cw, car, result', lhs, rhs, ?_⟩
  refine ⟨?_, ?_, ?_⟩
  · simpa [CtAddLoopInvAt, RuntimeState.setRegion?] using hloop
  · simpa [RuntimeState.setRegion?] using hcarry
  · refine ⟨?_, hwidth', ?_, ?_, ?_, hwidthL, hlenL, hnullL,
      ?_, hwidthH, hlenH, hnullH, haccessR, haccessL, haccessH⟩
    · simp [RuntimeState.setRegion?, RuntimeState.getRegion?]
    · rw [hlen', hlenR]
    · rw [hnull']; exact hnullR
    · simpa [RuntimeState.setRegion?, RuntimeState.getRegion?] using hregL
    · simpa [RuntimeState.setRegion?, RuntimeState.getRegion?] using hregH

/-- Under a true guard, all three reachable regions are non-null, stated for a
fixed witness tuple. -/
theorem ctAddFactsGuardNonnull {s : RuntimeState} {iw cw car : Word .w64}
    {result lhs rhs : RegionValue}
    (hf : CtAddReadyFacts s iw cw car result lhs rhs)
    (hcond : evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true)) :
    result.state.isNull = false ∧ lhs.state.isNull = false ∧ rhs.state.isNull = false := by
  have hlt := ctAddLoopConditionTrue hf.loopInv hcond
  have hcw : cw.toNat ≠ 0 := by omega
  rcases hf.regions with
    ⟨_hregR, _hwidthR, _hlenR, hnullR,
     _hregL, _hwidthL, _hlenL, hnullL,
     _hregH, _hwidthH, _hlenH, hnullH, _haccessR, _haccessL, _haccessH⟩
  exact ⟨hnullR.resolve_right hcw, hnullL.resolve_right hcw, hnullH.resolve_right hcw⟩

/-- The real `ct_add` loop body has finite normal source execution and preserves
`CtAddReady`. -/
theorem ctAddReadyBodyProgress {s : RuntimeState} (h : CtAddReady s)
    (hcond : evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true)) :
    ∃ s3 : RuntimeState,
      ExecSeq ctAddCtx s ctAddLoopBody.statements (.ok (s3, .normal)) ∧
      CtAddReady s3 := by
  rcases h with ⟨iw, cw, car, result, lhs, rhs, hf0⟩
  have hready0 : CtAddReady s := ⟨iw, cw, car, result, lhs, rhs, hf0⟩
  have hlt0 := ctAddLoopConditionTrue hf0.loopInv hcond
  have hnn0 := ctAddFactsGuardNonnull hf0 hcond
  rcases hf0 with ⟨hloop0, hcarry0, hregions0⟩
  rcases hloop0 with ⟨hi0, hc0, hiname0, hcname0⟩
  rcases hregions0 with
    ⟨hregR0, hwidthR0, hlenR0, hnullR0,
     hregL0, hwidthL0, hlenL0, hnullL0,
     hregH0, hwidthH0, hlenH0, hnullH0, haccessR0, haccessL0, haccessH0⟩
  have hidxL : iw.toNat < lhs.state.length := by rw [hlenL0]; exact hlt0
  have hidxR : iw.toNat < rhs.state.length := by rw [hlenH0]; exact hlt0
  have hsumEval := evalExpr?_ctAddSumExpr s iw lhs rhs car hi0 hcarry0
    hregL0 hwidthL0 hidxL hnn0.2.1 hregH0 hwidthH0 hidxR hnn0.2.2
  let sumVal : Word .w64 := wordAdd .w64
    (wordAdd .w64
      (wordCast .w64 (lhs.state.data ⟨iw.toNat, hidxL⟩))
      (wordCast .w64 (rhs.state.data ⟨iw.toNat, hidxR⟩)))
    car
  have hsumEval' : evalExpr? ctAddCtx.exprCtx s ctAddSumExpr =
      some (.ok (.scalar (.word .w64 sumVal))) := by
    simpa [sumVal] using hsumEval
  let s1 : RuntimeState := s.addLocal? "ct_add.sum" "sum" (ctAddSumBinding sumVal)
  have hsumStmt : ExecStmt ctAddCtx s ctAddSumDeclStmt (.ok (s1, .normal)) := by
    simpa [s1] using ctAddSumDeclExec s sumVal hsumEval'
  have hready1 : CtAddReady s1 := by
    simpa [s1] using ctAddReadyAddSum hready0 sumVal
  have hsumLocal1 : s1.locals "ct_add.sum" = some (ctAddSumBinding sumVal) := by
    simp [s1, RuntimeState.addLocal?]
  rcases hready1 with ⟨iw1, cw1, car1, result1, lhs1, rhs1, hf1⟩
  have hf1' : CtAddReadyFacts s1 iw1 cw1 car1 result1 lhs1 rhs1 := hf1
  rcases hf1 with ⟨hloop1, hcarry1, hregions1⟩
  rcases hloop1 with ⟨hi1, hc1, hiname1, hcname1⟩
  rcases hregions1 with
    ⟨hregR1, hwidthR1, hlenR1, hnullR1,
     hregL1, hwidthL1, hlenL1, hnullL1,
     hregH1, hwidthH1, hlenH1, hnullH1, haccessR1, haccessL1, haccessH1⟩
  have hlt1 := ctAddLoopConditionTrue hf1'.loopInv hcond
  have hnn1 := ctAddFactsGuardNonnull hf1' hcond
  have hidxResult : iw1.toNat < result1.state.length := by rw [hlenR1]; exact hlt1
  rcases ctAddResultAssignExec s1 iw1 result1 sumVal hi1 hsumLocal1 hregR1 hwidthR1
      hidxResult hnn1.1 with
    ⟨result', hwidth', hlen', hnull', hresultStmt⟩
  have hready2 : CtAddReady (s1.setRegion? "result" result') :=
    ctAddReadyOfResult hf1' result' hwidth' hlen' hnull'
  let s2 : RuntimeState := s1.setRegion? "result" result'
  have hcarry2 : s2.locals "ct_add.carry" = some (ctAddIBinding car1) := by
    simpa [s2, RuntimeState.setRegion?] using hcarry1
  have hsum2 : s2.locals "ct_add.sum" = some (ctAddSumBinding sumVal) := by
    simpa [s2, RuntimeState.setRegion?] using hsumLocal1
  have hcarryStmt := ctAddCarryAssignExec s2 car1 sumVal hcarry2 hsum2
  let s3 : RuntimeState := s2.setLocal? "ct_add.carry" (ctAddIBinding (sumVal >>> 32))
  have hready3 : CtAddReady s3 := by
    simpa [s3] using ctAddReadySetCarry hready2 (sumVal >>> 32)
  refine ⟨s3, ?_, hready3⟩
  change ExecSeq ctAddCtx s [ctAddSumDeclStmt, ctAddResultAssign, ctAddCarryAssign]
    (.ok (s3, .normal))
  apply ExecSeq.consNormal hsumStmt
  apply ExecSeq.consNormal
  · simpa [s2] using hresultStmt
  apply ExecSeq.consNormal
  · simpa [s3] using hcarryStmt
  exact ExecSeq.nil

/-- Unconditional finite `ExecLoop` totality/exit for the real `ct_add` loop on
the strong reachable invariant: every ready loop head has a finite normal exit
and the exit state remains ready. -/
theorem ctAddReadyLoopTotal {s : RuntimeState} (h : CtAddReady s) :
    ∃ s' : RuntimeState,
      ExecLoop ctAddCtx (some ctAddCondition) ctAddLoopBody
        (some ctAddStepStmt) true s (.ok (s', .normal)) ∧
      CtAddReady s' := by
  let m : RuntimeState → Nat := fun s => (ctAddCtx.contract.loopMeasure? s "loop-1").getD 0
  have hmain : ∀ n : Nat, ∀ s : RuntimeState, m s = n → CtAddReady s →
      ∃ s' : RuntimeState,
        ExecLoop ctAddCtx (some ctAddCondition) ctAddLoopBody
          (some ctAddStepStmt) true s (.ok (s', .normal)) ∧
        CtAddReady s' := by
    intro n
    refine Nat.strongRecOn n ?_
    intro n ih s hmn hready
    rcases ctAddReadyConditionTotal hready with ⟨b, hcond⟩
    cases b with
    | false =>
        exact ⟨s, ExecLoop.preExit hcond, hready⟩
    | true =>
        rcases ctAddReadyBodyProgress hready hcond with ⟨s1, hbody, hready1⟩
        rcases ctAddReadyStepProgress hready1 with ⟨s2, hstep, hready2⟩
        have hInv : CtAddLoopInvariant s := ctAddReady_loopInvariant hready
        have hback : ctAddLoopBackedge s s2 :=
          LoopBackedge.preNormal hcond hbody hstep
        rcases ctAddLoopMeasureDecreaseOnInvariant hInv hback with
          ⟨m₁, m₂, hm₁, hm₂, hlt⟩
        have hlt' : m s2 < n := by
          have hms : m s = m₁ := by simp [m, hm₁]
          have hms2 : m s2 = m₂ := by simp [m, hm₂]
          rw [hms2, ← hmn, hms]
          exact hlt
        rcases ih (m s2) hlt' s2 rfl hready2 with ⟨s', hloop2, hready'⟩
        exact ⟨s', ExecLoop.preBodyNormalStep hcond hbody hstep hloop2, hready'⟩
  exact hmain (m s) s rfl h

theorem ctAddResultAssignPure? (s : RuntimeState) (iw : Word .w64)
    (result : RegionValue) (sum : Word .w64)
    (hi : s.locals "ct_add.i" = some (ctAddIBinding iw))
    (hsum : s.locals "ct_add.sum" = some (ctAddSumBinding sum))
    (hreg : s.getRegion? "result" = some result)
    (hwidth : result.width = .w32)
    (hidx : iw.toNat < result.state.length)
    (hnull : result.state.isNull = false) :
    ∃ result' : RegionValue,
      result'.width = .w32 ∧
      result'.state.length = result.state.length ∧
      result'.state.isNull = result.state.isNull ∧
      assignPure? ctAddCtx.exprCtx s ctAddResultAtLValue .assign ctAddSumCast =
        some (.ok (s.setRegion? "result" result')) := by
  rcases ctAddResultAssignExec s iw result sum hi hsum hreg hwidth hidx hnull with
    ⟨result', hw, hl, hn, hstmt⟩
  refine ⟨result', hw, hl, hn, ?_⟩
  cases hstmt with
  | assignPure hlift hfin =>
      exact liftStateOutcome?_ok_normal_inv hlift

theorem ctAddCarryAssignPure? (s : RuntimeState) (car sum : Word .w64)
    (hcarry : s.locals "ct_add.carry" = some (ctAddIBinding car))
    (hsum : s.locals "ct_add.sum" = some (ctAddSumBinding sum)) :
    assignPure? ctAddCtx.exprCtx s ctAddCarryTarget .assign ctAddShiftExpr =
      some (.ok (s.setLocal? "ct_add.carry" (ctAddIBinding (sum >>> 32)))) := by
  cases ctAddCarryAssignExec s car sum hcarry hsum with
  | assignPure hlift hfin =>
      exact liftStateOutcome?_ok_normal_inv hlift

theorem ctAddSumDeclExec_state {s s1 : RuntimeState} (sum : Word .w64)
    (hsumEval : evalExpr? ctAddCtx.exprCtx s ctAddSumExpr =
      some (.ok (.scalar (.word .w64 sum))))
    (h : ExecStmt ctAddCtx s ctAddSumDeclStmt (.ok (s1, .normal))) :
    s1 = s.addLocal? "ct_add.sum" "sum" (ctAddSumBinding sum) := by
  have hpure := declareLocalPure?_ctAddSumDecl s sum hsumEval
  cases h with
  | varDecl hdecls =>
      change ExecDecls ctAddCtx s [ctAddSumDecl] (.ok (s1, .normal)) at hdecls
      cases hdecls with
      | cons hd hrest =>
          cases hrest with
          | nil =>
              cases hd with
              | pure hpure' hfin =>
                  rw [hpure] at hpure'
                  cases hpure'
                  rfl
              | call hinit hcall hfinish hfin => cases hinit

theorem ctAddResultAssignExec_state {s s2 : RuntimeState} (iw : Word .w64)
    (result : RegionValue) (sum : Word .w64)
    (hi : s.locals "ct_add.i" = some (ctAddIBinding iw))
    (hsum : s.locals "ct_add.sum" = some (ctAddSumBinding sum))
    (hreg : s.getRegion? "result" = some result)
    (hwidth : result.width = .w32)
    (hidx : iw.toNat < result.state.length)
    (hnull : result.state.isNull = false)
    (h : ExecStmt ctAddCtx s ctAddResultAssign (.ok (s2, .normal))) :
    ∃ result' : RegionValue,
      result'.width = .w32 ∧
      result'.state.length = result.state.length ∧
      result'.state.isNull = result.state.isNull ∧
      s2 = s.setRegion? "result" result' := by
  rcases ctAddResultAssignPure? s iw result sum hi hsum hreg hwidth hidx hnull with
    ⟨result', hw, hl, hn, hassign⟩
  cases h with
  | assignPure hlift hfin =>
      have hs2 := liftStateOutcome?_ok_normal_inv hlift
      rw [hassign] at hs2
      cases hs2
      exact ⟨result', hw, hl, hn, rfl⟩

theorem ctAddCarryAssignExec_state {s s2 : RuntimeState} (car sum : Word .w64)
    (hcarry : s.locals "ct_add.carry" = some (ctAddIBinding car))
    (hsum : s.locals "ct_add.sum" = some (ctAddSumBinding sum))
    (h : ExecStmt ctAddCtx s ctAddCarryAssign (.ok (s2, .normal))) :
    s2 = s.setLocal? "ct_add.carry" (ctAddIBinding (sum >>> 32)) := by
  have hassign := ctAddCarryAssignPure? s car sum hcarry hsum
  cases h with
  | assignPure hlift hfin =>
      have hs2 := liftStateOutcome?_ok_normal_inv hlift
      rw [hassign] at hs2
      cases hs2
      rfl

/-- Every finite normal source execution of the real `ct_add` body from a ready
state (with a true guard) preserves `CtAddReady`. -/
theorem ctAddReadyOfBodyExec {s s' : RuntimeState} (hready : CtAddReady s)
    (hcond : evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true))
    (hbody : ExecSeq ctAddCtx s ctAddLoopBody.statements (.ok (s', .normal))) :
    CtAddReady s' := by
  rcases hready with ⟨iw, cw, car, result, lhs, rhs, hf0⟩
  have hready0 : CtAddReady s := ⟨iw, cw, car, result, lhs, rhs, hf0⟩
  have hlt0 := ctAddLoopConditionTrue hf0.loopInv hcond
  have hnn0 := ctAddFactsGuardNonnull hf0 hcond
  rcases hf0 with ⟨hloop0, hcarry0, hregions0⟩
  rcases hloop0 with ⟨hi0, hc0, hiname0, hcname0⟩
  rcases hregions0 with
    ⟨hregR0, hwidthR0, hlenR0, hnullR0,
     hregL0, hwidthL0, hlenL0, hnullL0,
     hregH0, hwidthH0, hlenH0, hnullH0, haccessR0, haccessL0, haccessH0⟩
  have hidxL : iw.toNat < lhs.state.length := by rw [hlenL0]; exact hlt0
  have hidxR : iw.toNat < rhs.state.length := by rw [hlenH0]; exact hlt0
  have hsumEval := evalExpr?_ctAddSumExpr s iw lhs rhs car hi0 hcarry0
    hregL0 hwidthL0 hidxL hnn0.2.1 hregH0 hwidthH0 hidxR hnn0.2.2
  let sumVal : Word .w64 := wordAdd .w64
    (wordAdd .w64
      (wordCast .w64 (lhs.state.data ⟨iw.toNat, hidxL⟩))
      (wordCast .w64 (rhs.state.data ⟨iw.toNat, hidxR⟩)))
    car
  have hsumEval' : evalExpr? ctAddCtx.exprCtx s ctAddSumExpr =
      some (.ok (.scalar (.word .w64 sumVal))) := by
    simpa [sumVal] using hsumEval
  rcases ctAddLoopBody_normal_inv hbody with
    ⟨s1, s2, hsumStmt, hresultStmt, hcarryStmt⟩
  have hs1 : s1 = s.addLocal? "ct_add.sum" "sum" (ctAddSumBinding sumVal) :=
    ctAddSumDeclExec_state sumVal hsumEval' hsumStmt
  subst s1
  have hready1 : CtAddReady
      (s.addLocal? "ct_add.sum" "sum" (ctAddSumBinding sumVal)) :=
    ctAddReadyAddSum hready0 sumVal
  have hsumLocal1 : (s.addLocal? "ct_add.sum" "sum" (ctAddSumBinding sumVal)).locals
      "ct_add.sum" = some (ctAddSumBinding sumVal) := by
    simp [RuntimeState.addLocal?]
  rcases hready1 with ⟨iw1, cw1, car1, result1, lhs1, rhs1, hf1⟩
  have hf1' : CtAddReadyFacts
      (s.addLocal? "ct_add.sum" "sum" (ctAddSumBinding sumVal))
      iw1 cw1 car1 result1 lhs1 rhs1 := hf1
  rcases hf1 with ⟨hloop1, hcarry1, hregions1⟩
  rcases hloop1 with ⟨hi1, hc1, hiname1, hcname1⟩
  rcases hregions1 with
    ⟨hregR1, hwidthR1, hlenR1, hnullR1,
     hregL1, hwidthL1, hlenL1, hnullL1,
     hregH1, hwidthH1, hlenH1, hnullH1, haccessR1, haccessL1, haccessH1⟩
  have hlt1 := ctAddLoopConditionTrue hf1'.loopInv hcond
  have hnn1 := ctAddFactsGuardNonnull hf1' hcond
  have hidxResult : iw1.toNat < result1.state.length := by rw [hlenR1]; exact hlt1
  rcases ctAddResultAssignExec_state (s := s.addLocal? "ct_add.sum" "sum" (ctAddSumBinding sumVal))
      iw1 result1 sumVal hi1 hsumLocal1 hregR1 hwidthR1 hidxResult hnn1.1
      hresultStmt with
    ⟨result', hwidth', hlen', hnull', hs2⟩
  have hready2 : CtAddReady s2 := by
    rw [hs2]
    exact ctAddReadyOfResult hf1' result' hwidth' hlen' hnull'
  have hcarry2 : s2.locals "ct_add.carry" = some (ctAddIBinding car1) := by
    rw [hs2]
    simpa [RuntimeState.setRegion?] using hcarry1
  have hsum2 : s2.locals "ct_add.sum" = some (ctAddSumBinding sumVal) := by
    rw [hs2]
    simpa [RuntimeState.setRegion?] using hsumLocal1
  have hs' := ctAddCarryAssignExec_state (s := s2) car1 sumVal hcarry2 hsum2 hcarryStmt
  have hready3 : CtAddReady
      (s2.setLocal? "ct_add.carry" (ctAddIBinding (sumVal >>> 32))) :=
    ctAddReadySetCarry hready2 (sumVal >>> 32)
  rw [hs']
  exact hready3



/-- A finite normal source `++i` step preserves `CtAddReady`. -/
theorem ctAddReadyOfStepExec {s s' : RuntimeState} (hready : CtAddReady s)
    (hstep : ExecOptionalStep ctAddCtx (some ctAddStepStmt) s (.ok (s', .normal))) :
    CtAddReady s' := by
  rcases hready with ⟨iw, cw, car, result, lhs, rhs, hf⟩
  rcases hf.loopInv with ⟨hi, _hc, _hiname, _hcname⟩
  cases hstep with
  | some hstmt =>
      have hinc := ctAddStepStmt_normal_inv hstmt
      have hexec := ctAddStep_execEq s iw hi
      rw [hexec] at hinc
      injection hinc with h1
      injection h1 with h2
      rw [← h2]
      exact ctAddReadyOfStep hf

/-- Any real `ct_add` loop backedge starting from a ready state ends in a ready
state. -/
theorem ctAddReadyOfBackedge {s s' : RuntimeState} (hready : CtAddReady s)
    (hback : LoopBackedge ctAddCtx (some ctAddCondition) ctAddLoopBody
      (some ctAddStepStmt) true s s') : CtAddReady s' := by
  cases hback with
  | preNormal hcond hbody hstep =>
      exact ctAddReadyOfStepExec (ctAddReadyOfBodyExec hready hcond hbody) hstep
  | preContinue _hcond hbody _hstep =>
      exact False.elim (ctAddLoopBody_not_continue hbody)

/-- The guarded termination obligation for the ready invariant. -/
theorem ctAddReadyTerminationObligation :
    ContractLoopTerminationObligation ctAddCtx "loop-1"
      (fun s => CtAddReady s ∧
        evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true))
      (fun s s' => ctAddLoopBackedge s s') := by
  have hbase := ctAddContractLoopTerminationObligation
  constructor
  · intro s hs
    exact hbase.positive s ⟨ctAddReady_loopInvariant hs.1, hs.2⟩
  · intro s s' hs hback
    exact hbase.decrease s s' ⟨ctAddReady_loopInvariant hs.1, hs.2⟩ hback

/-- Ready-invariant loop certificate for the real `ct_add` loop. -/
def ctAddReadyLoopCertificate :
    Translation.LoopCertificate ctAddCtx "loop-1" (some ctAddCondition)
      ctAddLoopBody (some ctAddStepStmt) true
      (fun s => evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true)) where
  invariant := CtAddReady
  invariantPreserved := by
    intro s s' hready hback
    exact ctAddReadyOfBackedge hready hback
  termination := ctAddReadyTerminationObligation

/-- The ready loop certificate is valid. -/
theorem ctAddReadyLoopCertificate_valid :
    ctAddReadyLoopCertificate.toLoopTermination.Valid :=
  Translation.LoopCertificate.toLoopTermination_valid ctAddReadyLoopCertificate

/-- The ready loop certificate's well-foundedness consequence. -/
theorem ctAddReadyLoopCertificate_wellFounded :
    WellFounded (fun a b => ctAddReadyLoopCertificate.toLoopTermination.Step b a) :=
  Translation.LoopCertificate.toLoopTermination_wellFounded ctAddReadyLoopCertificate

/-- The ready loop certificate is complete: every reachable loop head has a
finite `ExecLoop` derivation. -/
theorem ctAddReadyLoopCertificate_complete : ctAddReadyLoopCertificate.complete := by
  intro s hready
  rcases ctAddReadyLoopTotal hready with ⟨s', hloop, _hready'⟩
  exact ⟨_, hloop⟩



/-- A canonical scalar value is unchanged by a same-width cast. -/
theorem ScalarValue.word_wordCast_self (w : WordWidth) (x : Word w) :
    ScalarValue.word w (wordCast w x) = ScalarValue.word w x := by
  rw [wordCast_self]

/-- The final return value for a loop-exit carry value. -/
def ctAddReturnValue (car : Word .w64) : RValue :=
  .scalar (.word .w32 (wordCast .w32 car))

theorem evalExpr?_ctAddCarryCast (ctx : ExprCtx) (s : RuntimeState) (car : Word .w64)
    (hcarry : s.locals "ct_add.carry" = some (ctAddIBinding car)) :
    evalExpr? ctx s ctAddCarryCast =
      some (.ok (.scalar (.word .w32 (wordCast .w32 car)))) := by
  have h := evalExpr?_cast_scalar (ctx := ctx) (s := s) .uint32 .uint32 ctAddCarryName
    ctAddSpan (.word .w64 car) (by rfl)
    (evalExpr?_ctAddCarryName ctx s car hcarry)
  simpa [ctAddCarryCast, ScalarValue.cast] using h

theorem ctAddReturnValue_coerce (car : Word .w64) :
    RValue.coerceAssign? ctAddFunction.returnType
        (.scalar (.word .w32 (wordCast .w32 car))) =
      some (.scalar (.word .w32 (wordCast .w32 car))) := by
  simp [ctAddFunction, RValue.coerceAssign?, ScalarValue.cast]

theorem ctAddReturnExec (s : RuntimeState) (car : Word .w64)
    (hcarry : s.locals "ct_add.carry" = some (ctAddIBinding car)) :
    ExecStmt ctAddCtx s ctAddReturnStmt
      (.ok (s, .return (some (ctAddReturnValue car)))) := by
  apply ExecStmt.returnValueOk
  · exact evalExpr?_ctAddCarryCast ctAddCtx.exprCtx s car hcarry
  · simpa [ctAddCtx, ctAddReturnValue] using ctAddReturnValue_coerce car

theorem ctAddFinishReturn (s : RuntimeState) (car : Word .w64) :
    finishCall? ctAddFunction.returnType
        (.ok (s, .return (some (ctAddReturnValue car)))) =
      some (.ok (some (ctAddReturnValue car))) := by
  have hcoerce : RValue.coerceAssign? (.scalar .uint32)
      (.scalar (.word .w32 (wordCast .w32 car))) =
      some (.scalar (.word .w32 (wordCast .w32 car))) := by
    simpa [ctAddFunction] using ctAddReturnValue_coerce car
  simp [finishCall?, ctAddFunction, ctAddReturnValue, hcoerce]



/-- The loop measure is defined at every ready loop head. -/
theorem ctAddReadyLoopMeasureDefined {s : RuntimeState} (h : CtAddReady s) :
    LoopMeasureDefined ctAddCtx s "loop-1" := by
  rcases h with ⟨iw, cw, _car, _result, _lhs, _rhs, hf⟩
  exact ⟨_, loopMeasure?_onCtAddLoopInvAt s iw cw hf.loopInv⟩

/-- The real, hand-written `ct_add` source entry runs to a finite normal return
on every well-formed input whose entry binding succeeds.  The theorem constructs
the actual `ExecEntry` derivation (including carry initialization, for-init,
the loop, the return cast and the final region map). -/
theorem ctAddSourceExecEntry {inputs : EntryInputs} {s0 : RuntimeState}
    (hWF : EntryWellFormed ctAddProgram ctAddContracts ctAddFunction ctAddContract inputs)
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s0) :
    ∃ (sL : RuntimeState) (car : Word .w64),
      CtAddReady sL ∧
      sL.locals "ct_add.carry" = some (ctAddIBinding car) ∧
      ExecEntry ctAddProgram ctAddContracts ctAddFunction ctAddContract inputs
        (.ok (some (ctAddReturnValue car))) ∧
      Source.EntryOutcomeAt ctAddProgram ctAddContracts ctAddFunction ctAddContract inputs
        (.ok { value := some (ctAddReturnValue car), regions := sL.regions }) := by
  rcases ctAddEntryToReadyLoopHead hbind with
    ⟨s1, s2, hcarryStmt, hinitStmt, hready2⟩
  rcases ctAddReadyLoopTotal hready2 with ⟨sL, hloop, hreadyL⟩
  have hreadyL0 : CtAddReady sL := hreadyL
  rcases hreadyL with ⟨iwL, cwL, carL, resultL, lhsL, rhsL, hfL⟩
  have hcarryL : sL.locals "ct_add.carry" = some (ctAddIBinding carL) := hfL.carry
  have hmeasure : LoopMeasureDefined ctAddCtx s2 "loop-1" :=
    ctAddReadyLoopMeasureDefined hready2
  have hfor : ExecStmt ctAddCtx s1 ctAddForStmt (.ok (sL, .normal)) := by
    apply ExecStmt.forSome (s := s1) (s1 := s2) (o := .ok (sL, .normal))
    · exact hinitStmt
    · exact hmeasure
    · exact hloop
  have hret : ExecStmt ctAddCtx sL ctAddReturnStmt
      (.ok (sL, .return (some (ctAddReturnValue carL)))) :=
    ctAddReturnExec sL carL hcarryL
  have hblock : ExecStmt ctAddCtx s0 (.block ctAddBody)
      (.ok (sL, .return (some (ctAddReturnValue carL)))) := by
    apply ExecStmt.block
    change ExecSeq ctAddCtx s0
      [ctAddCarryDeclStmt, ctAddForStmt, ctAddReturnStmt]
      (.ok (sL, .return (some (ctAddReturnValue carL))))
    apply ExecSeq.consNormal hcarryStmt
    apply ExecSeq.consNormal hfor
    apply ExecSeq.consReturn hret
  have hfinish := ctAddFinishReturn sL carL
  have hExec : ExecEntry ctAddProgram ctAddContracts ctAddFunction ctAddContract inputs
      (.ok (some (ctAddReturnValue carL))) :=
    ExecEntry.run hWF hbind hblock hfinish (Outcome.finite_ok _)
  have hAt : Source.EntryOutcomeAt ctAddProgram ctAddContracts ctAddFunction ctAddContract
      inputs (.ok { value := some (ctAddReturnValue carL), regions := sL.regions }) :=
    Source.EntryOutcomeAt.ok hWF hbind hblock hfinish
  exact ⟨sL, carL, hreadyL0, hcarryL, hExec, hAt⟩

end NexusLift.P1
