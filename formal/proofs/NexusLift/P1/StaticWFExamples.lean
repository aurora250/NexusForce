import NexusLift.P1.StaticWF
import NexusLift.P1.StmtExec

/-!
# Static well-formedness examples

These examples exercise the entry-level static obligations separately from the
concrete `ct_add` model: external struct arguments must match the Program's
struct shape (name, order, field names and field types), and the runtime
`bindEntry?` step intentionally does not perform that Program-level check by
itself.
-/

namespace NexusLift.P1

set_option maxHeartbeats 2000000

def swfSpan : SourceSpan := ⟨"swf.cpp", 1, 1, 1, 1⟩

def swfFieldA : FieldDef := ⟨"a", .scalar .uint64, (1 : BitVec 64)⟩
def swfFieldB : FieldDef := ⟨"b", .scalar .bool, true⟩
def swfPairDef : StructDef := ⟨"Pair", [swfFieldA, swfFieldB]⟩

def swfPairFields (a : BitVec 64) (b : Bool) : String → Option RValue :=
  fun name =>
    if name = "a" then some (.scalar (.word .w64 a))
    else if name = "b" then some (.scalar (.bool b))
    else none

def swfPairValue (a : BitVec 64) (b : Bool) : RValue :=
  .struct swfPairDef (swfPairFields a b)

def swfBadOrderDef : StructDef := ⟨"Pair", [swfFieldB, swfFieldA]⟩

def swfBadOrderValue (a : BitVec 64) (b : Bool) : RValue :=
  .struct swfBadOrderDef (swfPairFields a b)

def swfBadTypeFieldA : FieldDef := ⟨"a", .scalar .uint32, (1 : BitVec 32)⟩
def swfBadTypeDef : StructDef := ⟨"Pair", [swfBadTypeFieldA, swfFieldB]⟩

def swfBadTypeValue : RValue :=
  .struct swfBadTypeDef (fun name =>
    if name = "a" then some (.scalar (.word .w32 (1 : BitVec 32)))
    else if name = "b" then some (.scalar (.bool true))
    else none)

def swfStructParam : Parameter :=
  { id := "pair", name := "pair", type := .struct "Pair", isConst := false,
    attributes := [], span := swfSpan }

def swfStructFn : Function :=
  { qualifiedName := "swf.struct", name := "structFn", namespaceParts := [],
    returnType := .void, parameters := [swfStructParam], isNoexcept := true,
    specifiers := [], attributes := [],
    body := { statements := [.returnStmt none swfSpan], span := swfSpan },
    span := swfSpan }

def swfStructProgram : Program :=
  { entryFunction := "swf.struct", functions := [swfStructFn], structs := [swfPairDef],
    constants := [] }

def swfStructContract : Contract := { regions := [], aliasing := [], loops := [] }

def swfStructContracts : ContractEnv :=
  fun q => if q = "swf.struct" then some swfStructContract else none

def swfStructInputsWith (v : RValue) : EntryInputs :=
  { values := fun id => if id = "pair" then some v else none, regions := fun _ => none }

def swfStructInputs : EntryInputs := swfStructInputsWith (swfPairValue 1 true)

theorem swfStructInputAccepted :
    entryInputsWF swfStructProgram swfStructFn swfStructInputs = true := by
  rfl

theorem swfStructBadOrderRejected :
    entryInputsWF swfStructProgram swfStructFn
      (swfStructInputsWith (swfBadOrderValue 1 true)) = false := by
  rfl

theorem swfStructBadTypeRejected :
    entryInputsWF swfStructProgram swfStructFn
      (swfStructInputsWith swfBadTypeValue) = false := by
  rfl

/-- `bindEntry?` itself only checks the embedded struct definition.  It can
therefore accept the bad-order value; the Program-level `entryInputsWF` rejects
it, so entry execution cannot start with it. -/
theorem swfStructBindEntryAcceptsBadOrder :
    (bindEntry? swfStructContract swfStructFn
      (swfStructInputsWith (swfBadOrderValue 1 true))).isSome = true := by
  rfl

