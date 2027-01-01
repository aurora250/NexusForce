import NexusLift.P1.Canon.CtAddModel
import NexusLift.P1.Translation

/-!
# `ct_add` reference-model validation

This module is the reference validation layer for the hand-written `ct_add`
shallow model in `CtAddModel`.  It is not a C++-generated artifact and it is not
an official L2 claim.

The first part proves that the real source body and the reference shallow body
have the same outcome on every reachable loop head with a true guard.  The
remaining sections prove the loop, entry, final-region and translation-validity
obligations.  This canonical target copy uses the canonical proof view; the
shallow model remains an explicitly labeled reference model.
-/

namespace NexusLift.P1.Canon

open NexusLift.P1

set_option maxHeartbeats 2000000


/-- If every possible outcome of a statement from a state is the same normal
outcome, the remainder of a statement list runs from that state. -/
theorem ExecSeq_cons_of_stmt_unique {ctx : ExecContext} {s : RuntimeState}
    {stmt : Stmt} {rest : List Stmt} {s1 : RuntimeState} {o : Outcome StateControl}
    (hu : ∀ x, ExecStmt ctx s stmt x → x = .ok (s1, .normal))
    (h : ExecSeq ctx s (stmt :: rest) o) :
    ExecSeq ctx s1 rest o := by
  cases h with
  | consNormal hstmt hrest =>
      have hx := hu _ hstmt
      cases hx
      exact hrest
  | consContinue hstmt =>
      have hx := hu _ hstmt
      cases hx
  | consBreak hstmt =>
      have hx := hu _ hstmt
      cases hx
  | consReturn hstmt =>
      have hx := hu _ hstmt
      cases hx
  | consUB hstmt =>
      have hx := hu _ hstmt
      cases hx


/-- A one-statement list has the unique outcome of that statement. -/
theorem ExecSeq_single_outcome_eq {ctx : ExecContext} {s : RuntimeState}
    {stmt : Stmt} {o : Outcome StateControl} {target : Outcome StateControl}
    (hu : ∀ x, ExecStmt ctx s stmt x → x = target)
    (h : ExecSeq ctx s [stmt] o) : o = target := by
  cases h with
  | consNormal hstmt hrest =>
      have hx := hu _ hstmt
      cases hx
      cases hrest
      rfl
  | consBreak hstmt =>
      have hx := hu _ hstmt
      cases hx
      rfl
  | consContinue hstmt =>
      have hx := hu _ hstmt
      cases hx
      rfl
  | consReturn hstmt =>
      have hx := hu _ hstmt
      cases hx
      rfl
  | consUB hstmt =>
      have hx := hu _ hstmt
      cases hx
      rfl

/-- The source loop body has exactly the reference shallow body outcome. -/
theorem ctAddSourceBody_eq_model {s : RuntimeState} (hready : CtAddReady s)
    (hcond : evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true))
    {o : Outcome StateControl}
    (hbody : ExecSeq ctAddCtx s ctAddLoopBody.statements o) :
    o = ctAddModelBody s := by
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
  let s1 : RuntimeState := s.addLocal? "l2" "sum" (ctAddSumBinding sumVal)
  have hsumPure := declareLocalPure?_ctAddSumDecl s sumVal hsumEval'
  have hmodelSum : ctAddModelDecl s ctAddSumDecl = .ok s1 := by
    simpa [s1] using ctAddModelSumDecl_eq s sumVal hsumEval'
  have hready1 : CtAddReady s1 := by
    simpa [s1] using ctAddReadyAddSum hready0 sumVal
  have hsumLocal1 : s1.locals "l2" = some (ctAddSumBinding sumVal) := by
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
  rcases ctAddResultAssignPure? s1 iw1 result1 sumVal hi1 hsumLocal1 hregR1 hwidthR1
      hidxResult hnn1.1 with
    ⟨result', hwidth', hlen', hnull', hassignPure⟩
  let s2 : RuntimeState := s1.setRegion? "result" result'
  have hmodelResult : ctAddModelAssign s1 ctAddResultAtLValue .assign ctAddSumCast =
      .ok s2 := by
    simpa [s2] using ctAddModelAssign_eq_of_assignPure hassignPure
  have hcarry2 : s2.locals "l0" = some (ctAddIBinding car1) := by
    simpa [s2, RuntimeState.setRegion?] using hcarry1
  have hsum2 : s2.locals "l2" = some (ctAddSumBinding sumVal) := by
    simpa [s2, RuntimeState.setRegion?] using hsumLocal1
  have hcarryPure := ctAddCarryAssignPure? s2 car1 sumVal hcarry2 hsum2
  let s3 : RuntimeState := s2.setLocal? "l0" (ctAddIBinding (sumVal >>> 32))
  have hmodelCarry : ctAddModelAssign s2 ctAddCarryTarget .assign ctAddShiftExpr =
      .ok s3 := by
    simpa [s3] using ctAddModelAssign_eq_of_assignPure hcarryPure
  have hmodelBody : ctAddModelBody s = .ok (s3, .normal) := by
    unfold ctAddModelBody
    simp only [hmodelSum]
    simp only [hmodelResult]
    simp only [hmodelCarry]
  have hsumUnique : ∀ x : Outcome StateControl,
      ExecStmt ctAddCtx s ctAddSumDeclStmt x → x = .ok (s1, .normal) := by
    intro x hx
    have hx' : ExecStmt ctAddCtx s (.varDecl ⟨[ctAddSumDecl], ctAddSumDeclStmtSpan⟩) x := by
      simpa [ctAddSumDeclStmt] using hx
    have hres := ExecStmt_varDecl_single_outcome_eq (ctx := ctAddCtx)
      (d := ctAddSumDecl) (span := ctAddSumDeclStmtSpan) hsumPure hx'
    simpa using hres
  have hresultUnique : ∀ x : Outcome StateControl,
      ExecStmt ctAddCtx s1 ctAddResultAssign x → x = .ok (s2, .normal) := by
    intro x hx
    have hres := ExecStmt_assign_outcome_eq (ctx := ctAddCtx) hassignPure hx
    simpa [s2] using hres
  have hcarryUnique : ∀ x : Outcome StateControl,
      ExecStmt ctAddCtx s2 ctAddCarryAssign x → x = .ok (s3, .normal) := by
    intro x hx
    have hres := ExecStmt_assign_outcome_eq (ctx := ctAddCtx) hcarryPure hx
    simpa [s3] using hres
  have hbody' : ExecSeq ctAddCtx s [ctAddSumDeclStmt, ctAddResultAssign, ctAddCarryAssign] o := by
    simpa [ctAddLoopBody] using hbody
  have hrest1 := ExecSeq_cons_of_stmt_unique hsumUnique hbody'
  have hrest2 := ExecSeq_cons_of_stmt_unique hresultUnique hrest1
  have hrest3 := ExecSeq_cons_of_stmt_unique hcarryUnique hrest2
  have ho : o = .ok (s3, .normal) := by
    cases hrest3
    rfl
  rw [ho, hmodelBody]



