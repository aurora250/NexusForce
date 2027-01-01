import NexusForce.Crypto.Limb

/-!
# NexusForce fixed-width arithmetic model

This module models the fixed-width base layer declared in
`src/core/crypto/ct_arith.hpp`: `ct_mask_of`, `ct_zero`, `ct_copy`, `ct_add`,
`ct_sub`, `ct_compare`, `ct_nonzero`, `ct_bit_mask` and `ct_select`.  Limbs are
32-bit little-endian natural numbers; the public limb count determines every
loop bound.  In-place C++ operations are modelled as functions returning the
written limb list (and the explicit carry/borrow result where the C++ function
returns one).

The correctness statements below are value-level: for valid inputs (every limb
strictly below `2^32`) the model produces the same value as a direct integer
operation, and the auxiliary structural facts (length, limb validity and carry
or borrow bounds) are recorded as well.  Multiplication, inversion, modular and
Montgomery arithmetic, and byte conversion are outside this base-layer slice;
their status is tracked in `docs/design/CRYPTO_VERIFICATION_STATUS.md`.
-/

namespace NexusForce.Crypto

/-! ## Masks, zeroing and copying -/

/-- C++ `ct_mask_of`: `true` becomes `0xFFFFFFFF`, `false` becomes `0`. -/
def ct_mask_of (condition : Bool) : Nat :=
  if condition then limbMask else 0

@[simp] theorem ct_mask_of_true : ct_mask_of true = limbMask := rfl

@[simp] theorem ct_mask_of_false : ct_mask_of false = 0 := rfl

theorem ct_mask_of_lt_limbBase (condition : Bool) : ct_mask_of condition < limbBase := by
  cases condition <;> simp [ct_mask_of, limbBase_pos, limbMask_lt_limbBase]

theorem ct_mask_of_eq_limbMask_iff (condition : Bool) :
    ct_mask_of condition = limbMask ↔ condition = true := by
  cases condition <;> simp [ct_mask_of, eq_comm, limbMask_ne_zero]

theorem ct_mask_of_eq_zero_iff (condition : Bool) :
    ct_mask_of condition = 0 ↔ condition = false := by
  cases condition <;> simp [ct_mask_of, eq_comm, limbMask_ne_zero]

/-- C++ `ct_zero`: the returned limb list consists of `count` zero limbs. -/
def ct_zero (count : Nat) : List Nat := List.replicate count 0

theorem ct_zero_length (count : Nat) : (ct_zero count).length = count := by
  simp [ct_zero]

theorem ct_zero_valid (count : Nat) : ValidLimbs (ct_zero count) := by
  intro x hx
  rw [List.eq_of_mem_replicate hx]
  exact limbBase_pos

@[simp] theorem ct_zero_value (count : Nat) : limbValue (ct_zero count) = 0 := by
  simpa [ct_zero] using limbValue_replicate_zero count

/-- C++ `ct_copy`: after copying, the destination holds the first `count` limbs
of the source. -/
def ct_copy (count : Nat) (source : List Nat) : List Nat := source.take count

theorem ct_copy_length (count : Nat) (source : List Nat) :
    (ct_copy count source).length = min count source.length := by
  simp [ct_copy]

theorem ct_copy_eq_of_length_le {count : Nat} {source : List Nat} (h : source.length ≤ count) :
    ct_copy count source = source := by
  simp [ct_copy, List.take_of_length_le h]

theorem ct_copy_getD {count : Nat} {source : List Nat} {i : Nat} (hi : i < count) :
    (ct_copy count source).getD i 0 = source.getD i 0 := by
  simpa [ct_copy] using getD_take_of_lt (xs := source) (n := count) hi

/-! ## Addition -/

/-- Add two equal-length limb lists, returning the low limbs and the final
carry (the C++ `ct_add` loop). -/
def addAux : List Nat → List Nat → Nat → List Nat × Nat
  | x :: xs, y :: ys, c =>
      ((x + y + c) % limbBase :: (addAux xs ys ((x + y + c) / limbBase)).1,
       (addAux xs ys ((x + y + c) / limbBase)).2)
  | _, _, c => ([], c)

/-- C++ `ct_add` restricted to the public limb count. -/
def ct_add (count : Nat) (lhs rhs : List Nat) : List Nat × Nat :=
  addAux (lhs.take count) (rhs.take count) 0

