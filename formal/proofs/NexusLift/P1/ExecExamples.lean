import NexusLift.P1.StmtExec
import NexusLift.P1.LoopExec
import NexusLift.P1.StaticWF

/-!
# NexusLift P1 execution examples

Kernel-checked examples for the runtime/expression/statement semantics:

* call-free scalar, array and struct expression evaluation, including explicit
  out-of-bounds, null and access-mode UB results;
* runtime entry binding checks and a concrete void entry execution;
* concrete function calls through the relational `ExecCall` relation: a void
  no-argument call, a bool argument/return call, and a missing-return UB call;
* a `ct_add` loop-control skeleton (`i < count`, `++i`, `continue` body) with
  symbolic contract condition/measure evaluation, arithmetic measure decrease,
  and a concrete two-iteration relational execution that exits normally;
* a `LoopTermination` instance for the same counter loop, and a guard-false test
  of the certified executable single-loop combinator.

The `ct_add` test is a loop-control skeleton, not the full pointer/carry data
body.  It does not prove a universal semantic backedge measure obligation over
all runtime states; the relational semantics and the per-loop obligation
interface are in `StmtExec.lean`.  Divergence is not modelled here.
-/

namespace NexusLift.P1

set_option maxHeartbeats 1000000

/-! ## Expression and memory examples -/

def execSpan : SourceSpan := ⟨"exec_example.cpp", 1, 1, 1, 1⟩

def execEmptyProgram : Program :=
  { entryFunction := "main", functions := [], structs := [], constants := [] }

def execEmptyContract : Contract := { regions := [], aliasing := [], loops := [] }

def execExprCtx : ExprCtx := { program := execEmptyProgram, contract := execEmptyContract }

def execU32 (n : Nat) : ScalarValue := .word .w32 (BitVec.ofNat 32 n)

def execU64 (n : Nat) : ScalarValue := .word .w64 (BitVec.ofNat 64 n)

def execLocalBinding (ty : P1Type) (v : RValue) : LocalBinding :=
  { type := ty, value := v, isConst := false, isParameter := false }

def execAddLocal (s : RuntimeState) (id name : String) (ty : P1Type) (v : RValue) :
    RuntimeState :=
  s.addLocal? id name (execLocalBinding ty v)

def execExprAdd : Expr :=
  .binary .add
    (.name (.localVar "x") (.scalar .uint32) execSpan)
    (.literal .uint32 (.integer 3) execSpan)
    .uint32 execSpan

theorem exec_expr_local_add :
    evalExpr? execExprCtx
      (execAddLocal RuntimeState.empty "x" "x" (.scalar .uint32) (.scalar (execU32 5)))
      execExprAdd = some (.ok (.scalar (execU32 8))) := by
  rfl

def execPtrSpec (access : AccessMode) : RegionSpec :=
  { pointerParameter := "p", elementType := .w32, access := access,
    length := .constant 4, nullWhenLengthZero := true, alignment := .natural }

def execPtrContract (access : AccessMode) : Contract :=
  { regions := [execPtrSpec access], aliasing := [], loops := [] }

def execPtrRegion (length : Nat) (isNull : Bool) (start : Nat) : RegionValue :=
  { width := .w32
    state := { length := length, data := fun i => BitVec.ofNat 32 (start + i.val), isNull := isNull } }

def execPtrCtx (access : AccessMode) : ExprCtx :=
  { program := execEmptyProgram, contract := execPtrContract access }

def execPtrState (length : Nat) (isNull : Bool) (start : Nat) : RuntimeState :=
  RuntimeState.empty.setRegion? "p" (execPtrRegion length isNull start)

def execPtrRead (idx : Nat) : Expr :=
  .indexPointer "p" (.literal .uint64 (.integer idx) execSpan) .w32 execSpan

def execPtrWriteLv (idx : Nat) : LValue :=
  .indexPointer "p" (.literal .uint64 (.integer idx) execSpan) .w32 execSpan

example :
    evalExpr? (execPtrCtx .read) (execPtrState 4 false 10) (execPtrRead 2) =
      some (.ok (.scalar (execU32 12))) := by
  rfl

example :
    evalExpr? (execPtrCtx .read) (execPtrState 4 false 10) (execPtrRead 9) = some .ub := by
  rfl

example :
    evalExpr? (execPtrCtx .write) (execPtrState 4 false 10) (execPtrRead 0) = some .ub := by
  rfl