/-- Any finite normal source `++i` step from a ready state is the model step and
ends in a ready state. -/
theorem ctAddSourceStep_eq_model {s : RuntimeState} (hready : CtAddReady s)
    {o : Outcome StateControl}
    (h : ExecOptionalStep ctAddCtx (some ctAddStepStmt) s o) :
    ∃ s2 : RuntimeState,
      o = .ok (s2, .normal) ∧
      ctAddModelStep s = .ok s2 ∧
      CtAddReady s2 := by
  cases h with
  | some hstmt =>
      rcases hready with ⟨iw, cw, car, result, lhs, rhs, hf⟩
      rcases hf.loopInv with ⟨hi, _hc, _hiname, _hcname⟩
      let s2 : RuntimeState := s.setLocal? "l1" (ctAddIBinding (iw + 1))
      have hinc := ctAddStep_execEq s iw hi
      have hstmt' : ExecStmt ctAddCtx s
          (.incDec ⟨ctAddITarget, IncDecOp.increment, ctAddStepSpan⟩) o := by
        simpa [ctAddStepStmt, ctAddStep, ForStep.toStmt, ctAddIncDecStmt, ctAddITarget]
          using hstmt
      have ho := ExecStmt_incDec_outcome_eq (ctx := ctAddCtx) hinc hstmt'
      have hmodel := ctAddModelStep_eq s iw hi
      have hready2 := ctAddReadyOfStep hf
      refine ⟨s2, ?_, ?_, ?_⟩
      · simpa [s2] using ho
      · simpa [s2] using hmodel
      · simpa [s2] using hready2




/-- Every source body outcome from a ready loop head with a true guard is
normal. -/
theorem ctAddSourceBody_is_normal {s : RuntimeState} (hready : CtAddReady s)
    (hcond : evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true))
    {o : Outcome StateControl} (hbody : ExecSeq ctAddCtx s ctAddLoopBody.statements o) :
    ∃ s3 : RuntimeState, o = .ok (s3, .normal) := by
  have hmodel : ∃ s3 : RuntimeState, ctAddModelBody s = .ok (s3, .normal) := by
    rcases ctAddReadyBodyProgress hready hcond with ⟨s3, hbodyGood, _hready3⟩
    have heq := ctAddSourceBody_eq_model hready hcond hbodyGood
    exact ⟨s3, heq.symm⟩
  rcases hmodel with ⟨s3, hms⟩
  have ho := ctAddSourceBody_eq_model hready hcond hbody
  exact ⟨s3, by rw [ho, hms]⟩

/-- A normal source step ends at the model step state and preserves
reachability. -/
theorem ctAddSourceStep_eq_model_normal {s s2 : RuntimeState} (hready : CtAddReady s)
    (h : ExecOptionalStep ctAddCtx (some ctAddStepStmt) s (.ok (s2, .normal))) :
    ctAddModelStep s = .ok s2 ∧ CtAddReady s2 := by
  rcases ctAddSourceStep_eq_model hready h with ⟨s2', hEq, hmodel, hready2'⟩
  injection hEq with h1
  injection h1 with hs
  have hs' : s2 = s2' := hs
  subst s2'
  exact ⟨hmodel, hready2'⟩

/-- The recursive step case of the source-loop/model-loop correspondence. -/
theorem ctAddSourceLoop_step_eq_model {s s1 s2 : RuntimeState} {o : Outcome StateControl}
    (n : Nat) (hmn : ctAddModelMeasure s = n) (hready : CtAddReady s)
    (ih : ∀ n' : Nat, n' < n → ∀ s : RuntimeState, ctAddModelMeasure s = n' →
      CtAddReady s → ∀ o : Outcome StateControl,
        ExecLoop ctAddCtx (some ctAddCondition) ctAddLoopBody
          (some ctAddStepStmt) true s o → o = ctAddModelLoop s)
    (hcond : evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true))
    (hbody : ExecSeq ctAddCtx s ctAddLoopBody.statements (.ok (s1, .normal)))
    (hstep : ExecOptionalStep ctAddCtx (some ctAddStepStmt) s1 (.ok (s2, .normal)))
    (hnext : ExecLoop ctAddCtx (some ctAddCondition) ctAddLoopBody
      (some ctAddStepStmt) true s2 o) :
    o = ctAddModelLoop s := by
  have hready1 := ctAddReadyOfBodyExec hready hcond hbody
  have hbodyEq := ctAddSourceBody_eq_model hready hcond hbody
  have hmodelBody : ctAddModelBody s = .ok (s1, .normal) := hbodyEq.symm
  rcases ctAddSourceStep_eq_model_normal hready1 hstep with ⟨hmodelStep, hready2⟩
  have hiter : ctAddModelLoopIter s = .ok (s2, .normal) := by
    simp [ctAddModelLoopIter, hmodelBody, hmodelStep]
  have hmc := (ctAddModelCondition_ready_true hready).mpr hcond
  have hdec := ctAddModelMeasureDecrease s s2 .normal hmc hiter (Or.inl rfl)
  have hlt : ctAddModelMeasure s2 < n := by
    rw [← hmn]
    exact hdec
  have htail := ih (ctAddModelMeasure s2) hlt s2 rfl hready2 o hnext
  rw [ctAddModelLoop_cond_true_normal s s2 hmc hiter]
  exact htail

