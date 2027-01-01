import Mathlib

/-!
# Fixed-width limb helpers

This module contains the little-endian 32-bit limb representation shared by the
NexusForce reference models and the basic arithmetic lemmas used by
`NexusForce.Crypto.CtArith`.

A limb list `[x₀, x₁, ..., xₙ₋₁]` denotes the natural number
`x₀ + 2^32 * x₁ + ... + (2^32)^(n-1) * xₙ₋₁` (see `limbValue`).  The public
limb count of an operation is the length of the list passed to it.
-/

namespace NexusForce.Crypto

/-- Number of bits in one limb. -/
def limbBits : Nat := 32

/-- Value of the base used by little-endian limb lists. -/
def limbBase : Nat := 2 ^ limbBits

/-- Mask with all 32 bits of a limb set. -/
def limbMask : Nat := limbBase - 1

@[simp] theorem limbBits_eq : limbBits = 32 := rfl

theorem limbBase_eq : limbBase = 2 ^ 32 := rfl

theorem limbMask_eq : limbMask = 2 ^ 32 - 1 := rfl

theorem limbBase_pos : 0 < limbBase := by
  rw [limbBase_eq]
  positivity

theorem limbBase_gt_one : 1 < limbBase := by
  rw [limbBase_eq]
  norm_num

theorem limbBase_ne_zero : limbBase ≠ 0 := Nat.ne_of_gt limbBase_pos

theorem limbMask_lt_limbBase : limbMask < limbBase := by
  rw [limbMask_eq, limbBase_eq]
  norm_num

theorem limbMask_add_one : limbMask + 1 = limbBase := by
  rw [limbMask_eq, limbBase_eq]
  norm_num

/-- Two to the power of a multiple of the limb width. -/
theorem limbBase_pow_eq (n : Nat) : limbBase ^ n = 2 ^ (limbBits * n) := by
  rw [limbBase, ← pow_mul]

/-- Value of a little-endian list of unsigned limbs. -/
def limbValue : List Nat → Nat
  | [] => 0
  | x :: xs => x + limbBase * limbValue xs

/-- Every limb of the list fits in 32 bits. -/
def ValidLimbs (xs : List Nat) : Prop := ∀ x ∈ xs, x < limbBase

theorem validLimbs_nil : ValidLimbs [] := by
  simp [ValidLimbs]

theorem validLimbs_cons_iff {x : Nat} {xs : List Nat} :
    ValidLimbs (x :: xs) ↔ x < limbBase ∧ ValidLimbs xs := by
  constructor
  · intro h
    exact ⟨h x (by simp), fun z hz => h z (by simp [hz])⟩
  · rintro ⟨hx, hxs⟩ z hz
    rcases List.mem_cons.mp hz with rfl | hz
    · exact hx
    · exact hxs z hz

theorem validLimbs_tail {x : Nat} {xs : List Nat} (h : ValidLimbs (x :: xs)) :
    ValidLimbs xs := (validLimbs_cons_iff.mp h).2

theorem validLimbs_head {x : Nat} {xs : List Nat} (h : ValidLimbs (x :: xs)) :
    x < limbBase := (validLimbs_cons_iff.mp h).1

theorem validLimbs_take {xs : List Nat} (h : ValidLimbs xs) (n : Nat) :
    ValidLimbs (xs.take n) := by
  intro x hx
  exact h x (List.mem_of_mem_take hx)

theorem validLimbs_reverse {xs : List Nat} (h : ValidLimbs xs) :
    ValidLimbs xs.reverse := by
  intro x hx
  exact h x (List.mem_reverse.mp hx)

theorem validLimbs_append_iff {xs ys : List Nat} :
    ValidLimbs (xs ++ ys) ↔ ValidLimbs xs ∧ ValidLimbs ys := by
  constructor
  · intro h
    refine ⟨fun z hz => h z (List.mem_append.mpr (Or.inl hz)),
      fun z hz => h z (List.mem_append.mpr (Or.inr hz))⟩
  · rintro ⟨hx, hy⟩ z hz
    rcases List.mem_append.mp hz with hz | hz
    · exact hx z hz
    · exact hy z hz