example :
    evalExpr? (execPtrCtx .read) (execPtrState 0 true 0) (execPtrRead 0) = some .ub := by
  rfl

example :
    writeLValue? (execPtrCtx .read) (execPtrState 4 false 10) (execPtrWriteLv 1)
      (.scalar (execU32 99)) = some .ub := by
  rfl

example :
    writeLValue? (execPtrCtx .readWrite) (execPtrState 4 false 10) (execPtrWriteLv 9)
      (.scalar (execU32 99)) = some .ub := by
  rfl

def execArrayType : ArrayType := { element := .w32, length := 2 }

def execArrayValue : RValue :=
  .array execArrayType (fun i => BitVec.ofNat 32 (10 + i.val))

def execArrayState : RuntimeState :=
  execAddLocal RuntimeState.empty "a" "a" (.array execArrayType) execArrayValue

def execIndexExpr (idx : Nat) : Expr :=
  .indexArray (.name (.localVar "a") (.array execArrayType) execSpan)
    (.literal .uint64 (.integer idx) execSpan) .w32 execSpan

example :
    evalExpr? execExprCtx execArrayState (execIndexExpr 1) =
      some (.ok (.scalar (execU32 11))) := by
  rfl

example :
    evalExpr? execExprCtx execArrayState (execIndexExpr 2) = some .ub := by
  rfl

def execStruct : StructDef :=
  { name := "S"
    fields := [ { name := "f", type := .scalar .uint32, default := (7 : BitVec 32) } ] }

def execStructValue : RValue :=
  .struct execStruct (fun n => if n = "f" then some (.scalar (execU32 7)) else none)

def execStructState : RuntimeState :=
  execAddLocal RuntimeState.empty "s" "s" (.struct "S") execStructValue

def execMemberExpr : Expr :=
  .member (.name (.localVar "s") (.struct "S") execSpan) "f" (.scalar .uint32) execSpan

example :
    evalExpr? execExprCtx execStructState execMemberExpr =
      some (.ok (.scalar (execU32 7))) := by
  rfl

/-! ## Entry binding and entry execution examples -/

def execCountParam : Parameter :=
  { id := "p_count", name := "count", type := .scalar .uint64, isConst := false,
    attributes := [], span := execSpan }

def execPtrParam : Parameter :=
  { id := "p_ptr", name := "p", type := .pointer .w32 true, isConst := false,
    attributes := [], span := execSpan }

def execBindingFn : Function :=
  { qualifiedName := "test.fn", name := "fn", namespaceParts := ["test"],
    returnType := .void, parameters := [execCountParam, execPtrParam],
    isNoexcept := true, specifiers := [], attributes := [],
    body := { statements := [], span := execSpan }, span := execSpan }

def execBindingSpec (access : AccessMode) (elementType : WordWidth) : RegionSpec :=
  { pointerParameter := "p", elementType := elementType, access := access,
    length := .parameter "count", nullWhenLengthZero := true, alignment := .natural }

def execBindingContract (access : AccessMode) (elementType : WordWidth) : Contract :=
  { regions := [execBindingSpec access elementType], aliasing := [], loops := [] }

def execBindingInputs (countVal length : Nat) (isNull : Bool) : EntryInputs :=
  { values := (fun id => if id = "p_count" then some (.scalar (execU64 countVal)) else none)
    regions := (fun name => if name = "p" then some (execPtrRegion length isNull 0) else none) }

theorem exec_entry_binding_accepts :
    (bindEntry? (execBindingContract .read .w32) execBindingFn
      (execBindingInputs 4 4 false)).isSome = true := by
  rfl

theorem exec_entry_binding_wrong_length :
    (bindEntry? (execBindingContract .read .w32) execBindingFn
      (execBindingInputs 5 4 false)).isSome = false := by
  rfl

theorem exec_entry_binding_null_nonzero :
    (bindEntry? (execBindingContract .read .w32) execBindingFn
      (execBindingInputs 4 4 true)).isSome = false := by
  rfl

theorem exec_entry_binding_null_zero_ok :
    (bindEntry? (execBindingContract .read .w32) execBindingFn
      (execBindingInputs 0 0 true)).isSome = true := by
  rfl

