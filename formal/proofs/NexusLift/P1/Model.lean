import NexusLift.P1.StmtExec

/-!
# NexusLift stage-3 shallow model interface

This module defines the public interface of a generated shallow model for one
entry and its P1 call closure:

* `Model.EntryResult` is the public entry result: the return value plus the final
  external region map.  Locals are deliberately not exposed.
* `Model.Function` has a closed shallow body `RuntimeState → Outcome StateControl`.
* `Model.Program` binds the entry identity, the function closure, the contract
  environment and a total `execEntry : EntryInputs → Outcome EntryResult` function.

The model interface is only an interface.  This module does not generate models
and does not prove `Translation.Valid`.

## Primitive boundary

`Model.Primitive` names the trusted atomic operations that generated model code
is intended to share with the P1 semantics: entry binding/finish, expression and
lvalue evaluation, region read/write, local declaration/coercion, and word/UB
primitives.  It is a documented name boundary only; a shallow Lean function
cannot be prevented by the type system from calling the whole `ExecStmt`,
`ExecSeq`, `ExecLoop`, `ExecCall` or `ExecEntry` relations.  The independent
gate/review must reject generated model code that uses such relation wrappers or
otherwise delegates a statement/loop/call to the source interpreter.  This
module does not claim that such a check has been implemented.
-/

namespace NexusLift.P1.Model

/-- Public result of a finished entry: return value and final external regions. -/
structure EntryResult where
  value : Option RValue
  regions : String → Option RegionValue

/-- A shallow function body.  Its state includes the function's locals and
parameters; external pointer regions remain in the runtime state. -/
structure Function where
  qualifiedName : String
  execBody : RuntimeState → Outcome StateControl

/-- A generated model for one entry and its call closure. -/
structure Program where
  entryFunction : String
  functions : List Function
  contracts : ContractEnv
  entryContract : Contract
  execEntry : EntryInputs → Outcome EntryResult

/-- Names of the functions in a model closure, in list order. -/
def closureNames (functions : List Function) : List String :=
  functions.map (fun f => f.qualifiedName)

/- 
Allowed trusted atomic primitive boundary for generated shallow models.  This is
an interface/documentation boundary, not a type-system enforcement mechanism; the
independent gate must check that generated models do not call the whole
statement/loop/call/entry relations.
-/
namespace Primitive

abbrev bindEntry? := NexusLift.P1.bindEntry?
abbrev finishCall? := NexusLift.P1.finishCall?

abbrev evalExpr? := NexusLift.P1.evalExpr?
abbrev evalCondition? := NexusLift.P1.evalCondition?
abbrev evalIndexNat? := NexusLift.P1.evalIndexNat?
abbrev readLValue? := NexusLift.P1.readLValue?
abbrev writeLValue? := NexusLift.P1.writeLValue?
abbrev assignWithValue? := NexusLift.P1.assignWithValue?
abbrev compoundRValue? := NexusLift.P1.compoundRValue?

abbrev declareLocalValue? := NexusLift.P1.declareLocalValue?
abbrev coerceAssign? := NexusLift.P1.RValue.coerceAssign?
abbrev hasType := NexusLift.P1.RValue.hasType
abbrev toScalar? := NexusLift.P1.RValue.toScalar?
abbrev asWordOf? := NexusLift.P1.RValue.asWordOf?
abbrev defaultRValue? := NexusLift.P1.P1Type.defaultRValue?
abbrev structToRValue := NexusLift.P1.StructDef.toRValue
abbrev arrayZero := NexusLift.P1.ArrayType.zero

abbrev regionRead := NexusLift.P1.RegionValue.read
abbrev regionWrite := NexusLift.P1.RegionValue.write
abbrev regionStateRead {w : WordWidth} (r : RegionState w) (mode : AccessMode)
    (index : Nat) : Outcome (Word w) :=
  NexusLift.P1.RegionState.read r mode index
abbrev regionStateWrite {w : WordWidth} (r : RegionState w) (mode : AccessMode)
    (index : Nat) (value : Word w) : Outcome (RegionState w) :=
  NexusLift.P1.RegionState.write r mode index value

abbrev evalBinaryStrict := NexusLift.P1.evalBinaryStrict
abbrev evalBinaryArith := NexusLift.P1.evalBinaryArith
abbrev evalCompare := NexusLift.P1.evalCompare
abbrev evalShift := NexusLift.P1.evalShift
abbrev evalShiftAt := NexusLift.P1.evalShiftAt

abbrev wordCast (dst : WordWidth) {src : WordWidth} (a : Word src) : Word dst :=
  NexusLift.P1.wordCast dst a
abbrev wordAdd := NexusLift.P1.wordAdd
abbrev wordSub := NexusLift.P1.wordSub
abbrev wordMul := NexusLift.P1.wordMul
abbrev wordNeg := NexusLift.P1.wordNeg
abbrev wordNot := NexusLift.P1.wordNot
abbrev wordUdiv? := NexusLift.P1.wordUdiv?
abbrev wordUmod? := NexusLift.P1.wordUmod?
abbrev wordShl? := NexusLift.P1.wordShl?
abbrev wordShr? := NexusLift.P1.wordShr?
abbrev wordToBool {w : WordWidth} (a : Word w) : Bool :=
  NexusLift.P1.wordToBool a
abbrev boolToWord := NexusLift.P1.boolToWord

end Primitive

end NexusLift.P1.Model
