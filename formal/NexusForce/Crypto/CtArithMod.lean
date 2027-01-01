import NexusForce.Crypto.CtArith

/-!
# Modular reduction and modular addition/subtraction

This module models the modular helpers declared in
`src/core/crypto/ct_arith.hpp`: `ct_cond_sub_high`, `ct_reduce_once`,
`ct_mod_add` and `ct_mod_sub`.  The models reuse the limb-level base layer
(`ct_add`, `ct_sub`, `ct_compare`, `ct_select`, `ct_mask_of`) from
`NexusForce.Crypto.CtArith`, so they describe exactly the limb arrays written
by the C++ loops.

`ct_cond_sub_high` is the only function of this slice that works on `count + 1`
limbs: the C++ implementation zero-extends the `count`-limb modulus into a
`count + 1`-limb temporary, subtracts it from `value` and writes `count + 1`
limbs to `result` (the non-final `ct_select` call uses `count + 1`).  Its model
therefore requires `value` to have exactly `count + 1` limbs and `modulus` to
have exactly `count` limbs; `ct_mod_add` feeds its `count + 1`-limb sum to it.
The `_low_count` corollary describes the common special case where the top limb
of `value` is zero and only the low `count` limbs are consumed by the caller.
`ct_reduce_once` and `ct_mod_sub` operate directly on `count`-limb arrays.
-/

namespace NexusForce.Crypto

/-! ## Helpers -/

/-- Taking the low `k` limbs does not change the value when the list already
fits in those limbs. -/
theorem limbValue_take_eq_of_lt_pow {xs : List Nat} {k : Nat}
    (hlen : k ≤ xs.length) (hval : limbValue xs < limbBase ^ k) :
    limbValue (xs.take k) = limbValue xs := by
  have htakeLen : (xs.take k).length = k := by
    simp [List.length_take, hlen]
  have hEq : limbValue xs = limbValue (xs.take k) + limbBase ^ k * limbValue (xs.drop k) := by
    conv_lhs => rw [← List.take_append_drop k xs]
    rw [limbValue_append, htakeLen]
  have hdrop : limbValue (xs.drop k) = 0 := by
    by_contra hne
    have hpos : 0 < limbValue (xs.drop k) := Nat.pos_of_ne_zero hne
    have hmul : limbBase ^ k ≤ limbBase ^ k * limbValue (xs.drop k) := by
      calc
        limbBase ^ k = limbBase ^ k * 1 := (Nat.mul_one _).symm
        _ ≤ limbBase ^ k * limbValue (xs.drop k) :=
          Nat.mul_le_mul_left _ (Nat.succ_le_of_lt hpos)
    omega
  rw [hEq, hdrop, Nat.mul_zero, Nat.add_zero]

/-- Model of `ct_zero(padded, count + 1); ct_copy(padded, modulus, count)`:
the low `count` limbs of `modulus`, followed by a zero limb.  With
`modulus.length = count` this is `modulus ++ [0]`; shorter inputs are
zero-filled by the model. -/
def ct_modulus_pad (count : Nat) (modulus : List Nat) : List Nat :=
  modulus.take count ++ List.replicate (count + 1 - (modulus.take count).length) 0

theorem ct_modulus_pad_length (count : Nat) (modulus : List Nat) :
    (ct_modulus_pad count modulus).length = count + 1 := by
  simp only [ct_modulus_pad, List.length_append, List.length_replicate, List.length_take]
  omega

theorem ct_modulus_pad_valid {count : Nat} {modulus : List Nat} (h : ValidLimbs modulus) :
    ValidLimbs (ct_modulus_pad count modulus) := by
  intro z hz
  rcases List.mem_append.mp hz with hz | hz
  · exact validLimbs_take h count z hz
  · rw [List.eq_of_mem_replicate hz]
    exact limbBase_pos

theorem ct_modulus_pad_value {count : Nat} {modulus : List Nat}
    (hlen : modulus.length = count) :
    limbValue (ct_modulus_pad count modulus) = limbValue modulus := by
  have htake : modulus.take count = modulus := List.take_of_length_le (by omega)
  have hpad : ct_modulus_pad count modulus = modulus ++ [0] := by
    simp [ct_modulus_pad, htake, hlen]
  rw [hpad, limbValue_append]
  simp