theorem validLimbs_replicate (n x : Nat) (hx : x < limbBase) :
    ValidLimbs (List.replicate n x) := by
  intro z hz
  rw [List.eq_of_mem_replicate hz]
  exact hx

@[simp] theorem validLimbs_singleton (x : Nat) :
    ValidLimbs [x] ↔ x < limbBase := by
  simp [validLimbs_cons_iff, validLimbs_nil]

@[simp] theorem limbValue_nil : limbValue [] = 0 := rfl

@[simp] theorem limbValue_cons (x : Nat) (xs : List Nat) :
    limbValue (x :: xs) = x + limbBase * limbValue xs := rfl

@[simp] theorem limbValue_singleton (x : Nat) : limbValue [x] = x := by
  simp [limbValue]

theorem limbValue_append (xs ys : List Nat) :
    limbValue (xs ++ ys) = limbValue xs + limbBase ^ xs.length * limbValue ys := by
  induction xs with
  | nil => simp
  | cons x xs ih =>
      simp only [List.cons_append, limbValue_cons, ih, List.length_cons, pow_succ]
      ring

theorem limbValue_replicate_zero (n : Nat) : limbValue (List.replicate n 0) = 0 := by
  induction n with
  | zero => simp
  | succ n ih =>
      simp [List.replicate_succ, ih]

/-- A valid limb list is bounded by the base raised to its length. -/
theorem limbValue_lt_pow {xs : List Nat} (h : ValidLimbs xs) :
    limbValue xs < limbBase ^ xs.length := by
  induction xs with
  | nil => simp
  | cons x xs ih =>
      obtain ⟨hx, hxs⟩ := validLimbs_cons_iff.mp h
      have ih' := ih hxs
      have hle : limbValue xs + 1 ≤ limbBase ^ xs.length := Nat.succ_le_of_lt ih'
      have hmul : limbBase * (limbValue xs + 1) ≤ limbBase * limbBase ^ xs.length :=
        Nat.mul_le_mul_left limbBase hle
      rw [Nat.mul_add, Nat.mul_one] at hmul
      simp only [limbValue_cons, List.length_cons]
      rw [pow_succ]
      have hmul' : limbBase * limbValue xs + limbBase ≤ limbBase ^ xs.length * limbBase := by
        rw [Nat.mul_comm (limbBase ^ xs.length) limbBase]
        exact hmul
      omega

/-- The `i`-th limb is the `i`-th base-`2^32` digit of the value. -/
theorem limbValue_digit {xs : List Nat} (h : ValidLimbs xs) (i : Nat) :
    limbValue xs / limbBase ^ i % limbBase = xs.getD i 0 := by
  induction xs generalizing i with
  | nil => simp
  | cons x xs ih =>
      obtain ⟨hx, hxs⟩ := validLimbs_cons_iff.mp h
      cases i with
      | zero =>
          simp only [pow_zero, Nat.div_one, limbValue_cons, List.getD_cons_zero]
          rw [Nat.add_mul_mod_self_left, Nat.mod_eq_of_lt hx]
      | succ i =>
          simp only [limbValue_cons, List.getD_cons_succ]
          have hdiv : (x + limbBase * limbValue xs) / limbBase = limbValue xs := by
            rw [Nat.add_mul_div_left x (limbValue xs) limbBase_pos,
              Nat.div_eq_of_lt hx, Nat.zero_add]
          rw [pow_succ', ← Nat.div_div_eq_div_mul, hdiv]
          exact ih hxs i

/-- A valid limb list with value zero is the all-zero limb list. -/
theorem limbValue_eq_zero_iff {xs : List Nat} (h : ValidLimbs xs) :
    limbValue xs = 0 ↔ ∀ x ∈ xs, x = 0 := by
  constructor
  · intro hzero x hx
    -- Use the digit representation at a position where `x` occurs.
    obtain ⟨i, hi, rfl⟩ := List.mem_iff_getElem.mp hx
    have hdigit := limbValue_digit h i
    rw [hzero, Nat.zero_div, Nat.zero_mod] at hdigit
    have hget : xs.getD i 0 = xs[i]'hi := by
      rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hi]
      rfl
    rw [hget] at hdigit
    exact hdigit.symm
  · intro hall
    induction xs with
    | nil => simp
    | cons x xs ih =>
        have hx : x = 0 := hall x (by simp)
        have hxsValid : ValidLimbs xs := validLimbs_tail h
        have hxs : ∀ z ∈ xs, z = 0 := fun z hz => hall z (by simp [hz])
        have hzero := ih hxsValid hxs
        simp [limbValue, hx, hzero]

