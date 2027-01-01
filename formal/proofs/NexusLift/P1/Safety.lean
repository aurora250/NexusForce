import Init

/-!
# NexusLift P1 outcomes, UB and termination

The semantic result of a P1 evaluation/function is `Outcome α`:

* `ok v` — the computation returned normally with value `v`;
* `ub` — the computation reached an undefined-behaviour obligation;
* `diverge` — the computation does not terminate (not UB).

`ub` and `diverge` are deliberately distinct.  `NoUB` only rules out the
undefined-behaviour outcome; a terminating result is expressed separately by
`Terminates`, which requires an `ok` outcome.

Termination is not modelled with a fixed fuel or bounded unrolling.  Instead a
loop exposes a `LoopTermination` interface: a condition, one-step backedge
relation and a natural-number measure.  A valid obligation gives a strictly
decreasing measure on every backedge and therefore well-foundedness of the
(reversed) backedge relation via `Acc`.  The concrete statement/loop semantics
will later instantiate this interface; this module does not assume a fuel
parameter.
-/

namespace NexusLift.P1

/-- Semantic outcome of a P1 evaluation or function call. -/
inductive Outcome (α : Type u) : Type u where
  | ok (value : α)
  | ub
  | diverge
  deriving Repr, DecidableEq

namespace Outcome

/-- Sequential composition.  `ub` and `diverge` are absorbing and are not
collapsed into one another. -/
def bind {α β : Type u} (o : Outcome α) (f : α → Outcome β) : Outcome β :=
  match o with
  | .ok a => f a
  | .ub => .ub
  | .diverge => .diverge

/-- Functorial map over a normal result. -/
def map {α β : Type u} (f : α → β) : Outcome α → Outcome β
  | .ok a => .ok (f a)
  | .ub => .ub
  | .diverge => .diverge

/-- The computation returned a value. -/
def Terminates {α : Type u} (o : Outcome α) : Prop :=
  ∃ a, o = .ok a

/-- The computation did not reach UB.  Divergence still satisfies `NoUB`; use
`Terminates` when normal termination is required. -/
def NoUB {α : Type u} (o : Outcome α) : Prop := o ≠ .ub

/-- The computation took the divergence outcome. -/
def Diverges {α : Type u} (o : Outcome α) : Prop := o = .diverge

@[simp] theorem bind_ok {α β : Type u} (a : α) (f : α → Outcome β) :
    Outcome.bind (.ok a) f = f a := rfl

@[simp] theorem bind_ub {β : Type u} (f : α → Outcome β) :
    Outcome.bind (.ub : Outcome α) f = .ub := rfl

@[simp] theorem bind_diverge {β : Type u} (f : α → Outcome β) :
    Outcome.bind (.diverge : Outcome α) f = .diverge := rfl

@[simp] theorem map_ok {α β : Type u} (f : α → β) (a : α) :
    Outcome.map f (.ok a) = .ok (f a) := rfl

@[simp] theorem map_ub {α β : Type u} (f : α → β) :
    Outcome.map f (.ub : Outcome α) = .ub := rfl

@[simp] theorem map_diverge {α β : Type u} (f : α → β) :
    Outcome.map f (.diverge : Outcome α) = .diverge := rfl

theorem terminates_ok {α : Type u} (a : α) : Outcome.Terminates (.ok a : Outcome α) :=
  ⟨a, rfl⟩

theorem ok_noUB {α : Type u} (a : α) : Outcome.NoUB (.ok a : Outcome α) := by
  simp [Outcome.NoUB]

theorem ub_not_noUB {α : Type u} : ¬ Outcome.NoUB (.ub : Outcome α) := by
  simp [Outcome.NoUB]

theorem diverge_not_terminates {α : Type u} :
    ¬ Outcome.Terminates (.diverge : Outcome α) := by
  rintro ⟨a, h⟩
  cases h

theorem diverge_noUB {α : Type u} : Outcome.NoUB (.diverge : Outcome α) := by
  simp [Outcome.NoUB]

end Outcome

/-- A measure decreases on every step of a relation. -/
def MeasureDecreasesOn {State : Type u} (measure : State → Nat)
    (step : State → State → Prop) : Prop :=
  ∀ s s', step s s' → measure s' < measure s

/-- If every step strictly decreases a natural-number measure, then the reversed
step relation is well-founded.  This is the kernel-checked termination
interface used by P1 loop obligations; no fuel or unrolling is involved. -/
theorem acc_reverse_of_measure_decreases {State : Type u} (measure : State → Nat)
    (step : State → State → Prop) (h : MeasureDecreasesOn measure step) :
    ∀ s, Acc (fun a b => step b a) s := by
  have aux : ∀ n, ∀ s, measure s = n → Acc (fun a b => step b a) s := by
    intro n
    induction n using Nat.strongRecOn with
    | ind n ih =>
        intro s hs
        refine Acc.intro s ?_
        intro y hy
        exact ih (measure y) (by simpa [hs] using h s y hy) y rfl
  intro s
  exact aux (measure s) s rfl

theorem wellFounded_reverse_of_measure_decreases {State : Type u} (measure : State → Nat)
    (step : State → State → Prop) (h : MeasureDecreasesOn measure step) :
    WellFounded (fun a b => step b a) :=
  ⟨acc_reverse_of_measure_decreases measure step h⟩

/-- A loop-termination interface.  `condition` is the loop condition (or the
backedge guard), `backedge` one iteration transition, and `measure` the
contract-supplied natural-number measure. -/
structure LoopTermination (State : Type u) : Type u where
  condition : State → Prop
  backedge : State → State → Prop
  measure : State → Nat

namespace LoopTermination

/-- The effective transition of one loop iteration: the condition holds and the
backedge is taken. -/
def Step {State : Type u} (t : LoopTermination State) (s s' : State) : Prop :=
  t.condition s ∧ t.backedge s s'

/-- The P1 loop-termination obligation: while the condition holds the measure is
positive, and every effective backedge strictly decreases it. -/
def Valid {State : Type u} (t : LoopTermination State) : Prop :=
  (∀ s, t.condition s → 0 < t.measure s) ∧
    ∀ s s', t.Step s s' → t.measure s' < t.measure s

/-- A valid loop-termination obligation implies well-foundedness of the
reversed effective backedge relation. -/
theorem wellFounded_of_valid {State : Type u} (t : LoopTermination State)
    (h : t.Valid) : WellFounded (fun a b => t.Step b a) := by
  apply wellFounded_reverse_of_measure_decreases t.measure t.Step
  intro s s' hs
  exact h.2 s s' hs

/-- `Valid` implies the measure-decrease property alone. -/
theorem measure_decreases {State : Type u} (t : LoopTermination State)
    (h : t.Valid) : MeasureDecreasesOn t.measure t.Step := by
  intro s s' hs
  exact h.2 s s' hs

end LoopTermination

end NexusLift.P1
