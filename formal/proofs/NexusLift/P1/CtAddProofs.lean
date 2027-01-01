import NexusLift.P1.CtAdd
import NexusLift.P1.StaticWF

/-!
# Static and binding proofs for the concrete `ct_add` model

This module proves the static entry well-formedness and runtime pointer-region
binding facts for the hand-written `ct_add` source model in `CtAdd.lean`:

* the contract regions/aliasing are complete and well-formed;
* every AST loop has its unique contract entry, the loop measure is in the
  actual lexical/numeric scope, and no extra contract loop entries exist;
* the Program call graph has a static rank (there are no calls in this model),
  with no pointer-parameter callee and with call-position/call-result checks;
* static `EntryWellFormed` and `bindEntry?` accept matching pointer regions, and
  reject wrong lengths, null-at-nonzero, missing regions, wrong element widths
  and a const-pointer/write-access mismatch, while null-at-zero is accepted.

These are static/entry-binding results, not a full `ExecEntry` derivation for a
nonzero limb count and not an official L2 claim.
-/

namespace NexusLift.P1

set_option maxHeartbeats 2000000

/-! ## Structural contract checks -/

theorem ctAddPointerParamNames : ctAddFunction.pointerParamNames = ["result", "lhs", "rhs"] := by
  rfl

theorem ctAddRegionsComplete : ctAddContract.regionsComplete ctAddFunction.pointerParamNames := by
  rw [ctAddPointerParamNames]
  unfold Contract.regionsComplete
  constructor
  · intro p hp
    simp at hp
    rcases hp with rfl | rfl | rfl <;>
      simp [Contract.regionsFor, ctAddContract, ctAddRegion]
  · intro r hr
    simp [ctAddContract] at hr
    rcases hr with rfl | rfl | rfl <;> decide

theorem ctAddAliasComplete : ctAddContract.aliasComplete ctAddFunction.pointerParamNames := by
  rw [ctAddPointerParamNames]
  unfold Contract.aliasComplete
  intro p hp q hq hne
  simp at hp hq
  rcases hp with rfl | rfl | rfl <;> rcases hq with rfl | rfl | rfl
  all_goals try contradiction
  all_goals simp [Contract.aliasEntries, ctAddContract, ctAddAlias]

theorem ctAddAliasResultLhs :
    Contract.AliasPair.wellFormed (ctAddAlias "result" "lhs" .disjoint) ctAddContract := by
  refine ⟨?_, ctAddRegion "result" .write, ctAddRegion "lhs" .read, rfl, rfl, ?_⟩
  · decide
  · intro h; cases h

theorem ctAddAliasResultRhs :
    Contract.AliasPair.wellFormed (ctAddAlias "result" "rhs" .disjoint) ctAddContract := by
  refine ⟨?_, ctAddRegion "result" .write, ctAddRegion "rhs" .read, rfl, rfl, ?_⟩
  · decide
  · intro h; cases h

theorem ctAddAliasLhsRhs :
    Contract.AliasPair.wellFormed (ctAddAlias "lhs" "rhs" .mayAlias) ctAddContract := by
  refine ⟨?_, ctAddRegion "lhs" .read, ctAddRegion "rhs" .read, rfl, rfl, ?_⟩
  · decide
  · intro h
    constructor <;> simp [ctAddRegion, AccessMode.isReadOnly]

theorem ctAddAliasPairsWellFormed : ctAddContract.aliasPairsWellFormed := by
  unfold Contract.aliasPairsWellFormed
  intro a ha
  simp [ctAddContract] at ha
  rcases ha with rfl | rfl | rfl
  · exact ctAddAliasResultLhs
  · exact ctAddAliasResultRhs
  · exact ctAddAliasLhsRhs

theorem ctAddEntryStructure : EntryStructuralPrecondition ctAddFunction ctAddContract :=
  ⟨ctAddRegionsComplete, ctAddAliasComplete, ctAddAliasPairsWellFormed⟩

/-! ## Loop-contract completeness and lexical measurement scope -/

theorem ctAddLoopIds : ctAddFunction.loopIds = ["loop-1"] := by
  simp [Function.loopIds, Stmt.loopIds, List.flatMap, List.map, List.flatten, List.append,
    ctAddFunction, ctAddBody, ctAddCarryDeclStmt, ctAddForStmt, ctAddReturnStmt, ctAddLoopBody,
    ctAddSumDeclStmt, ctAddResultAssign, ctAddCarryAssign]

theorem ctAddParamNames : ctAddFunction.paramNames = ["result", "lhs", "rhs", "count"] := by
  rfl

theorem ctAddLocalNames : ctAddFunction.localNames = ["carry", "i", "sum"] := by
  simp [Function.localNames, Stmt.localNames, List.flatMap, List.map, List.flatten, List.append,
    ForInit.localNames, ctAddFunction, ctAddBody, ctAddCarryDeclStmt, ctAddForStmt,
    ctAddReturnStmt, ctAddLoopBody, ctAddSumDeclStmt, ctAddResultAssign, ctAddCarryAssign,
    ctAddInit, ctAddIDecl, ctAddCarryDecl, ctAddSumDecl]

theorem ctAddLoopsComplete : ctAddContract.loopsComplete ctAddFunction.loopIds := by
  rw [ctAddLoopIds]
  simp [ctAddContract, Contract.loopsComplete, Contract.loopsFor, ctAddLoopSpec]

