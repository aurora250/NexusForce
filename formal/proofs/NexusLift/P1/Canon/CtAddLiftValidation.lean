import NexusLift.Ast
import NexusLift.P1.LiftProtocol
import NexusLift.P1.Canon.CtAddLiftModel
import NexusLift.P1.Canon.CtAddValidation

/-!
# Reference accepted-model validation for the looped `ct_add` candidate

This module mirrors the generated `lift.obligations.lean` shape for the looped
protocol.  It defines the closed single-entry contract environment, packages the
raw builder as a `Lift.RawCandidate`, supplies the proved loop certificate, and
proves the accepted model valid against the trusted canonical artifact.

The proof is complete: there is no fuel, no runtime proof/certificate parameter
in `acceptedModel`, and no proof placeholder.  This is still a reference proof,
not C++ lift output and not an official L2 assertion.
-/

namespace NexusLift.P1.Canon.CtAddLiftValidation

open NexusLift.P1
open NexusLift.P1.Canon.CtAddLift

/-- The canonical single-entry contract environment for `ct_add`. -/
def sourceContracts : ContractEnv :=
  Model.singleEntryContractEnv sourceProgram entryContract

/-- Wrapper used by the gate/validation protocol. -/
def rawCandidate : Lift.RawCandidate sourceProgram sourceContracts entryContract :=
  { certificateType := LoopCertificates, rawModel := rawModel }

/-- The proved loop certificate applied to the generated-style raw model. -/
def loopCertificates : LoopCertificates :=
  { loop_1 := { decrease := ctAddLiftDecrease } }

/-- The closed accepted model.  No certificate, proof or fuel parameter remains. -/
def acceptedModel : Model.Program := rawCandidate.rawModel loopCertificates

theorem translation_valid :
    Translation.Valid sourceProgram sourceContracts entryContract acceptedModel := by
  have hmodel : acceptedModel = ctAddModel := by
    simpa [acceptedModel, rawCandidate] using rawModel_eq_ctAddModel loopCertificates
  have hprog : sourceProgram = ctAddProgram := sourceProgram_eq
  have henv : sourceContracts = ctAddContracts := contracts_eq
  have hentry : entryContract = ctAddContract := entryContract_eq
  rw [hmodel, hprog, henv, hentry]
  exact ctAddCanonicalTranslationValid

/-- Artifact-facing form of the validation theorem: the program and entry
contract are the canonical imported artifact's declarations directly. -/
theorem translation_valid_artifact :
    Translation.Valid
      (NexusLift.Ast.«neforce::inner::ct_add».program)
      sourceContracts
      (NexusLift.Ast.«neforce::inner::ct_add».entryContract)
      acceptedModel := by
  have hprog : (NexusLift.Ast.«neforce::inner::ct_add».program) = sourceProgram :=
    sourceProgram_eq.symm
  have hentry :
      (NexusLift.Ast.«neforce::inner::ct_add».entryContract) = entryContract :=
    entryContract_eq.symm
  rw [hprog, hentry]
  exact translation_valid

/-- For the current single-entry closure, the frozen artifact's program and
entry contract determine the complete contract environment. -/
theorem ctAddLiftSingleEntryBinding :
    Lift.SingleEntryContractBinding sourceProgram entryContract sourceContracts := by
  refine ⟨rfl, ?_⟩
  unfold Lift.singleEntryClosure
  have hf : sourceProgram.functions = [ctAddFunction] := by
    simpa [sourceProgram] using ctAddCanonicalFunctions
  have hq : ctAddFunction.qualifiedName = sourceProgram.entryFunction := by
    rw [sourceProgram_eq]
    rfl
  rw [hf]
  simp [hq]

/-- On ready `ct_add` loop states, the generated contract-measure primitive
agrees with the reference model measure used by the canonical proof. -/
theorem ctAddLiftRank_eq_contractMeasure_of_ready {s : RuntimeState}
    (hready : CtAddReady s) :
    Model.Primitive.contractLoopMeasure entryContract "loop-1" s =
      ctAddModelMeasure s := by
  rcases hready with ⟨iw, cw, _car, _result, _lhs, _rhs, hf⟩
  have hmeasure := loopMeasure?_onCtAddLoopInvAt s iw cw hf.loopInv
  have hcontract :
      entryContract.loopMeasure? s "loop-1" = some (cw.toNat - iw.toNat) := by
    rw [entryContract_eq]
    simpa [ctAddCtx] using hmeasure
  have hmodel : ctAddModelMeasure s = cw.toNat - iw.toNat := by
    simp [ctAddModelMeasure, ctAddModelIValue_eq hf.loopInv.1,
      ctAddModelCValue_eq hf.loopInv.2.1]
  simp [Model.Primitive.contractLoopMeasure, hcontract, hmodel]

/-- Artifact-facing form of the single-entry closure-contract binding. -/
theorem ctAddLiftSingleEntryBinding_artifact :
    Lift.SingleEntryContractBinding
      (NexusLift.Ast.«neforce::inner::ct_add».program)
      (NexusLift.Ast.«neforce::inner::ct_add».entryContract)
      sourceContracts :=
  ctAddLiftSingleEntryBinding

/-- Proof-level acceptance record for the reference validation module. -/
def acceptedEvidence :
    Lift.AcceptedEvidence sourceProgram sourceContracts entryContract rawCandidate :=
  { certificate := loopCertificates, valid := translation_valid }

end NexusLift.P1.Canon.CtAddLiftValidation