theorem swfStructBadOrderNotWellFormed :
    ¬ EntryWellFormed swfStructProgram swfStructContracts swfStructFn
      swfStructContract (swfStructInputsWith (swfBadOrderValue 1 true)) := by
  intro h
  have hinputs := h.hinputs
  rw [swfStructBadOrderRejected] at hinputs
  contradiction

theorem swfStructBindEntryAcceptsBadType :
    (bindEntry? swfStructContract swfStructFn
      (swfStructInputsWith swfBadTypeValue)).isSome = true := by
  rfl

theorem swfStructBadTypeNotWellFormed :
    ¬ EntryWellFormed swfStructProgram swfStructContracts swfStructFn
      swfStructContract (swfStructInputsWith swfBadTypeValue) := by
  intro h
  have hinputs := h.hinputs
  rw [swfStructBadTypeRejected] at hinputs
  contradiction

def swfCallSpan : SourceSpan := ⟨"swf_call.cpp", 1, 1, 1, 1⟩

def swfHelperParam : Parameter :=
  { id := "x", name := "x", type := .scalar .uint64, isConst := false,
    attributes := [], span := swfCallSpan }

def swfHelperReturn : Expr :=
  .name (.parameter "x") (.scalar .uint64) swfCallSpan

def swfHelperBody : Block :=
  ⟨[.returnStmt (some swfHelperReturn) swfCallSpan], swfCallSpan⟩

def swfHelperFn : Function :=
  { qualifiedName := "swf.helper", name := "helper", namespaceParts := [],
    returnType := .scalar .uint64, parameters := [swfHelperParam], isNoexcept := true,
    specifiers := [], attributes := [], body := swfHelperBody, span := swfCallSpan }

def swfCallArg : Expr := .literal .uint64 (.integer 1) swfCallSpan

def swfCallExpr : Expr :=
  .call "swf.helper" [swfCallArg] (.scalar .uint64) swfCallSpan

def swfCallerDecl : LocalDecl :=
  ⟨"y", "y", .scalar .uint64, false, false, .expression swfCallExpr, [], swfCallSpan⟩

def swfCallerReturn : Expr :=
  .name (.localVar "y") (.scalar .uint64) swfCallSpan

def swfCallerDeclStmt : Stmt := .varDecl ⟨[swfCallerDecl], swfCallSpan⟩

def swfCallerBody : Block :=
  ⟨[swfCallerDeclStmt, .returnStmt (some swfCallerReturn) swfCallSpan], swfCallSpan⟩

def swfCallerFn : Function :=
  { qualifiedName := "swf.caller", name := "caller", namespaceParts := [],
    returnType := .scalar .uint64, parameters := [], isNoexcept := true,
    specifiers := [], attributes := [], body := swfCallerBody, span := swfCallSpan }

def swfCallProgram : Program :=
  { entryFunction := "swf.caller", functions := [swfCallerFn, swfHelperFn],
    structs := [], constants := [] }

def swfCallerContract : Contract := { regions := [], aliasing := [], loops := [] }

def swfCallContracts : ContractEnv :=
  fun q => if q = "swf.caller" then some swfCallerContract else none

def swfCallRank : String → Nat :=
  fun q => if q = "swf.helper" then 0 else 1

def swfEmptyInputs : EntryInputs :=
  { values := fun _ => none, regions := fun _ => none }

theorem swfHelperCallsWF :
    FunctionCallsWF swfCallProgram swfCallRank swfHelperFn = true := by
  rfl

theorem swfCallerCallsWF :
    FunctionCallsWF swfCallProgram swfCallRank swfCallerFn = true := by
  rfl

theorem swfHelperLoopIds : swfHelperFn.loopIds = [] := by
  simp [Function.loopIds, Stmt.loopIds, List.flatMap, List.map, List.flatten, swfHelperFn,
    swfHelperBody, swfHelperReturn]

theorem swfCallerLoopIds : swfCallerFn.loopIds = [] := by
  simp [Function.loopIds, Stmt.loopIds, List.flatMap, List.map, List.flatten, swfCallerFn,
    swfCallerBody, swfCallerDeclStmt, swfCallerReturn]