/-- Reversing a little-endian limb list and using the ordinary value after a
second reversal. -/
theorem limbValue_reverse_append (xs ys : List Nat) :
    limbValue ((xs ++ ys).reverse) = limbValue (ys.reverse) + limbBase ^ ys.length * limbValue (xs.reverse) := by
  rw [List.reverse_append, limbValue_append, List.length_reverse]

/-- Bit `i` of a limb list's value, when all limbs are valid, is the bit
`i % 32` of limb `i / 32`.  Out-of-range limbs are treated as zero. -/
theorem limbValue_testBit {xs : List Nat} (h : ValidLimbs xs) (i : Nat) :
    Nat.testBit (limbValue xs) i =
      decide ((xs.getD (i / limbBits) 0 / 2 ^ (i % limbBits)) % 2 = 1) := by
  let q := i / limbBits
  let r := i % limbBits
  have hr : r < 32 := by
    show i % limbBits < 32
    rw [limbBits_eq]
    exact Nat.mod_lt i (by norm_num)
  have hi : i = r + limbBits * q := by
    have hmd : i % limbBits + limbBits * (i / limbBits) = i := Nat.mod_add_div i limbBits
    simpa [q, r] using hmd.symm
  have hbit : Nat.testBit (limbValue xs) i =
      Nat.testBit (limbValue xs / limbBase ^ q) r := by
    conv_lhs => rw [hi]
    rw [Nat.testBit_add, ← limbBase_pow_eq q]
  let y := limbValue xs / limbBase ^ q
  have hmod : Nat.testBit (y % limbBase) r = Nat.testBit y r := by
    have h' := Nat.testBit_mod_two_pow y 32 r
    rw [← limbBase_eq] at h'
    have hdec : decide (r < 32) = true := decide_eq_true hr
    simpa [hdec] using h'
  have hdigit : y % limbBase = xs.getD q 0 := limbValue_digit h q
  calc
    Nat.testBit (limbValue xs) i = Nat.testBit y r := hbit
    _ = Nat.testBit (y % limbBase) r := hmod.symm
    _ = Nat.testBit (xs.getD q 0) r := by rw [hdigit]
    _ = decide ((xs.getD q 0 / 2 ^ r) % 2 = 1) :=
      Nat.testBit_eq_decide_div_mod_eq (x := xs.getD q 0) (i := r)
    _ = decide ((xs.getD (i / limbBits) 0 / 2 ^ (i % limbBits)) % 2 = 1) := by
      simp [q, r]


theorem limbMask_ne_zero : limbMask ≠ 0 := by
  rw [limbMask_eq]
  norm_num

/-- Masking a valid limb with `limbMask` leaves it unchanged. -/
theorem and_limbMask_eq_of_lt {x : Nat} (hx : x < limbBase) : x &&& limbMask = x := by
  rw [limbBase_eq] at hx
  rw [limbMask_eq]
  exact Nat.and_two_pow_sub_one_of_lt_two_pow hx

/-- A bitwise AND of a valid limb with anything is still a valid limb. -/
theorem land_lt_limbBase {x y : Nat} (hx : x < limbBase) : x &&& y < limbBase :=
  lt_of_le_of_lt Nat.and_le_left hx

/-- A bitwise OR of two valid limbs is still a valid limb. -/
theorem lor_lt_limbBase {x y : Nat} (hx : x < limbBase) (hy : y < limbBase) :
    x ||| y < limbBase := by
  rw [limbBase_eq] at hx hy ⊢
  exact Nat.or_lt_two_pow hx hy

/-- Value of a high-to-low (most significant first) limb list. -/
def highValue (xs : List Nat) : Nat := limbValue xs.reverse

