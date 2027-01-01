import NexusLift.P1.ReferenceFixture
import NexusLift.P1.Model

/-!
# M3-2 reference shallow model and lowering specification

This module is the trusted reference model for the loop-free/call-free
`ref_flag` fixture, plus the reference lowering specification for the M3-2
fragment.  It is **not** the C++ lifter.  A future lifter must produce the same
shallow shape and a proof, and the independent gate must check the generated
source/contract/model/proof binding.

## Lowering specification (M3-2, loop-free/call-free fragment)

1. **Entry wrapper.**  Start from `bindEntry? entryContract entry inputs`.
   Binding failure is not a source execution (the source `ExecEntry` relation has
   no derivation for it), so the reference wrapper returns `.diverge`.  On a
   successful binding, run the generated body `RuntimeState → Outcome StateControl`
   and pass its outcome to `finishCall? entry.returnType`; map normal
   `.ok value` to `Model.EntryResult { value := value, regions := final.regions }`
   and preserve `.ub`/`.diverge`.  This mirrors entry binding and final return
   handling without calling `ExecEntry`.
2. **Function closure.**  Each AST function gets one `Model.Function` with the
   same qualified name and a closed shallow body.  The model closure names are
   exactly the AST function closure names (`Model.closureNames`).  Calls are
   outside M3-2 and remain M3-4 work.
3. **Control flow (generated, not delegated).**  Blocks/sequences become nested
   matches/lets; `if` lowers to `evalCondition?` plus a Lean `match`; `return`
   produces `.return` control after evaluating its expression; declarations,
   assignments and lvalues use the trusted primitives in `Model.Primitive`.
   Loops are outside M3-2; M3-3 uses well-founded recursion with the
   `LoopCertificate` interface from M3-1.
4. **Expressions and regions.**  Expression/lvalue evaluation may call the
   trusted expression/lvalue/region primitives named by `Model.Primitive`
   (`evalExpr?`, `readLValue?`, `writeLValue?`, `RegionValue.read/write`, word
   and coercion primitives, etc.).  Generated model code must not call the whole
   `ExecStmt`, `ExecSeq`, `ExecLoop`, `ExecCall` or `ExecEntry` relations.  The
   type system cannot enforce this; the independent gate/review must check it.
5. **Proof template/obligations.**
   - extract the entry-bound state from the successful binding;
   - prove the generated body has a corresponding source `ExecStmt` derivation
     and, conversely, that every finite source derivation produces the generated
     outcome (normal return/UB compatibility);
   - lift to `Source.EntryOutcomeAt` and through `finishCall?`;
   - prove `Translation.Valid` behavior equivalence for all
     `EntryWellFormed` + successfully bound inputs, including final regions;
   - prove the read-only region frame and the fixture's source
     `EntryTotal`/`EntryFunctional` finite-derivation targets.
   A loop certificate additionally needs invariant reachability and source
   `ExecLoop` totality/progress in M3-3; the certificate interface itself does
   not prove those.

The reference model below implements the M3-2 fixture.  The false branch has no
return, so the normal and missing-return UB outcomes are both represented.
-/

namespace NexusLift.P1.Reference

/-- Reference entry wrapper for a generated shallow body.  It uses only trusted
entry-binding/finish primitives and generated body outcomes. -/
def referenceExecEntry (entryContract : Contract) (entry : Function)
    (body : RuntimeState → Outcome StateControl) (inputs : EntryInputs) :
    Outcome Model.EntryResult :=
  match bindEntry? entryContract entry inputs with
  | none => .diverge
  | some s =>
      match body s with
      | .ok (final, control) =>
          match finishCall? entry.returnType (.ok (final, control)) with
          | some (.ok value) => .ok { value := value, regions := final.regions }
          | some .ub => .ub
          | some .diverge => .diverge
          | none => .diverge
      | .ub => .ub
      | .diverge => .diverge

/-- Reference shallow body for `ref_flag`: generated `if`/`return`/missing-return
control flow.  It delegates only expression/condition evaluation to trusted
primitives; it does not call `ExecStmt` or `ExecLoop`. -/
def refFlagShallowBody (s : RuntimeState) : Outcome StateControl :=
  match evalCondition? refFlagCtx.exprCtx s refCondition with
  | some (.ok true) =>
      match evalExpr? refFlagCtx.exprCtx s refReturnExpr with
      | some (.ok v) =>
          match RValue.coerceAssign? refFlagFunction.returnType v with
          | some v' => .ok (s, .return (some v'))
          | none => .ub
      | some .ub => .ub
      | some .diverge => .diverge
      | none => .ub
  | some (.ok false) => .ok (s, .normal)
  | some .ub => .ub
  | some .diverge => .diverge
  | none => .ub

def refFlagModelFunction : Model.Function :=
  { qualifiedName := refFlagFunction.qualifiedName,
    execBody := refFlagShallowBody }

/-- The M3-2 reference shallow model for `ref_flag`. -/
def refFlagModel : Model.Program :=
  { entryFunction := refFlagProgram.entryFunction,
    functions := [refFlagModelFunction],
    contracts := refFlagContracts,
    entryContract := refFlagContract,
    execEntry := referenceExecEntry refFlagContract refFlagFunction refFlagShallowBody }

end NexusLift.P1.Reference
