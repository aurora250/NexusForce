import NexusLift.P1.CtAddEntry

/-!
# `ct_add` reachable loop invariant and entry reachability

This module strengthens the loop-head invariant for the reference `ct_add`
fixture.  `CtAddReady` requires, besides `i`/`count`:

* the carry local to be present with its correct type;
* the `result`, `lhs` and `rhs` regions to be present;
* each region to have width `.w32` and contract length `cw.toNat`;
* each region's null policy to obey the contract (`null` is permitted only when
  the count is zero, which the guard excludes on a backedge);
* the contract lookup and access mode for each region;
* the entry prefix to establish those facts for every successful `bindEntry?`.

`ctAddEntryToReadyLoopHead` proves that entry binding, the carry declaration and
the `i = 0` initializer reach such a state.  The completed body/data-path
progress, loop totality, return/UB/final-region and translation-validity proofs
are in the later `CtAdd*` modules.  The trusted canonical target stack is under
`NexusLift.P1.Canon` and still uses an explicitly labeled reference shallow model
because the lifter does not yet generate a `ct_add` loop model.
-/

namespace NexusLift.P1

set_option maxHeartbeats 2000000

def ctAddRegionFacts (s : RuntimeState) (cw : Word .w64) (result lhs rhs : RegionValue) : Prop :=
  s.getRegion? "result" = some result ∧
    result.width = .w32 ∧
    result.state.length = cw.toNat ∧
    (result.state.isNull = false ∨ cw.toNat = 0) ∧
    s.getRegion? "lhs" = some lhs ∧
    lhs.width = .w32 ∧
    lhs.state.length = cw.toNat ∧
    (lhs.state.isNull = false ∨ cw.toNat = 0) ∧
    s.getRegion? "rhs" = some rhs ∧
    rhs.width = .w32 ∧
    rhs.state.length = cw.toNat ∧
    (rhs.state.isNull = false ∨ cw.toNat = 0) ∧
    ctAddContract.findRegion? "result" = some (ctAddRegion "result" .write) ∧
    ctAddContract.findRegion? "lhs" = some (ctAddRegion "lhs" .read) ∧
    ctAddContract.findRegion? "rhs" = some (ctAddRegion "rhs" .read)

structure CtAddReadyFacts (s : RuntimeState) (iw cw car : Word .w64)
    (result lhs rhs : RegionValue) : Prop where
  loopInv : CtAddLoopInvAt iw cw s
  carry : s.locals "ct_add.carry" = some (ctAddIBinding car)
  regions : ctAddRegionFacts s cw result lhs rhs

def CtAddReady (s : RuntimeState) : Prop :=
  ∃ iw cw car result lhs rhs, CtAddReadyFacts s iw cw car result lhs rhs

theorem ctAddPointerParamsNodup :
    (ctAddFunction.pointerParams.map Parameter.name).Nodup := by
  decide