/-- Every finite source loop derivation from a reachable loop head has exactly
the reference model loop outcome.  Strong induction is on the model measure; the
recursive tail is at a strictly smaller measure and remains ready. -/
theorem ctAddSourceLoop_eq_model {s : RuntimeState} {o : Outcome StateControl}
    (hready : CtAddReady s)
    (h : ExecLoop ctAddCtx (some ctAddCondition) ctAddLoopBody
      (some ctAddStepStmt) true s o) :
    o = ctAddModelLoop s := by
  have hmain : ∀ n : Nat, ∀ s : RuntimeState, ctAddModelMeasure s = n → CtAddReady s →
      ∀ o : Outcome StateControl,
        ExecLoop ctAddCtx (some ctAddCondition) ctAddLoopBody
          (some ctAddStepStmt) true s o →
        o = ctAddModelLoop s := by
    intro n
    refine Nat.strongRecOn n ?_
    intro n ih s hmn hready o h
    cases h with
    | preExit hcond =>
        have hfalse := (ctAddModelCondition_ready_false hready).mpr hcond
        rw [ctAddModelLoop_cond_false s hfalse]
    | preCondUB hcond =>
        rcases ctAddReadyConditionTotal hready with ⟨b, hb⟩
        rw [hcond] at hb
        cases hb
    | preBodyNormalStep hcond hbody hstep hnext =>
        exact ctAddSourceLoop_step_eq_model n hmn hready ih hcond hbody hstep hnext
    | preBodyContinueStep hcond hbody hstep hnext =>
        rcases ctAddSourceBody_is_normal hready hcond hbody with ⟨s3, hEq⟩
        cases hEq
    | preBodyNormalStepUB hcond hbody hstep =>
        have hready1 := ctAddReadyOfBodyExec hready hcond hbody
        rcases ctAddSourceStep_eq_model hready1 hstep with ⟨s2, hEq, _⟩
        cases hEq
    | preBodyContinueStepUB hcond hbody hstep =>
        rcases ctAddSourceBody_is_normal hready hcond hbody with ⟨s3, hEq⟩
        cases hEq
    | preBodyBreak hcond hbody =>
        rcases ctAddSourceBody_is_normal hready hcond hbody with ⟨s3, hEq⟩
        cases hEq
    | preBodyReturn hcond hbody =>
        rcases ctAddSourceBody_is_normal hready hcond hbody with ⟨s3, hEq⟩
        cases hEq
    | preBodyUB hcond hbody =>
        rcases ctAddSourceBody_is_normal hready hcond hbody with ⟨s3, hEq⟩
        cases hEq
  exact hmain (ctAddModelMeasure s) s rfl hready o h



theorem ctAddCarryPure (s : RuntimeState) :
    declareLocalPure? ctAddCtx.exprCtx s ctAddCarryDecl =
      some (.ok (s.addLocal? "l0" "carry" (ctAddIBinding (0 : Word .w64)))) := by
  rfl

theorem ctAddInitPure (s : RuntimeState) :
    declareLocalPure? ctAddCtx.exprCtx s ctAddIDecl =
      some (.ok (s.addLocal? "l1" "i" (ctAddIBinding (0 : Word .w64)))) := by
  rfl

theorem ctAddModelCarryDecl_eq (s : RuntimeState) :
    ctAddModelDecl s ctAddCarryDecl =
      .ok (s.addLocal? "l0" "carry" (ctAddIBinding (0 : Word .w64))) := by
  have hp := ctAddCarryPure s
  simpa using ctAddModelDecl_eq_of_declareLocalPure (s := s) (d := ctAddCarryDecl)
    (e := ctAddCarryInitLiteral) (s' := s.addLocal? "l0" "carry"
      (ctAddIBinding (0 : Word .w64))) (by rfl) hp

theorem ctAddModelInitDecl_eq (s : RuntimeState) :
    ctAddModelDecl s ctAddIDecl =
      .ok (s.addLocal? "l1" "i" (ctAddIBinding (0 : Word .w64))) := by
  have hp := ctAddInitPure s
  simpa using ctAddModelDecl_eq_of_declareLocalPure (s := s) (d := ctAddIDecl)
    (e := ctAddInitLiteral) (s' := s.addLocal? "l1" "i"
      (ctAddIBinding (0 : Word .w64))) (by rfl) hp

theorem ctAddCarryStmt_outcome_eq {s : RuntimeState} {o : Outcome StateControl}
    (h : ExecStmt ctAddCtx s ctAddCarryDeclStmt o) :
    o = .ok (s.addLocal? "l0" "carry" (ctAddIBinding (0 : Word .w64)),
      .normal) := by
  have hp := ctAddCarryPure s
  have h' : ExecStmt ctAddCtx s (.varDecl ⟨[ctAddCarryDecl], ctAddCarryDeclStmtSpan⟩) o := by
    simpa [ctAddCarryDeclStmt] using h
  simpa using ExecStmt_varDecl_single_outcome_eq (ctx := ctAddCtx)
    (d := ctAddCarryDecl) (span := ctAddCarryDeclStmtSpan) hp h'