theorem swfHelperLoopWF : FunctionLoopWF swfCallContracts swfHelperFn := by
  unfold FunctionLoopWF
  rw [show swfCallContracts swfHelperFn.qualifiedName = none by rfl]
  dsimp only
  exact swfHelperLoopIds

theorem swfCallerLoopWF : FunctionLoopWF swfCallContracts swfCallerFn := by
  unfold FunctionLoopWF
  rw [show swfCallContracts swfCallerFn.qualifiedName = some swfCallerContract by rfl]
  dsimp only
  refine ⟨?_, ?_, ?_, ?_⟩
  · rw [swfCallerLoopIds]
    simp [swfCallerContract, Contract.loopsComplete, Contract.loopsFor]
  · simp [swfCallerContract, Contract.measureNamesInScope]
  · rw [swfCallerLoopIds]
    decide
  · rfl

theorem swfCallProgramLoopWF : ProgramLoopWF swfCallContracts swfCallProgram := by
  intro f hf
  simp [swfCallProgram] at hf
  rcases hf with rfl | rfl
  · exact swfCallerLoopWF
  · exact swfHelperLoopWF

theorem swfCallProgramCallGraphWF : ProgramCallGraphWF swfCallProgram := by
  refine ⟨swfCallRank, ?_⟩
  intro f hf
  simp [swfCallProgram] at hf
  rcases hf with rfl | rfl
  · exact swfCallerCallsWF
  · exact swfHelperCallsWF

theorem swfCallProgramStaticWF : ProgramStaticWF swfCallProgram swfCallContracts :=
  ⟨swfCallProgramLoopWF, swfCallProgramCallGraphWF⟩

theorem swfCallerStructure : EntryStructuralPrecondition swfCallerFn swfCallerContract := by
  simp [EntryStructuralPrecondition, Contract.regionsComplete, Contract.aliasComplete,
    Contract.aliasPairsWellFormed, Function.pointerParamNames, Function.pointerParams,
    swfCallerFn, swfCallerContract]

theorem swfCallerEntryWellFormed :
    EntryWellFormed swfCallProgram swfCallContracts swfCallerFn swfCallerContract
      swfEmptyInputs := by
  refine ⟨rfl, rfl, rfl, swfCallerStructure, swfCallProgramStaticWF, ?_⟩
  rfl

theorem swfCallerBinding :
    (bindEntry? swfCallerContract swfCallerFn swfEmptyInputs).isSome = true := by
  rfl

def swfNegSpan : SourceSpan := ⟨"swf_neg.cpp", 1, 1, 1, 1⟩

/-! Recursive call rejection -/

def swfRecCall : Expr :=
  .call "swf.rec" [] (.scalar .uint64) swfNegSpan

def swfRecDecl : LocalDecl :=
  ⟨"y", "y", .scalar .uint64, false, false, .expression swfRecCall, [], swfNegSpan⟩

def swfRecReturn : Expr :=
  .name (.localVar "y") (.scalar .uint64) swfNegSpan

def swfRecBody : Block :=
  ⟨[.varDecl ⟨[swfRecDecl], swfNegSpan⟩,
    .returnStmt (some swfRecReturn) swfNegSpan], swfNegSpan⟩

def swfRecFn : Function :=
  { qualifiedName := "swf.rec", name := "rec", namespaceParts := [],
    returnType := .scalar .uint64, parameters := [], isNoexcept := true,
    specifiers := [], attributes := [], body := swfRecBody, span := swfNegSpan }

def swfRecProgram : Program :=
  { entryFunction := "swf.rec", functions := [swfRecFn], structs := [], constants := [] }

theorem swfRecCallOK_false (rank : String → Nat) :
    Expr.callOK swfRecProgram rank swfRecFn swfRecCall = false := by
  simp [Expr.callOK, swfRecCall, swfRecProgram, swfRecFn, Program.findFunction?]

theorem swfRecAllowedRHS_false (rank : String → Nat) :
    Expr.allowedRHS swfRecProgram rank swfRecFn swfRecCall = false := by
  unfold Expr.allowedRHS
  change Expr.callOK swfRecProgram rank swfRecFn swfRecCall = false
  exact swfRecCallOK_false rank