/-- Conditional subtraction of two equal-length valid limb lists: subtract
when the subtraction does not borrow, otherwise keep the left operand. -/
theorem ct_cond_select_sub_spec {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus) :
    (ct_select count value (ct_sub count value modulus).1
        (ct_mask_of ((ct_sub count value modulus).2 == 0))).length = count ∧
    ValidLimbs (ct_select count value (ct_sub count value modulus).1
        (ct_mask_of ((ct_sub count value modulus).2 == 0))) ∧
    limbValue (ct_select count value (ct_sub count value modulus).1
        (ct_mask_of ((ct_sub count value modulus).2 == 0))) =
      if limbValue modulus ≤ limbValue value
      then limbValue value - limbValue modulus
      else limbValue value := by
  set difference := ct_sub count value modulus with hdiff
  have hsub := ct_sub_spec hvl hml hv hm
  have hsubLen : difference.1.length = count := by simpa [← hdiff] using hsub.1
  have hsubValid : ValidLimbs difference.1 := by simpa [← hdiff] using hsub.2.1
  have hsubBorrowLt : difference.2 < 2 := by simpa [← hdiff] using hsub.2.2.1
  have hsubValue : limbValue value + limbBase ^ count * difference.2 =
      limbValue modulus + limbValue difference.1 := by
    simpa [← hdiff] using hsub.2.2.2
  have hborrow : difference.2 = 1 ↔ limbValue value < limbValue modulus := by
    simpa [← hdiff] using ct_sub_borrow_eq_one_iff hvl hml hv hm
  have hborrowCases : difference.2 = 0 ∨ difference.2 = 1 := by omega
  have hlen : (ct_select count value difference.1
      (ct_mask_of (difference.2 == 0))).length = count :=
    ct_select_length (le_of_eq hvl.symm) (le_of_eq hsubLen.symm)
  have hvalid : ValidLimbs (ct_select count value difference.1
      (ct_mask_of (difference.2 == 0))) :=
    ct_select_valid hv hsubValid
  refine ⟨hlen, hvalid, ?_⟩
  by_cases hge : limbValue modulus ≤ limbValue value
  · have h0 : difference.2 = 0 := by
      rcases hborrowCases with h0 | h1
      · exact h0
      · have hlt := hborrow.mp h1
        omega
    have hsel : ct_select count value difference.1 (ct_mask_of (difference.2 == 0)) =
        difference.1 := by
      have h := ct_select_mask_of (count := count) (lhs := value) (rhs := difference.1)
        hvl hsubLen hv hsubValid (difference.2 == 0)
      simpa [h0] using h
    rw [hsel]
    simp [hge]
    have hval : limbValue value = limbValue modulus + limbValue difference.1 := by
      simpa [h0] using hsubValue
    omega
  · have h1 : difference.2 = 1 := by
      exact hborrow.mpr (Nat.lt_of_not_le hge)
    have hsel : ct_select count value difference.1 (ct_mask_of (difference.2 == 0)) =
        value := by
      have h := ct_select_mask_of (count := count) (lhs := value) (rhs := difference.1)
        hvl hsubLen hv hsubValid (difference.2 == 0)
      simpa [h1] using h
    rw [hsel]
    simp [hge]

/-! ## Conditional subtraction with an extra high limb -/

/-- C++ `ct_cond_sub_high`: conditionally subtract the zero-extended modulus
from a `count + 1`-limb value, writing `count + 1` limbs. -/
def ct_cond_sub_high (count : Nat) (value modulus : List Nat) : List Nat :=
  let difference := ct_sub (count + 1) value (ct_modulus_pad count modulus)
  ct_select (count + 1) value difference.1 (ct_mask_of (difference.2 == 0))

theorem ct_cond_sub_high_spec {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count + 1) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus) :
    (ct_cond_sub_high count value modulus).length = count + 1 ∧
    ValidLimbs (ct_cond_sub_high count value modulus) ∧
    limbValue (ct_cond_sub_high count value modulus) =
      if limbValue modulus ≤ limbValue value
      then limbValue value - limbValue modulus
      else limbValue value := by
  have hpadLen := ct_modulus_pad_length count modulus
  have hpadValid := ct_modulus_pad_valid (count := count) hm
  have hpadValue := ct_modulus_pad_value hml
  have h := ct_cond_select_sub_spec (count := count + 1) (value := value)
    (modulus := ct_modulus_pad count modulus) hvl hpadLen hv hpadValid
  simpa [ct_cond_sub_high, hpadValue] using h

