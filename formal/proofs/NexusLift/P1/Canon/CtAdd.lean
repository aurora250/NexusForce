import NexusLift.Ast.CtAdd
import NexusLift.P1.StmtExec

/-!
# Proof-view decomposition of the trusted canonical `ct_add` AST

This module is a proof-friendly decomposition of the trusted frontend artifact
`NexusLift/Ast/CtAdd.lean` (canonical AST provenance retained there).  Every
node below is exactly the corresponding node in the artifact, including source
spans, ids, literal annotations and parameter constness.  The assembled
`ctAddProgram` and `ctAddContract` are proved definitionally equal to the
imported artifact's `program` and `entryContract`.

This notation view is not a replacement trusted artifact: the canonical proof
modules state their results about these definitions and the final `Valid`
theorem is rewritten to the imported frontend program.  The imported artifact is
`formal/proofs/NexusLift/Ast/CtAdd.lean` (module `NexusLift.Ast.CtAdd`), copied
unmodified from the frontend output with SHA-256
`b9f959f62668e1a48e9823d466730c7183af71faf0bc1e5a7870982933d3f8b4`; its provenance
record is retained there.

The canonical artifact currently exports only `program` and `entryContract`, not
a closure `ContractEnv`.  `ctAddContracts` below is the explicit single-entry
environment mapping this function to its entry contract; `ct_add` has no
callees.  Exporting or independently checking closure contract environments
remains a tool/gate integration boundary for later batches.
-/

namespace NexusLift.P1.Canon

open NexusLift.P1

set_option maxHeartbeats 2000000

def ctAddFunctionSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 41, beginColumn := 1, endLine := 49, endColumn := 1 })
def ctAddBodySpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 41, beginColumn := 113, endLine := 49, endColumn := 1 })
def ctAddCarryDeclStmtSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 42, beginColumn := 5, endLine := 42, endColumn := 23 })
def ctAddCarryDeclSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 42, beginColumn := 5, endLine := 42, endColumn := 22 })
def ctAddCarryInitSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 42, beginColumn := 22, endLine := 42, endColumn := 22 })
def ctAddForStmtSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 5, endLine := 47, endColumn := 5 })
def ctAddInitStmtSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 10, endLine := 43, endColumn := 22 })
def ctAddInitDeclSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 10, endLine := 43, endColumn := 21 })
def ctAddInitExprSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 21, endLine := 43, endColumn := 21 })
def ctAddConditionSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 24, endLine := 43, endColumn := 28 })
def ctAddCondINameSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 24, endLine := 43, endColumn := 24 })
def ctAddCountNameSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 28, endLine := 43, endColumn := 28 })
def ctAddStepSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 35, endLine := 43, endColumn := 37 })
def ctAddITargetSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 37, endLine := 43, endColumn := 37 })
def ctAddLoopSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 5, endLine := 47, endColumn := 5 })
def ctAddLoopBodySpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 43, beginColumn := 40, endLine := 47, endColumn := 5 })
def ctAddSumDeclStmtSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 44, beginColumn := 9, endLine := 44, endColumn := 76 })
def ctAddSumDeclSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 44, beginColumn := 9, endLine := 44, endColumn := 71 })
def ctAddSumExprSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 44, beginColumn := 30, endLine := 44, endColumn := 71 })
def ctAddSumExpr1Span : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 44, beginColumn := 30, endLine := 44, endColumn := 67 })
def ctAddLhsAtSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 44, beginColumn := 52, endLine := 44, endColumn := 57 })
def ctAddLhsCastSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 44, beginColumn := 30, endLine := 44, endColumn := 58 })
def ctAddRhsAtSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 44, beginColumn := 62, endLine := 44, endColumn := 67 })
def ctAddLhsIndexSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 44, beginColumn := 56, endLine := 44, endColumn := 56 })
def ctAddRhsIndexSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 44, beginColumn := 66, endLine := 44, endColumn := 66 })
def ctAddSumCarryNameSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 44, beginColumn := 71, endLine := 44, endColumn := 71 })
def ctAddResultAssignSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 45, beginColumn := 9, endLine := 45, endColumn := 46 })
def ctAddResultTargetSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 45, beginColumn := 9, endLine := 45, endColumn := 17 })
def ctAddResultIndexSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 45, beginColumn := 16, endLine := 45, endColumn := 16 })
def ctAddResultSumNameSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 45, beginColumn := 43, endLine := 45, endColumn := 43 })
def ctAddSumCastSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 45, beginColumn := 21, endLine := 45, endColumn := 46 })
def ctAddCarryAssignSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 46, beginColumn := 9, endLine := 46, endColumn := 24 })
def ctAddCarryTargetSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 46, beginColumn := 9, endLine := 46, endColumn := 9 })
def ctAddShiftExprSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 46, beginColumn := 17, endLine := 46, endColumn := 24 })
def ctAddShiftSumNameSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 46, beginColumn := 17, endLine := 46, endColumn := 17 })
def ctAddShiftCountSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 46, beginColumn := 24, endLine := 46, endColumn := 24 })
def ctAddReturnStmtSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 48, beginColumn := 5, endLine := 48, endColumn := 39 })
def ctAddReturnExprSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 48, beginColumn := 12, endLine := 48, endColumn := 39 })
def ctAddReturnCarryNameSpan : SourceSpan := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 48, beginColumn := 34, endLine := 48, endColumn := 34 })

