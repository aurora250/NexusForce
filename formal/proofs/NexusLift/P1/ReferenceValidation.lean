import NexusLift.P1.ReferenceModel
import NexusLift.P1.SourceBridge
import NexusLift.P1.Translation

/-!
# M3-2 complete `Translation.Valid` proof for the loop-free `ref_flag` fixture

This module proves, for every input satisfying `EntryWellFormed` and successful
`bindEntry?`, that the trusted source `EntryOutcomeAt` relation has exactly one
outcome and that the reference shallow model `refFlagModel` returns that same
outcome.

Covered behavior:

* normal branch (`flag = true`): returns `1U`, with final external regions equal
  to the bound state's regions;
* missing-return UB branch (`flag = false`): source and model both produce `.ub`;
* the read-only region frame for normal results;
* source totality and functionality for the fixture (`Source.EntryTotal`,
  `Source.EntryFunctional`, `Source.EntryComplete`);
* no loops and no calls.  The model body uses only binding/condition/expression/
  finish primitives and generated control flow, not `ExecStmt` or `ExecLoop`.

This is a reference fixture and model, not a frontend-generated artifact and not
an official L2 proof.  `Translation.Valid` still has no static-WF/input-existence
field (the M3-1 approved shape); the M3-5 gate must check the fixture's static
well-formedness and acceptance domain.  The `Model.Primitive` boundary is not
type-enforced, so the gate must also check that the model does not call the
whole statement/loop/call/entry relations.
-/

namespace NexusLift.P1.Reference

def refFlagBinding (b : Bool) : LocalBinding :=
  { type := .scalar .bool, value := .scalar (.bool b), isConst := false,
    isParameter := true }

def refFlagNormalValue : RValue := .scalar (.word .w32 (BitVec.ofNat 32 1))

theorem RValue.hasType_bool_scalar {v : RValue}
    (h : v.hasType (.scalar .bool) = true) :
    ∃ b : Bool, v = .scalar (.bool b) := by
  cases v with
  | scalar sv =>
      cases sv with
      | bool b => exact ⟨b, rfl⟩
      | word w a =>
          cases w <;> simp [RValue.hasType, ScalarValue.type, WordWidth.toScalarType] at h
  | void => simp [RValue.hasType] at h
  | array a arr => simp [RValue.hasType] at h
  | struct s fields => simp [RValue.hasType] at h

theorem refFlag_byValueParams :
    refFlagFunction.byValueParams = [refFlagParam] := by
  rfl

theorem refFlag_bind_flag {inputs : EntryInputs} {s : RuntimeState}
    (h : bindEntry? refFlagContract refFlagFunction inputs = some s) :
    ∃ b : Bool, s.locals "ref.flag" = some (refFlagBinding b) ∧
      s.localNames "flag" = some "ref.flag" := by
  rcases bindEntry?_locals_of_singleton_byValue refFlagContract refFlagFunction
      inputs s refFlagParam refFlag_byValueParams h with
    ⟨value, hvalue, htype, hlocals, hnames⟩
  rcases RValue.hasType_bool_scalar htype with ⟨b, rfl⟩
  refine ⟨b, ?_, hnames⟩
  simpa [refFlagBinding, refFlagParam] using hlocals

theorem refFlag_evalCondition {s : RuntimeState} {b : Bool}
    (hflag : s.locals "ref.flag" = some (refFlagBinding b)) :
    evalCondition? refFlagCtx.exprCtx s refCondition = some (.ok b) := by
  simp [refCondition, refFlagCtx, refFlagProgram, evalCondition?, evalExpr?, evalName?,
    RuntimeState.getLocal?, hflag, refFlagBinding, RValue.hasType, RValue.toScalar?]

theorem refFlagLiteral_eval (s : RuntimeState) :
    evalExpr? refFlagCtx.exprCtx s refReturnExpr = some (.ok refFlagNormalValue) := by
  rfl

theorem refFlagCoerce' :
    RValue.coerceAssign? (.scalar .uint32) refFlagNormalValue =
      some refFlagNormalValue := by
  simp [refFlagNormalValue, RValue.coerceAssign?, ScalarValue.cast, wordCast]

