import NexusLift.P1.StmtExec
import NexusLift.P1.StaticWF

/-!
# NexusLift P1 `ct_add` source model

This module is a hand-written P1 semantic model of the production `ct_add`
fixture (`src/core/crypto/ct_arith.hpp`, fixture contract
`tools/NexusLift/tests/fixtures/p1/pos_ct_add/contract.json`).  It is a concrete
fixture for the execution/static-well-formedness layer, not a generated
`canonical.ast.lean` artifact and not an official L2 assertion.

The model contains the actual pointer parameters and contract regions
(`result` write, `lhs`/`rhs` read, all length `count`), the real loop body with
local `uint64_t sum`, `result[i]` write, `carry = sum >> 32`, and the final
`return static_cast<uint32_t>(carry)`.  The loop id and measure are the fixture's
`loop-1` and `count - i`.
-/

namespace NexusLift.P1

def ctAddFilePath : String := "src/core/crypto/ct_arith.hpp"

def ctAddSpan : SourceSpan :=
  { file := ctAddFilePath, beginLine := 41, beginColumn := 1, endLine := 49, endColumn := 1 }

def ctAddLoopSpan : SourceSpan :=
  { file := ctAddFilePath, beginLine := 43, beginColumn := 5, endLine := 47, endColumn := 5 }

/-! ## Parameters, local declarations and expressions -/

def ctAddResultParam : Parameter :=
  { id := "ct_add.result", name := "result", type := .pointer .w32 false,
    isConst := false, attributes := [], span := ctAddSpan }

def ctAddLhsParam : Parameter :=
  { id := "ct_add.lhs", name := "lhs", type := .pointer .w32 true,
    isConst := false, attributes := [], span := ctAddSpan }

def ctAddRhsParam : Parameter :=
  { id := "ct_add.rhs", name := "rhs", type := .pointer .w32 true,
    isConst := false, attributes := [], span := ctAddSpan }

def ctAddCountParam : Parameter :=
  { id := "ct_add.count", name := "count", type := .scalar .uint64,
    isConst := false, attributes := [], span := ctAddSpan }

def ctAddU64Lit (n : Nat) : Expr :=
  .literal .uint64 (.integer n) ctAddSpan

def ctAddResultName : Expr :=
  .name (.parameter "ct_add.result") (.pointer .w32 false) ctAddSpan

def ctAddLhsName : Expr :=
  .name (.parameter "ct_add.lhs") (.pointer .w32 true) ctAddSpan

def ctAddRhsName : Expr :=
  .name (.parameter "ct_add.rhs") (.pointer .w32 true) ctAddSpan

def ctAddCountName : Expr :=
  .name (.parameter "ct_add.count") (.scalar .uint64) ctAddSpan

def ctAddIName : Expr :=
  .name (.localVar "ct_add.i") (.scalar .uint64) ctAddSpan

def ctAddCarryName : Expr :=
  .name (.localVar "ct_add.carry") (.scalar .uint64) ctAddSpan

def ctAddSumName : Expr :=
  .name (.localVar "ct_add.sum") (.scalar .uint64) ctAddSpan

def ctAddCondition : Expr :=
  .binary .lt ctAddIName ctAddCountName .bool ctAddSpan

def ctAddLhsAt : Expr :=
  .indexPointer "lhs" ctAddIName .w32 ctAddSpan

def ctAddRhsAt : Expr :=
  .indexPointer "rhs" ctAddIName .w32 ctAddSpan

def ctAddResultAtLValue : LValue :=
  .indexPointer "result" ctAddIName .w32 ctAddSpan

def ctAddLhsCast : Expr :=
  .cast .uint64 ctAddLhsAt .uint64 ctAddSpan

def ctAddSumExpr1 : Expr :=
  .binary .add ctAddLhsCast ctAddRhsAt .uint64 ctAddSpan

def ctAddSumExpr : Expr :=
  .binary .add ctAddSumExpr1 ctAddCarryName .uint64 ctAddSpan

def ctAddSumCast : Expr :=
  .cast .uint32 ctAddSumName .uint32 ctAddSpan

def ctAddShiftExpr : Expr :=
  .binary .shiftRight ctAddSumName (ctAddU64Lit 32) .uint64 ctAddSpan

def ctAddCarryCast : Expr :=
  .cast .uint32 ctAddCarryName .uint32 ctAddSpan

def ctAddSumDecl : LocalDecl :=
  ⟨"ct_add.sum", "sum", .scalar .uint64, true, false,
    .expression ctAddSumExpr, [], ctAddSpan⟩

def ctAddCarryDecl : LocalDecl :=
  ⟨"ct_add.carry", "carry", .scalar .uint64, false, false,
    .expression (ctAddU64Lit 0), [], ctAddSpan⟩

def ctAddIDecl : LocalDecl :=
  ⟨"ct_add.i", "i", .scalar .uint64, false, false,
    .expression (ctAddU64Lit 0), [], ctAddLoopSpan⟩

/-! ## Statements and function body -/

def ctAddSumDeclStmt : Stmt :=
  .varDecl ⟨[ctAddSumDecl], ctAddSpan⟩