def ctAddResultParam : Parameter := { id := "p0", name := "result", type := ((.pointer .w32 false)), isConst := false, attributes := [], span := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 41, beginColumn := 24, endLine := 41, endColumn := 34 }) }
def ctAddLhsParam : Parameter := { id := "p1", name := "lhs", type := ((.pointer .w32 true)), isConst := false, attributes := [], span := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 41, beginColumn := 42, endLine := 41, endColumn := 58 }) }
def ctAddRhsParam : Parameter := { id := "p2", name := "rhs", type := ((.pointer .w32 true)), isConst := false, attributes := [], span := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 41, beginColumn := 63, endLine := 41, endColumn := 79 }) }
def ctAddCountParam : Parameter := { id := "p3", name := "count", type := ((.scalar .uint64)), isConst := true, attributes := [], span := ({ file := "src/core/crypto/ct_arith.hpp", beginLine := 41, beginColumn := 84, endLine := 41, endColumn := 97 }) }

def ctAddCarryInitLiteral : Expr := Expr.literal .uint32 (Literal.integer 0) ctAddCarryInitSpan
def ctAddInitLiteral : Expr := Expr.literal .uint32 (Literal.integer 0) ctAddInitExprSpan
def ctAddShiftCountLiteral : Expr := Expr.literal .uint32 (Literal.integer 32) ctAddShiftCountSpan

def ctAddCondIName : Expr := Expr.name (.localVar "l1") (.scalar .uint64) ctAddCondINameSpan
def ctAddLhsIndex : Expr := Expr.name (.localVar "l1") (.scalar .uint64) ctAddLhsIndexSpan
def ctAddRhsIndex : Expr := Expr.name (.localVar "l1") (.scalar .uint64) ctAddRhsIndexSpan
def ctAddResultIndex : Expr := Expr.name (.localVar "l1") (.scalar .uint64) ctAddResultIndexSpan
def ctAddCountName : Expr := Expr.name (.parameter "p3") (.scalar .uint64) ctAddCountNameSpan
def ctAddSumCarryName : Expr := Expr.name (.localVar "l0") (.scalar .uint64) ctAddSumCarryNameSpan
def ctAddReturnCarryName : Expr := Expr.name (.localVar "l0") (.scalar .uint64) ctAddReturnCarryNameSpan
def ctAddResultSumName : Expr := Expr.name (.localVar "l2") (.scalar .uint64) ctAddResultSumNameSpan
def ctAddShiftSumName : Expr := Expr.name (.localVar "l2") (.scalar .uint64) ctAddShiftSumNameSpan

def ctAddCondition : Expr := Expr.binary .lt ctAddCondIName ctAddCountName .bool ctAddConditionSpan
def ctAddLhsAt : Expr := Expr.indexPointer "lhs" ctAddLhsIndex .w32 ctAddLhsAtSpan
def ctAddRhsAt : Expr := Expr.indexPointer "rhs" ctAddRhsIndex .w32 ctAddRhsAtSpan
def ctAddLhsCast : Expr := Expr.cast .uint64 ctAddLhsAt .uint64 ctAddLhsCastSpan
def ctAddSumExpr1 : Expr := Expr.binary .add ctAddLhsCast ctAddRhsAt .uint64 ctAddSumExpr1Span
def ctAddSumExpr : Expr := Expr.binary .add ctAddSumExpr1 ctAddSumCarryName .uint64 ctAddSumExprSpan
def ctAddSumCast : Expr := Expr.cast .uint32 ctAddResultSumName .uint32 ctAddSumCastSpan
def ctAddShiftExpr : Expr := Expr.binary .shiftRight ctAddShiftSumName ctAddShiftCountLiteral .uint64 ctAddShiftExprSpan
def ctAddCarryCast : Expr := Expr.cast .uint32 ctAddReturnCarryName .uint32 ctAddReturnExprSpan

def ctAddResultAtLValue : LValue := LValue.indexPointer "result" ctAddResultIndex .w32 ctAddResultTargetSpan
def ctAddCarryTarget : LValue := LValue.name (.localVar "l0") (.scalar .uint64) ctAddCarryTargetSpan
def ctAddITarget : LValue := LValue.name (.localVar "l1") (.scalar .uint64) ctAddITargetSpan