theorem exec_entry_binding_const_write_rejected :
    (bindEntry? (execBindingContract .write .w32) execBindingFn
      (execBindingInputs 4 4 false)).isSome = false := by
  rfl

theorem exec_entry_binding_wrong_element_width :
    (bindEntry? (execBindingContract .read .w64) execBindingFn
      (execBindingInputs 4 4 false)).isSome = false := by
  rfl

def execEntryFn : Function :=
  { qualifiedName := "test.main", name := "main", namespaceParts := ["test"],
    returnType := .void, parameters := [], isNoexcept := true, specifiers := [],
    attributes := [],
    body := { statements := [.returnStmt none execSpan], span := execSpan },
    span := execSpan }

def execEntryContract : Contract := { regions := [], aliasing := [], loops := [] }

def execEntryProgram : Program :=
  { entryFunction := "test.main", functions := [execEntryFn], structs := [], constants := [] }

def execEntryContracts : ContractEnv :=
  fun q => if q = "test.main" then some execEntryContract else none

def execEntryInputs : EntryInputs := { values := (fun _ => none), regions := (fun _ => none) }

theorem execEntryStructure : EntryStructuralPrecondition execEntryFn execEntryContract := by
  simp [EntryStructuralPrecondition, Contract.regionsComplete, Contract.aliasComplete,
    Contract.aliasPairsWellFormed, Function.pointerParamNames, Function.pointerParams,
    execEntryFn, execEntryContract]

example : bindEntry? execEntryContract execEntryFn execEntryInputs = some RuntimeState.empty := by
  rfl


theorem execEntryProgramStatic : ProgramStaticWF execEntryProgram execEntryContracts := by
  constructor
  · intro f hf
    simp [execEntryProgram] at hf
    subst f
    simp [FunctionLoopWF, execEntryContracts, execEntryContract, execEntryFn,
      Function.loopIds, Function.localNames, Function.paramNames, Function.numericParamNames,
      Stmt.loopIds, Stmt.localNames, Stmt.loopScopeWF, stmtListLoopScopeWF,
      Contract.loopsComplete, Contract.loopsFor, Contract.measureNamesInScope, Measure.InScope]
  · refine ⟨fun _ => 0, ?_⟩
    intro f hf
    simp [execEntryProgram] at hf
    subst f
    simp [FunctionCallsWF, Stmt.callWF, stmtListCallWF, execEntryFn]

theorem execEntryWellFormed :
    EntryWellFormed execEntryProgram execEntryContracts execEntryFn execEntryContract
      execEntryInputs := by
  refine ⟨rfl, rfl, rfl, execEntryStructure, execEntryProgramStatic, ?_⟩
  rfl

theorem execEntryVoidReturn :
    ExecEntry execEntryProgram execEntryContracts execEntryFn execEntryContract execEntryInputs
      (.ok none) := by
  refine ExecEntry.run (state := RuntimeState.empty)
    (bodyOutcome := .ok (RuntimeState.empty, .return none)) ?_ ?_ ?_ ?_ ?_
  · exact execEntryWellFormed
  · rfl
  · apply ExecStmt.block
    apply ExecSeq.consReturn
    apply ExecStmt.returnVoid
    rfl
  · rfl
  · trivial

/-! ## `ct_add` loop-control skeleton -/

def ctaSpan : SourceSpan := ⟨"ct_add.cpp", 1, 1, 1, 1⟩

def ctaCountParam : Parameter :=
  { id := "c_id", name := "count", type := .scalar .uint64, isConst := false,
    attributes := [], span := ctaSpan }

def ctaFunction : Function :=
  { qualifiedName := "ct_add", name := "ct_add", namespaceParts := [],
    returnType := .void, parameters := [ctaCountParam], isNoexcept := true,
    specifiers := [], attributes := [], body := { statements := [], span := ctaSpan },
    span := ctaSpan }

def ctaLoopSpec : LoopSpec :=
  { loopId := "ct_add.loop", sourceSpan := ctaSpan,
    measure := .sub (.parameter "count") (.local "i") }

def ctaContract : Contract := { regions := [], aliasing := [], loops := [ctaLoopSpec] }

def ctaCtx : ExecContext :=
  { program := { entryFunction := "ct_add", functions := [], structs := [], constants := [] }
    contracts := (fun _ => none)
    function := ctaFunction
    contract := ctaContract
    activeFunctions := ["ct_add"] }

