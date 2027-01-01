import NexusLift.P1.CtAddProofs

/-!
# Invariant-restricted loop measure for the concrete `ct_add` model

This module proves the semantic locality facts needed for the real `ct_add`
loop body and step, then establishes an invariant-restricted version of the
contract's loop measure obligation:

* `CtAddLoopInvariant` states that the loop-head state contains the uint64
  local `i` and uint64 parameter `count` with their expected source-name
  mappings;
* the actual three-statement body (`sum` declaration, `result[i]` pointer
  write, `carry = sum >> 32`) preserves `i`/`count` and cannot produce a
  `continue`;
* the actual `++i` step increments `i` by one and preserves `count`, so the
  loop measure `count - i` strictly decreases;
* the invariant is preserved across the real loop backedge.

The obligation is stated under `CtAddLoopInvariant`; `CtAddEntry` proves that
this invariant is established by the actual entry binding, `carry = 0`
declaration and for-init for every successful runtime binding.  The stronger
entry-reachable `CtAddReady` invariant, completed body progress, finite loop
totality/exit, the loop certificate and the entry/validity proofs are in the
later `CtAdd*` modules.
-/

namespace NexusLift.P1

set_option maxHeartbeats 2000000

/-! ## Invariant and word-level helpers -/

def ctAddIBinding (w : Word .w64) : LocalBinding :=
  { type := .scalar .uint64, value := .scalar (.word .w64 w), isConst := false,
    isParameter := false }

def ctAddCBinding (w : Word .w64) : LocalBinding :=
  { type := .scalar .uint64, value := .scalar (.word .w64 w), isConst := false,
    isParameter := true }

def CtAddLoopInvAt (iw cw : Word .w64) (s : RuntimeState) : Prop :=
  s.locals "ct_add.i" = some (ctAddIBinding iw) ∧
    s.locals "ct_add.count" = some (ctAddCBinding cw) ∧
    s.localNames "i" = some "ct_add.i" ∧
    s.localNames "count" = some "ct_add.count"

def CtAddLoopInvariant (s : RuntimeState) : Prop :=
  ∃ iw cw, CtAddLoopInvAt iw cw s

theorem wordCast_self_bv64 (a : BitVec 64) :
    wordCast (dst := .w64) (src := .w64) a = a := by
  unfold wordCast
  simp only [WordWidth.bits_w64]
  exact BitVec.setWidth_eq a

theorem wordCast_self_word64 (a : Word .w64) : wordCast .w64 a = a := by
  unfold wordCast
  simp only [WordWidth.bits_w64]
  exact BitVec.setWidth_eq a

theorem scalarCast_uint64_word (a : Word .w64) :
    ScalarValue.cast .uint64 (.word .w64 a) = .word .w64 a := by
  change ScalarValue.cast WordWidth.w64.toScalarType (.word .w64 a) = .word .w64 a
  exact ScalarValue.cast_type (.word .w64 a)

theorem ctAddWordCastLtDecide (a b : Word .w64) :
    decide (wordCast .w64 a < wordCast .w64 b) = decide (a.toNat < b.toNat) := by
  rw [wordCast_self_word64 a, wordCast_self_word64 b]
  simp [BitVec.lt_def]

theorem incDecValue?_increment_w64 (a : Word .w64) :
    incDecValue? .increment (.scalar (.word .w64 a)) =
      some (.ok (.scalar (.word .w64 (a + 1)))) := by
  unfold incDecValue?
  simp [RValue.toScalar?, evalBinaryStrict, evalBinaryArith, WordWidth.toScalarType,
    ScalarType.toWordWidth?, WordWidth.isWide, WordWidth.join, mapScalarR, wordAdd,
    wordCast_self_bv64]

/-! ## State-locality lemmas -/

theorem getLocal?_setLocal?_self (s : RuntimeState) (id : String) (b : LocalBinding) :
    (s.setLocal? id b).getLocal? id = some b := by
  simp [RuntimeState.setLocal?, RuntimeState.getLocal?]