theorem addAux_spec (xs : List Nat) :
    ∀ (ys : List Nat), xs.length = ys.length → ValidLimbs xs → ValidLimbs ys →
      ∀ c < 2,
        (addAux xs ys c).1.length = xs.length ∧
        ValidLimbs (addAux xs ys c).1 ∧
        (addAux xs ys c).2 < 2 ∧
        limbValue (addAux xs ys c).1 + limbBase ^ xs.length * (addAux xs ys c).2 =
          limbValue xs + limbValue ys + c := by
  induction xs with
  | nil =>
      intro ys hlen hx hy c hc
      cases ys with
      | nil => simp [addAux, ValidLimbs, hc]
      | cons y ys => simp at hlen
  | cons x xs ih =>
      intro ys hlen hx hy c hc
      cases ys with
      | nil => simp at hlen
      | cons y ys =>
          have hlen' : xs.length = ys.length := by simpa using hlen
          have hx' : ValidLimbs xs := validLimbs_tail hx
          have hy' : ValidLimbs ys := validLimbs_tail hy
          have hxlt : x < limbBase := validLimbs_head hx
          have hylt : y < limbBase := validLimbs_head hy
          have hs_lt : x + y + c < 2 * limbBase := by omega
          have hc' : (x + y + c) / limbBase < 2 :=
            (Nat.div_lt_iff_lt_mul limbBase_pos).2 hs_lt
          have hrec := ih ys hlen' hx' hy' ((x + y + c) / limbBase) hc'
          obtain ⟨hrec_len, hrec_valid, hrec_carry, hrec_val⟩ := hrec
          simp only [addAux]
          refine ⟨?_, ?_, ?_, ?_⟩
          · simp [hrec_len]
          · intro z hz
            rcases List.mem_cons.mp hz with rfl | hz
            · exact Nat.mod_lt _ limbBase_pos
            · exact hrec_valid z hz
          · exact hrec_carry
          · have hmod : (x + y + c) % limbBase + limbBase * ((x + y + c) / limbBase) =
                x + y + c := Nat.mod_add_div (x + y + c) limbBase
            have hpow : limbBase ^ (xs.length + 1) = limbBase ^ xs.length * limbBase := by
              rw [pow_succ]
            simp only [limbValue_cons, List.length_cons]
            nlinarith [hrec_val, hmod, hpow]

theorem ct_add_spec {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_add count lhs rhs).1.length = count ∧
    ValidLimbs (ct_add count lhs rhs).1 ∧
    (ct_add count lhs rhs).2 < 2 ∧
    limbValue (ct_add count lhs rhs).1 + limbBase ^ count * (ct_add count lhs rhs).2 =
      limbValue lhs + limbValue rhs := by
  have htakeL : lhs.take count = lhs := List.take_of_length_le (by omega)
  have htakeR : rhs.take count = rhs := List.take_of_length_le (by omega)
  have h := addAux_spec (lhs.take count) (rhs.take count)
    (by simp [List.length_take, hl, hr])
    (validLimbs_take hx count) (validLimbs_take hy count) 0 (by norm_num)
  simpa [ct_add, htakeL, htakeR, hl, hr] using h

theorem ct_add_length {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_add count lhs rhs).1.length = count :=
  (ct_add_spec hl hr hx hy).1

