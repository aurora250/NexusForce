import NexusLift.P1.Model
import NexusLift.P1.StaticWF

/-!
# NexusLift source consequence bridge (M3-1)

This module adds an additive wrapper for the existing `ExecEntry` relation.  It
exposes the final external region map on normal termination without changing the
`ExecEntry` rules:

* `Source.EntryOutcomeAt` is an inductive relation for a fixed entry function.
  Its normal constructor carries the final state and return value, and its UB
  constructor delegates to `ExecEntry ... .ub`.  It has no divergence
  constructor, and the UB constructor carries no `Model.EntryResult`.
* `Source.EntryOutcome` resolves the entry function from
  `Program.entryFunction` via `Program.findFunction?`.
* The soundness/projection lemmas show that the wrapper and `ExecEntry` agree on
  normal return values and UB, that neither derives divergence, and that a normal
  `ExecEntry` result is projected to a wrapper result whose final regions are
  those of a final state.

`Source.EntryTotal`, `Source.EntryFunctional` and `Source.EntryComplete` are
targets for M3-2/M3-3.  This module only defines them; it does not prove any
unconditional source totality/completeness theorem for P1 programs.

These targets are stated on the `EntryWellFormed` input domain, so the static
program/loop-contract and call-graph checks included in `EntryWellFormed` (via
`ProgramStaticWF`) are part of the source target boundary; this module does not
reprove static well-formedness.
-/

namespace NexusLift.P1.Source

/-- Source entry result with final external regions, for a fixed entry function.
The normal constructor exposes the final state; the UB constructor deliberately
has no result value or final memory. -/
inductive EntryOutcomeAt (program : Program) (contracts : ContractEnv)
    (entry : Function) (entryContract : Contract) (inputs : EntryInputs) :
    Outcome Model.EntryResult → Prop where
  | ok {initial final : RuntimeState} {control : Control} {value : Option RValue}
      (hWF : EntryWellFormed program contracts entry entryContract inputs)
      (hbind : bindEntry? entryContract entry inputs = some initial)
      (hbody : ExecStmt (entryContext program contracts entry entryContract) initial
        (.block entry.body) (.ok (final, control)))
      (hfinish : finishCall? entry.returnType (.ok (final, control)) = some (.ok value)) :
      EntryOutcomeAt program contracts entry entryContract inputs
        (.ok { value := value, regions := final.regions })
  | ub (h : ExecEntry program contracts entry entryContract inputs .ub) :
      EntryOutcomeAt program contracts entry entryContract inputs .ub

/-- Entry result relation with the entry function resolved from the program's
declared `entryFunction` name. -/
def EntryOutcome (program : Program) (contracts : ContractEnv)
    (entryContract : Contract) (inputs : EntryInputs)
    (o : Outcome Model.EntryResult) : Prop :=
  ∃ entry : Function,
    program.findFunction? program.entryFunction = some entry ∧
      EntryOutcomeAt program contracts entry entryContract inputs o

private theorem finishCall?_ok_body {returnType : P1Type}
    {bodyOutcome : Outcome StateControl} {value : Option RValue}
    (h : finishCall? returnType bodyOutcome = some (.ok value)) :
    ∃ final control, bodyOutcome = .ok (final, control) := by
  cases bodyOutcome with
  | ok sc => exact ⟨sc.1, sc.2, rfl⟩
  | ub => simp [finishCall?] at h
  | diverge => simp [finishCall?] at h

/-- Soundness of the normal wrapper constructor: it projects to the existing
`ExecEntry` normal result with the same return value. -/
theorem entryOutcomeAt_ok_sound {r : Model.EntryResult}
    (h : EntryOutcomeAt program contracts entry entryContract inputs (.ok r)) :
    ExecEntry program contracts entry entryContract inputs (.ok r.value) := by
  cases h with
  | ok hWF hbind hbody hfinish =>
      exact ExecEntry.run hWF hbind hbody hfinish (Outcome.finite_ok _)

/-- Soundness of the UB wrapper constructor. -/
theorem entryOutcomeAt_ub_sound
    (h : EntryOutcomeAt program contracts entry entryContract inputs .ub) :
    ExecEntry program contracts entry entryContract inputs .ub := by
  cases h with
  | ub hExec => exact hExec

/-- The wrapper can never derive divergence. -/
theorem entryOutcomeAt_not_diverge
    (h : EntryOutcomeAt program contracts entry entryContract inputs .diverge) :
    False := by
  cases h

/-- The existing entry relation can never derive divergence. -/
theorem execEntry_not_diverge
    (h : ExecEntry program contracts entry entryContract inputs .diverge) : False := by
  cases h with
  | run _ _ _ _ hfin => exact hfin

/-- The entry function in an `ExecEntry` derivation is the resolved program
entry, giving the binding needed to relate it to the resolved wrapper. -/
theorem execEntry_entryResolution {o : Outcome (Option RValue)}
    (h : ExecEntry program contracts entry entryContract inputs o) :
    program.findFunction? program.entryFunction = some entry := by
  cases h with
  | run hWF _ _ _ _ =>
      rw [hWF.hentry]
      exact hWF.hfn