theorem ctAddInitStmt_outcome_eq {s : RuntimeState} {o : Outcome StateControl}
    (h : ExecStmt ctAddCtx s ctAddInit.toStmt o) :
    o = .ok (s.addLocal? "l1" "i" (ctAddIBinding (0 : Word .w64)), .normal) := by
  have hp := ctAddInitPure s
  have h' : ExecStmt ctAddCtx s (.varDecl ⟨[ctAddIDecl], ctAddInitStmtSpan⟩) o := by
    simpa [ctAddInit, ForInit.toStmt] using h
  simpa using ExecStmt_varDecl_single_outcome_eq (ctx := ctAddCtx)
    (d := ctAddIDecl) (span := ctAddInitStmtSpan) hp h'

/-- Every source `for`-statement outcome, with a normal init at `s2`, is the
reference model loop outcome. -/
theorem ctAddForOutcome_eq_model {s1 s2 : RuntimeState}
    (hinitPure : declareLocalPure? ctAddCtx.exprCtx s1 ctAddIDecl = some (.ok s2))
    (hready2 : CtAddReady s2) {o : Outcome StateControl}
    (h : ExecStmt ctAddCtx s1 ctAddForStmt o) :
    o = ctAddModelLoop s2 := by
  have hinitUnique : ∀ x, ExecStmt ctAddCtx s1 ctAddInit.toStmt x →
      x = .ok (s2, .normal) := by
    intro x hx
    have hx' : ExecStmt ctAddCtx s1 (.varDecl ⟨[ctAddIDecl], ctAddInitStmtSpan⟩) x := by
      simpa [ctAddInit, ForInit.toStmt] using hx
    simpa using ExecStmt_varDecl_single_outcome_eq (ctx := ctAddCtx)
      (d := ctAddIDecl) (span := ctAddInitStmtSpan) hinitPure hx'
  cases h with
  | forSome hinit hmeasure hloop =>
      have hs := hinitUnique _ hinit
      cases hs
      exact ctAddSourceLoop_eq_model hready2 hloop
  | forSomeUB hinit =>
      have hs := hinitUnique _ hinit
      cases hs

/-- At every reachable loop head the reference model loop terminates normally at
a later reachable loop head. -/
theorem ctAddModelLoop_normal {s : RuntimeState} (hready : CtAddReady s) :
    ∃ sL : RuntimeState,
      ctAddModelLoop s = .ok (sL, .normal) ∧ CtAddReady sL := by
  rcases ctAddReadyLoopTotal hready with ⟨sL, hloop, hreadyL⟩
  have hEq := ctAddSourceLoop_eq_model hready hloop
  exact ⟨sL, hEq.symm, hreadyL⟩




/-- A normal return statement outcome is the source return value, for every
derivation. -/
theorem ctAddReturnStmt_outcome_eq {s : RuntimeState} {car : Word .w64}
    (hcarry : s.locals "l0" = some (ctAddIBinding car))
    {o : Outcome StateControl} (h : ExecStmt ctAddCtx s ctAddReturnStmt o) :
    o = .ok (s, .return (some (ctAddReturnValue car))) := by
  have heval := evalExpr?_ctAddCarryCast ctAddCtx.exprCtx s car hcarry
  have hcoerce : RValue.coerceAssign? ctAddCtx.function.returnType
      (.scalar (.word .w32 (wordCast .w32 car))) =
      some (.scalar (.word .w32 (wordCast .w32 car))) := by
    simpa [ctAddCtx] using ctAddReturnValue_coerce car
  have h' : ExecStmt ctAddCtx s (.returnStmt (some ctAddCarryCast) ctAddReturnStmtSpan) o := by
    simpa [ctAddReturnStmt] using h
  have hres := ExecStmt_return_some_outcome_eq (ctx := ctAddCtx) heval hcoerce h'
  simpa [ctAddReturnValue] using hres

/-- The reference model return primitive computes the same return state as the
source return statement. -/
theorem ctAddModelReturn_eq (s : RuntimeState) (car : Word .w64)
    (hcarry : s.locals "l0" = some (ctAddIBinding car)) :
    ctAddModelReturn s = .ok (s, .return (some (ctAddReturnValue car))) := by
  have heval := evalExpr?_ctAddCarryCast ctAddCtx.exprCtx s car hcarry
  have hcoerce : RValue.coerceAssign? ctAddFunction.returnType
      (.scalar (.word .w32 (wordCast .w32 car))) =
      some (.scalar (.word .w32 (wordCast .w32 car))) :=
    ctAddReturnValue_coerce car
  unfold ctAddModelReturn
  simp [Model.Primitive.evalExpr?, Model.Primitive.coerceAssign?, heval, hcoerce,
    ctAddReturnValue]