def ctaState (count i : Nat) : RuntimeState :=
  let pb : LocalBinding :=
    { type := .scalar .uint64, value := .scalar (execU64 count), isConst := false,
      isParameter := true }
  let ib : LocalBinding :=
    { type := .scalar .uint64, value := .scalar (execU64 i), isConst := false,
      isParameter := false }
  (RuntimeState.empty.addLocal? "c_id" "count" pb).addLocal? "i_id" "i" ib

def ctaCondition : Expr :=
  .binary .lt
    (.name (.localVar "i_id") (.scalar .uint64) ctaSpan)
    (.name (.parameter "c_id") (.scalar .uint64) ctaSpan)
    .bool ctaSpan

def ctaTarget : LValue := .name (.localVar "i_id") (.scalar .uint64) ctaSpan

def ctaIncDecStmt : IncDecStmt := ⟨ctaTarget, .increment, ctaSpan⟩

def ctaStep : ForStep := .incDec ctaIncDecStmt

def ctaStepStmt : Stmt := .incDec ctaIncDecStmt

def ctaBody : Block := { statements := [.continueStmt ctaSpan], span := ctaSpan }

def ctaForStmt : Stmt :=
  .forStmt none (some ctaCondition) (some ctaStep) ctaBody "ct_add.loop" ctaSpan