/-- Projection of a normal `ExecEntry` derivation into the additive wrapper.  The
produced result has the same return value; its external regions are those of the
final state in the projection. -/
theorem execEntry_ok_to_entryOutcomeAt {value : Option RValue}
    (h : ExecEntry program contracts entry entryContract inputs (.ok value)) :
    ∃ r : Model.EntryResult, r.value = value ∧
      EntryOutcomeAt program contracts entry entryContract inputs (.ok r) := by
  cases h with
  | run hWF hbind hbody hfinish _ =>
      rcases finishCall?_ok_body hfinish with ⟨final, control, hout⟩
      rw [hout] at hbody hfinish
      refine ⟨{ value := value, regions := final.regions }, rfl, ?_⟩
      exact EntryOutcomeAt.ok hWF hbind hbody hfinish

/-- Projection of an existing UB derivation into the additive wrapper. -/
theorem execEntry_ub_to_entryOutcomeAt
    (h : ExecEntry program contracts entry entryContract inputs .ub) :
    EntryOutcomeAt program contracts entry entryContract inputs .ub :=
  EntryOutcomeAt.ub h

/-- Resolved-entry projection of a normal `ExecEntry` derivation. -/
theorem execEntry_ok_to_entryOutcome {value : Option RValue}
    (h : ExecEntry program contracts entry entryContract inputs (.ok value)) :
    ∃ r : Model.EntryResult, r.value = value ∧
      EntryOutcome program contracts entryContract inputs (.ok r) := by
  have hfind := execEntry_entryResolution h
  rcases execEntry_ok_to_entryOutcomeAt h with ⟨r, hr, hAt⟩
  exact ⟨r, hr, entry, hfind, hAt⟩

/-- Resolved-entry projection of an existing UB derivation. -/
theorem execEntry_ub_to_entryOutcome
    (h : ExecEntry program contracts entry entryContract inputs .ub) :
    EntryOutcome program contracts entryContract inputs .ub := by
  have hfind := execEntry_entryResolution h
  exact ⟨entry, hfind, EntryOutcomeAt.ub h⟩

/-- Soundness of the resolved normal wrapper: it projects to an existing
`ExecEntry` result, for the same resolved entry. -/
theorem entryOutcome_ok_sound {r : Model.EntryResult}
    (h : EntryOutcome program contracts entryContract inputs (.ok r)) :
    ∃ entry : Function,
      program.findFunction? program.entryFunction = some entry ∧
        ExecEntry program contracts entry entryContract inputs (.ok r.value) := by
  rcases h with ⟨entry, hfind, hAt⟩
  exact ⟨entry, hfind, entryOutcomeAt_ok_sound hAt⟩

/-- Soundness of the resolved UB wrapper. -/
theorem entryOutcome_ub_sound
    (h : EntryOutcome program contracts entryContract inputs .ub) :
    ∃ entry : Function,
      program.findFunction? program.entryFunction = some entry ∧
        ExecEntry program contracts entry entryContract inputs .ub := by
  rcases h with ⟨entry, hfind, hAt⟩
  exact ⟨entry, hfind, entryOutcomeAt_ub_sound hAt⟩

/-- The resolved wrapper can never derive divergence. -/
theorem entryOutcome_not_diverge
    (h : EntryOutcome program contracts entryContract inputs .diverge) : False := by
  rcases h with ⟨_, _, hAt⟩
  exact entryOutcomeAt_not_diverge hAt

/-- For a resolved entry, the resolved wrapper and the explicit-entry wrapper
agree. -/
theorem entryOutcome_iff_entryOutcomeAt_of_find {o : Outcome Model.EntryResult}
    {entry : Function}
    (hfind : program.findFunction? program.entryFunction = some entry) :
    EntryOutcome program contracts entryContract inputs o ↔
      EntryOutcomeAt program contracts entry entryContract inputs o := by
  constructor
  · rintro ⟨entry', hfind', hAt⟩
    rw [hfind] at hfind'
    cases hfind'
    exact hAt
  · intro hAt
    exact ⟨entry, hfind, hAt⟩

/-- Source totality target: every well-formed, successfully bound input has at
least one finite source entry outcome.  Not proved unconditionally in M3-1. -/
def EntryTotal (program : Program) (contracts : ContractEnv)
    (entry : Function) (entryContract : Contract) : Prop :=
  ∀ (inputs : EntryInputs) (initial : RuntimeState),
    EntryWellFormed program contracts entry entryContract inputs →
    bindEntry? entryContract entry inputs = some initial →
    ∃ o : Outcome Model.EntryResult,
      EntryOutcomeAt program contracts entry entryContract inputs o

/-- Source determinism/completeness target: at most one source outcome on the
contract input domain.  Not proved unconditionally in M3-1. -/
def EntryFunctional (program : Program) (contracts : ContractEnv)
    (entry : Function) (entryContract : Contract) : Prop :=
  ∀ (inputs : EntryInputs) (initial : RuntimeState),
    EntryWellFormed program contracts entry entryContract inputs →
    bindEntry? entryContract entry inputs = some initial →
    ∀ (o₁ o₂ : Outcome Model.EntryResult),
      EntryOutcomeAt program contracts entry entryContract inputs o₁ →
      EntryOutcomeAt program contracts entry entryContract inputs o₂ →
      o₁ = o₂

/-- Combined source completeness target (totality and functionality). -/
def EntryComplete (program : Program) (contracts : ContractEnv)
    (entry : Function) (entryContract : Contract) : Prop :=
  EntryTotal program contracts entry entryContract ∧
    EntryFunctional program contracts entry entryContract

end NexusLift.P1.Source