theorem getLocal?_setLocal?_ne (s : RuntimeState) (id id' : String) (b : LocalBinding)
    (h : id' ≠ id) : (s.setLocal? id b).getLocal? id' = s.getLocal? id' := by
  simp [RuntimeState.setLocal?, RuntimeState.getLocal?, h]

theorem localNames_setLocal? (s : RuntimeState) (id : String) (b : LocalBinding) :
    (s.setLocal? id b).localNames = s.localNames := rfl

theorem getLocal?_addLocal?_self (s : RuntimeState) (id name : String) (b : LocalBinding) :
    (s.addLocal? id name b).getLocal? id = some b := by
  simp [RuntimeState.addLocal?, RuntimeState.getLocal?]

theorem getLocal?_addLocal?_ne (s : RuntimeState) (id id' name : String) (b : LocalBinding)
    (h : id' ≠ id) : (s.addLocal? id name b).getLocal? id' = s.getLocal? id' := by
  simp [RuntimeState.addLocal?, RuntimeState.getLocal?, h]

theorem localNames_addLocal?_self (s : RuntimeState) (id name : String) (b : LocalBinding) :
    (s.addLocal? id name b).localNames name = some id := by
  simp [RuntimeState.addLocal?]

theorem localNames_addLocal?_ne (s : RuntimeState) (id name name' : String)
    (b : LocalBinding) (h : name' ≠ name) :
    (s.addLocal? id name b).localNames name' = s.localNames name' := by
  simp [RuntimeState.addLocal?, h]

theorem writeLocalValue?_ok_preserves (s : RuntimeState) (id : String) (targetType : P1Type)
    (rhs : RValue) (s' : RuntimeState)
    (h : writeLocalValue? s id targetType rhs = some (.ok s')) :
    s'.localNames = s.localNames ∧ ∀ j, j ≠ id → s'.locals j = s.locals j := by
  unfold writeLocalValue? at h
  split at h
  · cases h
  · split at h
    · cases h
    · split at h
      · split at h
        · cases h
          constructor
          · rfl
          · intro j hj
            simp [RuntimeState.setLocal?, hj]
        · cases h
      · cases h

theorem writePointerElement?_ok_preserves (ctx : ExprCtx) (state : RuntimeState)
    (pointer : String) (indexExpr : Expr) (elementTy : WordWidth) (rhs : RValue)
    (s' : RuntimeState)
    (h : writePointerElement? ctx state pointer indexExpr elementTy rhs = some (.ok s')) :
    s'.locals = state.locals ∧ s'.localNames = state.localNames := by
  unfold writePointerElement? at h
  repeat (
    split at h
    all_goals try cases h
  )
  simp [RuntimeState.setRegion?]

theorem assignPure?_indexPointer_ok (ctx : ExprCtx) (s : RuntimeState)
    (pointer : String) (indexExpr : Expr) (ty : WordWidth) (span : SourceSpan)
    (valueExpr : Expr) (s' : RuntimeState)
    (h : assignPure? ctx s (.indexPointer pointer indexExpr ty span) .assign valueExpr =
      some (.ok s')) :
    s'.locals = s.locals ∧ s'.localNames = s.localNames := by
  unfold assignPure? at h
  repeat (
    split at h
    all_goals try cases h
  )
  simp [assignWithValue?, writeLValue?] at h
  exact writePointerElement?_ok_preserves _ _ _ _ _ _ _ h

theorem assignPure?_local_ok (ctx : ExprCtx) (s : RuntimeState)
    (id : String) (ty : P1Type) (span : SourceSpan) (valueExpr : Expr) (s' : RuntimeState)
    (h : assignPure? ctx s (.name (.localVar id) ty span) .assign valueExpr =
      some (.ok s')) :
    s'.localNames = s.localNames ∧ ∀ j, j ≠ id → s'.locals j = s.locals j := by
  unfold assignPure? at h
  repeat (
    split at h
    all_goals try cases h
  )
  simp [assignWithValue?, writeLValue?] at h
  exact writeLocalValue?_ok_preserves _ _ _ _ _ h

theorem declareLocalPure?_expression_ok (ctx : ExprCtx) (s : RuntimeState)
    (d : LocalDecl) (e : Expr) (s' : RuntimeState)
    (hinit : d.initializer = .expression e)
    (h : declareLocalPure? ctx s d = some (.ok s')) :
    ∃ v : RValue, s' = s.addLocal? d.id d.name
      { type := d.type, value := v, isConst := d.isConst, isParameter := false } := by
  unfold declareLocalPure? at h
  rw [hinit] at h
  repeat (
    split at h
    all_goals try cases h
    all_goals try contradiction
  )
  exact ⟨_, rfl⟩

theorem evalCondition?_onCtAddLoopInvAt (s : RuntimeState) (iw cw : Word .w64)
    (h : CtAddLoopInvAt iw cw s) :
    evalCondition? ctAddCtx.exprCtx s ctAddCondition =
      some (.ok (decide (iw.toNat < cw.toNat))) := by
  rcases h with ⟨hi, hc, hiname, hcname⟩
  simp [ctAddCondition, ctAddIName, ctAddCountName, evalCondition?, evalExpr?, evalName?, bindR,
    evalBinaryStrict, evalCompare, mapScalarR, ctAddCtx, hi, hc,
    RuntimeState.getLocal?, RValue.hasType, RValue.toScalar?,
    WordWidth.isWide, WordWidth.join, WordWidth.toScalarType, ctAddIBinding, ctAddCBinding]
  exact ctAddWordCastLtDecide iw cw

theorem loopMeasure?_onCtAddLoopInvAt (s : RuntimeState) (iw cw : Word .w64)
    (h : CtAddLoopInvAt iw cw s) :
    ctAddCtx.contract.loopMeasure? s "loop-1" = some (cw.toNat - iw.toNat) := by
  rcases h with ⟨hi, hc, hiname, hcname⟩
  simp [ctAddCtx, ctAddContract, Contract.loopMeasure?, Contract.loopsFor, ctAddLoopSpec,
    Measure.eval?, RuntimeState.measureEnv, RuntimeState.getLocalByName?,
    ctAddIBinding, ctAddCBinding, hi, hc, hiname, hcname, RValue.toNat?, ScalarValue.toNat?,
    Option.bind]

/-! ## Control-outcome inversion and statement locality -/

theorem liftStateOutcome?_ok_normal_inv {o : Option (Outcome RuntimeState)}
    {s : RuntimeState} (h : liftStateOutcome? o = some (.ok (s, .normal))) :
    o = some (.ok s) := by
  cases o with
  | none => cases h
  | some out =>
      cases out with
      | ok s0 =>
          simp [liftStateOutcome?] at h
          cases h
          rfl
      | ub => cases h
      | diverge => cases h

theorem liftStateOutcome?_not_continue {o : Option (Outcome RuntimeState)}
    {s : RuntimeState} (h : liftStateOutcome? o = some (.ok (s, .continue))) : False := by
  cases o with
  | none => cases h
  | some out =>
      cases out <;> simp [liftStateOutcome?] at h

theorem execDecls_singleton_normal {ctx : ExecContext} {s : RuntimeState}
    {d : LocalDecl} {s' : RuntimeState}
    (h : ExecDecls ctx s [d] (.ok (s', .normal))) :
    ExecDecl ctx s d (.ok s') := by
  cases h with
  | cons hd hrest =>
      cases hrest with
      | nil => exact hd

theorem ctAddSumStmt_not_continue {s s' : RuntimeState}
    (h : ExecStmt ctAddCtx s ctAddSumDeclStmt (.ok (s', .continue))) : False := by
  cases h with
  | varDecl hdecls =>
      cases hdecls with
      | cons hd hrest => cases hrest

theorem ctAddResultAssign_not_continue {s s' : RuntimeState}
    (h : ExecStmt ctAddCtx s ctAddResultAssign (.ok (s', .continue))) : False := by
  cases h with
  | assignPure hlift hfin => exact liftStateOutcome?_not_continue hlift

theorem ctAddCarryAssign_not_continue {s s' : RuntimeState}
    (h : ExecStmt ctAddCtx s ctAddCarryAssign (.ok (s', .continue))) : False := by
  cases h with
  | assignPure hlift hfin => exact liftStateOutcome?_not_continue hlift

theorem ctAddSumStmt_preserves {s s' : RuntimeState} {iw cw : Word .w64}
    (hInv : CtAddLoopInvAt iw cw s)
    (h : ExecStmt ctAddCtx s ctAddSumDeclStmt (.ok (s', .normal))) :
    CtAddLoopInvAt iw cw s' := by
  cases h with
  | varDecl hdecls =>
      have hdecls' : ExecDecls ctAddCtx s [ctAddSumDecl] (.ok (s', .normal)) := by
        simpa [ctAddSumDeclStmt] using hdecls
      have hdecl : ExecDecl ctAddCtx s ctAddSumDecl (.ok s') :=
        execDecls_singleton_normal hdecls'
      cases hdecl with
      | pure hlocal hfin =>
          rcases declareLocalPure?_expression_ok ctAddCtx.exprCtx s ctAddSumDecl
            ctAddSumExpr s' rfl hlocal with ⟨v, hs'⟩
          subst s'
          rcases hInv with ⟨hi, hc, hiname, hcname⟩
          refine ⟨?_, ?_, ?_, ?_⟩
          · simp [RuntimeState.addLocal?, ctAddSumDecl, hi]
          · simp [RuntimeState.addLocal?, ctAddSumDecl, hc]
          · simp [RuntimeState.addLocal?, ctAddSumDecl, hiname]
          · simp [RuntimeState.addLocal?, ctAddSumDecl, hcname]
      | call hinit hcall hfinish hfin => cases hinit


theorem ctAddResultAssign_preserves {s s' : RuntimeState} {iw cw : Word .w64}
    (hInv : CtAddLoopInvAt iw cw s)
    (h : ExecStmt ctAddCtx s ctAddResultAssign (.ok (s', .normal))) :
    CtAddLoopInvAt iw cw s' := by
  cases h with
  | assignPure hlift hfin =>
      have hassign : assignPure? ctAddCtx.exprCtx s ctAddResultAtLValue .assign
          ctAddSumCast = some (.ok s') := liftStateOutcome?_ok_normal_inv hlift
      have hloc := assignPure?_indexPointer_ok ctAddCtx.exprCtx s "result" ctAddIName
        .w32 ctAddSpan ctAddSumCast s' hassign
      rcases hInv with ⟨hi, hc, hiname, hcname⟩
      refine ⟨?_, ?_, ?_, ?_⟩
      · rw [hloc.1]; exact hi
      · rw [hloc.1]; exact hc
      · rw [hloc.2]; exact hiname
      · rw [hloc.2]; exact hcname

theorem ctAddCarryAssign_preserves {s s' : RuntimeState} {iw cw : Word .w64}
    (hInv : CtAddLoopInvAt iw cw s)
    (h : ExecStmt ctAddCtx s ctAddCarryAssign (.ok (s', .normal))) :
    CtAddLoopInvAt iw cw s' := by
  cases h with
  | assignPure hlift hfin =>
      have hassign : assignPure? ctAddCtx.exprCtx s ctAddCarryTarget .assign
          ctAddShiftExpr = some (.ok s') := liftStateOutcome?_ok_normal_inv hlift
      have hloc := assignPure?_local_ok ctAddCtx.exprCtx s "ct_add.carry" (.scalar .uint64)
        ctAddSpan ctAddShiftExpr s' hassign
      rcases hInv with ⟨hi, hc, hiname, hcname⟩
      refine ⟨?_, ?_, ?_, ?_⟩
      · rw [hloc.2 "ct_add.i" (by decide)]; exact hi
      · rw [hloc.2 "ct_add.count" (by decide)]; exact hc
      · rw [hloc.1]; exact hiname
      · rw [hloc.1]; exact hcname


theorem readLValue?_ctaI (s : RuntimeState) (iw : Word .w64)
    (hi : s.locals "ct_add.i" = some (ctAddIBinding iw)) :
    readLValue? ctAddCtx.exprCtx s ctAddITarget =
      some (.ok (.scalar (.word .w64 iw))) := by
  unfold readLValue? LValue.toExpr
  simp [ctAddITarget, evalExpr?, evalName?, RuntimeState.getLocal?, hi, ctAddIBinding,
    RValue.hasType, WordWidth.toScalarType]

theorem execIncDec?_ctaI (s s' : RuntimeState) (iw : Word .w64)
    (hi : s.locals "ct_add.i" = some (ctAddIBinding iw))
    (h : execIncDec? ctAddCtx.exprCtx s ctAddITarget .increment = some (.ok s')) :
    s'.locals "ct_add.i" = some (ctAddIBinding (iw + 1)) ∧
      s'.locals "ct_add.count" = s.locals "ct_add.count" ∧
      s'.localNames = s.localNames := by
  unfold execIncDec? at h
  rw [readLValue?_ctaI s iw hi] at h
  dsimp only at h
  rw [incDecValue?_increment_w64 iw] at h
  dsimp only at h
  unfold writeLValue? at h
  simp [ctAddITarget, NameBinding.asLocalId?] at h
  unfold writeLocalValue? at h
  rw [show s.getLocal? "ct_add.i" = some (ctAddIBinding iw) by
    simpa [RuntimeState.getLocal?] using hi] at h
  simp [ctAddIBinding, RValue.coerceAssign?, RuntimeState.setLocal?] at h
  cases h
  constructor
  · simp [ctAddIBinding, scalarCast_uint64_word]
  · constructor
    · simp
    · rfl

theorem ctAddStepStmt_normal_inv {s s' : RuntimeState}
    (h : ExecStmt ctAddCtx s ctAddStepStmt (.ok (s', .normal))) :
    execIncDec? ctAddCtx.exprCtx s ctAddITarget .increment = some (.ok s') := by
  cases h with
  | incDec hlift hfin =>
      have hinc := liftStateOutcome?_ok_normal_inv hlift
      simpa [ctAddStepStmt, ctAddIncDecStmt, ctAddITarget] using hinc

theorem ctAddStep_preserves {s s' : RuntimeState} {iw cw : Word .w64}
    (hInv : CtAddLoopInvAt iw cw s)
    (hstep : ExecOptionalStep ctAddCtx (some ctAddStepStmt) s (.ok (s', .normal))) :
    CtAddLoopInvAt (iw + 1) cw s' := by
  cases hstep with
  | some hstmt =>
      have hinc := ctAddStepStmt_normal_inv hstmt
      rcases hInv with ⟨hi, hc, hiname, hcname⟩
      rcases execIncDec?_ctaI s s' iw hi hinc with ⟨hi', hc', hnames'⟩
      refine ⟨?_, ?_, ?_, ?_⟩
      · exact hi'
      · rw [hc']; exact hc
      · rw [hnames']; exact hiname
      · rw [hnames']; exact hcname


theorem ctAddLoopBody_normal_inv {s s' : RuntimeState}
    (h : ExecSeq ctAddCtx s [ctAddSumDeclStmt, ctAddResultAssign, ctAddCarryAssign]
      (.ok (s', .normal))) :
    ∃ x y : RuntimeState,
      ExecStmt ctAddCtx s ctAddSumDeclStmt (.ok (x, .normal)) ∧
      ExecStmt ctAddCtx x ctAddResultAssign (.ok (y, .normal)) ∧
      ExecStmt ctAddCtx y ctAddCarryAssign (.ok (s', .normal)) := by
  cases h with
  | consNormal h1 hrest =>
      cases hrest with
      | consNormal h2 hrest2 =>
          cases hrest2 with
          | consNormal h3 hnil =>
              cases hnil with
              | nil => exact ⟨_, _, h1, h2, h3⟩

theorem ctAddLoopBody_preserves {s s' : RuntimeState} {iw cw : Word .w64}
    (hInv : CtAddLoopInvAt iw cw s)
    (h : ExecSeq ctAddCtx s ctAddLoopBody.statements (.ok (s', .normal))) :
    CtAddLoopInvAt iw cw s' := by
  change ExecSeq ctAddCtx s [ctAddSumDeclStmt, ctAddResultAssign, ctAddCarryAssign]
    (.ok (s', .normal)) at h
  rcases ctAddLoopBody_normal_inv h with ⟨s1, s2, hsum, hresult, hcarry⟩
  have hInv1 := ctAddSumStmt_preserves hInv hsum
  have hInv2 := ctAddResultAssign_preserves hInv1 hresult
  exact ctAddCarryAssign_preserves hInv2 hcarry

theorem ctAddLoopBody_not_continue {s s' : RuntimeState}
    (h : ExecSeq ctAddCtx s ctAddLoopBody.statements (.ok (s', .continue))) : False := by
  change ExecSeq ctAddCtx s [ctAddSumDeclStmt, ctAddResultAssign, ctAddCarryAssign]
    (.ok (s', .continue)) at h
  cases h with
  | consContinue h1 => exact ctAddSumStmt_not_continue h1
  | consNormal h1 hrest =>
      cases hrest with
      | consContinue h2 => exact ctAddResultAssign_not_continue h2
      | consNormal h2 hrest2 =>
          cases hrest2 with
          | consContinue h3 => exact ctAddCarryAssign_not_continue h3
          | consNormal h3 hnil => cases hnil


theorem ctAddLoopConditionTrue {s : RuntimeState} {iw cw : Word .w64}
    (hInv : CtAddLoopInvAt iw cw s)
    (hcond : evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true)) :
    iw.toNat < cw.toNat := by
  simp [evalLoopCondition?] at hcond
  have h := evalCondition?_onCtAddLoopInvAt s iw cw hInv
  rw [h] at hcond
  have hdec : decide (iw.toNat < cw.toNat) = true := by
    simpa using hcond
  exact of_decide_eq_true hdec

theorem ctAddMeasureStepDecrease (iw cw : Word .w64) (hlt : iw.toNat < cw.toNat) :
    cw.toNat - (iw + 1).toNat < cw.toNat - iw.toNat := by
  have hcw : cw.toNat < 2 ^ 64 := cw.isLt
  have hno : iw.toNat + 1 < 2 ^ 64 := by omega
  have hplus : (iw + 1).toNat = iw.toNat + 1 := by
    rw [BitVec.toNat_add_of_lt (by simpa using hno)]
    simp
  rw [hplus]
  omega

theorem ctAddLoopInvariant_preserves {s s' : RuntimeState}
    (hInv : CtAddLoopInvariant s)
    (hback : LoopBackedge ctAddCtx (some ctAddCondition) ctAddLoopBody
      (some ctAddStepStmt) true s s') :
    CtAddLoopInvariant s' := by
  rcases hInv with ⟨iw, cw, hAt⟩
  cases hback with
  | preNormal hcond hbody hstep =>
      have hInv1 := ctAddLoopBody_preserves hAt hbody
      have hInv2 := ctAddStep_preserves hInv1 hstep
      exact ⟨iw + 1, cw, hInv2⟩
  | preContinue hcond hbody hstep =>
      exact False.elim (ctAddLoopBody_not_continue hbody)

theorem ctAddLoopMeasureDecreaseOnInvariant {s s' : RuntimeState}
    (hInv : CtAddLoopInvariant s)
    (hback : LoopBackedge ctAddCtx (some ctAddCondition) ctAddLoopBody
      (some ctAddStepStmt) true s s') :
    ∃ m n, ctAddCtx.contract.loopMeasure? s "loop-1" = some m ∧
      ctAddCtx.contract.loopMeasure? s' "loop-1" = some n ∧ n < m := by
  rcases hInv with ⟨iw, cw, hAt⟩
  cases hback with
  | preNormal hcond hbody hstep =>
      have hlt := ctAddLoopConditionTrue hAt hcond
      have hInv1 := ctAddLoopBody_preserves hAt hbody
      have hInv2 := ctAddStep_preserves hInv1 hstep
      have hm := loopMeasure?_onCtAddLoopInvAt s iw cw hAt
      have hn := loopMeasure?_onCtAddLoopInvAt s' (iw + 1) cw hInv2
      refine ⟨cw.toNat - iw.toNat, cw.toNat - (iw + 1).toNat, hm, hn, ?_⟩
      exact ctAddMeasureStepDecrease iw cw hlt
  | preContinue hcond hbody hstep =>
      exact False.elim (ctAddLoopBody_not_continue hbody)

/-- The real `ct_add` loop measure obligation, restricted to the explicit
loop-head invariant.  `CtAddEntry` establishes the invariant from the actual
entry binding, `carry = 0` declaration and for-init. -/
theorem ctAddLoopMeasureObligationOn :
    LoopMeasureObligationOn ctAddCtx "loop-1" CtAddLoopInvariant
      (some ctAddCondition) ctAddLoopBody (some ctAddStepStmt) true := by
  intro s s' hInv hback
  exact ctAddLoopMeasureDecreaseOnInvariant hInv hback

theorem ctAddLoopBackedge_wellFoundedOnInvariant :
    WellFounded (fun a b => CtAddLoopInvariant b ∧
      LoopBackedge ctAddCtx (some ctAddCondition) ctAddLoopBody
        (some ctAddStepStmt) true b a) :=
  loopBackedge_wellFoundedOnInvariant ctAddCtx "loop-1" CtAddLoopInvariant
    (some ctAddCondition) ctAddLoopBody (some ctAddStepStmt) true ctAddLoopMeasureObligationOn


end NexusLift.P1
