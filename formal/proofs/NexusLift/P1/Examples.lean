import NexusLift.P1.Types
import NexusLift.P1.Safety
import NexusLift.P1.Word
import NexusLift.P1.Ast
import NexusLift.P1.Memory
import NexusLift.P1.Contract
import NexusLift.P1.Semantics

/-!
# Stage-1 kernel-checked examples

These small theorems exercise the stage-1 semantic foundation: unsigned
wrap-around, width conversion, region access boundaries, pure scalar expression
evaluation (including div-by-zero UB and short-circuiting), contract measure
interpretation and the loop-termination interface.

They are test-local examples of the semantic definitions, not L2 evidence for
any C++ function and not tool-acceptance fixtures.
-/

namespace NexusLift.P1

/-- A dummy source span used only by the example AST nodes. -/
def exampleSpan : SourceSpan :=
  { file := "formal/proofs/NexusLift/P1/Examples.lean"
    beginLine := 1
    beginColumn := 1
    endLine := 1
    endColumn := 1 }

/-! ## Word wrap and conversion -/

theorem example_word_add_wrap_8 :
    wordAdd .w8 (BitVec.ofNat 8 255) (BitVec.ofNat 8 1) = (0 : Word .w8) := by
  decide

theorem example_word_add_wrap_32 :
    wordAdd .w32 (BitVec.ofNat 32 4294967295) (BitVec.ofNat 32 1) =
      (0 : Word .w32) := by
  decide

theorem example_word_cast_truncates_32_to_8 :
    wordCast (dst := .w8) (src := .w32) (BitVec.ofNat 32 300 : Word .w32) =
      (BitVec.ofNat 8 44 : Word .w8) := by
  rfl

theorem example_bool_to_word_true :
    (ScalarValue.bool true).cast .uint32 = ScalarValue.word .w32 (BitVec.ofNat 32 1) := by
  decide

theorem example_word_to_bool_nonzero :
    (ScalarValue.word .w32 (BitVec.ofNat 32 300)).cast .bool = ScalarValue.bool true := by
  decide

/-! ## Simple struct and array defaults -/

def exampleArrayType : ArrayType :=
  { element := .w8, length := 2 }

def exampleFieldArray : FieldDef :=
  { name := "a", type := .array exampleArrayType, default := exampleArrayType.zero }

def exampleFieldScalar : FieldDef :=
  { name := "x", type := .scalar .uint32, default := (BitVec.ofNat 32 7 : Word .w32) }

def exampleStruct : StructDef :=
  { name := "Example", fields := [exampleFieldScalar, exampleFieldArray] }

theorem example_struct_default_scalar :
    (exampleStruct.default ⟨0, by decide⟩).toNat = 7 := by
  decide

theorem example_struct_default_array (i : Fin 2) :
    (exampleStruct.default ⟨1, by decide⟩) i = (BitVec.ofNat 8 0 : Word .w8) := by
  rfl

theorem example_struct_valid : exampleStruct.Valid := by
  simp [StructDef.Valid, exampleStruct, StructDef.fieldNames, exampleFieldScalar,
    exampleFieldArray, exampleArrayType, FieldType.Valid, ArrayType.Valid]

/-! ## Region boundaries and access modes -/

def exampleRegion : RegionState .w8 :=
  { length := 2
    data := fun i => BitVec.ofNat 8 (i.val + 1)
    isNull := false }

theorem example_region_read_in_bounds :
    exampleRegion.read .read 1 = .ok (BitVec.ofNat 8 2) := by
  decide

theorem example_region_read_out_of_bounds :
    exampleRegion.read .read 2 = .ub := by
  decide

theorem example_region_read_write_only :
    exampleRegion.read .write 0 = .ub := by
  decide

theorem example_region_write_read_only :
    exampleRegion.write .read 0 (BitVec.ofNat 8 9) = .ub := by
  simp [RegionState.write]

/-! ## Pure scalar expression evaluation -/