theorem ct_cond_sub_high_length {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count + 1) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus) :
    (ct_cond_sub_high count value modulus).length = count + 1 :=
  (ct_cond_sub_high_spec hvl hml hv hm).1

theorem ct_cond_sub_high_valid {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count + 1) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus) :
    ValidLimbs (ct_cond_sub_high count value modulus) :=
  (ct_cond_sub_high_spec hvl hml hv hm).2.1

theorem ct_cond_sub_high_value {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count + 1) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus) :
    limbValue (ct_cond_sub_high count value modulus) =
      if limbValue modulus ≤ limbValue value
      then limbValue value - limbValue modulus
      else limbValue value :=
  (ct_cond_sub_high_spec hvl hml hv hm).2.2

theorem ct_cond_sub_high_value_of_ge {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count + 1) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus)
    (hge : limbValue modulus ≤ limbValue value) :
    limbValue (ct_cond_sub_high count value modulus) =
      limbValue value - limbValue modulus := by
    rw [ct_cond_sub_high_value hvl hml hv hm]
    simp [hge]

theorem ct_cond_sub_high_value_of_lt {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count + 1) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus)
    (hlt : limbValue value < limbValue modulus) :
    limbValue (ct_cond_sub_high count value modulus) = limbValue value := by
  rw [ct_cond_sub_high_value hvl hml hv hm]
  simp [show ¬ limbValue modulus ≤ limbValue value by omega]

