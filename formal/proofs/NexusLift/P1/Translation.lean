import NexusLift.P1.Model
import NexusLift.P1.SourceBridge
import NexusLift.P1.LoopCertificate

/-!
# NexusLift translation-validity interface (M3-1)

This module defines the approved strong `Translation.Valid` shape for one entry
and its model:

* entry/closure/contract binding (entry identity, model closure names, model
  contract environment, model entry contract, model entry function);
* for every input satisfying `EntryWellFormed` for the entry and whose entry
  binding succeeds, the model's `execEntry` returns exactly the source outcome:
  same return value, same UB status and, on normal return, same final external
  region map;
* a read-only-region frame condition on normal results.

`Valid` follows design
`docs/design/NEXUSLIFT_STAGE3_TRANSLATION_DESIGN.md` section 3.3.  It
deliberately does **not** add a static-WF or input-existence conjunction: if no
input satisfies `EntryWellFormed` and binding, the behavioral equivalence is
vacuous.  The independent M3-5 gate must check static well-formedness and the
required acceptance-domain/non-vacuity conditions.  The shallow model interface
also cannot type-enforce the primitive boundary: the gate must check that
generated models do not call the whole `ExecStmt`/`ExecSeq`/`ExecLoop`/
`ExecCall`/`ExecEntry` relations.  This module does not implement the generator,
lifter, L1 refinement or any official L2 proof.

The separate loop-invariant reachability and source loop-totality obligations
are also targets rather than proved theorems here; the gate/source-completeness
proof must discharge them.

The module does not claim unconditional source totality for arbitrary P1
programs.  It proves only that a successful `Valid` instance entails the source
`EntryTotal`/`EntryFunctional` targets and model non-divergence on its contract
input domain, via the already-defined `Source.EntryOutcome` relation.
-/

namespace NexusLift.P1

/-- A region is read-only in a contract when it is declared with `read` access.
An absent region is not read-only. -/
def Contract.regionAccessIsReadOnly (c : Contract) (pointer : String) : Prop :=
  match c.findRegion? pointer with
  | some region => region.access.isReadOnly
  | none => False

end NexusLift.P1

namespace NexusLift.P1.Translation

/-- Translation validity for a fixed resolved entry.  This is the proof-bearing
shape behind the public `Valid`; it has no extra static WF or input-existence
field beyond the approved entry/closure/contract binding and per-input behavior. -/
structure ValidForEntry (ast : Program) (contracts : ContractEnv)
    (entry : Function) (entryContract : Contract) (model : Model.Program) : Prop where
  entryName : ast.entryFunction = entry.qualifiedName
  modelEntry : model.entryFunction = ast.entryFunction
  modelContracts : model.contracts = contracts
  modelEntryContract : model.entryContract = entryContract
  closure : Model.closureNames model.functions =
    ast.functions.map (fun f => f.qualifiedName)
  behavior : ∀ (inputs : EntryInputs) (initial : RuntimeState)
      (o : Outcome Model.EntryResult),
    EntryWellFormed ast contracts entry entryContract inputs →
    bindEntry? entryContract entry inputs = some initial →
    (model.execEntry inputs = o ↔ Source.EntryOutcome ast contracts entryContract inputs o)
  frame : ∀ (inputs : EntryInputs) (initial : RuntimeState) (r : Model.EntryResult),
    EntryWellFormed ast contracts entry entryContract inputs →
    bindEntry? entryContract entry inputs = some initial →
    model.execEntry inputs = .ok r →
    ∀ p : String, Contract.regionAccessIsReadOnly entryContract p →
      r.regions p = initial.getRegion? p

/-- Approved translation-validity signature: resolve the declared entry function
and compare the model to the trusted source semantics for all contract inputs. -/
def Valid (ast : Program) (contracts : ContractEnv) (entryContract : Contract)
    (model : Model.Program) : Prop :=
  ∃ entry : Function,
    ast.findFunction? ast.entryFunction = some entry ∧
      ValidForEntry ast contracts entry entryContract model

namespace ValidForEntry

/-- The source outcome for the model's actual result, on the contract domain. -/
theorem sourceOutcome {ast : Program} {contracts : ContractEnv} {entry : Function}
    {entryContract : Contract} {model : Model.Program}
    (h : ValidForEntry ast contracts entry entryContract model)
    {inputs : EntryInputs} {initial : RuntimeState}
    (hWF : EntryWellFormed ast contracts entry entryContract inputs)
    (hbind : bindEntry? entryContract entry inputs = some initial) :
    Source.EntryOutcome ast contracts entryContract inputs (model.execEntry inputs) :=
  (h.behavior inputs initial (model.execEntry inputs) hWF hbind).mp rfl