def litU32 (n : Nat) : Expr :=
  .literal .uint32 (.integer n) exampleSpan

def litBool (b : Bool) : Expr :=
  .literal .bool (.boolean b) exampleSpan

def exprAddWrap : Expr :=
  .binary .add (litU32 4294967295) (litU32 1) .uint32 exampleSpan

def exprDivZero : Expr :=
  .binary .div (litU32 1) (litU32 0) .uint32 exampleSpan

def exprDivZeroNeZero : Expr :=
  .binary .ne exprDivZero (litU32 0) .bool exampleSpan

def exprShortCircuitOr : Expr :=
  .binary .logicalOr (litBool true) exprDivZeroNeZero .bool exampleSpan

def exprShiftTooWide : Expr :=
  .binary .shiftLeft (litU32 1) (litU32 32) .uint32 exampleSpan

def exprConditionalSkip : Expr :=
  .conditional (litBool true) (litU32 7) exprDivZero .uint32 exampleSpan

def exprNameParameter : Expr :=
  .name (.parameter "count") (.scalar .uint32) exampleSpan

def exampleScalarEnv : ScalarEnv :=
  { locals := fun _ => some (ScalarValue.word .w32 (BitVec.ofNat 32 5))
    parameters := fun _ => some (ScalarValue.word .w32 (BitVec.ofNat 32 7))
    constants := fun _ => none }

theorem example_expr_add_wrap :
    evalPureScalar? ScalarEnv.empty exprAddWrap =
      some (.ok (ScalarValue.word .w32 (BitVec.ofNat 32 0))) := by
  decide

theorem example_expr_div_zero_is_ub :
    evalPureScalar? ScalarEnv.empty exprDivZero = some .ub := by
  decide

theorem example_expr_shift_out_of_range_is_ub :
    evalPureScalar? ScalarEnv.empty exprShiftTooWide = some .ub := by
  decide

theorem example_expr_logical_or_short_circuits :
    evalPureScalar? ScalarEnv.empty exprShortCircuitOr =
      some (.ok (ScalarValue.bool true)) := by
  decide

theorem example_expr_conditional_skips_unselected :
    evalPureScalar? ScalarEnv.empty exprConditionalSkip =
      some (.ok (ScalarValue.word .w32 (BitVec.ofNat 32 7))) := by
  decide

theorem example_expr_name_lookup :
    evalPureScalar? exampleScalarEnv exprNameParameter =
      some (.ok (ScalarValue.word .w32 (BitVec.ofNat 32 7))) := by
  decide

/-! ## Contract measure interpretation -/

def exampleMeasureEnv : MeasureEnv :=
  { parameters := fun _ => some 10
    locals := fun _ => some 3 }

theorem example_measure_add :
    (Measure.add (Measure.parameter "count") (Measure.local "i")).eval? exampleMeasureEnv =
      some 13 := by
  decide

theorem example_measure_sub_truncates :
    (Measure.sub (Measure.local "i") (Measure.parameter "count")).eval? exampleMeasureEnv =
      some 0 := by
  decide

/-- An empty contract is structurally valid for an empty pointer/loop scope. -/
theorem example_empty_contract_structural :
    ({ regions := [], aliasing := [], loops := [] : Contract }).structuralValid [] [] [] [] := by
  simp [Contract.structuralValid, Contract.regionsComplete, Contract.aliasComplete,
    Contract.aliasPairsWellFormed, Contract.loopsComplete, Contract.measureNamesInScope]

/-! ## Loop-termination interface -/

def exampleLoop : LoopTermination Nat :=
  { condition := fun n => 0 < n
    backedge := fun n m => m < n
    measure := fun n => n }

theorem example_loop_valid : exampleLoop.Valid := by
  constructor
  · intro n hn
    exact hn
  · intro n m hstep
    exact hstep.2

theorem example_loop_wellFounded :
    WellFounded (fun a b : Nat => exampleLoop.Step b a) :=
  exampleLoop.wellFounded_of_valid example_loop_valid

end NexusLift.P1