def ctaStepState (s : RuntimeState) : RuntimeState :=
  match execIncDec? ctaCtx.exprCtx s ctaTarget .increment with
  | some (.ok s') => s'
  | _ => s

def ctaState0 : RuntimeState := ctaState 2 0
def ctaState1 : RuntimeState := ctaStepState ctaState0
def ctaState2 : RuntimeState := ctaStepState ctaState1

/-- Symbolic contract condition evaluation for the `ct_add` loop header. -/
theorem ctaConditionEval (count i : Nat) :
    evalCondition? ctaCtx.exprCtx (ctaState count i) ctaCondition =
      some (.ok (decide (i % 2^64 < count % 2^64))) := by
  rfl

/-- Symbolic contract measure evaluation for the `ct_add` loop. -/
theorem ctaMeasureEval (count i : Nat) :
    ctaCtx.contract.loopMeasure? (ctaState count i) "ct_add.loop" =
      some (count % 2^64 - i % 2^64) := by
  rfl

theorem ctaMeasureStepNat (count i : Nat) (h : i < count) :
    count - (i + 1) < count - i := by
  omega

theorem ctaMeasureStepMod (count i : Nat) (h : i % 2^64 < count % 2^64) :
    count % 2^64 - (i % 2^64 + 1) < count % 2^64 - i % 2^64 := by
  omega

theorem ctaStepExec (s s' : RuntimeState)
    (h : execIncDec? ctaCtx.exprCtx s ctaTarget .increment = some (.ok s')) :
    ExecStmt ctaCtx s ctaStepStmt (.ok (s', .normal)) := by
  refine ExecStmt.incDec (out := .ok (s', .normal)) ?_ trivial
  simp [liftStateOutcome?, h]

theorem ctaBodyContinue (s : RuntimeState) :
    ExecSeq ctaCtx s ctaBody.statements (.ok (s, .continue)) := by
  apply ExecSeq.consContinue
  apply ExecStmt.continueStmt

theorem ctaStepOptional (s s' : RuntimeState)
    (h : execIncDec? ctaCtx.exprCtx s ctaTarget .increment = some (.ok s')) :
    ExecOptionalStep ctaCtx (some ctaStepStmt) s (.ok (s', .normal)) :=
  ExecOptionalStep.some (ctaStepExec s s' h)

/-- Concrete two-iteration `ct_add` loop-control execution from `i = 0` to the
normal exit state `i = 2`. -/
theorem ctaLoopExitsTwo :
    ExecLoop ctaCtx ctaCondition ctaBody (some ctaStepStmt) true ctaState0
      (.ok (ctaState2, .normal)) := by
  apply ExecLoop.preBodyContinueStep
  · rfl
  · exact ctaBodyContinue ctaState0
  · exact ctaStepOptional ctaState0 ctaState1 rfl
  · apply ExecLoop.preBodyContinueStep
    · rfl
    · exact ctaBodyContinue ctaState1
    · exact ctaStepOptional ctaState1 ctaState2 rfl
    · apply ExecLoop.preExit
      rfl

/-- The full `for` statement (without its initialization clause) executes to a
normal exit for the concrete two-iteration loop-control example. -/
theorem ctaForExitsTwo :
    ExecStmt ctaCtx ctaState0 ctaForStmt (.ok (ctaState2, .normal)) := by
  apply ExecStmt.forNone
  · exact ⟨2, rfl⟩
  · exact ctaLoopExitsTwo

theorem ctaMeasureConcrete :
    ctaCtx.contract.loopMeasure? ctaState0 "ct_add.loop" = some 2 ∧
      ctaCtx.contract.loopMeasure? ctaState1 "ct_add.loop" = some 1 ∧
      ctaCtx.contract.loopMeasure? ctaState2 "ct_add.loop" = some 0 := by
  exact ⟨rfl, rfl, rfl⟩

/-- The `LoopTermination` interface for the counter abstraction of the `ct_add`
loop.  The measure is `count - i`; the guard and backedge are the loop-control
conditions. -/
def ctaControlLoop (count : Nat) : LoopTermination Nat :=
  { condition := (fun i => i < count)
    backedge := (fun i j => j = i + 1)
    measure := (fun i => count - i) }

theorem ctaControlLoopValid (count : Nat) : (ctaControlLoop count).Valid := by
  refine ⟨?_, ?_⟩
  · intro i hi
    dsimp [ctaControlLoop] at hi ⊢
    omega
  · intro i j hij
    rcases hij with ⟨hguard, hback⟩
    dsimp [ctaControlLoop] at hguard hback ⊢
    omega

theorem ctaControlLoopWellFounded (count : Nat) :
    WellFounded (fun a b => (ctaControlLoop count).Step b a) :=
  LoopTermination.wellFounded_of_valid _ (ctaControlLoopValid count)

/-! ## Certified executable loop combinator example -/

def execNatIncBody (s : Nat) : Outcome (Nat × Control) := .ok (s + 1, .normal)

theorem execNatIncBodyDec (limit : Nat) :
    ∀ s s' c, decide (s < limit) = true → execNatIncBody s = .ok (s', c) →
      (c = .normal ∨ c = .continue) → limit - s' < limit - s := by
  intro s s' c hcond hbody hcontrol
  simp [execNatIncBody] at hbody
  rcases hbody with ⟨rfl, rfl⟩
  have hs : s < limit := of_decide_eq_true hcond
  omega

example :
    execWhileWith (fun i => decide (i < 2)) execNatIncBody (fun i => 2 - i)
      (execNatIncBodyDec 2) 2 = .ok (2, .normal) := by
  apply execWhileWith_cond_false
  rfl

/-! ## Function call example -/

def execCallCalleeFn : Function :=
  { qualifiedName := "test.callee", name := "callee", namespaceParts := ["test"],
    returnType := .void, parameters := [], isNoexcept := true, specifiers := [],
    attributes := [],
    body := { statements := [.returnStmt none execSpan], span := execSpan },
    span := execSpan }

def execCallCallerFn : Function :=
  { qualifiedName := "test.caller", name := "caller", namespaceParts := ["test"],
    returnType := .void, parameters := [], isNoexcept := true, specifiers := [],
    attributes := [], body := { statements := [], span := execSpan }, span := execSpan }

def execCallProgram : Program :=
  { entryFunction := "test.caller", functions := [execCallCallerFn, execCallCalleeFn],
    structs := [], constants := [] }

def execCallContracts : ContractEnv :=
  fun q => if q = "test.callee" then some execEmptyContract else none

def execCallCtx : ExecContext :=
  { program := execCallProgram, contracts := execCallContracts,
    function := execCallCallerFn, contract := execEmptyContract,
    activeFunctions := ["test.caller"] }

/-- A concrete void call: a no-pointer callee is found in the closure, is not
already active, receives no arguments, executes its `return;` body and produces
the void result. -/
theorem execCallVoidExample :
    ExecCall execCallCtx "test.callee" [] RuntimeState.empty (.ok none) := by
  refine ExecCall.run (s := RuntimeState.empty) (f := execCallCalleeFn)
    (c := execEmptyContract) (s0 := RuntimeState.empty)
    (bodyOutcome := .ok (RuntimeState.empty, .return none)) (out := .ok none)
    ?_ ?_ ?_ ?_ ?_ ?_ ?_ ?_
  · rfl
  · rfl
  · rfl
  · decide
  · rfl
  · apply ExecStmt.block
    apply ExecSeq.consReturn
    apply ExecStmt.returnVoid
    rfl
  · rfl
  · trivial


def execBoolCallParam : Parameter :=
  { id := "x_id", name := "x", type := .scalar .bool, isConst := false,
    attributes := [], span := execSpan }

def execBoolCallReturn : Expr :=
  .name (.localVar "x_id") (.scalar .bool) execSpan

def execBoolCallCalleeFn : Function :=
  { qualifiedName := "test.bool_callee", name := "bool_callee",
    namespaceParts := ["test"], returnType := .scalar .bool,
    parameters := [execBoolCallParam], isNoexcept := true, specifiers := [],
    attributes := [],
    body := { statements := [.returnStmt (some execBoolCallReturn) execSpan], span := execSpan },
    span := execSpan }

def execBoolCallProgram : Program :=
  { entryFunction := "test.caller",
    functions := [execCallCallerFn, execBoolCallCalleeFn],
    structs := [], constants := [] }

def execBoolCallContracts : ContractEnv :=
  fun q => if q = "test.bool_callee" then some execEmptyContract else none

def execBoolCallCtx : ExecContext :=
  { program := execBoolCallProgram, contracts := execBoolCallContracts,
    function := execCallCallerFn, contract := execEmptyContract,
    activeFunctions := ["test.caller"] }

def execBoolCallCalleeState : RuntimeState :=
  RuntimeState.empty.addLocal? "x_id" "x"
    { type := .scalar .bool, value := .scalar (.bool true),
      isConst := false, isParameter := true }

def execBoolCallArg : Expr := .literal .bool (.boolean true) execSpan

/-- A concrete bool argument/return call: argument evaluation and parameter
binding, `return x;` value conversion and the call result are all checked. -/
theorem execCallBoolExample :
    ExecCall execBoolCallCtx "test.bool_callee" [execBoolCallArg] RuntimeState.empty
      (.ok (some (.scalar (.bool true)))) := by
  refine ExecCall.run (s := RuntimeState.empty) (f := execBoolCallCalleeFn)
    (c := execEmptyContract) (s0 := execBoolCallCalleeState)
    (bodyOutcome := .ok (execBoolCallCalleeState, .return (some (.scalar (.bool true)))))
    (out := .ok (some (.scalar (.bool true)))) ?_ ?_ ?_ ?_ ?_ ?_ ?_ ?_
  · rfl
  · rfl
  · rfl
  · decide
  · rfl
  · apply ExecStmt.block
    apply ExecSeq.consReturn
    apply ExecStmt.returnValueOk
    · rfl
    · rfl
  · rfl
  · trivial


def execMissingReturnCalleeFn : Function :=
  { qualifiedName := "test.missing_return", name := "missing_return",
    namespaceParts := ["test"], returnType := .scalar .uint64,
    parameters := [], isNoexcept := true, specifiers := [], attributes := [],
    body := { statements := [], span := execSpan }, span := execSpan }

def execMissingReturnProgram : Program :=
  { entryFunction := "test.caller",
    functions := [execCallCallerFn, execMissingReturnCalleeFn],
    structs := [], constants := [] }

def execMissingReturnContracts : ContractEnv :=
  fun q => if q = "test.missing_return" then some execEmptyContract else none

def execMissingReturnCtx : ExecContext :=
  { program := execMissingReturnProgram, contracts := execMissingReturnContracts,
    function := execCallCallerFn, contract := execEmptyContract,
    activeFunctions := ["test.caller"] }

/-- A non-void callee that falls off the end is explicit UB, not a successful
void-like call result. -/
theorem execCallMissingReturnUB :
    ExecCall execMissingReturnCtx "test.missing_return" [] RuntimeState.empty .ub := by
  refine ExecCall.run (s := RuntimeState.empty) (f := execMissingReturnCalleeFn)
    (c := execEmptyContract) (s0 := RuntimeState.empty)
    (bodyOutcome := .ok (RuntimeState.empty, .normal)) (out := .ub)
    ?_ ?_ ?_ ?_ ?_ ?_ ?_ ?_
  · rfl
  · rfl
  · rfl
  · decide
  · rfl
  · apply ExecStmt.block
    apply ExecSeq.nil
  · rfl
  · trivial


end NexusLift.P1