/-- A valid model cannot return divergence on a contract input. -/
theorem modelNoDiverge {ast : Program} {contracts : ContractEnv} {entry : Function}
    {entryContract : Contract} {model : Model.Program}
    (h : ValidForEntry ast contracts entry entryContract model)
    {inputs : EntryInputs} {initial : RuntimeState}
    (hWF : EntryWellFormed ast contracts entry entryContract inputs)
    (hbind : bindEntry? entryContract entry inputs = some initial) :
    model.execEntry inputs ≠ .diverge := by
  intro hdiv
  have hsource := (h.behavior inputs initial .diverge hWF hbind).mp hdiv
  exact Source.entryOutcome_not_diverge hsource

/-- A valid model entails the source totality target for its resolved entry. -/
theorem entryTotal {ast : Program} {contracts : ContractEnv} {entry : Function}
    {entryContract : Contract} {model : Model.Program}
    (h : ValidForEntry ast contracts entry entryContract model) :
    Source.EntryTotal ast contracts entry entryContract := by
  intro inputs initial hWF hbind
  have hfind : ast.findFunction? ast.entryFunction = some entry := by
    rw [hWF.hentry]
    exact hWF.hfn
  rcases sourceOutcome h hWF hbind with ⟨entry', hfind', hAt⟩
  rw [hfind] at hfind'
  cases hfind'
  exact ⟨model.execEntry inputs, hAt⟩

/-- A valid model entails source functionality for its resolved entry. -/
theorem entryFunctional {ast : Program} {contracts : ContractEnv} {entry : Function}
    {entryContract : Contract} {model : Model.Program}
    (h : ValidForEntry ast contracts entry entryContract model) :
    Source.EntryFunctional ast contracts entry entryContract := by
  intro inputs initial hWF hbind o₁ o₂ h₁ h₂
  have hfind : ast.findFunction? ast.entryFunction = some entry := by
    rw [hWF.hentry]
    exact hWF.hfn
  have hs₁ : Source.EntryOutcome ast contracts entryContract inputs o₁ := ⟨entry, hfind, h₁⟩
  have hs₂ : Source.EntryOutcome ast contracts entryContract inputs o₂ := ⟨entry, hfind, h₂⟩
  have hm₁ : model.execEntry inputs = o₁ :=
    (h.behavior inputs initial o₁ hWF hbind).mpr hs₁
  have hm₂ : model.execEntry inputs = o₂ :=
    (h.behavior inputs initial o₂ hWF hbind).mpr hs₂
  exact hm₁.symm.trans hm₂

/-- A valid model entails the combined source completeness target. -/
theorem entryComplete {ast : Program} {contracts : ContractEnv} {entry : Function}
    {entryContract : Contract} {model : Model.Program}
    (h : ValidForEntry ast contracts entry entryContract model) :
    Source.EntryComplete ast contracts entry entryContract :=
  ⟨entryTotal h, entryFunctional h⟩

end ValidForEntry

/-- A successful public `Valid` instance entails source totality for the
resolved entry.  This is conditional on `Valid`; unconditional source totality
for arbitrary P1 programs is not proved here. -/
theorem Valid.sourceEntryTotal {ast : Program} {contracts : ContractEnv}
    {entryContract : Contract} {model : Model.Program}
    (h : Valid ast contracts entryContract model) :
    ∃ entry : Function,
      ast.findFunction? ast.entryFunction = some entry ∧
        Source.EntryTotal ast contracts entry entryContract := by
  rcases h with ⟨entry, hfind, hValid⟩
  exact ⟨entry, hfind, ValidForEntry.entryTotal hValid⟩

/-- A successful public `Valid` instance entails source functionality for the
resolved entry.  This is conditional on `Valid`. -/
theorem Valid.sourceEntryFunctional {ast : Program} {contracts : ContractEnv}
    {entryContract : Contract} {model : Model.Program}
    (h : Valid ast contracts entryContract model) :
    ∃ entry : Function,
      ast.findFunction? ast.entryFunction = some entry ∧
        Source.EntryFunctional ast contracts entry entryContract := by
  rcases h with ⟨entry, hfind, hValid⟩
  exact ⟨entry, hfind, ValidForEntry.entryFunctional hValid⟩

/-- A successful public `Valid` instance entails both source completeness
targets for the resolved entry.  This is conditional on `Valid`; unconditional
source completeness for arbitrary P1 programs is not proved here. -/
theorem Valid.sourceEntryComplete {ast : Program} {contracts : ContractEnv}
    {entryContract : Contract} {model : Model.Program}
    (h : Valid ast contracts entryContract model) :
    ∃ entry : Function,
      ast.findFunction? ast.entryFunction = some entry ∧
        Source.EntryComplete ast contracts entry entryContract := by
  rcases h with ⟨entry, hfind, hValid⟩
  exact ⟨entry, hfind, ValidForEntry.entryComplete hValid⟩

end NexusLift.P1.Translation