theorem ct_add_valid {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    ValidLimbs (ct_add count lhs rhs).1 :=
  (ct_add_spec hl hr hx hy).2.1

theorem ct_add_carry_lt_two {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_add count lhs rhs).2 < 2 :=
  (ct_add_spec hl hr hx hy).2.2.1

theorem ct_add_value {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    limbValue (ct_add count lhs rhs).1 + limbBase ^ count * (ct_add count lhs rhs).2 =
      limbValue lhs + limbValue rhs :=
  (ct_add_spec hl hr hx hy).2.2.2

/-! ## Subtraction -/

/-- Borrow out of one limb when subtracting `y + b` from `x`. -/
def subBorrow (x y b : Nat) : Nat := if x < y + b then 1 else 0

/-- Subtract two equal-length limb lists, returning the low limbs and the final
borrow (the C++ `ct_sub` loop). -/
def subAux : List Nat → List Nat → Nat → List Nat × Nat
  | x :: xs, y :: ys, b =>
      ((x + limbBase - y - b) % limbBase ::
          (subAux xs ys (subBorrow x y b)).1,
        (subAux xs ys (subBorrow x y b)).2)
  | _, _, b => ([], b)

/-- C++ `ct_sub` restricted to the public limb count. -/
def ct_sub (count : Nat) (lhs rhs : List Nat) : List Nat × Nat :=
  subAux (lhs.take count) (rhs.take count) 0

theorem subAux_spec (xs : List Nat) :
    ∀ (ys : List Nat), xs.length = ys.length → ValidLimbs xs → ValidLimbs ys →
      ∀ b < 2,
        (subAux xs ys b).1.length = xs.length ∧
        ValidLimbs (subAux xs ys b).1 ∧
        (subAux xs ys b).2 < 2 ∧
        limbValue xs + limbBase ^ xs.length * (subAux xs ys b).2 =
          limbValue ys + limbValue (subAux xs ys b).1 + b := by
  induction xs with
  | nil =>
      intro ys hlen hx hy b hb
      cases ys with
      | nil => simp [subAux, ValidLimbs, hb]
      | cons y ys => simp at hlen
  | cons x xs ih =>
      intro ys hlen hx hy b hb
      cases ys with
      | nil => simp at hlen
      | cons y ys =>
          have hlen' : xs.length = ys.length := by simpa using hlen
          have hx' : ValidLimbs xs := validLimbs_tail hx
          have hy' : ValidLimbs ys := validLimbs_tail hy
          have hxlt : x < limbBase := validLimbs_head hx
          have hylt : y < limbBase := validLimbs_head hy
          have hb' : subBorrow x y b < 2 := by
            dsimp [subBorrow]; split_ifs <;> omega
          have hrec := ih ys hlen' hx' hy' (subBorrow x y b) hb'
          obtain ⟨hrec_len, hrec_valid, hrec_carry, hrec_val⟩ := hrec
          have hstep : x + limbBase * subBorrow x y b =
              y + (x + limbBase - y - b) % limbBase + b := by
            by_cases hxy : x < y + b
            · have hlt : x + limbBase - y - b < limbBase := by omega
              have hborrow : subBorrow x y b = 1 := by simp [subBorrow, hxy]
              have hres : (x + limbBase - y - b) % limbBase = x + limbBase - y - b :=
                Nat.mod_eq_of_lt hlt
              rw [hborrow, hres]
              omega
            · have hge : y + b ≤ x := Nat.le_of_not_lt hxy
              have hborrow : subBorrow x y b = 0 := by simp [subBorrow, hxy]
              have hsub_lt : x - y - b < limbBase := by omega
              have heq : x + limbBase - y - b = (x - y - b) + limbBase := by omega
              have hres : (x + limbBase - y - b) % limbBase = x - y - b := by
                rw [heq, Nat.add_mod_right]
                exact Nat.mod_eq_of_lt hsub_lt
              rw [hborrow, hres]
              omega
          simp only [subAux]
          refine ⟨?_, ?_, ?_, ?_⟩
          · simp [hrec_len]
          · intro z hz
            rcases List.mem_cons.mp hz with rfl | hz
            · exact Nat.mod_lt _ limbBase_pos
            · exact hrec_valid z hz
          · exact hrec_carry
          · have hpow : limbBase ^ (xs.length + 1) = limbBase ^ xs.length * limbBase := by
              rw [pow_succ]
            simp only [limbValue_cons, List.length_cons]
            nlinarith [hrec_val, hstep, hpow]

theorem ct_sub_spec {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_sub count lhs rhs).1.length = count ∧
    ValidLimbs (ct_sub count lhs rhs).1 ∧
    (ct_sub count lhs rhs).2 < 2 ∧
    limbValue lhs + limbBase ^ count * (ct_sub count lhs rhs).2 =
      limbValue rhs + limbValue (ct_sub count lhs rhs).1 := by
  have htakeL : lhs.take count = lhs := List.take_of_length_le (by omega)
  have htakeR : rhs.take count = rhs := List.take_of_length_le (by omega)
  have h := subAux_spec (lhs.take count) (rhs.take count)
    (by simp [List.length_take, hl, hr])
    (validLimbs_take hx count) (validLimbs_take hy count) 0 (by norm_num)
  simpa [ct_sub, htakeL, htakeR, hl, hr] using h

theorem ct_sub_length {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_sub count lhs rhs).1.length = count :=
  (ct_sub_spec hl hr hx hy).1

theorem ct_sub_valid {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    ValidLimbs (ct_sub count lhs rhs).1 :=
  (ct_sub_spec hl hr hx hy).2.1

theorem ct_sub_borrow_lt_two {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_sub count lhs rhs).2 < 2 :=
  (ct_sub_spec hl hr hx hy).2.2.1

theorem ct_sub_value {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    limbValue lhs + limbBase ^ count * (ct_sub count lhs rhs).2 =
      limbValue rhs + limbValue (ct_sub count lhs rhs).1 :=
  (ct_sub_spec hl hr hx hy).2.2.2

/-- Borrow is `1` exactly when `lhs < rhs`. -/
theorem ct_sub_borrow_eq_one_iff {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_sub count lhs rhs).2 = 1 ↔ limbValue lhs < limbValue rhs := by
  have hspec := ct_sub_spec hl hr hx hy
  have hlenRes := hspec.1
  obtain ⟨_, hvalid, hcarry, hval⟩ := hspec
  have hboundL : limbValue lhs < limbBase ^ count := by
    have h := limbValue_lt_pow hx
    rwa [hl] at h
  have hboundR : limbValue rhs < limbBase ^ count := by
    have h := limbValue_lt_pow hy
    rwa [hr] at h
  have hboundRe : limbValue (ct_sub count lhs rhs).1 < limbBase ^ count := by
    have h := limbValue_lt_pow hvalid
    rwa [hlenRes] at h
  have hcr := hcarry
  -- The two possible borrow values lead to the two order cases.
  have hborrow_cases : (ct_sub count lhs rhs).2 = 0 ∨ (ct_sub count lhs rhs).2 = 1 := by omega
  rcases hborrow_cases with h0 | h1
  · rw [h0] at hval ⊢
    simp only [Nat.mul_zero, Nat.add_zero] at hval
    have hge : limbValue rhs ≤ limbValue lhs := by omega
    constructor
    · intro h; omega
    · intro hlt; omega
  · rw [h1] at hval ⊢
    have hlt : limbValue lhs < limbValue rhs := by omega
    simp [hlt]

/-- When no borrow is produced, the result is the ordinary difference. -/
theorem ct_sub_value_of_ge {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) (hge : limbValue rhs ≤ limbValue lhs) :
    limbValue (ct_sub count lhs rhs).1 = limbValue lhs - limbValue rhs := by
  have hspec := ct_sub_spec hl hr hx hy
  have hborrowCase : (ct_sub count lhs rhs).2 = 0 ∨ (ct_sub count lhs rhs).2 = 1 := by
    have := hspec.2.2.1; omega
  rcases hborrowCase with h0 | h1
  · rw [h0] at hspec
    have hval := hspec.2.2.2
    simp only [Nat.mul_zero, Nat.add_zero] at hval
    omega
  · have hlt := (ct_sub_borrow_eq_one_iff hl hr hx hy).mp h1
    omega

/-- When a borrow is produced, the result is `<rhs>` wrapped by `2^(32*count)`. -/
theorem ct_sub_value_of_lt {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) (hlt : limbValue lhs < limbValue rhs) :
    limbValue (ct_sub count lhs rhs).1 + limbValue rhs =
      limbValue lhs + limbBase ^ count := by
  have h1 : (ct_sub count lhs rhs).2 = 1 :=
    (ct_sub_borrow_eq_one_iff hl hr hx hy).mpr hlt
  have hval := ct_sub_value hl hr hx hy
  rw [h1, Nat.mul_one] at hval
  omega

/-! ## Comparison -/

/-- Compare two most-significant-first limb lists. -/
def compareHigh : List Nat → List Nat → Int
  | x :: xs, y :: ys =>
      if x > y then 1 else if x < y then -1 else compareHigh xs ys
  | _, _ => 0

/-- C++ `ct_compare` on little-endian limb lists. -/
def ct_compare (count : Nat) (lhs rhs : List Nat) : Int :=
  compareHigh (lhs.take count).reverse (rhs.take count).reverse

theorem compareHigh_spec (xs : List Nat) :
    ∀ (ys : List Nat), xs.length = ys.length → ValidLimbs xs → ValidLimbs ys →
      compareHigh xs ys =
        if highValue xs > highValue ys then 1
        else if highValue xs < highValue ys then -1 else 0 := by
  induction xs with
  | nil =>
      intro ys hlen hx hy
      cases ys with
      | nil => simp [compareHigh, highValue]
      | cons y ys => simp at hlen
  | cons x xs ih =>
      intro ys hlen hx hy
      cases ys with
      | nil => simp at hlen
      | cons y ys =>
          have hlen' : xs.length = ys.length := by simpa using hlen
          have hxs : ValidLimbs xs := validLimbs_tail hx
          have hys : ValidLimbs ys := validLimbs_tail hy
          have hxlt : x < limbBase := validLimbs_head hx
          have hylt : y < limbBase := validLimbs_head hy
          have hpow : limbBase ^ xs.length = limbBase ^ ys.length := by rw [hlen']
          have hxsval : highValue xs < limbBase ^ ys.length := by
            have h := highValue_lt_pow hxs
            rwa [hpow] at h
          have hysval : highValue ys < limbBase ^ ys.length := highValue_lt_pow hys
          by_cases hxy : x > y
          · have hgt : highValue (x :: xs) > highValue (y :: ys) := by
              rw [highValue_cons, highValue_cons, hpow]
              nlinarith [hxsval, hysval, hxy, hxlt, hylt,
                pow_pos limbBase_pos ys.length]
            simp [compareHigh, hxy, hgt]
          · by_cases hlt : x < y
            · have hltv : highValue (x :: xs) < highValue (y :: ys) := by
                rw [highValue_cons, highValue_cons, hpow]
                nlinarith [hxsval, hysval, hlt, hxlt, hylt,
                  pow_pos limbBase_pos ys.length]
              have hnotgt : ¬ highValue (x :: xs) > highValue (y :: ys) := by omega
              simp [compareHigh, hxy, hlt, hltv, hnotgt]
            · have heq : x = y := by omega
              subst heq
              have hgt_iff : (highValue (x :: xs) > highValue (x :: ys)) ↔
                  highValue xs > highValue ys := by
                rw [highValue_cons, highValue_cons, hpow]
                exact Nat.add_lt_add_iff_left
              have hlt_iff : (highValue (x :: xs) < highValue (x :: ys)) ↔
                  highValue xs < highValue ys := by
                rw [highValue_cons, highValue_cons, hpow]
                exact Nat.add_lt_add_iff_left
              have hIh := ih ys hlen' hxs hys
              have hrhs : (if highValue (x :: xs) > highValue (x :: ys) then (1 : Int)
                    else if highValue (x :: xs) < highValue (x :: ys) then -1 else 0) =
                  (if highValue xs > highValue ys then 1
                    else if highValue xs < highValue ys then -1 else 0) := by
                by_cases hg : highValue xs > highValue ys
                · have hgc : highValue (x :: xs) > highValue (x :: ys) := hgt_iff.mpr hg
                  simp [hg, hgc]
                · by_cases hl : highValue xs < highValue ys
                  · have hlc : highValue (x :: xs) < highValue (x :: ys) := hlt_iff.mpr hl
                    have hngc : ¬ highValue (x :: xs) > highValue (x :: ys) := by
                      intro h
                      have := hgt_iff.mp h
                      omega
                    simp [hg, hl, hlc, hngc]
                  · have hngc : ¬ highValue (x :: xs) > highValue (x :: ys) := by
                      intro h
                      exact hg (hgt_iff.mp h)
                    have hnc : ¬ highValue (x :: xs) < highValue (x :: ys) := by
                      intro h
                      exact hl (hlt_iff.mp h)
                    simp [hg, hl, hngc, hnc]
              rw [show compareHigh (x :: xs) (x :: ys) = compareHigh xs ys from by
                simp [compareHigh]]
              rw [hIh, hrhs]

theorem ct_compare_spec {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    ct_compare count lhs rhs =
      if limbValue lhs > limbValue rhs then 1
      else if limbValue lhs < limbValue rhs then -1 else 0 := by
  have htakeL : lhs.take count = lhs := List.take_of_length_le (by omega)
  have htakeR : rhs.take count = rhs := List.take_of_length_le (by omega)
  unfold ct_compare
  rw [htakeL, htakeR]
  have hlen : lhs.reverse.length = rhs.reverse.length := by simp [hl, hr]
  have h := compareHigh_spec lhs.reverse rhs.reverse hlen
    (validLimbs_reverse hx) (validLimbs_reverse hy)
  simpa [highValue] using h

theorem ct_compare_eq_one_iff {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    ct_compare count lhs rhs = 1 ↔ limbValue lhs > limbValue rhs := by
  rw [ct_compare_spec hl hr hx hy]
  by_cases hgt : limbValue lhs > limbValue rhs
  · simp [hgt]
  · by_cases hlt : limbValue lhs < limbValue rhs <;> simp [hgt, hlt]

theorem ct_compare_eq_neg_one_iff {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    ct_compare count lhs rhs = -1 ↔ limbValue lhs < limbValue rhs := by
  rw [ct_compare_spec hl hr hx hy]
  by_cases hgt : limbValue lhs > limbValue rhs
  · have hnotlt : ¬ limbValue lhs < limbValue rhs := by omega
    simp [hgt, hnotlt]
  · by_cases hlt : limbValue lhs < limbValue rhs <;> simp [hgt, hlt]

theorem ct_compare_eq_zero_iff {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    ct_compare count lhs rhs = 0 ↔ limbValue lhs = limbValue rhs := by
  rw [ct_compare_spec hl hr hx hy]
  by_cases hgt : limbValue lhs > limbValue rhs
  · have hne : limbValue lhs ≠ limbValue rhs := by omega
    simp [hgt, hne]
  · by_cases hlt : limbValue lhs < limbValue rhs
    · have hne : limbValue lhs ≠ limbValue rhs := by omega
      simp [hgt, hlt, hne]
    · have heq : limbValue lhs = limbValue rhs := by omega
      simp [heq]

theorem ct_compare_trichotomy {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    ct_compare count lhs rhs = 1 ∨ ct_compare count lhs rhs = 0 ∨
      ct_compare count lhs rhs = -1 := by
  rw [ct_compare_spec hl hr hx hy]
  split_ifs <;> simp

/-! ## Non-zero test -/

/-- Bitwise OR of all limbs (the `combined` value of `ct_nonzero`). -/
def orAux : List Nat → Nat
  | [] => 0
  | x :: xs => x ||| orAux xs

theorem orAux_lt_limbBase {xs : List Nat} (h : ValidLimbs xs) : orAux xs < limbBase := by
  induction xs with
  | nil => simp [orAux, limbBase_pos]
  | cons x xs ih =>
      have hx : x < limbBase := validLimbs_head h
      have hxs : ValidLimbs xs := validLimbs_tail h
      simp only [orAux]
      rw [limbBase_eq] at hx ih ⊢
      exact Nat.or_lt_two_pow hx (ih hxs)

theorem orAux_eq_zero_iff (xs : List Nat) :
    orAux xs = 0 ↔ ∀ x ∈ xs, x = 0 := by
  induction xs with
  | nil => simp [orAux]
  | cons x xs ih =>
      simp only [orAux]
      rw [Nat.or_eq_zero_iff]
      constructor
      · rintro ⟨hx, hrest⟩ z hz
        rcases List.mem_cons.mp hz with rfl | hz
        · exact hx
        · exact ih.mp hrest z hz
      · intro hall
        refine ⟨hall x (by simp), ih.mpr ?_⟩
        intro z hz
        exact hall z (by simp [hz])

theorem orAux_ne_zero_iff (xs : List Nat) :
    orAux xs ≠ 0 ↔ ∃ x ∈ xs, x ≠ 0 := by
  constructor
  · intro hne
    by_contra h
    push Not at h
    exact hne ((orAux_eq_zero_iff xs).mpr h)
  · rintro ⟨x, hx, hne⟩ hzero
    exact hne ((orAux_eq_zero_iff xs).mp hzero x hx)

/-- The top bit of `c | -c` for a 32-bit combined value. -/
theorem nonzero_bit (c : Nat) (hc : c < limbBase) :
    (c ||| ((limbBase - c) % limbBase)) / 2 ^ 31 = if c = 0 then 0 else 1 := by
  by_cases h0 : c = 0
  · subst h0
    simp [limbBase]
  · have hcpos : 0 < c := Nat.pos_of_ne_zero h0
    have hsub_lt : limbBase - c < limbBase := Nat.sub_lt limbBase_pos hcpos
    have hsub_mod : (limbBase - c) % limbBase = limbBase - c := Nat.mod_eq_of_lt hsub_lt
    rw [hsub_mod]
    simp [h0]
    have h1 : c < 2 ^ 32 := by simpa [limbBase_eq] using hc
    have h2 : limbBase - c < 2 ^ 32 := by
      simpa [limbBase_eq] using hsub_lt
    have hor_lt : c ||| (limbBase - c) < 2 ^ 32 := by
      simpa [limbBase_eq] using Nat.or_lt_two_pow h1 h2
    have hge : 2 ^ 31 ≤ c ||| (limbBase - c) := by
      rcases Nat.lt_or_ge c (2 ^ 31) with hc_lt | hc_ge
      · have hge' : 2 ^ 31 ≤ limbBase - c := by
          have hB : limbBase = 2 ^ 32 := rfl
          omega
        exact le_trans hge' Nat.right_le_or
      · exact le_trans hc_ge Nat.left_le_or
    exact Nat.div_eq_of_lt_le hge (by omega)

/-- C++ `ct_nonzero`: OR the limbs, then collapse to the top bit of
`combined | -combined`. -/
def ct_nonzero (count : Nat) (value : List Nat) : Nat :=
  let combined := orAux (value.take count)
  (combined ||| ((limbBase - combined) % limbBase)) / 2 ^ 31

theorem ct_nonzero_eq_one_iff {count : Nat} {value : List Nat}
    (hlen : value.length = count) (h : ValidLimbs value) :
    ct_nonzero count value = 1 ↔ limbValue value ≠ 0 := by
  have htake : value.take count = value := List.take_of_length_le (by omega)
  have hcomb_lt : orAux value < limbBase := orAux_lt_limbBase h
  unfold ct_nonzero
  rw [htake, nonzero_bit _ hcomb_lt]
  by_cases h0 : orAux value = 0
  · have hv : limbValue value = 0 :=
      (limbValue_eq_zero_iff h).mpr ((orAux_eq_zero_iff value).mp h0)
    simp [h0, hv]
  · have hv : limbValue value ≠ 0 := by
      intro hv0
      exact h0 ((orAux_eq_zero_iff value).mpr ((limbValue_eq_zero_iff h).mp hv0))
    simp [h0, hv]

theorem ct_nonzero_eq_zero_iff {count : Nat} {value : List Nat}
    (hlen : value.length = count) (h : ValidLimbs value) :
    ct_nonzero count value = 0 ↔ limbValue value = 0 := by
  have htake : value.take count = value := List.take_of_length_le (by omega)
  have hcomb_lt : orAux value < limbBase := orAux_lt_limbBase h
  unfold ct_nonzero
  rw [htake, nonzero_bit _ hcomb_lt]
  by_cases h0 : orAux value = 0
  · have hv : limbValue value = 0 :=
      (limbValue_eq_zero_iff h).mpr ((orAux_eq_zero_iff value).mp h0)
    simp [h0, hv]
  · have hv : limbValue value ≠ 0 := by
      intro hv0
      exact h0 ((orAux_eq_zero_iff value).mpr ((limbValue_eq_zero_iff h).mp hv0))
    simp [h0, hv]

/-- The non-zero test always returns either zero or one. -/
theorem ct_nonzero_lt_two (count : Nat) {value : List Nat} (h : ValidLimbs value) :
    ct_nonzero count value < 2 := by
  have hcomb_lt : orAux (value.take count) < limbBase :=
    orAux_lt_limbBase (validLimbs_take h count)
  unfold ct_nonzero
  rw [nonzero_bit _ hcomb_lt]
  split_ifs <;> omega

/-! ## Bit masks and selection -/

/-- C++ `ct_bit_mask`: extract one bit and turn it into a full 32-bit mask. -/
def ct_bit_mask (value : List Nat) (bit : Nat) : Nat :=
  ct_mask_of (decide ((value.getD (bit / limbBits) 0 / 2 ^ (bit % limbBits)) % 2 = 1))

theorem ct_bit_mask_eq {value : List Nat} (h : ValidLimbs value) (bit : Nat) :
    ct_bit_mask value bit = ct_mask_of (Nat.testBit (limbValue value) bit) := by
  unfold ct_bit_mask
  rw [limbValue_testBit h bit]

theorem ct_bit_mask_eq_limbMask_iff {value : List Nat} (h : ValidLimbs value) (bit : Nat) :
    ct_bit_mask value bit = limbMask ↔ Nat.testBit (limbValue value) bit = true := by
  rw [ct_bit_mask_eq h]
  cases Nat.testBit (limbValue value) bit <;> simp [ct_mask_of, eq_comm, limbMask_ne_zero]

theorem ct_bit_mask_eq_zero_or_limbMask {value : List Nat} (h : ValidLimbs value) (bit : Nat) :
    ct_bit_mask value bit = 0 ∨ ct_bit_mask value bit = limbMask := by
  rw [ct_bit_mask_eq h]
  cases Nat.testBit (limbValue value) bit <;> simp [ct_mask_of]

/-- C++ `ct_select` at the limb level: `(lhs & ~mask) | (rhs & mask)`. -/
def ct_select (count : Nat) (lhs rhs : List Nat) (mask : Nat) : List Nat :=
  let m := mask % limbBase
  List.zipWith (fun l r => (l &&& (limbMask - m)) ||| (r &&& m))
    (lhs.take count) (rhs.take count)

theorem ct_select_getD {count : Nat} {lhs rhs : List Nat} {mask i : Nat}
    (hl : count ≤ lhs.length) (hr : count ≤ rhs.length) (hi : i < count) :
    (ct_select count lhs rhs mask).getD i 0 =
      (lhs.getD i 0 &&& (limbMask - mask % limbBase)) ||| (rhs.getD i 0 &&& mask % limbBase) := by
  have hxl : i < (lhs.take count).length := by
    simp [List.length_take, hi, hl]
  have hxr : i < (rhs.take count).length := by
    simp [List.length_take, hi, hr]
  simp only [ct_select]
  rw [getD_zipWith_of_lt hxl hxr]
  rw [getD_take_of_lt (xs := lhs) (n := count) hi,
    getD_take_of_lt (xs := rhs) (n := count) hi]

theorem ct_select_length {count : Nat} {lhs rhs : List Nat} {mask : Nat}
    (hl : count ≤ lhs.length) (hr : count ≤ rhs.length) :
    (ct_select count lhs rhs mask).length = count := by
  simp [ct_select, List.length_zipWith, List.length_take, hl, hr]

theorem ct_select_valid {count : Nat} {lhs rhs : List Nat} {mask : Nat}
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    ValidLimbs (ct_select count lhs rhs mask) := by
  have hxl : ValidLimbs (lhs.take count) := validLimbs_take hx count
  have hxr : ValidLimbs (rhs.take count) := validLimbs_take hy count
  -- Any zipped output limb is a bitwise OR of two bounded-limb values.
  have hfun : ∀ a b : Nat, a < limbBase → b < limbBase →
      (a &&& (limbMask - mask % limbBase)) ||| (b &&& mask % limbBase) < limbBase := by
    intro a b ha hb
    exact lor_lt_limbBase (land_lt_limbBase ha) (land_lt_limbBase hb)
  have hzip : ∀ (xs ys : List Nat), ValidLimbs xs → ValidLimbs ys →
      ValidLimbs (List.zipWith
        (fun l r => (l &&& (limbMask - mask % limbBase)) ||| (r &&& mask % limbBase)) xs ys) := by
    intro xs ys hxs hys
    induction xs generalizing ys with
    | nil => simp [ValidLimbs]
    | cons a xs ih =>
        cases ys with
        | nil => simp [ValidLimbs]
        | cons b ys =>
            have ha : a < limbBase := validLimbs_head hxs
            have hb : b < limbBase := validLimbs_head hys
            have hxs' : ValidLimbs xs := validLimbs_tail hxs
            have hys' : ValidLimbs ys := validLimbs_tail hys
            intro z hz
            simp only [List.zipWith_cons_cons, List.mem_cons] at hz
            rcases hz with rfl | hz
            · exact hfun a b ha hb
            · exact ih ys hxs' hys' z hz
  have h := hzip (lhs.take count) (rhs.take count) hxl hxr
  simpa [ct_select] using h

/-- A full mask selects the right operand. -/
theorem ct_select_of_mask_limbMask {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hyr : ValidLimbs rhs) :
    ct_select count lhs rhs limbMask = rhs := by
  have hlen : (lhs.take count).length = (rhs.take count).length := by
    simp [List.length_take, hl, hr]
  have hz := zipWith_eq_right
    (f := fun l r => (l &&& (limbMask - limbMask % limbBase)) ||| (r &&& limbMask % limbBase))
    (xs := lhs.take count) (ys := rhs.take count) hlen ?_
  · have htakeR : rhs.take count = rhs := List.take_of_length_le (by omega)
    simpa [ct_select, htakeR] using hz
  · intro a b ha hb
    have hbval : b < limbBase := validLimbs_take hyr count b hb
    simp only [limbMask_mod_limbBase, Nat.sub_self, Nat.and_zero, Nat.zero_or,
      and_limbMask_eq_of_lt hbval]

/-- A zero mask selects the left operand. -/
theorem ct_select_of_mask_zero {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hxl : ValidLimbs lhs) :
    ct_select count lhs rhs 0 = lhs := by
  have hlen : (lhs.take count).length = (rhs.take count).length := by
    simp [List.length_take, hl, hr]
  have hz := zipWith_eq_left
    (f := fun l r => (l &&& (limbMask - 0 % limbBase)) ||| (r &&& 0 % limbBase))
    (xs := lhs.take count) (ys := rhs.take count) hlen ?_
  · have htake : lhs.take count = lhs := List.take_of_length_le (by omega)
    simpa [ct_select, htake] using hz
  · intro a b ha hb
    have haval : a < limbBase := validLimbs_take hxl count a ha
    simp only [Nat.zero_mod, Nat.sub_zero, Nat.and_zero, Nat.or_zero,
      and_limbMask_eq_of_lt haval]

/-- Selecting with a `ct_mask_of` mask chooses `rhs` on `true` and `lhs` on
`false`, the pattern used by the C++ callers. -/
theorem ct_select_mask_of {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hxl : ValidLimbs lhs) (hyr : ValidLimbs rhs) (condition : Bool) :
    ct_select count lhs rhs (ct_mask_of condition) =
      if condition then rhs else lhs := by
  cases condition
  · simp [ct_mask_of, ct_select_of_mask_zero hl hr hxl]
  · simp [ct_mask_of, ct_select_of_mask_limbMask hl hr hyr]

end NexusForce.Crypto