theorem refFlagFinishTrue (s : RuntimeState) :
    finishCall? refFlagFunction.returnType
      (.ok (s, .return (some refFlagNormalValue))) =
        some (.ok (some refFlagNormalValue)) := by
  simp [finishCall?, refFlagFunction, refFlagCoerce']

theorem refFlagFinishFalse (s : RuntimeState) :
    finishCall? refFlagFunction.returnType (.ok (s, .normal)) = some .ub := by
  simp [finishCall?, refFlagFunction]

theorem refFlagThenSeq_cases {s : RuntimeState} {o : Outcome StateControl}
    (h : ExecSeq refFlagCtx s refThenBlock.statements o) :
    o = .ok (s, .return (some refFlagNormalValue)) := by
  change ExecSeq refFlagCtx s [Stmt.returnStmt (some refReturnExpr) refFlagSpan] o at h
  cases h with
  | consReturn hret =>
      cases hret with
      | returnValueOk heval hcoerce =>
          have hval := refFlagLiteral_eval s
          rw [hval] at heval
          injection heval with h1
          injection h1 with h2
          subst h2
          have hcoerce' : RValue.coerceAssign? refFlagCtx.function.returnType
              refFlagNormalValue = some refFlagNormalValue := by
            simpa [refFlagCtx, refFlagFunction] using refFlagCoerce'
          rw [hcoerce'] at hcoerce
          cases hcoerce
          rfl
  | consNormal hret _ => cases hret
  | consContinue hret => cases hret
  | consBreak hret => cases hret
  | consUB hret =>
      cases hret with
      | returnValueUB h => simp [refFlagLiteral_eval s] at h

theorem refFlagIfExecCases {s : RuntimeState} {b : Bool} {o : Outcome StateControl}
    (hcond : evalCondition? refFlagCtx.exprCtx s refCondition = some (.ok b))
    (h : ExecStmt refFlagCtx s refIfStmt o) :
    (b = true ∧ o = .ok (s, .return (some refFlagNormalValue))) ∨
      (b = false ∧ o = .ok (s, .normal)) := by
  cases h with
  | ifTrue hcond' hthen =>
      left
      have hb : b = true := by
        rw [hcond] at hcond'
        injection hcond' with h1
        injection h1 with h2
      exact ⟨hb, refFlagThenSeq_cases hthen⟩
  | ifFalseNone hcond' =>
      right
      have hb : b = false := by
        rw [hcond] at hcond'
        injection hcond' with h1
        injection h1 with h2
      exact ⟨hb, rfl⟩
  | ifUB hcond' =>
      rw [hcond] at hcond'
      cases hcond'

def refFlagBodyOutcome (s : RuntimeState) (b : Bool) : Outcome StateControl :=
  if b then .ok (s, .return (some refFlagNormalValue)) else .ok (s, .normal)

theorem refFlagBodyExec_eq {s : RuntimeState} {b : Bool} {o : Outcome StateControl}
    (hcond : evalCondition? refFlagCtx.exprCtx s refCondition = some (.ok b))
    (h : ExecStmt refFlagCtx s (.block refFlagBody) o) :
    o = refFlagBodyOutcome s b := by
  cases h with
  | block hseq =>
      change ExecSeq refFlagCtx s [refIfStmt] o at hseq
      cases hseq with
      | consNormal hif hrest =>
          rcases refFlagIfExecCases hcond hif with ⟨hb, ho⟩ | ⟨hb, ho⟩
          · cases ho
          · cases hrest
            rw [ho]
            simp [refFlagBodyOutcome, hb]
      | consReturn hif =>
          rcases refFlagIfExecCases hcond hif with ⟨hb, ho⟩ | ⟨hb, ho⟩
          · rw [ho]
            simp [refFlagBodyOutcome, hb]
          · cases ho
      | consContinue hif =>
          rcases refFlagIfExecCases hcond hif with ⟨hb, ho⟩ | ⟨hb, ho⟩ <;> cases ho
      | consBreak hif =>
          rcases refFlagIfExecCases hcond hif with ⟨hb, ho⟩ | ⟨hb, ho⟩ <;> cases ho
      | consUB hif =>
          rcases refFlagIfExecCases hcond hif with ⟨hb, ho⟩ | ⟨hb, ho⟩ <;> cases ho

theorem refFlagShallowBody_eq {s : RuntimeState} {b : Bool}
    (hcond : evalCondition? refFlagCtx.exprCtx s refCondition = some (.ok b)) :
    refFlagShallowBody s = refFlagBodyOutcome s b := by
  unfold refFlagShallowBody
  rw [hcond]
  cases b
  · simp [refFlagBodyOutcome]
  · simp [refFlagBodyOutcome, refFlagFunction, refFlagLiteral_eval s, refFlagCoerce']



def refFlagEntryOutcome (s : RuntimeState) (b : Bool) : Outcome Model.EntryResult :=
  if b then .ok { value := some refFlagNormalValue, regions := s.regions } else .ub

theorem refFlagModelExecEntry_eq {inputs : EntryInputs} {s : RuntimeState} {b : Bool}
    (hbind : bindEntry? refFlagContract refFlagFunction inputs = some s)
    (hflag : s.locals "ref.flag" = some (refFlagBinding b)) :
    refFlagModel.execEntry inputs = refFlagEntryOutcome s b := by
  have hcond := refFlag_evalCondition hflag
  change referenceExecEntry refFlagContract refFlagFunction refFlagShallowBody inputs = _
  unfold referenceExecEntry
  rw [hbind]
  dsimp only
  rw [refFlagShallowBody_eq hcond]
  cases b
  · simp [refFlagEntryOutcome, refFlagBodyOutcome, refFlagFinishFalse]
  · simp [refFlagEntryOutcome, refFlagBodyOutcome, refFlagFinishTrue]



theorem refFlagReturnExec (s : RuntimeState) :
    ExecStmt refFlagCtx s (.returnStmt (some refReturnExpr) refFlagSpan)
      (.ok (s, .return (some refFlagNormalValue))) := by
  apply ExecStmt.returnValueOk
  · exact refFlagLiteral_eval s
  · simpa [refFlagCtx, refFlagFunction] using refFlagCoerce'

theorem refFlagIfExecTrue (s : RuntimeState)
    (hcond : evalCondition? refFlagCtx.exprCtx s refCondition = some (.ok true)) :
    ExecStmt refFlagCtx s refIfStmt
      (.ok (s, .return (some refFlagNormalValue))) := by
  apply ExecStmt.ifTrue hcond
  change ExecSeq refFlagCtx s [Stmt.returnStmt (some refReturnExpr) refFlagSpan] _
  apply ExecSeq.consReturn
  exact refFlagReturnExec s

theorem refFlagIfExecFalse (s : RuntimeState)
    (hcond : evalCondition? refFlagCtx.exprCtx s refCondition = some (.ok false)) :
    ExecStmt refFlagCtx s refIfStmt (.ok (s, .normal)) :=
  ExecStmt.ifFalseNone hcond

theorem refFlagBodyExecTrue (s : RuntimeState)
    (hcond : evalCondition? refFlagCtx.exprCtx s refCondition = some (.ok true)) :
    ExecStmt refFlagCtx s (.block refFlagBody)
      (.ok (s, .return (some refFlagNormalValue))) := by
  apply ExecStmt.block
  change ExecSeq refFlagCtx s [refIfStmt] _
  apply ExecSeq.consReturn
  exact refFlagIfExecTrue s hcond

theorem refFlagBodyExecFalse (s : RuntimeState)
    (hcond : evalCondition? refFlagCtx.exprCtx s refCondition = some (.ok false)) :
    ExecStmt refFlagCtx s (.block refFlagBody) (.ok (s, .normal)) := by
  apply ExecStmt.block
  change ExecSeq refFlagCtx s [refIfStmt] _
  apply ExecSeq.consNormal
  · exact refFlagIfExecFalse s hcond
  · exact ExecSeq.nil

theorem refFlagSourceAt_true_iff {inputs : EntryInputs} {s : RuntimeState}
    (hWF : EntryWellFormed refFlagProgram refFlagContracts refFlagFunction refFlagContract inputs)
    (hbind : bindEntry? refFlagContract refFlagFunction inputs = some s)
    (hflag : s.locals "ref.flag" = some (refFlagBinding true))
    (o : Outcome Model.EntryResult) :
    Source.EntryOutcomeAt refFlagProgram refFlagContracts refFlagFunction refFlagContract inputs o ↔
      o = refFlagEntryOutcome s true := by
  have hcond := refFlag_evalCondition hflag
  constructor
  · intro h
    cases h with
    | ok _hWF hbind' hbody hfinish =>
        rename_i initial final control value
        have hinit : initial = s := by
          have h' := hbind'
          rw [hbind] at h'
          exact (Option.some.inj h').symm
        subst initial
        have hbodyEq := refFlagBodyExec_eq hcond hbody
        have hbodyOut : (Outcome.ok (final, control) : Outcome StateControl) =
            Outcome.ok (s, .return (some refFlagNormalValue)) := by
          simpa [refFlagBodyOutcome] using hbodyEq
        injection hbodyOut with hpair
        cases hpair
        have hvalue : value = some refFlagNormalValue := by
          rw [refFlagFinishTrue s] at hfinish
          cases hfinish
          rfl
        subst value
        simp [refFlagEntryOutcome]
    | ub hExec =>
        cases hExec with
        | run _hWF hbind' hbody hfinish _hfin =>
            rename_i state bodyOutcome
            have hstate : state = s := by
              have h' := hbind'
              rw [hbind] at h'
              exact (Option.some.inj h').symm
            subst state
            have hbodyOut : bodyOutcome = .ok (s, .return (some refFlagNormalValue)) := by
              have hbodyEq := refFlagBodyExec_eq hcond hbody
              simpa [refFlagBodyOutcome] using hbodyEq
            rw [hbodyOut] at hfinish
            rw [refFlagFinishTrue s] at hfinish
            cases hfinish
  · intro h
    have ho : o = .ok { value := some refFlagNormalValue, regions := s.regions } := by
      simpa [refFlagEntryOutcome] using h
    rw [ho]
    exact Source.EntryOutcomeAt.ok hWF hbind (refFlagBodyExecTrue s hcond) (refFlagFinishTrue s)

theorem refFlagSourceAt_false_iff {inputs : EntryInputs} {s : RuntimeState}
    (hWF : EntryWellFormed refFlagProgram refFlagContracts refFlagFunction refFlagContract inputs)
    (hbind : bindEntry? refFlagContract refFlagFunction inputs = some s)
    (hflag : s.locals "ref.flag" = some (refFlagBinding false))
    (o : Outcome Model.EntryResult) :
    Source.EntryOutcomeAt refFlagProgram refFlagContracts refFlagFunction refFlagContract inputs o ↔
      o = .ub := by
  have hcond := refFlag_evalCondition hflag
  constructor
  · intro h
    cases h with
    | ok _hWF hbind' hbody hfinish =>
        rename_i initial final control value
        have hinit : initial = s := by
          have h' := hbind'
          rw [hbind] at h'
          exact (Option.some.inj h').symm
        subst initial
        have hbodyEq := refFlagBodyExec_eq hcond hbody
        have hbodyOut : (Outcome.ok (final, control) : Outcome StateControl) =
            Outcome.ok (s, .normal) := by
          simpa [refFlagBodyOutcome] using hbodyEq
        injection hbodyOut with hpair
        cases hpair
        rw [refFlagFinishFalse s] at hfinish
        cases hfinish
    | ub _hExec => rfl
  · intro h
    rw [h]
    apply Source.EntryOutcomeAt.ub
    refine ExecEntry.run (state := s) (bodyOutcome := .ok (s, .normal)) ?_ ?_ ?_ ?_ ?_
    · exact hWF
    · exact hbind
    · exact refFlagBodyExecFalse s hcond
    · exact refFlagFinishFalse s
    · trivial



theorem refFlagSourceOutcome_iff {inputs : EntryInputs} {s : RuntimeState} {b : Bool}
    (hWF : EntryWellFormed refFlagProgram refFlagContracts refFlagFunction refFlagContract inputs)
    (hbind : bindEntry? refFlagContract refFlagFunction inputs = some s)
    (hflag : s.locals "ref.flag" = some (refFlagBinding b))
    (o : Outcome Model.EntryResult) :
    Source.EntryOutcome refFlagProgram refFlagContracts refFlagContract inputs o ↔
      o = refFlagEntryOutcome s b := by
  have hfind : refFlagProgram.findFunction? refFlagProgram.entryFunction = some refFlagFunction := by
    rw [hWF.hentry]
    exact hWF.hfn
  rw [Source.entryOutcome_iff_entryOutcomeAt_of_find (program := refFlagProgram)
    (contracts := refFlagContracts) (entryContract := refFlagContract) (inputs := inputs)
    (o := o) (entry := refFlagFunction) hfind]
  cases b
  · exact refFlagSourceAt_false_iff hWF hbind hflag o
  · exact refFlagSourceAt_true_iff hWF hbind hflag o

theorem refFlagEntryTotal :
    Source.EntryTotal refFlagProgram refFlagContracts refFlagFunction refFlagContract := by
  intro inputs initial hWF hbind
  rcases refFlag_bind_flag hbind with ⟨b, hflag, _⟩
  cases b
  · exact ⟨.ub, (refFlagSourceAt_false_iff hWF hbind hflag .ub).mpr rfl⟩
  · exact ⟨refFlagEntryOutcome initial true,
      (refFlagSourceAt_true_iff hWF hbind hflag _).mpr rfl⟩

theorem refFlagEntryFunctional :
    Source.EntryFunctional refFlagProgram refFlagContracts refFlagFunction refFlagContract := by
  intro inputs initial hWF hbind o₁ o₂ h₁ h₂
  rcases refFlag_bind_flag hbind with ⟨b, hflag, _⟩
  cases b
  · have h₁' := (refFlagSourceAt_false_iff hWF hbind hflag o₁).mp h₁
    have h₂' := (refFlagSourceAt_false_iff hWF hbind hflag o₂).mp h₂
    exact h₁'.trans h₂'.symm
  · have h₁' := (refFlagSourceAt_true_iff hWF hbind hflag o₁).mp h₁
    have h₂' := (refFlagSourceAt_true_iff hWF hbind hflag o₂).mp h₂
    exact h₁'.trans h₂'.symm

theorem refFlagEntryComplete :
    Source.EntryComplete refFlagProgram refFlagContracts refFlagFunction refFlagContract :=
  ⟨refFlagEntryTotal, refFlagEntryFunctional⟩

theorem refFlagTranslationValid :
    Translation.Valid refFlagProgram refFlagContracts refFlagContract refFlagModel := by
  refine ⟨refFlagFunction, ?_, ?_⟩
  · rfl
  · refine
      { entryName := rfl
        modelEntry := rfl
        modelContracts := rfl
        modelEntryContract := rfl
        closure := rfl
        behavior := ?_
        frame := ?_ }
    · intro inputs initial o hWF hbind
      rcases refFlag_bind_flag hbind with ⟨b, hflag, _⟩
      have hmodel := refFlagModelExecEntry_eq hbind hflag
      have hsource := refFlagSourceOutcome_iff hWF hbind hflag o
      constructor
      · intro hmodelEq
        exact hsource.mpr (hmodelEq.symm.trans hmodel)
      · intro hsourceOut
        exact hmodel.trans (hsource.mp hsourceOut).symm
    · intro inputs initial r hWF hbind hmodelEq _hread p
      rcases refFlag_bind_flag hbind with ⟨b, hflag, _⟩
      have hmodel := refFlagModelExecEntry_eq hbind hflag
      cases b
      · have hmodelUb : refFlagModel.execEntry inputs = .ub := by
          simpa [refFlagEntryOutcome] using hmodel
        rw [hmodelUb] at hmodelEq
        cases hmodelEq
      · have hmodelOk : refFlagModel.execEntry inputs =
            .ok { value := some refFlagNormalValue, regions := initial.regions } := by
          simpa [refFlagEntryOutcome] using hmodel
        rw [hmodelOk] at hmodelEq
        cases hmodelEq
        simp [RuntimeState.getRegion?]


/-! ## Non-vacuity witness for the reference fixture

Both branches have a concrete input that satisfies `EntryWellFormed` and
successful runtime binding: `refFlagInputs true` (normal return) and
`refFlagInputs false` (missing-return UB).  This does not add an input-existence
field to `Translation.Valid`; the M3-5 gate must still check its own acceptance
domain.
-/

def refFlagRegion : RegionValue :=
  ⟨.w32, ⟨1, fun _ => 0, false⟩⟩

def refFlagInputs (b : Bool) : EntryInputs :=
  { values := fun id =>
      if id = "ref.flag" then some (.scalar (.bool b)) else none,
    regions := fun name =>
      if name = "p" then some refFlagRegion else none }

theorem refFlagPointerParamNames : refFlagFunction.pointerParamNames = ["p"] := by
  rfl

theorem refFlagEntryStructure : EntryStructuralPrecondition refFlagFunction refFlagContract := by
  constructor
  · rw [refFlagPointerParamNames]
    unfold Contract.regionsComplete
    constructor
    · intro p hp
      simp at hp
      subst p
      decide
    · intro r hr
      simp [refFlagContract] at hr
      subst r
      simp [refRegionSpec]
  · constructor
    · rw [refFlagPointerParamNames]
      unfold Contract.aliasComplete
      intro p hp q hq hne
      simp at hp hq
      subst p; subst q
      exact (hne rfl).elim
    · unfold Contract.aliasPairsWellFormed
      intro a ha
      simp [refFlagContract] at ha

theorem refFlagFunctionLoopIds : refFlagFunction.loopIds = [] := by
  simp [Function.loopIds, Stmt.loopIds, List.flatMap, refFlagFunction, refFlagBody,
    refIfStmt, refThenBlock]

theorem refFlagLoopScope :
    Stmt.loopScopeWF refFlagContract refFlagFunction.numericParamNames []
      (.block refFlagFunction.body) = true := by
  rfl

theorem refFlagFunctionLoopWF : FunctionLoopWF refFlagContracts refFlagFunction := by
  unfold FunctionLoopWF
  rw [show refFlagContracts refFlagFunction.qualifiedName = some refFlagContract by rfl]
  dsimp only
  rw [refFlagFunctionLoopIds]
  refine ⟨?_, ?_, ?_, ?_⟩
  · simp [Contract.loopsComplete, Contract.loopsFor, refFlagContract]
  · simp [Contract.measureNamesInScope, refFlagContract]
  · simp
  · exact refFlagLoopScope

theorem refFlagProgramStaticWF : ProgramStaticWF refFlagProgram refFlagContracts := by
  constructor
  · intro f hf
    simp [refFlagProgram] at hf
    subst f
    exact refFlagFunctionLoopWF
  · refine ⟨fun _ => 0, ?_⟩
    intro f hf
    simp [refFlagProgram] at hf
    subst f
    rfl

theorem refFlagEntryInputsWF (b : Bool) :
    entryInputsWF refFlagProgram refFlagFunction (refFlagInputs b) = true := by
  simp [entryInputsWF, refFlagFunction, refFlagParam, refPointerParam, refFlagInputs,
    paramInputWF, Parameter.isPointer, RValue.hasType, ScalarValue.type]

theorem refFlagEntryWellFormed (b : Bool) :
    EntryWellFormed refFlagProgram refFlagContracts refFlagFunction refFlagContract
      (refFlagInputs b) :=
  ⟨rfl, rfl, rfl, refFlagEntryStructure, refFlagProgramStaticWF, refFlagEntryInputsWF b⟩

theorem refFlagBindAccepts (b : Bool) :
    (bindEntry? refFlagContract refFlagFunction (refFlagInputs b)).isSome = true := by
  rfl

theorem refFlagTrueWitness :
    EntryWellFormed refFlagProgram refFlagContracts refFlagFunction refFlagContract
        (refFlagInputs true) ∧
      (bindEntry? refFlagContract refFlagFunction (refFlagInputs true)).isSome = true :=
  ⟨refFlagEntryWellFormed true, refFlagBindAccepts true⟩

theorem refFlagFalseWitness :
    EntryWellFormed refFlagProgram refFlagContracts refFlagFunction refFlagContract
        (refFlagInputs false) ∧
      (bindEntry? refFlagContract refFlagFunction (refFlagInputs false)).isSome = true :=
  ⟨refFlagEntryWellFormed false, refFlagBindAccepts false⟩


end NexusLift.P1.Reference
