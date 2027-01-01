import NexusLift.P1.ModelLoop
import NexusLift.P1.Translation

/-!
# Lift candidate / accepted-model protocol

This module freezes the interface between an untrusted generated `lift.model.lean`
and the trusted validation module `lift.obligations.lean` for the loop milestone.
The existing loop-free generated output (`lift.model.lean` contains a closed
`def model`, obligations contain `sourceContracts` and `translation_valid`) is
unchanged.

For looped functions:

* the generated model module keeps the existing provenance/source definitions,
  adds `import NexusLift.P1.ModelLoop` (and keeps `import NexusLift.Ast`), and
  additionally exposes a generated `LoopCertificates` type and an **open**
  builder

  ```text
  structure LoopCertificates : Type where
    loop_<id> : Model.ForLoopCertificate ...
  def rawModel (certificates : LoopCertificates) : Model.Program
  ```

  `LoopCertificates` must be declared `: Type`: a structure whose fields are
  only `Prop`-valued certificates would otherwise be placed in `Prop` and could
  not be eliminated into the data-valued `Model.Program`.  Each field of
  `LoopCertificates` is a
  `Model.ForLoopCertificate ...` or `Model.WhileLoopCertificate ...` from
  `NexusLift.P1.ModelLoop`.  That builder does not contain a closed proof; the
  certificate is a parameter, not a runtime value of the final model.

* the generated validation module adds `import NexusLift.P1.LiftProtocol` and
  defines the closed candidate/evidence shape

  ```text
  def sourceContracts : ContractEnv :=
    Model.singleEntryContractEnv sourceProgram entryContract
  def rawCandidate : Lift.RawCandidate sourceProgram sourceContracts entryContract :=
    { certificateType := LoopCertificates, rawModel := rawModel }
  def loopCertificates : LoopCertificates := ...
  def acceptedModel : Model.Program := rawCandidate.rawModel loopCertificates
  theorem translation_valid :
      Translation.Valid sourceProgram sourceContracts entryContract acceptedModel
  ```

  The candidate version may carry proof placeholders in `loopCertificates` and
  `translation_valid`; that is a candidate, not evidence.  The accepted version
  replaces every placeholder with a kernel-checked proof and must use only the
  approved axioms.  `acceptedModel` is closed: no certificate, fuel or proof is
  passed to `Model.Program`.

The helper types here are additive.  They do not change the M3-1 public shapes
`Model.EntryResult`, `Model.Function`, `Model.Program` or `Translation.Valid`.
The first loop milestone is limited to single-entry programs with plain pre-test
`for`/`while` loops, increment/decrement and contract measures; do-while,
break/continue, nested loops, calls, arrays and structs remain fail-closed.

Closure contract binding: for a program whose complete function list is the
entry function, `Model.singleEntryContractEnv` is the exact environment derivable
from the frozen canonical artifact's `program` and `entryContract`.  The
`SingleEntryContractBinding` predicate records that gate rule.  A program with
callees must not use this as a stand-in for missing callee contracts; the tool +
gate need an explicit full closure environment in that case.
-/

namespace NexusLift.P1.Lift

/-- The program closure contains only the entry function.  This is the scope in
which the frozen `program`/`entryContract` artifact can be bound to a complete
`ContractEnv` without a new tool JSON/CLI field. -/
def singleEntryClosure (ast : NexusLift.P1.Program) : Prop :=
  ast.functions.map (fun f => f.qualifiedName) = [ast.entryFunction]

/-- Gate rule for the current single-entry closure-contract binding. -/
structure SingleEntryContractBinding (ast : NexusLift.P1.Program)
    (entryContract : Contract) (contracts : ContractEnv) : Prop where
  env : contracts = Model.singleEntryContractEnv ast entryContract
  closure : singleEntryClosure ast

/-- A generated raw candidate: a family of shallow models indexed by an explicit
certificate type.  The generated model module exposes the builder directly; the
validation module packages it here for the gate. -/
structure RawCandidate (ast : NexusLift.P1.Program) (contracts : ContractEnv)
    (entryContract : Contract) where
  certificateType : Type
  rawModel : certificateType → Model.Program

/-- Proof-level acceptance evidence.  This is the interface the independent gate
is expected to require in addition to its source/provenance/primitive/no-placeholder
checks.  The certificate is applied at model-construction time; no proof or fuel
argument remains in the closed `Model.Program`. -/
structure AcceptedEvidence (ast : NexusLift.P1.Program) (contracts : ContractEnv)
    (entryContract : Contract) (raw : RawCandidate ast contracts entryContract) where
  certificate : raw.certificateType
  valid : Translation.Valid ast contracts entryContract (raw.rawModel certificate)

/-- The closed model carried by an acceptance record. -/
def AcceptedEvidence.model {ast : NexusLift.P1.Program} {contracts : ContractEnv}
    {entryContract : Contract} {raw : RawCandidate ast contracts entryContract}
    (evidence : AcceptedEvidence ast contracts entryContract raw) : Model.Program :=
  raw.rawModel evidence.certificate

end NexusLift.P1.Lift