theorem swfRecLocalDeclCallWF_false (rank : String → Nat) :
    LocalDecl.callWF swfRecProgram rank swfRecFn swfRecDecl = false := by
  simp [LocalDecl.callWF, swfRecDecl, swfRecAllowedRHS_false rank]

theorem swfRecVarDeclCallWF_false (rank : String → Nat) :
    VarDeclStmt.callWF swfRecProgram rank swfRecFn ⟨[swfRecDecl], swfNegSpan⟩ = false := by
  simp [VarDeclStmt.callWF, swfRecLocalDeclCallWF_false rank]

theorem swfRecVarDeclStmtCallWF_false (rank : String → Nat) :
    Stmt.callWF swfRecProgram rank swfRecFn
      (.varDecl ⟨[swfRecDecl], swfNegSpan⟩) = false := by
  simp [Stmt.callWF, swfRecVarDeclCallWF_false rank]

theorem stmtListCallWF_cons_false (program : Program) (rank : String → Nat)
    (caller : Function) (stmt : Stmt) (rest : List Stmt)
    (h : Stmt.callWF program rank caller stmt = false) :
    stmtListCallWF program rank caller (stmt :: rest) = false := by
  simp [stmtListCallWF, h]

theorem swfRecCallsWF_false (rank : String → Nat) :
    FunctionCallsWF swfRecProgram rank swfRecFn = false := by
  unfold FunctionCallsWF
  change stmtListCallWF swfRecProgram rank swfRecFn
    [.varDecl ⟨[swfRecDecl], swfNegSpan⟩, .returnStmt (some swfRecReturn) swfNegSpan] = false
  rw [stmtListCallWF_cons_false swfRecProgram rank swfRecFn
    (.varDecl ⟨[swfRecDecl], swfNegSpan⟩)
    [.returnStmt (some swfRecReturn) swfNegSpan] (swfRecVarDeclStmtCallWF_false rank)]

theorem swfRecNoCallGraphRank : ¬ ProgramCallGraphWF swfRecProgram := by
  intro h
  rcases h with ⟨rank, hall⟩
  have hcalls : FunctionCallsWF swfRecProgram rank swfRecFn = true :=
    hall swfRecFn (by simp [swfRecProgram])
  rw [swfRecCallsWF_false rank] at hcalls
  contradiction

/-! Loop-bearing function without a contract -/

def swfLoopCond : Expr :=
  .literal .bool (.boolean false) swfNegSpan

def swfLoopBody : Block := ⟨[], swfNegSpan⟩

def swfLoopStmt : Stmt :=
  .whileStmt swfLoopCond swfLoopBody "loop-x" swfNegSpan

def swfLoopFn : Function :=
  { qualifiedName := "swf.loop", name := "loop", namespaceParts := [],
    returnType := .void, parameters := [], isNoexcept := true, specifiers := [],
    attributes := [], body := ⟨[swfLoopStmt], swfNegSpan⟩, span := swfNegSpan }

def swfLoopProgram : Program :=
  { entryFunction := "swf.loop", functions := [swfLoopFn], structs := [], constants := [] }

def swfNoContracts : ContractEnv := fun _ => none

theorem swfLoopLoopIds : swfLoopFn.loopIds = ["loop-x"] := by
  simp [Function.loopIds, Stmt.loopIds, List.flatMap, List.map, List.flatten, swfLoopFn,
    swfLoopStmt, swfLoopBody]

theorem swfLoopFnWithoutContractRejected :
    ¬ FunctionLoopWF swfNoContracts swfLoopFn := by
  unfold FunctionLoopWF
  rw [show swfNoContracts swfLoopFn.qualifiedName = none by rfl]
  dsimp only
  rw [swfLoopLoopIds]
  simp

theorem swfLoopProgramWithoutContractRejected :
    ¬ ProgramLoopWF swfNoContracts swfLoopProgram := by
  intro h
  have hf : FunctionLoopWF swfNoContracts swfLoopFn :=
    h swfLoopFn (by simp [swfLoopProgram])
  exact swfLoopFnWithoutContractRejected hf

end NexusLift.P1
