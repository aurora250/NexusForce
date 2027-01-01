import NexusLift.P1.StmtExec

/-!
# NexusLift P1 certified single-level loop execution

The relational semantics in `StmtExec.lean` is the semantic contract.  This
module adds a small executable fragment for a single, pre-test loop whose body
execution is already a deterministic function.  The recursion is defined by
`WellFounded.fix` over the loop backedge relation and a strictly decreasing
natural-number measure; there is no fixed fuel and no bounded unrolling.

The executable fragment currently covers one loop level.  Nested loops, calls
inside an executable loop body, and a construction of the body function from
arbitrary AST statements are not covered here; those remain in the relational
semantics and are recorded as stage-1 gaps.
-/

namespace NexusLift.P1

/-- The semantic backedge relation of a deterministic pre-test loop: the guard
holds and the body returns normally or continues. -/
def LoopStepRel {α : Type} (condition : α → Bool)
    (body : α → Outcome (α × Control)) (s s' : α) : Prop :=
  condition s = true ∧
    ∃ c, body s = .ok (s', c) ∧ (c = .normal ∨ c = .continue)

/-- A body/guard decrease proof is exactly a measure-decrease proof for the
semantic backedge relation. -/
theorem loopStepRel_measureDecreases {α : Type} (condition : α → Bool)
    (body : α → Outcome (α × Control)) (measure : α → Nat)
    (h : ∀ s s' c, condition s = true → body s = .ok (s', c) →
      (c = .normal ∨ c = .continue) → measure s' < measure s) :
    MeasureDecreasesOn measure (LoopStepRel condition body) := by
  intro s s' hs
  rcases hs with ⟨hcond, c, hbody, hcontrol⟩
  exact h s s' c hcond hbody hcontrol

/-- Execute a single pre-test loop by well-founded recursion on the semantic
backedge relation.  Break is consumed by the loop, return propagates, UB is
propagated, and a normal/continue iteration recurses on the body state.  The
result control is therefore always `normal` or `return`; `break` and
`continue` do not escape this combinator. -/
def execWhileWith {α : Type} (condition : α → Bool)
    (body : α → Outcome (α × Control)) (measure : α → Nat)
    (hdec : ∀ s s' c, condition s = true → body s = .ok (s', c) →
      (c = .normal ∨ c = .continue) → measure s' < measure s)
    (s0 : α) : Outcome (α × Control) :=
  let wf : WellFounded (fun a b => LoopStepRel condition body b a) :=
    wellFounded_reverse_of_measure_decreases measure (LoopStepRel condition body)
      (loopStepRel_measureDecreases condition body measure hdec)
  WellFounded.fix (C := fun _ => Outcome (α × Control)) wf (fun s ih =>
    if hc : condition s = true then
      match hbody : body s with
      | .ok (s', c) =>
          match hc' : c with
          | .normal =>
              ih s' (by
                refine ⟨hc, .normal, ?_, Or.inl rfl⟩
                simpa [hc'] using hbody)
          | .continue =>
              ih s' (by
                refine ⟨hc, .continue, ?_, Or.inr rfl⟩
                simpa [hc'] using hbody)
          | .break => .ok (s', .normal)
          | .return v => .ok (s', .return v)
      | .ub => .ub
      | .diverge => .diverge
    else
      .ok (s, .normal)) s0

/-- A false guard exits immediately and normally. -/
theorem execWhileWith_cond_false {α : Type} (condition : α → Bool)
    (body : α → Outcome (α × Control)) (measure : α → Nat)
    (hdec : ∀ s s' c, condition s = true → body s = .ok (s', c) →
      (c = .normal ∨ c = .continue) → measure s' < measure s)
    {s : α} (hcond : condition s = false) :
    execWhileWith condition body measure hdec s = .ok (s, .normal) := by
  unfold execWhileWith
  rw [WellFounded.fix_eq]
  simp [hcond]

end NexusLift.P1