def ctAddResultAssign : Stmt :=
  .assign ⟨ctAddResultAtLValue, .assign, ctAddSumCast, ctAddSpan⟩

def ctAddCarryTarget : LValue :=
  .name (.localVar "ct_add.carry") (.scalar .uint64) ctAddSpan

def ctAddCarryAssign : Stmt :=
  .assign ⟨ctAddCarryTarget, .assign, ctAddShiftExpr, ctAddSpan⟩

def ctAddLoopBody : Block :=
  ⟨[ctAddSumDeclStmt, ctAddResultAssign, ctAddCarryAssign], ctAddSpan⟩

def ctAddIncDecStmt : IncDecStmt :=
  ⟨.name (.localVar "ct_add.i") (.scalar .uint64) ctAddSpan, .increment, ctAddSpan⟩

def ctAddStep : ForStep := .incDec ctAddIncDecStmt

def ctAddInit : ForInit := .varDecl ⟨[ctAddIDecl], ctAddSpan⟩

def ctAddForStmt : Stmt :=
  .forStmt (some ctAddInit) (some ctAddCondition) (some ctAddStep)
    ctAddLoopBody "loop-1" ctAddLoopSpan

def ctAddCarryDeclStmt : Stmt :=
  .varDecl ⟨[ctAddCarryDecl], ctAddSpan⟩

def ctAddReturnStmt : Stmt :=
  .returnStmt (some ctAddCarryCast) ctAddSpan

def ctAddBody : Block :=
  ⟨[ctAddCarryDeclStmt, ctAddForStmt, ctAddReturnStmt], ctAddSpan⟩

def ctAddFunction : Function :=
  { qualifiedName := "neforce::inner::ct_add", name := "ct_add",
    namespaceParts := ["neforce", "inner"], returnType := .scalar .uint32,
    parameters := [ctAddResultParam, ctAddLhsParam, ctAddRhsParam, ctAddCountParam],
    isNoexcept := true, specifiers := ["inline"], attributes := [],
    body := ctAddBody, span := ctAddSpan }

def ctAddProgram : Program :=
  { entryFunction := "neforce::inner::ct_add", functions := [ctAddFunction],
    structs := [], constants := [] }

/-! ## Contract -/

def ctAddRegion (pointer : String) (access : AccessMode) : RegionSpec :=
  ⟨pointer, .w32, access, .parameter "count", true, .natural⟩

def ctAddAlias (left right : String) (rel : AliasRelation) : AliasPair :=
  ⟨left, right, rel⟩

def ctAddLoopSpec : LoopSpec :=
  ⟨"loop-1", ctAddLoopSpan, .sub (.parameter "count") (.local "i")⟩

def ctAddContract : Contract :=
  { regions := [ctAddRegion "result" .write, ctAddRegion "lhs" .read,
      ctAddRegion "rhs" .read],
    aliasing := [ctAddAlias "result" "lhs" .disjoint,
      ctAddAlias "result" "rhs" .disjoint,
      ctAddAlias "lhs" "rhs" .mayAlias],
    loops := [ctAddLoopSpec] }

def ctAddContracts : ContractEnv :=
  fun q => if q = "neforce::inner::ct_add" then some ctAddContract else none

/-- The `for`-step as a statement, matching `ForStep.toStmt`. -/
def ctAddStepStmt : Stmt := ctAddStep.toStmt

/-- The increment target `i` of the actual `ct_add` `for` step. -/
def ctAddITarget : LValue :=
  .name (.localVar "ct_add.i") (.scalar .uint64) ctAddSpan

/-- Execution context of the concrete `ct_add` function. -/
def ctAddCtx : ExecContext :=
  { program := ctAddProgram, contracts := ctAddContracts, function := ctAddFunction,
    contract := ctAddContract, activeFunctions := [ctAddFunction.qualifiedName] }

/-! ## External pointer-region inputs -/

def ctAddRegionState32 (length start : Nat) (isNull : Bool) : RegionState .w32 :=
  ⟨length, fun i => BitVec.ofNat 32 (start + i.val), isNull⟩

def ctAddRegion32 (length start : Nat) (isNull : Bool := false) : RegionValue :=
  ⟨.w32, ctAddRegionState32 length start isNull⟩

def ctAddRegionState64 (length start : Nat) (isNull : Bool) : RegionState .w64 :=
  ⟨length, fun i => BitVec.ofNat 64 (start + i.val), isNull⟩

def ctAddRegion64 (length start : Nat) (isNull : Bool := false) : RegionValue :=
  ⟨.w64, ctAddRegionState64 length start isNull⟩

def ctAddInputsWith (countValue : Nat) (result lhs rhs : Option RegionValue) : EntryInputs :=
  { values := (fun id =>
      if id = "ct_add.count" then some (.scalar (.word .w64 (BitVec.ofNat 64 countValue)))
      else none)
    regions := (fun name =>
      if name = "result" then result
      else if name = "lhs" then lhs
      else if name = "rhs" then rhs
      else none) }

def ctAddInputs (countValue : Nat) : EntryInputs :=
  ctAddInputsWith countValue
    (some (ctAddRegion32 countValue 0))
    (some (ctAddRegion32 countValue 100))
    (some (ctAddRegion32 countValue 1000))

end NexusLift.P1