theorem ctAddMeasureNames : ctAddContract.measureNamesInScope ctAddFunction.paramNames
    ctAddFunction.localNames := by
  rw [ctAddParamNames, ctAddLocalNames]
  simp [ctAddContract, Contract.measureNamesInScope, Measure.InScope, ctAddLoopSpec,
    Measure.parameterNames, Measure.localNames]

/-- The scoped measure check: `i` is introduced by the for-init and is in scope at
the loop, and `count` is a numeric parameter. -/
theorem ctAddLoopScopeCheck :
    Stmt.loopScopeWF ctAddContract ctAddFunction.numericParamNames []
      (.block ctAddFunction.body) = true := by
  rfl

theorem ctAddFunctionLoopWF : FunctionLoopWF ctAddContracts ctAddFunction := by
  unfold FunctionLoopWF
  rw [show ctAddContracts ctAddFunction.qualifiedName = some ctAddContract by rfl]
  dsimp only
  refine ⟨ctAddLoopsComplete, ctAddMeasureNames, ?_, ?_⟩
  · rw [ctAddLoopIds]
    decide
  · exact ctAddLoopScopeCheck

/-! ## Program-wide static well-formedness -/

theorem ctAddFunctionCallsWF :
    FunctionCallsWF ctAddProgram (fun _ => 0) ctAddFunction = true := by
  rfl

theorem ctAddProgramLoopWF : ProgramLoopWF ctAddContracts ctAddProgram := by
  intro f hf
  simp [ctAddProgram] at hf
  subst f
  exact ctAddFunctionLoopWF

theorem ctAddProgramCallGraphWF : ProgramCallGraphWF ctAddProgram := by
  refine ⟨fun _ => 0, ?_⟩
  intro f hf
  simp [ctAddProgram] at hf
  subst f
  exact ctAddFunctionCallsWF

theorem ctAddProgramStaticWF : ProgramStaticWF ctAddProgram ctAddContracts :=
  ⟨ctAddProgramLoopWF, ctAddProgramCallGraphWF⟩

/-- Static entry well-formedness for every count value (the static part does
not depend on the concrete region contents).  Runtime binding is checked
separately by `bindEntry?`. -/
theorem ctAddEntryWellFormed (countValue : Nat) :
    EntryWellFormed ctAddProgram ctAddContracts ctAddFunction ctAddContract
      (ctAddInputs countValue) := by
  refine ⟨rfl, rfl, rfl, ctAddEntryStructure, ctAddProgramStaticWF, ?_⟩
  rfl

/-! ## Pointer-region entry binding -/

theorem ctAddEntryBindingAccepts2 :
    (bindEntry? ctAddContract ctAddFunction (ctAddInputs 2)).isSome = true := by
  rfl

theorem ctAddEntryBindingRejectsWrongLength :
    (bindEntry? ctAddContract ctAddFunction (ctAddInputsWith 2
      (some (ctAddRegion32 1 0)) (some (ctAddRegion32 2 100))
      (some (ctAddRegion32 2 1000)))).isSome = false := by
  rfl

theorem ctAddEntryBindingRejectsNullNonzero :
    (bindEntry? ctAddContract ctAddFunction (ctAddInputsWith 2
      (some (ctAddRegion32 2 0 true)) (some (ctAddRegion32 2 100))
      (some (ctAddRegion32 2 1000)))).isSome = false := by
  rfl

theorem ctAddEntryBindingRejectsMissingRegion :
    (bindEntry? ctAddContract ctAddFunction (ctAddInputsWith 2
      none (some (ctAddRegion32 2 100)) (some (ctAddRegion32 2 1000)))).isSome = false := by
  rfl

theorem ctAddEntryBindingRejectsWrongWidth :
    (bindEntry? ctAddContract ctAddFunction (ctAddInputsWith 2
      (some (ctAddRegion64 2 0)) (some (ctAddRegion32 2 100))
      (some (ctAddRegion32 2 1000)))).isSome = false := by
  rfl

theorem ctAddEntryBindingAcceptsNullZero :
    (bindEntry? ctAddContract ctAddFunction (ctAddInputsWith 0
      (some (ctAddRegion32 0 0 true)) (some (ctAddRegion32 0 100 true))
      (some (ctAddRegion32 0 1000 true)))).isSome = true := by
  rfl

/-- A contract variant with `lhs` declared writable although the pointer is
const; binding must reject the const-pointer/access mismatch. -/
def ctAddBadAccessContract : Contract :=
  { regions := [ctAddRegion "result" .write, ctAddRegion "lhs" .write,
      ctAddRegion "rhs" .read],
    aliasing := ctAddContract.aliasing
    loops := ctAddContract.loops }

theorem ctAddEntryBindingRejectsConstWrite :
    (bindEntry? ctAddBadAccessContract ctAddFunction (ctAddInputs 2)).isSome = false := by
  rfl

/-- Static well-formedness and the concrete runtime pointer-region binding are
separate conditions; the matching count-2 inputs satisfy both. -/
theorem ctAddEntryPreconditions2 :
    EntryWellFormed ctAddProgram ctAddContracts ctAddFunction ctAddContract (ctAddInputs 2) ∧
      (bindEntry? ctAddContract ctAddFunction (ctAddInputs 2)).isSome = true :=
  ⟨ctAddEntryWellFormed 2, ctAddEntryBindingAccepts2⟩

end NexusLift.P1