/-- The whole source function body has exactly the reference shallow function
body outcome, for every source derivation on a successfully bound entry. -/
theorem ctAddSourceFunctionBody_eq_model {inputs : EntryInputs} {s0 : RuntimeState}
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s0)
    {o : Outcome StateControl}
    (hbody : ExecStmt ctAddCtx s0 (.block ctAddBody) o) :
    o = ctAddModelFunctionBody s0 := by
  cases hbody with
  | block hseq =>
      rcases ctAddEntryToReadyLoopHead hbind with ⟨s1, s2, hcarryStmt, hinitStmt, hready2⟩
      have hcarryStateEq : s0.addLocal? "l0" "carry"
          (ctAddIBinding (0 : Word .w64)) = s1 := by
        have h := ctAddCarryStmt_outcome_eq hcarryStmt
        injection h with h1
        injection h1 with hs
        exact hs.symm
      have hinitStateEq : s1.addLocal? "l1" "i"
          (ctAddIBinding (0 : Word .w64)) = s2 := by
        have h := ctAddInitStmt_outcome_eq hinitStmt
        injection h with h1
        injection h1 with hs
        exact hs.symm
      have hinitPure : declareLocalPure? ctAddCtx.exprCtx s1 ctAddIDecl = some (.ok s2) := by
        rw [← hinitStateEq]
        exact ctAddInitPure s1
      have hcarryUnique : ∀ x, ExecStmt ctAddCtx s0 ctAddCarryDeclStmt x →
          x = .ok (s1, .normal) := by
        intro x hx
        have h := ctAddCarryStmt_outcome_eq hx
        rw [← hcarryStateEq]
        exact h
      have hmodelCarry : ctAddModelDecl s0 ctAddCarryDecl = .ok s1 := by
        rw [← hcarryStateEq]
        exact ctAddModelCarryDecl_eq s0
      have hmodelInit : ctAddModelDecl s1 ctAddIDecl = .ok s2 := by
        rw [← hinitStateEq]
        exact ctAddModelInitDecl_eq s1
      rcases ctAddModelLoop_normal hready2 with ⟨sL, hloopModel, hreadyL⟩
      have hforUnique : ∀ x, ExecStmt ctAddCtx s1 ctAddForStmt x →
          x = .ok (sL, .normal) := by
        intro x hx
        have hx' := ctAddForOutcome_eq_model hinitPure hready2 hx
        simpa [hloopModel] using hx'
      have hseq' : ExecSeq ctAddCtx s0
          [ctAddCarryDeclStmt, ctAddForStmt, ctAddReturnStmt] o := by
        simpa [ctAddBody] using hseq
      have hrest1 := ExecSeq_cons_of_stmt_unique hcarryUnique hseq'
      have hrest2 := ExecSeq_cons_of_stmt_unique hforUnique hrest1
      rcases hreadyL with ⟨iwL, cwL, carL, resultL, lhsL, rhsL, hfL⟩
      have hcarryL := hfL.carry
      have hretUnique : ∀ x, ExecStmt ctAddCtx sL ctAddReturnStmt x →
          x = .ok (sL, .return (some (ctAddReturnValue carL))) := by
        intro x hx
        exact ctAddReturnStmt_outcome_eq hcarryL hx
      have ho : o = .ok (sL, .return (some (ctAddReturnValue carL))) :=
        ExecSeq_single_outcome_eq hretUnique hrest2
      have hmodelReturn : ctAddModelReturn sL =
          .ok (sL, .return (some (ctAddReturnValue carL))) :=
        ctAddModelReturn_eq sL carL hcarryL
      have hmodelBody : ctAddModelFunctionBody s0 =
          .ok (sL, .return (some (ctAddReturnValue carL))) := by
        unfold ctAddModelFunctionBody
        simp [hmodelCarry, hmodelInit, hloopModel, hmodelReturn]
      rw [ho, hmodelBody]




/-- On a reachable loop head with a true guard, the reference model body keeps
every non-result external region unchanged. -/
theorem ctAddModelBody_ready_frame {s : RuntimeState} (hready : CtAddReady s)
    (hcond : evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true)) :
    ∃ s1 : RuntimeState,
      ctAddModelBody s = .ok (s1, .normal) ∧
      ∀ p : String, p ≠ "result" → s1.getRegion? p = s.getRegion? p := by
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
  let s1 : RuntimeState := s.addLocal? "l2" "sum" (ctAddSumBinding sumVal)
  have hmodelSum : ctAddModelDecl s ctAddSumDecl = .ok s1 := by
    simpa [s1] using ctAddModelSumDecl_eq s sumVal hsumEval'
  have hready1 : CtAddReady s1 := by
    simpa [s1] using ctAddReadyAddSum hready0 sumVal
  have hsumLocal1 : s1.locals "l2" = some (ctAddSumBinding sumVal) := by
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
  rcases ctAddResultAssignPure? s1 iw1 result1 sumVal hi1 hsumLocal1 hregR1 hwidthR1
      hidxResult hnn1.1 with
    ⟨result', hwidth', hlen', hnull', hassignPure⟩
  let s2 : RuntimeState := s1.setRegion? "result" result'
  have hmodelResult : ctAddModelAssign s1 ctAddResultAtLValue .assign ctAddSumCast =
      .ok s2 := by
    simpa [s2] using ctAddModelAssign_eq_of_assignPure hassignPure
  have hcarry2 : s2.locals "l0" = some (ctAddIBinding car1) := by
    simpa [s2, RuntimeState.setRegion?] using hcarry1
  have hsum2 : s2.locals "l2" = some (ctAddSumBinding sumVal) := by
    simpa [s2, RuntimeState.setRegion?] using hsumLocal1
  have hcarryPure := ctAddCarryAssignPure? s2 car1 sumVal hcarry2 hsum2
  let s3 : RuntimeState := s2.setLocal? "l0" (ctAddIBinding (sumVal >>> 32))
  have hmodelCarry : ctAddModelAssign s2 ctAddCarryTarget .assign ctAddShiftExpr =
      .ok s3 := by
    simpa [s3] using ctAddModelAssign_eq_of_assignPure hcarryPure
  have hmodelBody : ctAddModelBody s = .ok (s3, .normal) := by
    unfold ctAddModelBody
    simp only [hmodelSum]
    simp only [hmodelResult]
    simp only [hmodelCarry]
  refine ⟨s3, hmodelBody, ?_⟩
  intro p hp
  have h1 : s1.getRegion? p = s.getRegion? p := by
    simp [s1, RuntimeState.addLocal?, RuntimeState.getRegion?]
  have h2 : s2.getRegion? p = s1.getRegion? p := by
    simp [s2, RuntimeState.setRegion?, RuntimeState.getRegion?, hp]
  have h3 : s3.getRegion? p = s2.getRegion? p := by
    simp [s3, RuntimeState.setLocal?, RuntimeState.getRegion?]
  rw [h3, h2, h1]