/-- Public `count`-limb view of `ct_cond_sub_high`: with a zero top limb the
function keeps the value bounded by the low `count` limbs, so taking those
limbs yields the conditional subtraction on the public value. -/
theorem ct_cond_sub_high_low_count_spec {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus) :
    let result := ct_cond_sub_high count (value ++ [0]) modulus
    result.length = count + 1 ∧
    ValidLimbs result ∧
    (result.take count).length = count ∧
    ValidLimbs (result.take count) ∧
    limbValue (result.take count) =
      if limbValue modulus ≤ limbValue value
      then limbValue value - limbValue modulus
      else limbValue value := by
  have hlenV' : (value ++ [0]).length = count + 1 := by simp [hvl]
  have hvalV' : limbValue (value ++ [0]) = limbValue value := by
    rw [limbValue_append]
    simp
  have hvalidV' : ValidLimbs (value ++ [0]) := by
    rw [validLimbs_append_iff]
    refine ⟨hv, ?_⟩
    simpa using (validLimbs_singleton 0).mpr limbBase_pos
  have hspec := ct_cond_sub_high_spec (value := value ++ [0]) hlenV' hml hvalidV' hm
  rw [hvalV'] at hspec
  obtain ⟨hresLen, hresValid, hresValue⟩ := hspec
  have hvalLt : limbValue value < limbBase ^ count := by
    simpa [hvl] using limbValue_lt_pow hv
  have hresLt : limbValue (ct_cond_sub_high count (value ++ [0]) modulus) <
      limbBase ^ count := by
    rw [hresValue]
    split_ifs with hge <;> omega
  have htakeVal := limbValue_take_eq_of_lt_pow (xs := ct_cond_sub_high count (value ++ [0]) modulus)
    (k := count) (by omega) hresLt
  refine ⟨hresLen, hresValid, ?_, ?_, ?_⟩
  · simp [List.length_take, hresLen]
  · simpa [List.length_take, hresLen] using validLimbs_take hresValid count
  · rw [htakeVal]
    exact hresValue

/-! ## One-step reduction -/

private theorem mod_eq_cond_sub {v m : Nat} (h : v < 2 * m) :
    (if m ≤ v then v - m else v) = v % m := by
  split_ifs with hge
  · have hlt : v - m < m := by omega
    rw [Nat.mod_eq_sub_mod hge, Nat.mod_eq_of_lt hlt]
  · have hlt : v < m := Nat.lt_of_not_le hge
    rw [Nat.mod_eq_of_lt hlt]

/-- C++ `ct_reduce_once`: subtract the modulus when the subtraction does not
borrow, otherwise keep the value. -/
def ct_reduce_once (count : Nat) (value modulus : List Nat) : List Nat :=
  let difference := ct_sub count value modulus
  ct_select count value difference.1 (ct_mask_of (difference.2 == 0))

theorem ct_reduce_once_spec {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus) :
    (ct_reduce_once count value modulus).length = count ∧
    ValidLimbs (ct_reduce_once count value modulus) ∧
    limbValue (ct_reduce_once count value modulus) =
      if limbValue modulus ≤ limbValue value
      then limbValue value - limbValue modulus
      else limbValue value := by
  simpa [ct_reduce_once] using
    ct_cond_select_sub_spec (count := count) (value := value) (modulus := modulus)
      hvl hml hv hm

theorem ct_reduce_once_length {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus) :
    (ct_reduce_once count value modulus).length = count :=
  (ct_reduce_once_spec hvl hml hv hm).1

theorem ct_reduce_once_valid {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus) :
    ValidLimbs (ct_reduce_once count value modulus) :=
  (ct_reduce_once_spec hvl hml hv hm).2.1

theorem ct_reduce_once_value_ite {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus) :
    limbValue (ct_reduce_once count value modulus) =
      if limbValue modulus ≤ limbValue value
      then limbValue value - limbValue modulus
      else limbValue value :=
  (ct_reduce_once_spec hvl hml hv hm).2.2

/-- With `value < 2 * modulus`, one conditional subtraction is the full
reduction of `value` modulo `modulus`. -/
theorem ct_reduce_once_value {count : Nat} {value modulus : List Nat}
    (hvl : value.length = count) (hml : modulus.length = count)
    (hv : ValidLimbs value) (hm : ValidLimbs modulus)
    (hval : limbValue value < 2 * limbValue modulus) :
    limbValue (ct_reduce_once count value modulus) =
      limbValue value % limbValue modulus := by
  rw [ct_reduce_once_value_ite hvl hml hv hm]
  exact mod_eq_cond_sub hval

/-! ## Modular addition -/

/-- C++ `ct_mod_add`: add the low `count` limbs, keep the carry as limb
`count`, conditionally subtract the modulus and copy the low `count` limbs. -/
def ct_mod_add (count : Nat) (lhs rhs modulus : List Nat) : List Nat :=
  let sum := ct_add count lhs rhs
  (ct_cond_sub_high count (sum.1 ++ [sum.2]) modulus).take count

theorem ct_mod_add_spec {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus) :
    (ct_mod_add count lhs rhs modulus).length = count ∧
    ValidLimbs (ct_mod_add count lhs rhs modulus) ∧
    limbValue (ct_mod_add count lhs rhs modulus) =
      (limbValue lhs + limbValue rhs) % limbValue modulus := by
  unfold ct_mod_add
  dsimp only
  set sum := ct_add count lhs rhs with hsum
  set total := sum.1 ++ [sum.2] with htotal
  have hadd := ct_add_spec hll hrl hl hr
  have hsumLen : sum.1.length = count := by simpa [← hsum] using hadd.1
  have hsumValid : ValidLimbs sum.1 := by simpa [← hsum] using hadd.2.1
  have hsumCarryLt : sum.2 < 2 := by simpa [← hsum] using hadd.2.2.1
  have hsumValue : limbValue sum.1 + limbBase ^ count * sum.2 =
      limbValue lhs + limbValue rhs := by
    simpa [← hsum] using hadd.2.2.2
  have htotLen : total.length = count + 1 := by
    rw [htotal]
    simp [hsumLen]
  have htotValid : ValidLimbs total := by
    rw [htotal, validLimbs_append_iff]
    refine ⟨hsumValid, ?_⟩
    rw [validLimbs_singleton]
    have hbase := limbBase_gt_one
    omega
  have htotValue : limbValue total = limbValue lhs + limbValue rhs := by
    rw [htotal, limbValue_append, hsumLen, limbValue_singleton, hsumValue]
  have hmLt : limbValue modulus < limbBase ^ count := by
    simpa [hml] using limbValue_lt_pow hm
  have hsumLt : limbValue lhs + limbValue rhs < 2 * limbValue modulus := by omega
  have htotLt : limbValue total < 2 * limbValue modulus := by
    rw [htotValue]
    exact hsumLt
  have hcond := ct_cond_sub_high_spec (count := count) (value := total) (modulus := modulus)
    htotLen hml htotValid hm
  obtain ⟨hcondLen, hcondValid, hcondValue⟩ := hcond
  have hcondLt : limbValue (ct_cond_sub_high count total modulus) < limbBase ^ count := by
    rw [hcondValue]
    split_ifs with hge <;> omega
  have htakeLen : ((ct_cond_sub_high count total modulus).take count).length = count := by
    simp [List.length_take, hcondLen]
  have htakeValid : ValidLimbs ((ct_cond_sub_high count total modulus).take count) :=
    validLimbs_take hcondValid count
  have htakeValue : limbValue ((ct_cond_sub_high count total modulus).take count) =
      (limbValue lhs + limbValue rhs) % limbValue modulus := by
    rw [limbValue_take_eq_of_lt_pow (xs := ct_cond_sub_high count total modulus) (k := count)
      (by omega) hcondLt]
    rw [hcondValue, htotValue]
    exact mod_eq_cond_sub hsumLt
  exact ⟨htakeLen, htakeValid, htakeValue⟩

theorem ct_mod_add_length {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus) :
    (ct_mod_add count lhs rhs modulus).length = count :=
  (ct_mod_add_spec hll hrl hml hl hr hm hlhs hrhs).1

theorem ct_mod_add_valid {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus) :
    ValidLimbs (ct_mod_add count lhs rhs modulus) :=
  (ct_mod_add_spec hll hrl hml hl hr hm hlhs hrhs).2.1

theorem ct_mod_add_value {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus) :
    limbValue (ct_mod_add count lhs rhs modulus) =
      (limbValue lhs + limbValue rhs) % limbValue modulus :=
  (ct_mod_add_spec hll hrl hml hl hr hm hlhs hrhs).2.2

/-! ## Modular subtraction -/

private theorem limbValue_map_and_zero (xs : List Nat) :
    limbValue (xs.map (fun x => x &&& 0)) = 0 := by
  induction xs with
  | nil => simp
  | cons x xs ih =>
      change limbValue ((x &&& 0) :: xs.map (fun x => x &&& 0)) = 0
      rw [limbValue_cons, ih]
      simp

private theorem limbValue_map_and_limbMask {xs : List Nat} (h : ValidLimbs xs) :
    limbValue (xs.map (fun x => x &&& limbMask)) = limbValue xs := by
  induction xs with
  | nil => simp
  | cons x xs ih =>
      have hx := validLimbs_head h
      have hxs := validLimbs_tail h
      change limbValue ((x &&& limbMask) :: xs.map (fun x => x &&& limbMask)) =
        limbValue (x :: xs)
      rw [limbValue_cons, limbValue_cons, and_limbMask_eq_of_lt hx, ih hxs]

/-- The low `count` limbs of `ct_add` form the sum modulo
`limbBase ^ count`. -/
private theorem ct_add_value_mod_pow {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    limbValue (ct_add count lhs rhs).1 =
      (limbValue lhs + limbValue rhs) % limbBase ^ count := by
  have h := ct_add_spec hl hr hx hy
  obtain ⟨hlen, hvalid, -, hval⟩ := h
  have hresLt : limbValue (ct_add count lhs rhs).1 < limbBase ^ count := by
    simpa [hlen] using limbValue_lt_pow hvalid
  rw [← hval]
  rw [Nat.mul_comm (limbBase ^ count) (ct_add count lhs rhs).2]
  rw [Nat.add_mul_mod_self_right, Nat.mod_eq_of_lt hresLt]

/-- C++ `ct_mod_sub`: subtract, and add the modulus back at limb level when
the subtraction borrowed. -/
def ct_mod_sub (count : Nat) (lhs rhs modulus : List Nat) : List Nat :=
  let difference := ct_sub count lhs rhs
  let mask := ct_mask_of (difference.2 != 0)
  let addend := (modulus.take count).map (fun m => m &&& mask)
  ((ct_add count difference.1 addend).1).take count

theorem ct_mod_sub_spec {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (_hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus) :
    (ct_mod_sub count lhs rhs modulus).length = count ∧
    ValidLimbs (ct_mod_sub count lhs rhs modulus) ∧
    limbValue (ct_mod_sub count lhs rhs modulus) =
      if limbValue lhs < limbValue rhs
      then limbValue lhs + limbValue modulus - limbValue rhs
      else limbValue lhs - limbValue rhs := by
  unfold ct_mod_sub
  dsimp only
  set difference := ct_sub count lhs rhs with hdiff
  set mask := ct_mask_of (difference.2 != 0) with hmask
  set addend := (modulus.take count).map (fun m => m &&& mask) with haddend
  have hsub := ct_sub_spec hll hrl hl hr
  have hdiffLen : difference.1.length = count := by simpa [← hdiff] using hsub.1
  have hdiffValid : ValidLimbs difference.1 := by simpa [← hdiff] using hsub.2.1
  have hdiffBorrowLt : difference.2 < 2 := by simpa [← hdiff] using hsub.2.2.1
  have hdiffValue : limbValue lhs + limbBase ^ count * difference.2 =
      limbValue rhs + limbValue difference.1 := by
    simpa [← hdiff] using hsub.2.2.2
  have hborrow : difference.2 = 1 ↔ limbValue lhs < limbValue rhs := by
    simpa [← hdiff] using ct_sub_borrow_eq_one_iff hll hrl hl hr
  have hdiffLt : limbValue difference.1 < limbBase ^ count := by
    simpa [hdiffLen] using limbValue_lt_pow hdiffValid
  have hmLt : limbValue modulus < limbBase ^ count := by
    simpa [hml] using limbValue_lt_pow hm
  have hAddLen : addend.length = count := by
    simp [haddend, List.length_map, List.length_take, hml]
  have hAddValid : ValidLimbs addend := by
    intro z hz
    rw [haddend] at hz
    rcases List.mem_map.mp hz with ⟨m, hmem, rfl⟩
    exact land_lt_limbBase (validLimbs_take hm count m hmem)
  have hsum := ct_add_spec hdiffLen hAddLen hdiffValid hAddValid
  obtain ⟨hsumLen, hsumValid, -, -⟩ := hsum
  have hsumMod := ct_add_value_mod_pow hdiffLen hAddLen hdiffValid hAddValid
  have htakeEq : (ct_add count difference.1 addend).1.take count =
      (ct_add count difference.1 addend).1 :=
    List.take_of_length_le (by omega)
  have hresLen : ((ct_add count difference.1 addend).1.take count).length = count := by
    simp [List.length_take, hsumLen]
  have hresValid : ValidLimbs ((ct_add count difference.1 addend).1.take count) :=
    validLimbs_take hsumValid count
  refine ⟨hresLen, hresValid, ?_⟩
  by_cases hlt : limbValue lhs < limbValue rhs
  · have h1 : difference.2 = 1 := hborrow.mpr hlt
    have hmaskVal : mask = limbMask := by simp [hmask, h1]
    have hAddVal : limbValue addend = limbValue modulus := by
      rw [haddend, hmaskVal]
      rw [limbValue_map_and_limbMask (validLimbs_take hm count)]
      rw [List.take_of_length_le (by omega)]
    have hdiffRel : limbValue difference.1 + limbValue rhs =
        limbValue lhs + limbBase ^ count := by
      simpa [← hdiff] using ct_sub_value_of_lt hll hrl hl hr hlt
    have hsmallLt : limbValue lhs + limbValue modulus - limbValue rhs < limbBase ^ count := by
      omega
    have hdiffEq : limbValue difference.1 + limbValue modulus =
        limbBase ^ count + (limbValue lhs + limbValue modulus - limbValue rhs) := by
      omega
    have hsumVal : limbValue (ct_add count difference.1 addend).1 =
        limbValue lhs + limbValue modulus - limbValue rhs := by
      rw [hsumMod, hAddVal, hdiffEq, Nat.add_mod_left, Nat.mod_eq_of_lt hsmallLt]
    have hresValue : limbValue ((ct_add count difference.1 addend).1.take count) =
        limbValue lhs + limbValue modulus - limbValue rhs := by
      rw [htakeEq]
      exact hsumVal
    rw [hresValue]
    simp [hlt]
  · have h0 : difference.2 = 0 := by
      have hcases : difference.2 = 0 ∨ difference.2 = 1 := by omega
      rcases hcases with h0 | h1
      · exact h0
      · have := hborrow.mp h1
        omega
    have hmaskVal : mask = 0 := by simp [hmask, h0]
    have hAddVal : limbValue addend = 0 := by
      rw [haddend, hmaskVal]
      exact limbValue_map_and_zero (modulus.take count)
    have hdiffGe : limbValue rhs ≤ limbValue lhs := Nat.le_of_not_lt hlt
    have hdiffVal : limbValue difference.1 = limbValue lhs - limbValue rhs := by
      simpa [← hdiff] using ct_sub_value_of_ge hll hrl hl hr hdiffGe
    have hsumVal : limbValue (ct_add count difference.1 addend).1 =
        limbValue lhs - limbValue rhs := by
      rw [hsumMod, hAddVal, Nat.add_zero, Nat.mod_eq_of_lt hdiffLt, hdiffVal]
    have hresValue : limbValue ((ct_add count difference.1 addend).1.take count) =
        limbValue lhs - limbValue rhs := by
      rw [htakeEq]
      exact hsumVal
    rw [hresValue]
    simp [hlt]

theorem ct_mod_sub_length {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus) :
    (ct_mod_sub count lhs rhs modulus).length = count :=
  (ct_mod_sub_spec hll hrl hml hl hr hm hlhs hrhs).1

theorem ct_mod_sub_valid {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus) :
    ValidLimbs (ct_mod_sub count lhs rhs modulus) :=
  (ct_mod_sub_spec hll hrl hml hl hr hm hlhs hrhs).2.1

theorem ct_mod_sub_value_ite {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus) :
    limbValue (ct_mod_sub count lhs rhs modulus) =
      if limbValue lhs < limbValue rhs
      then limbValue lhs + limbValue modulus - limbValue rhs
      else limbValue lhs - limbValue rhs :=
  (ct_mod_sub_spec hll hrl hml hl hr hm hlhs hrhs).2.2

/-- Modular subtraction as the residue of `lhs - rhs`: when the subtraction
borrows, the modulus is added before taking the residue. -/
theorem ct_mod_sub_value {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus) :
    limbValue (ct_mod_sub count lhs rhs modulus) =
      (limbValue lhs + limbValue modulus - limbValue rhs) % limbValue modulus := by
  rw [ct_mod_sub_value_ite hll hrl hml hl hr hm hlhs hrhs]
  by_cases hlt : limbValue lhs < limbValue rhs
  · simp [hlt]
    have hsmallLt : limbValue lhs + limbValue modulus - limbValue rhs < limbValue modulus := by
      omega
    rw [Nat.mod_eq_of_lt hsmallLt]
  · simp [hlt]
    have hge : limbValue rhs ≤ limbValue lhs := Nat.le_of_not_lt hlt
    have hsubLt : limbValue lhs - limbValue rhs < limbValue modulus := by omega
    have hEq : limbValue lhs + limbValue modulus - limbValue rhs =
        limbValue modulus + (limbValue lhs - limbValue rhs) := by omega
    rw [hEq, Nat.add_mod_left, Nat.mod_eq_of_lt hsubLt]

theorem ct_mod_sub_value_of_ge {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus)
    (hge : limbValue rhs ≤ limbValue lhs) :
    limbValue (ct_mod_sub count lhs rhs modulus) =
      limbValue lhs - limbValue rhs := by
  rw [ct_mod_sub_value_ite hll hrl hml hl hr hm hlhs hrhs]
  simp [not_lt.mpr hge]

theorem ct_mod_sub_value_of_lt {count : Nat} {lhs rhs modulus : List Nat}
    (hll : lhs.length = count) (hrl : rhs.length = count)
    (hml : modulus.length = count)
    (hl : ValidLimbs lhs) (hr : ValidLimbs rhs) (hm : ValidLimbs modulus)
    (hlhs : limbValue lhs < limbValue modulus)
    (hrhs : limbValue rhs < limbValue modulus)
    (hlt : limbValue lhs < limbValue rhs) :
    limbValue (ct_mod_sub count lhs rhs modulus) =
      limbValue lhs + limbValue modulus - limbValue rhs := by
  rw [ct_mod_sub_value_ite hll hrl hml hl hr hm hlhs hrhs]
  simp [hlt]

end NexusForce.Crypto
