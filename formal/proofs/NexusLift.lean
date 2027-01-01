import Init
import NexusLift.P1.Types
import NexusLift.P1.Safety
import NexusLift.P1.Word
import NexusLift.P1.Ast
import NexusLift.P1.Contract
import NexusLift.P1.Memory
import NexusLift.P1.Semantics
import NexusLift.P1.Runtime
import NexusLift.P1.ExprExec
import NexusLift.P1.StaticWF
import NexusLift.P1.StmtExec
import NexusLift.P1.LoopExec
import NexusLift.P1.CtAdd
import NexusLift.P1.CtAddProofs
import NexusLift.P1.CtAddLoop
import NexusLift.P1.CtAddEntry
import NexusLift.P1.CtAddReady
import NexusLift.P1.CtAddDataPath
import NexusLift.P1.CtAddBody
import NexusLift.P1.CtAddModel
import NexusLift.P1.StaticWFExamples
import NexusLift.P1.Model
import NexusLift.P1.ModelLoop
import NexusLift.P1.SourceBridge
import NexusLift.P1.LoopCertificate
import NexusLift.P1.Translation
import NexusLift.P1.LiftProtocol
import NexusLift.P1.ReferenceFixture
import NexusLift.P1.ReferenceModel
import NexusLift.P1.ReferenceValidation
import NexusLift.P1.CtAddValidation
import NexusLift.P1.CtAddCertificate
import NexusLift.Ast
import NexusLift.Ast.CtAdd
import NexusLift.P1.Canon.CtAdd
import NexusLift.P1.Canon.CtAddLoop
import NexusLift.P1.Canon.CtAddEntry
import NexusLift.P1.Canon.CtAddReady
import NexusLift.P1.Canon.CtAddDataPath
import NexusLift.P1.Canon.CtAddBody
import NexusLift.P1.Canon.CtAddModel
import NexusLift.P1.Canon.CtAddValidation
import NexusLift.P1.Canon.CtAddCertificate
import NexusLift.P1.Canon.CtAddLiftModel
import NexusLift.P1.Canon.CtAddLiftValidation

/-!
# NexusLift trusted P1 semantics (stage 1 foundation)

This root module exposes the trusted P1 semantic foundation intended for future
NexusLift translation-validity proofs.  It contains types, unsigned word
semantics, the UB/termination outcome model, the expression/statement AST, the
region/contract foundation, the pointer-region access model, a pure scalar
expression evaluator, an executable call-free expression/lvalue evaluator, a
runtime local/external-region state and entry binding, a relational
statement/call/entry semantics with explicit finite UB and contract loop
measure obligations, and a certified executable single-level loop combinator
for deterministic loop bodies.

It also contains the P1 static well-formedness layer (`StaticWF`): per-function
loop-contract completeness and scoped numeric measure checks for every function
in the Program closure, a static call-graph rank certificate rejecting recursive
and pointer-parameter callees, call-position/call-result/argument checks, and
external entry-value validation (including Program `StructDef` name, field
order, field names and field types for struct arguments).  Static entry
well-formedness is required by `EntryWellFormed` inside `ExecEntry`; runtime
`bindEntry?` remains a separate input-binding condition.

The concrete hand-written `ct_add` source model (`CtAdd`) and its full
`CtAdd*` proof stack are retained as a reference/regression target.  That stack
proves static/binding facts, ready-invariant real body/data-path progress,
finite loop totality and exit, the real entry/return/UB/final-region/frame
behavior, the ready loop certificate and `Translation.Valid` for the explicitly
reference shallow model.  The trusted frontend canonical `ct_add` artifact is
also imported unmodified as `NexusLift.Ast.CtAdd`, with a separate canonical
proof stack described below.  Neither stack is an official L2/L1 refinement
claim.

`StaticWFExamples` exercises the entry checks: struct-name/field-order/field-type
rejection, a loop-free helper called under a strict call rank with no helper
contract, direct-recursion rejection, and rejection of a loop-bearing Program
closure member without a loop-contract entry.

The stage-3 M3-1 interface layer is also present, with interface definitions and
interface-level soundness/consistency consequences (but no generated-model
validity proof):
`P1.Model.Program`/`P1.Model.EntryResult`, the additive
`P1.Source.EntryOutcome` wrapper with soundness/projection lemmas from the
unchanged `ExecEntry` relation, the generic source `LoopCertificate` interface
with its guarded `LoopTermination`/well-foundedness derivation, and
`P1.Translation.Valid` with source `EntryTotal`/`EntryFunctional`/`EntryComplete`
targets.  `Valid` does not add a static-WF/input-existence conjunction: the
independent gate must check static well-formedness and acceptance-domain
existence, as well as the separate loop-invariant reachability and source
loop-totality obligations.  The `Model.Primitive` namespace documents the allowed atomic-
primitive boundary; it does not type-enforce that generated models avoid the
whole `ExecStmt`/`ExecLoop`/`ExecCall`/`ExecEntry` relations, so the gate must
check that as well.  A successful `Valid` instance implies the corresponding
source totality/functionality targets for its resolved entry, but no
unconditional source completeness theorem and no `Translation.Valid` proof for
any generated model is claimed.

The M3-2 reference fixture (`ReferenceFixture`, `ReferenceModel`,
`ReferenceValidation`) has a complete kernel-checked `Translation.Valid` proof
for the synthetic loop-free/call-free `ref_flag` fixture.  It covers the normal
return branch, the missing-return UB branch, final external regions, the
read-only frame, and the fixture's source `EntryTotal`/`EntryFunctional`/
`EntryComplete` targets.  The model is a reference hand-written shallow model,
not a generated model from the trusted canonical AST, and it is not an official
L2 claim.