theorem ctAddModelBody_regions_of_normal {s : RuntimeState} (hready : CtAddReady s)
    (hcond : evalLoopCondition? ctAddCtx.exprCtx s (some ctAddCondition) = some (.ok true))
    {s1 : RuntimeState} (h : ctAddModelBody s = .ok (s1, .normal)) :
    ∀ p : String, p ≠ "result" → s1.getRegion? p = s.getRegion? p := by
  rcases ctAddModelBody_ready_frame hready hcond with ⟨s3, h3, hframe⟩
  have hEq : s3 = s1 := by
    rw [h] at h3
    injection h3 with hpair
    injection hpair with hstate
    exact hstate.symm
  subst s3
  exact hframe

theorem ctAddModelStep_regions_of_i {s : RuntimeState} {iw : Word .w64}
    (hi : s.locals "l1" = some (ctAddIBinding iw)) {s' : RuntimeState}
    (h : ctAddModelStep s = .ok s') :
    ∀ p : String, s'.getRegion? p = s.getRegion? p := by
  intro p
  rw [ctAddModelStep_eq s iw hi] at h
  injection h with hs
  subst s'
  simp [RuntimeState.setLocal?, RuntimeState.getRegion?]

/-- The reference model loop preserves every non-result region on all reachable
loop heads, by strong induction on the model measure. -/
theorem ctAddModelLoop_regions {s : RuntimeState} (hready : CtAddReady s) :
    ∃ sL : RuntimeState,
      ctAddModelLoop s = .ok (sL, .normal) ∧ CtAddReady sL ∧
      ∀ p : String, p ≠ "result" → sL.getRegion? p = s.getRegion? p := by
  have hmain : ∀ n : Nat, ∀ s : RuntimeState, ctAddModelMeasure s = n → CtAddReady s →
      ∃ sL : RuntimeState,
        ctAddModelLoop s = .ok (sL, .normal) ∧ CtAddReady sL ∧
        ∀ p : String, p ≠ "result" → sL.getRegion? p = s.getRegion? p := by
    intro n
    refine Nat.strongRecOn n ?_
    intro n ih s hmn hready
    rcases ctAddReadyConditionTotal hready with ⟨b, hcond⟩
    cases b with
    | false =>
        have hmcFalse := (ctAddModelCondition_ready_false hready).mpr hcond
        refine ⟨s, ?_, hready, ?_⟩
        · rw [ctAddModelLoop_cond_false s hmcFalse]
        · intro p _hp
          rfl
    | true =>
        rcases ctAddReadyBodyProgress hready hcond with ⟨s1, hbodySrc, hready1⟩
        have hbodyModel : ctAddModelBody s = .ok (s1, .normal) :=
          (ctAddSourceBody_eq_model hready hcond hbodySrc).symm
        have hbodyFrame := ctAddModelBody_regions_of_normal hready hcond hbodyModel
        rcases ctAddReadyStepProgress hready1 with ⟨s2, hstepSrc, hready2⟩
        rcases ctAddSourceStep_eq_model_normal hready1 hstepSrc with ⟨hmodelStep, _⟩
        rcases hready1 with ⟨iw1, cw1, car1, result1, lhs1, rhs1, hf1⟩
        rcases hf1.loopInv with ⟨hi1, _hc1, _hiname1, _hcname1⟩
        have hstepFrame := ctAddModelStep_regions_of_i hi1 hmodelStep
        have hiter : ctAddModelLoopIter s = .ok (s2, .normal) := by
          simp [ctAddModelLoopIter, hbodyModel, hmodelStep]
        have hmc := (ctAddModelCondition_ready_true hready).mpr hcond
        have hdec := ctAddModelMeasureDecrease s s2 .normal hmc hiter (Or.inl rfl)
        have hlt : ctAddModelMeasure s2 < n := by
          rw [← hmn]
          exact hdec
        rcases ih (ctAddModelMeasure s2) hlt s2 rfl hready2 with
          ⟨sL, hloop2, hreadyL, hframe2⟩
        refine ⟨sL, ?_, hreadyL, ?_⟩
        · rw [ctAddModelLoop_cond_true_normal s s2 hmc hiter, hloop2]
        · intro p hp
          rw [hframe2 p hp, hstepFrame p, hbodyFrame p hp]
  exact hmain (ctAddModelMeasure s) s rfl hready

/-- The reference shallow function body always ends with a valued return on a
successfully bound entry. -/
theorem ctAddModelFunctionBody_return {inputs : EntryInputs} {s0 : RuntimeState}
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s0) :
    ∃ sL : RuntimeState, ∃ carL : Word .w64,
      ctAddModelFunctionBody s0 =
        .ok (sL, .return (some (ctAddReturnValue carL))) ∧
      ∀ p : String, p ≠ "result" → sL.getRegion? p = s0.getRegion? p := by
  rcases ctAddEntryToReadyLoopHead hbind with ⟨s1, s2, hcarryStmt, hinitStmt, hready2⟩
  have hcarryStateEq : s0.addLocal? "l0" "carry"
      (ctAddIBinding (0 : Word .w64)) = s1 := by
    have h := ctAddCarryStmt_outcome_eq hcarryStmt
    injection h with h1
    injection h1 with hs
    exact hs.symm
  have hinitStateEq : s1.addLocal? "l1" "i"
      (ctAddIBinding (0 : Word .w64)) = s2 := by
    have h := ctAddInitStmt_outcome_eq hinitStmt
    injection h with h1
    injection h1 with hs
    exact hs.symm
  have hmodelCarry : ctAddModelDecl s0 ctAddCarryDecl = .ok s1 := by
    rw [← hcarryStateEq]
    exact ctAddModelCarryDecl_eq s0
  have hmodelInit : ctAddModelDecl s1 ctAddIDecl = .ok s2 := by
    rw [← hinitStateEq]
    exact ctAddModelInitDecl_eq s1
  have hcarryRegions : ∀ p : String, s1.getRegion? p = s0.getRegion? p := by
    intro p
    rw [← hcarryStateEq]
    simp [RuntimeState.addLocal?, RuntimeState.getRegion?]
  have hinitRegions : ∀ p : String, s2.getRegion? p = s1.getRegion? p := by
    intro p
    rw [← hinitStateEq]
    simp [RuntimeState.addLocal?, RuntimeState.getRegion?]
  rcases ctAddModelLoop_regions hready2 with ⟨sL, hloopModel, hreadyL, hloopFrame⟩
  rcases hreadyL with ⟨iwL, cwL, carL, resultL, lhsL, rhsL, hfL⟩
  have hcarryL := hfL.carry
  have hmodelReturn := ctAddModelReturn_eq sL carL hcarryL
  have hreturn : ctAddModelFunctionBody s0 =
      .ok (sL, .return (some (ctAddReturnValue carL))) := by
    unfold ctAddModelFunctionBody
    simp [hmodelCarry, hmodelInit, hloopModel, hmodelReturn]
  refine ⟨sL, carL, hreturn, ?_⟩
  intro p hp
  rw [hloopFrame p hp, hinitRegions p, hcarryRegions p]

/-- Any source entry-outcome derivation on a successfully bound entry is the
reference model execution. -/
theorem ctAddSourceEntryOutcomeAt_eq_model {inputs : EntryInputs} {s0 : RuntimeState}
    (_hWF : EntryWellFormed ctAddProgram ctAddContracts ctAddFunction ctAddContract inputs)
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s0)
    {o : Outcome Model.EntryResult}
    (h : Source.EntryOutcomeAt ctAddProgram ctAddContracts ctAddFunction ctAddContract inputs o) :
    o = ctAddModel.execEntry inputs := by
  cases h with
  | ok hWF' hbind' hbody hfinish =>
      rename_i initial final control value
      have hinit : initial = s0 := by
        have h' := hbind'
        rw [hbind] at h'
        exact (Option.some.inj h').symm
      subst initial
      have hbodyEq := ctAddSourceFunctionBody_eq_model hbind hbody
      have hbodyModel : ctAddModelFunctionBody s0 = .ok (final, control) := hbodyEq.symm
      have hmodel : ctAddModel.execEntry inputs =
          .ok { value := value, regions := final.regions } := by
        change Reference.referenceExecEntry ctAddContract ctAddFunction
          ctAddModelFunctionBody inputs = _
        unfold Reference.referenceExecEntry
        rw [hbind]
        dsimp only
        rw [hbodyModel]
        simp [hfinish]
      rw [hmodel]
  | ub hExec =>
      exfalso
      cases hExec with
      | run hWF' hbind' hbody hfinish hfin =>
          have h' := hbind'
          rw [hbind] at h'
          cases h'
          have hbodyEq := ctAddSourceFunctionBody_eq_model hbind hbody
          rcases ctAddModelFunctionBody_return hbind with ⟨sL, carL, hreturn, _hframe⟩
          rw [hbodyEq, hreturn] at hfinish
          rw [ctAddFinishReturn sL carL] at hfinish
          cases hfinish

/-- The source entry outcome for the resolved entry is the reference model
execution. -/
theorem ctAddSourceEntryOutcome_iff_model {inputs : EntryInputs} {s0 : RuntimeState}
    (hWF : EntryWellFormed ctAddProgram ctAddContracts ctAddFunction ctAddContract inputs)
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s0)
    (o : Outcome Model.EntryResult) :
    Source.EntryOutcome ctAddProgram ctAddContracts ctAddContract inputs o ↔
      o = ctAddModel.execEntry inputs := by
  have hfind : ctAddProgram.findFunction? ctAddProgram.entryFunction = some ctAddFunction := by
    rw [hWF.hentry]
    exact hWF.hfn
  rw [Source.entryOutcome_iff_entryOutcomeAt_of_find (program := ctAddProgram)
    (contracts := ctAddContracts) (entryContract := ctAddContract) (inputs := inputs)
    (o := o) (entry := ctAddFunction) hfind]
  constructor
  · intro h
    exact ctAddSourceEntryOutcomeAt_eq_model hWF hbind h
  · intro ho
    rcases ctAddSourceExecEntry hWF hbind with ⟨sL, car, hreadyL, hcarryL, hExec, hAt0⟩
    have h0 := ctAddSourceEntryOutcomeAt_eq_model hWF hbind hAt0
    rw [ho]
    rw [← h0]
    exact hAt0




