import NexusLift.P1.Types
import NexusLift.P1.Safety
import NexusLift.P1.Word
import NexusLift.P1.Contract

/-!
# NexusLift P1 external-region memory model

A P1 pointer parameter denotes one external region with a fixed element width, a
runtime length and a data array.  P1 has no pointer arithmetic, comparison,
dereference or null literal; the only pointer operation is indexing a declared
pointer parameter.  A region access is therefore a single region state plus an
index:

* a write-only region read is UB by contract;
* a read-only region write is UB by contract;
* a null region is not dereferenceable;
* an index outside `[0, length)` is UB.

`RegionState` is parameterized by the element width, so every stored word has
the correct width.  The current module models one region state at a time.  A
multi-region memory map, runtime alias partition, local-object store and the
contract precondition tying a pointer argument to its region are later-stage
work; the contract-side alias and access rules are defined in `Contract.lean`.
-/

namespace NexusLift.P1

/-- Runtime state of one external pointer region.  `length` is the public
region length, `data` stores the initialized elements and `isNull` records the
pointer nullness allowed at length zero by the contract. -/
structure RegionState (w : WordWidth) where
  length : Nat
  data : Fin length → Word w
  isNull : Bool := false

/-- A well-formed region may be null only when its length is zero.  The contract
additionally has to allow null-at-zero via `null_when_length_zero`. -/
def RegionState.wellFormed (r : RegionState w) : Prop :=
  r.isNull = true → r.length = 0

/-- The empty region: length zero and null.  Writing to it is never allowed and
reading any index is UB by the out-of-bounds rule. -/
def RegionState.empty (w : WordWidth) : RegionState w :=
  { length := 0, data := fun i => Fin.elim0 i, isNull := true }

theorem RegionState.empty_wellFormed (w : WordWidth) :
    (RegionState.empty w).wellFormed := by
  intro _
  rfl

/-- Read one element of a region with the given access declaration. -/
def RegionState.read (r : RegionState w) (mode : AccessMode) (index : Nat) :
    Outcome (Word w) :=
  if !mode.canRead then
    .ub
  else if r.isNull then
    .ub
  else
    if h : index < r.length then
      .ok (r.data ⟨index, h⟩)
    else
      .ub

/-- Write one element of a region with the given access declaration.  A
successful write preserves the region length and non-nullness. -/
def RegionState.write (r : RegionState w) (mode : AccessMode) (index : Nat)
    (value : Word w) : Outcome (RegionState w) :=
  if !mode.canWrite then
    .ub
  else if r.isNull then
    .ub
  else
    if index < r.length then
      .ok
        { length := r.length
          data := fun j => if j.val = index then value else r.data j
          isNull := r.isNull }
    else
      .ub

theorem RegionState.read_ub_of_writeOnly (r : RegionState w) (index : Nat) :
    r.read .write index = .ub := by
  simp [RegionState.read]

theorem RegionState.write_ub_of_readOnly (r : RegionState w) (index : Nat)
    (value : Word w) :
    r.write .read index value = .ub := by
  simp [RegionState.write]

theorem RegionState.read_ub_of_null (r : RegionState w) (mode : AccessMode)
    (index : Nat) (h : r.isNull = true) :
    r.read mode index = .ub := by
  simp [RegionState.read, h]

theorem RegionState.write_ub_of_null (r : RegionState w) (mode : AccessMode)
    (index : Nat) (value : Word w) (h : r.isNull = true) :
    r.write mode index value = .ub := by
  simp [RegionState.write, h]

theorem RegionState.read_ub_of_length_zero (r : RegionState w) (mode : AccessMode)
    (index : Nat) (h : r.length = 0) :
    r.read mode index = .ub := by
  simp [RegionState.read, h]

theorem RegionState.write_ub_of_length_zero (r : RegionState w) (mode : AccessMode)
    (index : Nat) (value : Word w) (h : r.length = 0) :
    r.write mode index value = .ub := by
  simp [RegionState.write, h]

theorem RegionState.read_ok_of_lt (r : RegionState w) (mode : AccessMode) (index : Nat)
    (hmode : mode.canRead = true) (hnull : r.isNull = false) (hidx : index < r.length) :
    r.read mode index = .ok (r.data ⟨index, hidx⟩) := by
  simp [RegionState.read, hmode, hnull, hidx]

theorem RegionState.read_ub_of_ge (r : RegionState w) (mode : AccessMode) (index : Nat)
    (hmode : mode.canRead = true) (hnull : r.isNull = false) (hge : r.length ≤ index) :
    r.read mode index = .ub := by
  have hnot : ¬ index < r.length := Nat.not_lt.mpr hge
  simp [RegionState.read, hmode, hnull, hnot]

theorem RegionState.write_ub_of_ge (r : RegionState w) (mode : AccessMode) (index : Nat)
    (value : Word w) (hmode : mode.canWrite = true) (hnull : r.isNull = false)
    (hge : r.length ≤ index) :
    r.write mode index value = .ub := by
  have hnot : ¬ index < r.length := Nat.not_lt.mpr hge
  simp [RegionState.write, hmode, hnull, hnot]

theorem RegionState.write_ok_of_lt (r : RegionState w) (mode : AccessMode) (index : Nat)
    (value : Word w) (hmode : mode.canWrite = true) (hnull : r.isNull = false)
    (hidx : index < r.length) :
    r.write mode index value =
      .ok
        { length := r.length
          data := fun j => if j.val = index then value else r.data j
          isNull := r.isNull } := by
  simp [RegionState.write, hmode, hnull, hidx]

/-- A successful write preserves the region length. -/
theorem RegionState.write_preserves_length (r : RegionState w) (mode : AccessMode)
    (index : Nat) (value : Word w) (r' : RegionState w)
    (h : r.write mode index value = .ok r') : r'.length = r.length := by
  by_cases hcan : mode.canWrite = true
  · by_cases hnull : r.isNull = true
    · have hb := RegionState.write_ub_of_null r mode index value hnull
      rw [hb] at h
      cases h
    · have hnull' : r.isNull = false := by simpa using hnull
      by_cases hidx : index < r.length
      · have hok := RegionState.write_ok_of_lt r mode index value hcan hnull' hidx
        rw [hok] at h
        injection h with h'
        rw [← h']
      · have hge : r.length ≤ index := Nat.le_of_not_lt hidx
        have hb := RegionState.write_ub_of_ge r mode index value hcan hnull' hge
        rw [hb] at h
        cases h
  · have hb : r.write mode index value = .ub := by simp [RegionState.write, hcan]
    rw [hb] at h
    cases h

end NexusLift.P1