def ctAddSumDecl : LocalDecl := { id := "l2", name := "sum", type := (.scalar .uint64), isConst := true, isConstexpr := false, initializer := Initializer.expression ctAddSumExpr, attributes := [], span := ctAddSumDeclSpan }
def ctAddCarryDecl : LocalDecl := { id := "l0", name := "carry", type := (.scalar .uint64), isConst := false, isConstexpr := false, initializer := Initializer.expression ctAddCarryInitLiteral, attributes := [], span := ctAddCarryDeclSpan }
def ctAddIDecl : LocalDecl := { id := "l1", name := "i", type := (.scalar .uint64), isConst := false, isConstexpr := false, initializer := Initializer.expression ctAddInitLiteral, attributes := [], span := ctAddInitDeclSpan }

def ctAddSumDeclStmt : Stmt := Stmt.varDecl { declarations := [ctAddSumDecl], span := ctAddSumDeclStmtSpan }
def ctAddResultAssign : Stmt := Stmt.assign { target := ctAddResultAtLValue, op := .assign, value := ctAddSumCast, span := ctAddResultAssignSpan }
def ctAddCarryAssign : Stmt := Stmt.assign { target := ctAddCarryTarget, op := .assign, value := ctAddShiftExpr, span := ctAddCarryAssignSpan }
def ctAddLoopBody : Block := { statements := [ctAddSumDeclStmt, ctAddResultAssign, ctAddCarryAssign], span := ctAddLoopBodySpan }
def ctAddIncDecStmt : IncDecStmt := { target := ctAddITarget, op := .increment, span := ctAddStepSpan }
def ctAddStep : ForStep := ForStep.incDec ctAddIncDecStmt
def ctAddInit : ForInit := ForInit.varDecl { declarations := [ctAddIDecl], span := ctAddInitStmtSpan }
def ctAddForStmt : Stmt := Stmt.forStmt (some ctAddInit) (some ctAddCondition) (some ctAddStep) ctAddLoopBody "loop-1" ctAddForStmtSpan
def ctAddCarryDeclStmt : Stmt := Stmt.varDecl { declarations := [ctAddCarryDecl], span := ctAddCarryDeclStmtSpan }
def ctAddReturnStmt : Stmt := Stmt.returnStmt (some ctAddCarryCast) ctAddReturnStmtSpan
def ctAddBody : Block := { statements := [ctAddCarryDeclStmt, ctAddForStmt, ctAddReturnStmt], span := ctAddBodySpan }

def ctAddFunction : Function := { qualifiedName := "neforce::inner::ct_add", name := "ct_add", namespaceParts := ["neforce", "inner"], returnType := ((.scalar .uint32)), parameters := [ctAddResultParam, ctAddLhsParam, ctAddRhsParam, ctAddCountParam], isNoexcept := true, specifiers := ["inline"], attributes := [], body := ctAddBody, span := ctAddFunctionSpan }
def ctAddProgram : Program := { entryFunction := "neforce::inner::ct_add", functions := [ctAddFunction], structs := [], constants := [] }

def ctAddRegion (pointer : String) (access : AccessMode) : RegionSpec :=
  { pointerParameter := pointer, elementType := .w32, access := access,
    length := .parameter "count", nullWhenLengthZero := true, alignment := .natural }

def ctAddAlias (left right : String) (relation : AliasRelation) : AliasPair :=
  { left := left, right := right, relation := relation }

def ctAddLoopSpec : LoopSpec :=
  { loopId := "loop-1", sourceSpan := ctAddLoopSpan,
    measure := .sub (.parameter "count") (.local "i") }

def ctAddContract : Contract :=
  { regions := [ctAddRegion "result" .write, ctAddRegion "lhs" .read,
      ctAddRegion "rhs" .read],
    aliasing := [ctAddAlias "result" "lhs" .disjoint,
      ctAddAlias "result" "rhs" .disjoint,
      ctAddAlias "lhs" "rhs" .mayAlias],
    loops := [ctAddLoopSpec] }

def ctAddContracts : ContractEnv :=
  fun q => if q = "neforce::inner::ct_add" then some ctAddContract else none

def ctAddStepStmt : Stmt := ctAddStep.toStmt

def ctAddCtx : ExecContext :=
  { program := ctAddProgram, contracts := ctAddContracts,
    function := ctAddFunction, contract := ctAddContract,
    activeFunctions := [ctAddFunction.qualifiedName] }



theorem ctAddProgram_eq :
    ctAddProgram = NexusLift.Ast.«neforce::inner::ct_add».program := by
  rfl

theorem ctAddContract_eq :
    ctAddContract = NexusLift.Ast.«neforce::inner::ct_add».entryContract := by
  rfl

end NexusLift.P1.Canon