/-- The `ct_add` contract has exactly two read-only regions: `lhs` and `rhs`. -/
theorem ctAddRegionAccessIsReadOnly_iff (p : String) :
    Contract.regionAccessIsReadOnly ctAddContract p ↔ p = "lhs" ∨ p = "rhs" := by
  unfold Contract.regionAccessIsReadOnly
  by_cases hr : p = "result"
  · subst p
    simp [ctAddContract, Contract.findRegion?, ctAddRegion, AccessMode.isReadOnly]
  · by_cases hl : p = "lhs"
    · subst p
      simp [ctAddContract, Contract.findRegion?, ctAddRegion, AccessMode.isReadOnly]
    · by_cases hh : p = "rhs"
      · subst p
        simp [ctAddContract, Contract.findRegion?, ctAddRegion, AccessMode.isReadOnly]
      · have hr' : "result" ≠ p := by intro h; exact hr h.symm
        have hl' : "lhs" ≠ p := by intro h; exact hl h.symm
        have hh' : "rhs" ≠ p := by intro h; exact hh h.symm
        have hfind : ctAddContract.findRegion? p = none := by
          simp [ctAddContract, Contract.findRegion?, ctAddRegion, hr', hl', hh']
        simp [hfind, hl, hh]

/-- On a normal reference-model entry result, every non-result region is the
bound initial region. -/
theorem ctAddModelExecEntry_regions {inputs : EntryInputs} {s0 : RuntimeState}
    {r : Model.EntryResult}
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s0)
    (hmodel : ctAddModel.execEntry inputs = .ok r) :
    ∀ p : String, p ≠ "result" → r.regions p = s0.getRegion? p := by
  rcases ctAddModelFunctionBody_return hbind with ⟨sL, carL, hreturn, hframe⟩
  have hmodelResult : ctAddModel.execEntry inputs =
      .ok { value := some (ctAddReturnValue carL), regions := sL.regions } := by
    change Reference.referenceExecEntry ctAddContract ctAddFunction
      ctAddModelFunctionBody inputs = _
    unfold Reference.referenceExecEntry
    rw [hbind]
    dsimp only
    rw [hreturn]
    simp [ctAddFinishReturn sL carL]
  rw [hmodelResult] at hmodel
  cases hmodel
  intro p hp
  exact hframe p hp