theorem ctAddRegionFactsOfBind {inputs : EntryInputs} {s : RuntimeState}
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s)
    (q : Parameter) (hq : q ∈ ctAddFunction.pointerParams)
    (et : WordWidth) (ic : Bool) (htype : q.type = .pointer et ic)
    (specExpected : RegionSpec)
    (hfind : ctAddContract.findRegion? q.name = some specExpected)
    (hspecLength : specExpected.length = .parameter "count")
    (cw : Word .w64) (hcountValue : s.parameterUInt64? "count" = some cw.toNat) :
    ∃ region : RegionValue,
      s.getRegion? q.name = some region ∧
      region.width = et ∧
      region.state.length = cw.toNat ∧
      (region.state.isNull = false ∨ cw.toNat = 0) := by
  rcases bindEntry?_pointerRegion_member ctAddContract ctAddFunction inputs s hbind q hq
      ctAddPointerParamsNodup et ic htype with
    ⟨spec, region, hspec, hreg, helem, hwidth, _hac, hlen, hlookup⟩
  have hspecEq : spec = specExpected := by
    have hboth : some spec = some specExpected := hspec.symm.trans hfind
    cases hboth
    rfl
  rcases hlen with ⟨length, heval, hreglen, hnull⟩
  have hlength' : length = cw.toNat := by
    have hparam : LengthSpec.eval? (fun name => s.parameterUInt64? name) specExpected.length =
        s.parameterUInt64? "count" := by
      rw [hspecLength]
      rfl
    rw [hspecEq] at heval
    rw [hparam, hcountValue] at heval
    cases heval
    rfl
  refine ⟨region, hlookup, hwidth, ?_, ?_⟩
  · rw [hreglen, hlength']
  · rcases hnull with hnull | ⟨hzero, _⟩
    · exact Or.inl hnull
    · exact Or.inr (by rw [← hlength', ← hreglen]; exact hzero)


theorem ctAddBindEntry_regionsOfCount {inputs : EntryInputs} {s : RuntimeState}
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s)
    (cw : Word .w64) (hcountValue : s.parameterUInt64? "count" = some cw.toNat) :
    ∃ result lhs rhs : RegionValue, ctAddRegionFacts s cw result lhs rhs := by
  have hqR : ctAddResultParam ∈ ctAddFunction.pointerParams := by
    simp [ctAddFunction, Function.pointerParams, Parameter.isPointer, ctAddResultParam]
  have hqL : ctAddLhsParam ∈ ctAddFunction.pointerParams := by
    simp [ctAddFunction, Function.pointerParams, Parameter.isPointer, ctAddLhsParam]
  have hqH : ctAddRhsParam ∈ ctAddFunction.pointerParams := by
    simp [ctAddFunction, Function.pointerParams, Parameter.isPointer, ctAddRhsParam]
  rcases ctAddRegionFactsOfBind hbind ctAddResultParam hqR .w32 false
      (by rfl) (ctAddRegion "result" .write) (by rfl) (by rfl) cw hcountValue with
    ⟨result, hlookupR, hwidthR, hlenR, hnullR⟩
  rcases ctAddRegionFactsOfBind hbind ctAddLhsParam hqL .w32 true
      (by rfl) (ctAddRegion "lhs" .read) (by rfl) (by rfl) cw hcountValue with
    ⟨lhs, hlookupL, hwidthL, hlenL, hnullL⟩
  rcases ctAddRegionFactsOfBind hbind ctAddRhsParam hqH .w32 true
      (by rfl) (ctAddRegion "rhs" .read) (by rfl) (by rfl) cw hcountValue with
    ⟨rhs, hlookupH, hwidthH, hlenH, hnullH⟩
  exact ⟨result, lhs, rhs, hlookupR, hwidthR, hlenR, hnullR, hlookupL, hwidthL, hlenL,
    hnullL, hlookupH, hwidthH, hlenH, hnullH, by rfl, by rfl, by rfl⟩

theorem ctAddBindEntry_countAndRegions {inputs : EntryInputs} {s : RuntimeState}
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s) :
    ∃ cw : Word .w64,
      s.parameterUInt64? "count" = some cw.toNat ∧
      s.locals "ct_add.count" = some (ctAddCBinding cw) ∧
      s.localNames "count" = some "ct_add.count" ∧
      ∃ result lhs rhs : RegionValue, ctAddRegionFacts s cw result lhs rhs := by
  rcases ctAddBindEntry_countBinding hbind with ⟨cw, hcount, hname⟩
  have hcountValue : s.parameterUInt64? "count" = some cw.toNat := by
    simp [RuntimeState.parameterUInt64?, RuntimeState.getLocalByName?, hname, hcount,
      ctAddCBinding, RValue.toNat?, ScalarValue.toNat?]
  rcases ctAddBindEntry_regionsOfCount hbind cw hcountValue with
    ⟨result, lhs, rhs, hregions⟩
  exact ⟨cw, hcountValue, hcount, hname, result, lhs, rhs, hregions⟩

private theorem ctAddCarryPure' (s : RuntimeState) :
    declareLocalPure? ctAddCtx.exprCtx s ctAddCarryDecl =
      some (.ok (s.addLocal? "ct_add.carry" "carry" (ctAddIBinding (0 : Word .w64)))) := by
  rfl

private theorem ctAddInitPure' (s : RuntimeState) :
    declareLocalPure? ctAddCtx.exprCtx s ctAddIDecl =
      some (.ok (s.addLocal? "ct_add.i" "i" (ctAddIBinding (0 : Word .w64)))) := by
  rfl

private theorem ctAddCarryExec' (s : RuntimeState) :
    ExecStmt ctAddCtx s ctAddCarryDeclStmt
      (.ok (s.addLocal? "ct_add.carry" "carry" (ctAddIBinding (0 : Word .w64)), .normal)) := by
  apply ExecStmt.varDecl
  apply ExecDecls.cons
  · exact ExecDecl.pure (ctAddCarryPure' s) trivial
  · exact ExecDecls.nil

private theorem ctAddInitExec' (s : RuntimeState) :
    ExecStmt ctAddCtx s ctAddInit.toStmt
      (.ok (s.addLocal? "ct_add.i" "i" (ctAddIBinding (0 : Word .w64)), .normal)) := by
  apply ExecStmt.varDecl
  apply ExecDecls.cons
  · exact ExecDecl.pure (ctAddInitPure' s) trivial
  · exact ExecDecls.nil

private theorem ctAddRegionFacts_addLocal? {s : RuntimeState} {cw : Word .w64}
    {result lhs rhs : RegionValue}
    (h : ctAddRegionFacts s cw result lhs rhs) (id name : String) (b : LocalBinding) :
    ctAddRegionFacts (s.addLocal? id name b) cw result lhs rhs := by
  simpa [ctAddRegionFacts, RuntimeState.getRegion?, RuntimeState.addLocal?] using h

theorem ctAddEntryToReadyLoopHead {inputs : EntryInputs} {s0 : RuntimeState}
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s0) :
    ∃ s1 s2 : RuntimeState,
      ExecStmt ctAddCtx s0 ctAddCarryDeclStmt (.ok (s1, .normal)) ∧
      ExecStmt ctAddCtx s1 ctAddInit.toStmt (.ok (s2, .normal)) ∧
      CtAddReady s2 := by
  rcases ctAddBindEntry_countAndRegions hbind with
    ⟨cw, _hcountValue, hcount, hname, result, lhs, rhs, hregions⟩
  let s1 : RuntimeState := s0.addLocal? "ct_add.carry" "carry" (ctAddIBinding 0)
  have hcarry : ExecStmt ctAddCtx s0 ctAddCarryDeclStmt (.ok (s1, .normal)) := by
    simpa [s1] using ctAddCarryExec' s0
  have hcount1 : s1.locals "ct_add.count" = some (ctAddCBinding cw) := by
    simp [s1, RuntimeState.addLocal?, hcount]
  have hname1 : s1.localNames "count" = some "ct_add.count" := by
    simp [s1, RuntimeState.addLocal?, hname]
  have hcarry1 : s1.locals "ct_add.carry" = some (ctAddIBinding (0 : Word .w64)) := by
    simp [s1, RuntimeState.addLocal?, ctAddIBinding]
  have hRegions1 : ctAddRegionFacts s1 cw result lhs rhs :=
    ctAddRegionFacts_addLocal? hregions "ct_add.carry" "carry" (ctAddIBinding 0)
  let s2 : RuntimeState := s1.addLocal? "ct_add.i" "i" (ctAddIBinding 0)
  have hinit : ExecStmt ctAddCtx s1 ctAddInit.toStmt (.ok (s2, .normal)) := by
    simpa [s2] using ctAddInitExec' s1
  have hcount2 : s2.locals "ct_add.count" = some (ctAddCBinding cw) := by
    simp [s2, RuntimeState.addLocal?, hcount1]
  have hname2 : s2.localNames "count" = some "ct_add.count" := by
    simp [s2, RuntimeState.addLocal?, hname1]
  have hi2 : s2.locals "ct_add.i" = some (ctAddIBinding 0) := by
    simp [s2, RuntimeState.addLocal?, ctAddIBinding]
  have hiname2 : s2.localNames "i" = some "ct_add.i" := by
    simp [s2, RuntimeState.addLocal?]
  have hcarry2 : s2.locals "ct_add.carry" = some (ctAddIBinding (0 : Word .w64)) := by
    simp [s2, RuntimeState.addLocal?, hcarry1, ctAddIBinding]
  have hRegions2 : ctAddRegionFacts s2 cw result lhs rhs :=
    ctAddRegionFacts_addLocal? hRegions1 "ct_add.i" "i" (ctAddIBinding 0)
  refine ⟨s1, s2, hcarry, hinit, ?_⟩
  refine ⟨(0 : Word .w64), cw, (0 : Word .w64), result, lhs, rhs, ?_⟩
  exact ⟨⟨hi2, hcount2, hiname2, hname2⟩, hcarry2, hRegions2⟩


theorem ctAddReady_loopInvariant {s : RuntimeState} (h : CtAddReady s) :
    CtAddLoopInvariant s := by
  rcases h with ⟨iw, cw, _car, _result, _lhs, _rhs, hfacts⟩
  exact ⟨iw, cw, hfacts.loopInv⟩

/-- The ct_add guard condition is defined on every reachable loop-head state. -/
theorem ctAddReadyConditionTotal {s : RuntimeState} (h : CtAddReady s) :
    ∃ b : Bool,
      evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok b) := by
  rcases h with ⟨iw, cw, _car, _result, _lhs, _rhs, hfacts⟩
  refine ⟨decide (iw.toNat < cw.toNat), ?_⟩
  simp [evalLoopCondition?, evalCondition?_onCtAddLoopInvAt s iw cw hfacts.loopInv]

/-- Under a true guard the three reachable regions are non-null.  This is the
region-readiness fact used by the body/data-path proof. -/
theorem ctAddReadyGuardNonnull {s : RuntimeState} (h : CtAddReady s)
    (hcond : evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true)) :
    ∃ iw cw car result lhs rhs,
      CtAddReadyFacts s iw cw car result lhs rhs ∧
      result.state.isNull = false ∧
      lhs.state.isNull = false ∧
      rhs.state.isNull = false := by
  rcases h with ⟨iw, cw, car, result, lhs, rhs, hfacts⟩
  have hlt : iw.toNat < cw.toNat := ctAddLoopConditionTrue hfacts.loopInv hcond
  have hcw : cw.toNat ≠ 0 := by omega
  rcases hfacts.regions with
    ⟨_hlookupR, _hwidthR, _hlenR, hnullR,
     _hlookupL, _hwidthL, _hlenL, hnullL,
     _hlookupH, _hwidthH, _hlenH, hnullH, _haccessR, _haccessL, _haccessH⟩
  exact ⟨iw, cw, car, result, lhs, rhs, hfacts,
    hnullR.resolve_right hcw, hnullL.resolve_right hcw, hnullH.resolve_right hcw⟩

end NexusLift.P1