theorem highValue_nil : highValue [] = 0 := rfl

theorem highValue_cons (x : Nat) (xs : List Nat) :
    highValue (x :: xs) = x * limbBase ^ xs.length + highValue xs := by
  unfold highValue
  rw [List.reverse_cons, limbValue_append]
  simp only [List.length_reverse, limbValue_singleton]
  ring

theorem highValue_lt_pow {xs : List Nat} (h : ValidLimbs xs) :
    highValue xs < limbBase ^ xs.length := by
  unfold highValue
  rw [← List.length_reverse]
  exact limbValue_lt_pow (validLimbs_reverse h)


theorem limbMask_mod_limbBase : limbMask % limbBase = limbMask :=
  Nat.mod_eq_of_lt limbMask_lt_limbBase

/-- If a binary function returns its left argument on all pairs of valid
members, then the pointwise zip equals the left list. -/
theorem zipWith_eq_left {f : Nat → Nat → Nat} {xs ys : List Nat}
    (hlen : xs.length = ys.length)
    (h : ∀ a b, a ∈ xs → b ∈ ys → f a b = a) :
    List.zipWith f xs ys = xs := by
  induction xs generalizing ys with
  | nil => cases ys <;> simp_all
  | cons a xs ih =>
      cases ys with
      | nil => simp at hlen
      | cons b ys =>
          simp only [List.zipWith_cons_cons, List.cons.injEq]
          refine ⟨h a b (by simp) (by simp), ?_⟩
          apply ih (by simpa using hlen)
          intro a' b' ha' hb'
          exact h a' b' (by simp [ha']) (by simp [hb'])

theorem zipWith_eq_right {f : Nat → Nat → Nat} {xs ys : List Nat}
    (hlen : xs.length = ys.length)
    (h : ∀ a b, a ∈ xs → b ∈ ys → f a b = b) :
    List.zipWith f xs ys = ys := by
  induction xs generalizing ys with
  | nil => cases ys <;> simp_all
  | cons a xs ih =>
      cases ys with
      | nil => simp at hlen
      | cons b ys =>
          simp only [List.zipWith_cons_cons, List.cons.injEq]
          refine ⟨h a b (by simp) (by simp), ?_⟩
          apply ih (by simpa using hlen)
          intro a' b' ha' hb'
          exact h a' b' (by simp [ha']) (by simp [hb'])

/-- Access to a zipped list at an in-range index. -/
theorem getD_zipWith_of_lt {f : Nat → Nat → Nat} {xs ys : List Nat} {i : Nat}
    (hx : i < xs.length) (hy : i < ys.length) :
    (List.zipWith f xs ys).getD i 0 = f (xs.getD i 0) (ys.getD i 0) := by
  rw [List.getD_eq_getElem?_getD]
  have hlt : i < (List.zipWith f xs ys).length := by
    simp [List.length_zipWith, hx, hy]
  rw [List.getElem?_eq_getElem hlt]
  simp only [Option.getD_some]
  rw [List.getElem_zipWith (f := f) (l := xs) (l' := ys) (i := i) (h := hlt)]
  -- Simplify the `getD` accesses using the in-range hypotheses.
  have hgd : ∀ (l : List Nat) (hl : i < l.length), l.getD i 0 = l[i]'hl := by
    intro l hl
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hl]
    rfl
  rw [hgd xs hx, hgd ys hy]

/-- `getD` of a `take` agrees below the take bound. -/
theorem getD_take_of_lt {xs : List Nat} {i n : Nat} (h : i < n) :
    (xs.take n).getD i 0 = xs.getD i 0 := by
  by_cases hi : i < xs.length
  · have htake : i < (xs.take n).length := by
      simp [List.length_take, h, hi]
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem htake,
      List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hi]
    simp only [Option.getD_some]
    exact List.getElem_take
  · have hle : xs.length ≤ i := Nat.le_of_not_lt hi
    have hle2 : (xs.take n).length ≤ i := by
      simp [List.length_take]
      omega
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_none hle2,
      List.getD_eq_getElem?_getD, List.getElem?_eq_none hle]