/-- In particular, all contract read-only regions are framed by the reference
model. -/
theorem ctAddModelExecEntry_readonly_frame {inputs : EntryInputs} {s0 : RuntimeState}
    {r : Model.EntryResult}
    (hbind : bindEntry? ctAddContract ctAddFunction inputs = some s0)
    (hmodel : ctAddModel.execEntry inputs = .ok r)
    {p : String} (hro : Contract.regionAccessIsReadOnly ctAddContract p) :
    r.regions p = s0.getRegion? p := by
  rcases (ctAddRegionAccessIsReadOnly_iff p).mp hro with hp | hp
  · subst p
    exact ctAddModelExecEntry_regions hbind hmodel "lhs" (by decide)
  · subst p
    exact ctAddModelExecEntry_regions hbind hmodel "rhs" (by decide)

theorem ctAddTranslationValidForEntry :
    Translation.ValidForEntry ctAddProgram ctAddContracts ctAddFunction ctAddContract ctAddModel := by
  refine
    { entryName := rfl
      modelEntry := rfl
      modelContracts := rfl
      modelEntryContract := rfl
      closure := rfl
      behavior := ?_
      frame := ?_ }
  · intro inputs initial o hWF hbind
    have hsource := ctAddSourceEntryOutcome_iff_model (s0 := initial) hWF hbind o
    constructor
    · intro hmodel
      exact hsource.mpr hmodel.symm
    · intro hs
      exact (hsource.mp hs).symm
  · intro inputs initial r _hWF hbind hmodelEq p hread
    exact ctAddModelExecEntry_readonly_frame (p := p) hbind hmodelEq hread

theorem ctAddTranslationValid :
    Translation.Valid ctAddProgram ctAddContracts ctAddContract ctAddModel :=
  ⟨ctAddFunction, rfl, ctAddTranslationValidForEntry⟩



/-- The canonical translation-validity theorem, stated directly for the
trusted frontend program and entry contract imported from
`NexusLift.Ast.CtAdd`.  The proof-view definitions are definitionally equal to
the artifact. -/
theorem ctAddCanonicalFunctions :
    NexusLift.Ast.«neforce::inner::ct_add».program.functions = [ctAddFunction] := by
  rfl

theorem ctAddCanonicalFunctionFind :
    NexusLift.Ast.«neforce::inner::ct_add».program.findFunction?
      NexusLift.Ast.«neforce::inner::ct_add».program.entryFunction =
      some ctAddFunction := by
  rfl

theorem ctAddCanonicalTranslationValidForEntry :
    Translation.ValidForEntry
      NexusLift.Ast.«neforce::inner::ct_add».program
      ctAddContracts ctAddFunction
      NexusLift.Ast.«neforce::inner::ct_add».entryContract
      ctAddModel :=
  ctAddTranslationValidForEntry

theorem ctAddCanonicalTranslationValid :
    Translation.Valid
      NexusLift.Ast.«neforce::inner::ct_add».program
      ctAddContracts
      NexusLift.Ast.«neforce::inner::ct_add».entryContract
      ctAddModel := by
  exact ctAddTranslationValid

theorem ctAddCanonicalEntryTotal :
    Source.EntryTotal
      NexusLift.Ast.«neforce::inner::ct_add».program
      ctAddContracts ctAddFunction
      NexusLift.Ast.«neforce::inner::ct_add».entryContract :=
  Translation.ValidForEntry.entryTotal ctAddCanonicalTranslationValidForEntry

theorem ctAddCanonicalEntryFunctional :
    Source.EntryFunctional
      NexusLift.Ast.«neforce::inner::ct_add».program
      ctAddContracts ctAddFunction
      NexusLift.Ast.«neforce::inner::ct_add».entryContract :=
  Translation.ValidForEntry.entryFunctional ctAddCanonicalTranslationValidForEntry

theorem ctAddCanonicalEntryComplete :
    Source.EntryComplete
      NexusLift.Ast.«neforce::inner::ct_add».program
      ctAddContracts ctAddFunction
      NexusLift.Ast.«neforce::inner::ct_add».entryContract :=
  ⟨ctAddCanonicalEntryTotal, ctAddCanonicalEntryFunctional⟩

end NexusLift.P1.Canon