The M3-3 `ct_add` layer now has two targets.  The hand-written reference stack
(`CtAdd`, `CtAddLoop`, `CtAddEntry`, `CtAddReady`, `CtAddDataPath`, `CtAddBody`,
`CtAddModel`, `CtAddValidation`, `CtAddCertificate`) proves ready-invariant body
progress, real result/carry statement execution, loop totality/exit, entry/UB/
return/final-region behavior, the read-only frame, the complete ready loop
certificate and `ctAddTranslationValid : Translation.Valid` for its reference
shallow model.

The trusted frontend canonical `ct_add` artifact is imported without edits as
`NexusLift.Ast.CtAdd` (module path `NexusLift/Ast/CtAdd.lean`, SHA-256
`b9f959f62668e1a48e9823d466730c7183af71faf0bc1e5a7870982933d3f8b4`).
`NexusLift.Ast` is a formal import aggregator for generated files that keep
`import NexusLift.Ast`; it contains no program definitions.  The canonical proof
stack lives under `NexusLift.P1.Canon` and uses a
definitionally equal proof-view decomposition of the artifact (all source spans,
ids, literal annotations and parameter constness preserved; both `ctAddProgram`
and `ctAddContract` are proved equal to the imported artifact's `program` and
`entryContract`).  It proves the same ready-invariant real body/result/carry and
loop totality/certificate results, the entry/UB/return/final-region/frame
results, and `ctAddCanonicalTranslationValid` directly for that artifact program
and entry contract.  The resolved artifact entry function is recorded by
`ctAddCanonicalFunctionFind`/`ctAddCanonicalFunctions`; source
`EntryTotal`/`EntryFunctional`/`EntryComplete` for it are provided by
`ctAddCanonicalEntryTotal`/`ctAddCanonicalEntryFunctional`/
`ctAddCanonicalEntryComplete`.

The loop-lift protocol is additive in `P1.ModelLoop` and `P1.LiftProtocol`.
`ModelLoop` defines trusted `Model.LoopCertificate`, the specialized
`Model.ForLoopCertificate`/`Model.WhileLoopCertificate` aliases, the total
`Model.forLoop`/`Model.whileLoop` helpers, new `Model.Primitive` aliases
(`evalLoopCondition?`, `loopGuard`, `contractLoopMeasure?`, `contractLoopMeasure`,
`execIncDec?`, `incDecValue?`, `declareLocalPure?`) and the single-entry
`Model.singleEntryContractEnv`.  `LiftProtocol` adds `Lift.RawCandidate`,
`Lift.AcceptedEvidence`, `Lift.singleEntryClosure` and
`Lift.SingleEntryContractBinding`.  These are additive interfaces: the M3-1
`Model.Program`/`Translation.Valid` shapes and the loop-free generated output
shape are unchanged.  A looped raw model exposes a `LoopCertificates` type
(declared `: Type`) and an open `rawModel : LoopCertificates → Model.Program`;
the validation module supplies proved certificates, builds the closed
`acceptedModel` and states `translation_valid`.  The gate can package the proof
as `Lift.AcceptedEvidence` and check `Lift.SingleEntryContractBinding` for the
current single-entry closure scope.

The reference raw/validation demonstration is in `Canon.CtAddLiftModel` and
`Canon.CtAddLiftValidation`.  It targets the canonical artifact through the
`NexusLift.Ast` import aggregator (the trusted artifact remains
`NexusLift/Ast/CtAdd.lean`).  The raw module proves the loop-certificate
decrease and exposes the open `rawModel`; the validation module proves
`translation_valid`, the artifact-facing `translation_valid_artifact`,
`ctAddLiftSingleEntryBinding` and `acceptedEvidence`.  These are explicitly
reference protocol modules, not C++ lift output; the actual generated model and
its translation proof remain open.

The canonical proof uses the explicitly labeled reference shallow model
(`ctAddModel`) as an intermediate target.  The actual `lift` generator still
does not support the loop-bearing `ct_add` fixture, so no lift-generated model,
generator/model integration or independent M3-5 gate/tool acceptance is
claimed.  The canonical artifact exports a semantic `program` and `entryContract`
but no closure `ContractEnv`; the canonical theorem uses the defined single-entry
`ctAddContracts` environment.  The loop-lift protocol now defines
`Model.singleEntryContractEnv` and proves the `ct_add`
`SingleEntryContractBinding`; exporting a full closure contract environment for
multi-function closures remains a tool-interface gap for later m1r batches.
M3-3 is therefore proved at the canonical source/validity level for the
reference shallow model, not yet at the lift-generated-model/tool-acceptance
level; the loop protocol/reference do not change that boundary.

It does **not** contain lift-generated models, generated-model
translation-validity proofs, L2 theorems or registry data.  The imported
canonical `ct_add` AST is trusted frontend output, not a lifter product.  Stage 1
is still not complete: the executable total-function path for arbitrary nested
loops/calls, divergence semantics, complete closure-contract encoding (including
the unresolved single-sidecar contract schema for loop-bearing callees), lift
support for loops/`ct_add` and translation-validity proofs for lift-generated
models, and the independent gate/M3-5 tool acceptance remain gaps.  The
execution relations derive only finite `.ok`/`.ub` outcomes; a missing finite
derivation is not a proof of divergence.  See
`tools/NexusLift/docs/LEAN_INTERFACE.md` for the interface boundaries and the
project verification status documentation for recorded stage-1 gaps.
-/
