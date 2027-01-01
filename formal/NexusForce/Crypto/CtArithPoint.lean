import NexusForce.Crypto.CtArithMont

/-!
# Elliptic-curve point arithmetic model

This module begins the M2 model layer for the `ct_point_*` routines declared in
`src/core/crypto/ct_arith.hpp`: fixed-width Jacobian point arithmetic over the
Montgomery representation provided by `NexusForce.Crypto.CtArithMont`.

## Length model

The C++ `ct_point` stores three coordinate arrays of `ct_max_limbs = 17` limbs
and every routine writes only a prefix of those arrays (`ct_max_limbs` for
`ct_point_identity`, `field.count` for the other point routines).  This module
models an in-place write as the returned active prefix: a `ct_point` value
contains the coordinate limbs that the modelled routine writes, in little-endian
order.  Consequently

* `ct_point_identity` writes and returns `ct_max_limbs` zero limbs per
  coordinate;
* every other point routine writes and returns `field.count` limbs per
  coordinate, and the untouched high limbs of the C++ fixed-width arrays are not
  represented.

This mirrors the M1 convention for in-place limb routines (the model returns the
written buffer) and makes the public `count` parameter explicit.  The helper
`ct_point_copy`/`ct_point_zero` name the count-limb prefixes used when the C++
copies a coordinate or starts from the zeroed `ct_point_identity`.

## Scope

The models follow the C++ control flow step by step and reuse the M1 models of
`ct_mont_mul`, `ct_mod_add`, `ct_mod_sub`, `ct_select`, `ct_zero`, `ct_copy`,
`ct_nonzero`, `ct_bit_mask`, `ct_mont_pow` and `ct_mont_context`.  The
correctness statements are value-level and take a `ct_mont_context.WellFormed`
context (in particular `ct_mont_init` is still outside the model).  In
particular no statement here proves the full elliptic-curve group law for every
curve, C++ refinement or constant-time behaviour.
-/

namespace NexusForce.Crypto

/-- C++ `ct_max_limbs`: fixed limb width of every point coordinate array. -/
def ct_max_limbs : Nat := 17

theorem ct_max_limbs_eq : ct_max_limbs = 17 := rfl

/-- Lean model of the C++ `ct_point`: a Jacobian point with `x`, `y` and `z`
coordinate limb lists.  See the module comment for the active-prefix length
model. -/
structure ct_point where
  /-- `x` coordinate limbs. -/
  x : List Nat
  /-- `y` coordinate limbs. -/
  y : List Nat
  /-- `z` coordinate limbs. -/
  z : List Nat

/-- The requested `CtPoint` name for `ct_point`. -/
abbrev CtPoint := ct_point

/-- A point is well formed at `count` when each coordinate consists of exactly
`count` valid 32-bit limbs. -/
def ct_point.WellFormed (count : Nat) (p : ct_point) : Prop :=
  p.x.length = count ∧ p.y.length = count ∧ p.z.length = count ∧
    ValidLimbs p.x ∧ ValidLimbs p.y ∧ ValidLimbs p.z

theorem ct_point_wellFormed_x_length {count : Nat} {p : ct_point}
    (h : p.WellFormed count) : p.x.length = count := h.1

theorem ct_point_wellFormed_y_length {count : Nat} {p : ct_point}
    (h : p.WellFormed count) : p.y.length = count := h.2.1

theorem ct_point_wellFormed_z_length {count : Nat} {p : ct_point}
    (h : p.WellFormed count) : p.z.length = count := h.2.2.1

theorem ct_point_wellFormed_x_valid {count : Nat} {p : ct_point}
    (h : p.WellFormed count) : ValidLimbs p.x := h.2.2.2.1

theorem ct_point_wellFormed_y_valid {count : Nat} {p : ct_point}
    (h : p.WellFormed count) : ValidLimbs p.y := h.2.2.2.2.1

theorem ct_point_wellFormed_z_valid {count : Nat} {p : ct_point}
    (h : p.WellFormed count) : ValidLimbs p.z := h.2.2.2.2.2

/-- A point whose three coordinates are `count` zero limbs.  This is the
count-limb prefix of `ct_point_identity`, the starting accumulator of
`ct_point_scalar_mul` in the active-prefix model. -/
def ct_point_zero (count : Nat) : ct_point :=
  { x := ct_zero count, y := ct_zero count, z := ct_zero count }

theorem ct_point_zero_wellFormed (count : Nat) :
    (ct_point_zero count).WellFormed count := by
  refine ⟨?_, ?_, ?_, ?_, ?_, ?_⟩ <;> simp [ct_point_zero, ct_zero_length, ct_zero_valid]

/-- Copy the first `count` limbs of each coordinate, the per-field `ct_copy`
performed when the C++ scalar multiplication initialises its candidate point. -/
def ct_point_copy (count : Nat) (p : ct_point) : ct_point :=
  { x := ct_copy count p.x, y := ct_copy count p.y, z := ct_copy count p.z }

theorem ct_point_copy_wellFormed {count : Nat} {p : ct_point}
    (hp : p.WellFormed count) : (ct_point_copy count p).WellFormed count := by
  rcases hp with ⟨hx, hy, hz, vx, vy, vz⟩
  refine ⟨?_, ?_, ?_, ?_, ?_, ?_⟩
  · simp [ct_point_copy, ct_copy, hx]
  · simp [ct_point_copy, ct_copy, hy]
  · simp [ct_point_copy, ct_copy, hz]
  · exact validLimbs_take vx count
  · exact validLimbs_take vy count
  · exact validLimbs_take vz count

/-- C++ `ct_zero`/`ct_point_identity` zeroes all `ct_max_limbs` limbs of every
coordinate.  The model returns the three zeroed coordinate lists. -/
def ct_point_identity : ct_point :=
  { x := ct_zero ct_max_limbs, y := ct_zero ct_max_limbs, z := ct_zero ct_max_limbs }

@[simp] theorem ct_point_identity_x : ct_point_identity.x = ct_zero ct_max_limbs := rfl

@[simp] theorem ct_point_identity_y : ct_point_identity.y = ct_zero ct_max_limbs := rfl

@[simp] theorem ct_point_identity_z : ct_point_identity.z = ct_zero ct_max_limbs := rfl

theorem ct_point_identity_spec :
    ct_point_identity.x = ct_zero ct_max_limbs ∧
    ct_point_identity.y = ct_zero ct_max_limbs ∧
    ct_point_identity.z = ct_zero ct_max_limbs ∧
    ct_point_identity.x.length = ct_max_limbs ∧
    ct_point_identity.y.length = ct_max_limbs ∧
    ct_point_identity.z.length = ct_max_limbs ∧
    ValidLimbs ct_point_identity.x ∧
    ValidLimbs ct_point_identity.y ∧
    ValidLimbs ct_point_identity.z := by
  refine ⟨rfl, rfl, rfl, ?_, ?_, ?_, ?_, ?_, ?_⟩
  · simp [ct_zero_length]
  · simp [ct_zero_length]
  · simp [ct_zero_length]
  · simp [ct_zero_valid]
  · simp [ct_zero_valid]
  · simp [ct_zero_valid]

theorem ct_point_identity_length :
    ct_point_identity.x.length = ct_max_limbs ∧
    ct_point_identity.y.length = ct_max_limbs ∧
    ct_point_identity.z.length = ct_max_limbs :=
  by refine ⟨?_, ?_, ?_⟩ <;> simp [ct_zero_length]

theorem ct_point_identity_valid :
    ValidLimbs ct_point_identity.x ∧
    ValidLimbs ct_point_identity.y ∧
    ValidLimbs ct_point_identity.z :=
  by refine ⟨?_, ?_, ?_⟩ <;> simp [ct_zero_valid]

theorem ct_point_identity_value :
    limbValue ct_point_identity.x = 0 ∧
    limbValue ct_point_identity.y = 0 ∧
    limbValue ct_point_identity.z = 0 := by
  refine ⟨?_, ?_, ?_⟩ <;> simp [ct_zero_value]

/-- C++ `ct_point_select`: apply `ct_select` to each coordinate, selecting
`rhs` where the mask is all ones and `lhs` where it is zero. -/
def ct_point_select (count : Nat) (lhs rhs : ct_point) (mask : Nat) : ct_point :=
  { x := ct_select count lhs.x rhs.x mask,
    y := ct_select count lhs.y rhs.y mask,
    z := ct_select count lhs.z rhs.z mask }

@[simp] theorem ct_point_select_x (count : Nat) (lhs rhs : ct_point) (mask : Nat) :
    (ct_point_select count lhs rhs mask).x = ct_select count lhs.x rhs.x mask := rfl

@[simp] theorem ct_point_select_y (count : Nat) (lhs rhs : ct_point) (mask : Nat) :
    (ct_point_select count lhs rhs mask).y = ct_select count lhs.y rhs.y mask := rfl

@[simp] theorem ct_point_select_z (count : Nat) (lhs rhs : ct_point) (mask : Nat) :
    (ct_point_select count lhs rhs mask).z = ct_select count lhs.z rhs.z mask := rfl

/-- Per-coordinate specification of `ct_point_select`: each coordinate is the
limb-level `ct_select` of the same coordinate, the result has `count` limbs per
coordinate and remains limb-valid. -/
theorem ct_point_select_spec {count : Nat} {lhs rhs : ct_point} {mask : Nat}
    (hl : lhs.WellFormed count) (hr : rhs.WellFormed count) :
    (ct_point_select count lhs rhs mask).x = ct_select count lhs.x rhs.x mask ∧
    (ct_point_select count lhs rhs mask).y = ct_select count lhs.y rhs.y mask ∧
    (ct_point_select count lhs rhs mask).z = ct_select count lhs.z rhs.z mask ∧
    (ct_point_select count lhs rhs mask).x.length = count ∧
    (ct_point_select count lhs rhs mask).y.length = count ∧
    (ct_point_select count lhs rhs mask).z.length = count ∧
    ValidLimbs (ct_point_select count lhs rhs mask).x ∧
    ValidLimbs (ct_point_select count lhs rhs mask).y ∧
    ValidLimbs (ct_point_select count lhs rhs mask).z := by
  rcases hl with ⟨hlx, hly, hlz, vlx, vly, vlz⟩
  rcases hr with ⟨hrx, hry, hrz, vrx, vry, vrz⟩
  refine ⟨rfl, rfl, rfl, ?_, ?_, ?_, ?_, ?_, ?_⟩
  · simpa [ct_point_select] using
      ct_select_length (count := count) (lhs := lhs.x) (rhs := rhs.x) (mask := mask)
        (by omega) (by omega)
  · simpa [ct_point_select] using
      ct_select_length (count := count) (lhs := lhs.y) (rhs := rhs.y) (mask := mask)
        (by omega) (by omega)
  · simpa [ct_point_select] using
      ct_select_length (count := count) (lhs := lhs.z) (rhs := rhs.z) (mask := mask)
        (by omega) (by omega)
  · exact ct_select_valid vlx vrx
  · exact ct_select_valid vly vry
  · exact ct_select_valid vlz vrz

/-- The result of `ct_point_select` is well formed at `count`. -/
theorem ct_point_select_wellFormed {count : Nat} {lhs rhs : ct_point} {mask : Nat}
    (hl : lhs.WellFormed count) (hr : rhs.WellFormed count) :
    (ct_point_select count lhs rhs mask).WellFormed count := by
  have h := ct_point_select_spec (mask := mask) hl hr
  exact ⟨h.2.2.2.1, h.2.2.2.2.1, h.2.2.2.2.2.1,
    h.2.2.2.2.2.2.1, h.2.2.2.2.2.2.2.1, h.2.2.2.2.2.2.2.2⟩

/-- A zero mask selects the left point. -/
theorem ct_point_select_of_mask_zero {count : Nat} {lhs rhs : ct_point}
    (hl : lhs.WellFormed count) (hr : rhs.WellFormed count) :
    ct_point_select count lhs rhs 0 = lhs := by
  rcases hl with ⟨hlx, hly, hlz, vlx, vly, vlz⟩
  rcases hr with ⟨hrx, hry, hrz, _, _, _⟩
  unfold ct_point_select
  rw [ct_select_of_mask_zero hlx hrx vlx, ct_select_of_mask_zero hly hry vly,
    ct_select_of_mask_zero hlz hrz vlz]

/-- A full mask selects the right point. -/
theorem ct_point_select_of_mask_limbMask {count : Nat} {lhs rhs : ct_point}
    (hl : lhs.WellFormed count) (hr : rhs.WellFormed count) :
    ct_point_select count lhs rhs limbMask = rhs := by
  rcases hl with ⟨hlx, hly, hlz, _, _, _⟩
  rcases hr with ⟨hrx, hry, hrz, vrx, vry, vrz⟩
  unfold ct_point_select
  rw [ct_select_of_mask_limbMask hlx hrx vrx, ct_select_of_mask_limbMask hly hry vry,
    ct_select_of_mask_limbMask hlz hrz vrz]

/-- `ct_mask_of` mask semantics at the point level: `true` selects `rhs` and
`false` selects `lhs`. -/
theorem ct_point_select_mask_of {count : Nat} {lhs rhs : ct_point}
    (hl : lhs.WellFormed count) (hr : rhs.WellFormed count) (condition : Bool) :
    ct_point_select count lhs rhs (ct_mask_of condition) =
      if condition then rhs else lhs := by
  cases condition
  · rw [show ct_mask_of false = 0 from rfl]
    exact ct_point_select_of_mask_zero hl hr
  · rw [show ct_mask_of true = limbMask from rfl]
    exact ct_point_select_of_mask_limbMask hl hr

/-- A field-sized limb list: exactly `field.count` valid 32-bit limbs whose
value is below the modulus. -/
def ct_field_value (field : ct_mont_context) (v : List Nat) : Prop :=
  v.length = field.count ∧ ValidLimbs v ∧ limbValue v < limbValue field.modulus

/-- The normal-coordinate value represented by a Montgomery-form limb list:
the stored value scaled by `R⁻¹` in `ZMod modulus` with
`R = (2^32)^field.count`. -/
def ct_mont_normal (field : ct_mont_context) (v : List Nat) :
    ZMod (limbValue field.modulus) :=
  (limbValue v : ZMod (limbValue field.modulus)) *
    (((limbBase ^ field.count : Nat) : ZMod (limbValue field.modulus))⁻¹)

/-- A point whose three coordinates are field values. -/
def ct_point.InField (field : ct_mont_context) (p : ct_point) : Prop :=
  ct_field_value field p.x ∧ ct_field_value field p.y ∧ ct_field_value field p.z

/-- Modular subtraction of a reduced value from a sum, cast to `ZMod`: when
`b ≤ m`, the natural number `a + m - b` denotes `a - b` modulo `m`. -/
theorem ct_zmod_natCast_add_sub (m a b : Nat) (hb : b ≤ m) :
    ((a + m - b : Nat) : ZMod m) = (a : ZMod m) - (b : ZMod m) := by
  have h : a + m - b = a + (m - b) := by omega
  rw [h, Nat.cast_add]
  have hb' : ((m - b : Nat) : ZMod m) = -(b : ZMod m) := by
    have hsum : ((m - b : Nat) : ZMod m) + (b : ZMod m) = 0 := by
      rw [← Nat.cast_add, Nat.sub_add_cancel hb, ZMod.natCast_self]
    exact (neg_eq_of_add_eq_zero_left hsum).symm
  rw [hb']
  ring

/-- A Montgomery multiplication of two field values stays a field value, and
its normal-coordinate value is the product of the input normal values. -/
theorem ct_mont_mul_fieldValue_normal {field : ct_mont_context} {lhs rhs : List Nat}
    (hfield : field.WellFormed)
    (hl : ct_field_value field lhs) (hr : ct_field_value field rhs) :
    ct_field_value field (ct_mont_mul lhs rhs field) ∧
    ct_mont_normal field (ct_mont_mul lhs rhs field) =
      ct_mont_normal field lhs * ct_mont_normal field rhs := by
  rcases hl with ⟨hll, hvl, hltl⟩
  rcases hr with ⟨hrl, hvr, hltr⟩
  have h := ct_mont_mul_spec (lhs := lhs) (rhs := rhs) (ctx := field) hfield
    hll hrl hvl hvr hltl hltr
  obtain ⟨hlen, hvalid, hlt, _, hzmod⟩ := h
  refine ⟨⟨hlen, hvalid, hlt⟩, ?_⟩
  unfold ct_mont_normal
  rw [hzmod]
  ring

/-- Modular addition of two field values stays a field value, and its
normal-coordinate value is the sum of the input normal values. -/
theorem ct_mod_add_fieldValue_normal {field : ct_mont_context} {lhs rhs : List Nat}
    (hfield : field.WellFormed)
    (hl : ct_field_value field lhs) (hr : ct_field_value field rhs) :
    ct_field_value field (ct_mod_add field.count lhs rhs field.modulus) ∧
    ct_mont_normal field (ct_mod_add field.count lhs rhs field.modulus) =
      ct_mont_normal field lhs + ct_mont_normal field rhs := by
  rcases hl with ⟨hll, hvl, hltl⟩
  rcases hr with ⟨hrl, hvr, hltr⟩
  have h := ct_mod_add_spec (count := field.count) (lhs := lhs) (rhs := rhs)
    (modulus := field.modulus) hll hrl hfield.modulus_length hvl hvr hfield.modulus_valid hltl hltr
  obtain ⟨hlen, hvalid, hval⟩ := h
  have hmpos : 0 < limbValue field.modulus := by
    have := hfield.modulus_gt_two
    omega
  refine ⟨⟨hlen, hvalid, ?_⟩, ?_⟩
  · rw [hval]
    exact Nat.mod_lt _ hmpos
  · unfold ct_mont_normal
    rw [hval]
    have hcast : (((limbValue lhs + limbValue rhs) % limbValue field.modulus : Nat) :
        ZMod (limbValue field.modulus)) =
        (limbValue lhs : ZMod (limbValue field.modulus)) +
          (limbValue rhs : ZMod (limbValue field.modulus)) := by
      rw [ZMod.natCast_mod]
      push_cast
      rfl
    rw [hcast]
    ring

/-- Modular subtraction of two field values stays a field value, and its
normal-coordinate value is the difference of the input normal values. -/
theorem ct_mod_sub_fieldValue_normal {field : ct_mont_context} {lhs rhs : List Nat}
    (hfield : field.WellFormed)
    (hl : ct_field_value field lhs) (hr : ct_field_value field rhs) :
    ct_field_value field (ct_mod_sub field.count lhs rhs field.modulus) ∧
    ct_mont_normal field (ct_mod_sub field.count lhs rhs field.modulus) =
      ct_mont_normal field lhs - ct_mont_normal field rhs := by
  rcases hl with ⟨hll, hvl, hltl⟩
  rcases hr with ⟨hrl, hvr, hltr⟩
  have h := ct_mod_sub_spec (count := field.count) (lhs := lhs) (rhs := rhs)
    (modulus := field.modulus) hll hrl hfield.modulus_length hvl hvr hfield.modulus_valid hltl hltr
  obtain ⟨hlen, hvalid, hval⟩ := h
  have hmpos : 0 < limbValue field.modulus := by
    have := hfield.modulus_gt_two
    omega
  refine ⟨⟨hlen, hvalid, ?_⟩, ?_⟩
  · rw [hval]
    split_ifs with hlt <;> omega
  · unfold ct_mont_normal
    rw [hval]
    by_cases hlt : limbValue lhs < limbValue rhs
    · rw [ite_eq_left hlt]
      have hcast := ct_zmod_natCast_add_sub (limbValue field.modulus) (limbValue lhs)
        (limbValue rhs) (by omega)
      rw [hcast]
      ring
    · rw [ite_eq_right hlt]
      have hge : limbValue rhs ≤ limbValue lhs := Nat.le_of_not_lt hlt
      have hcast : ((limbValue lhs - limbValue rhs : Nat) :
          ZMod (limbValue field.modulus)) =
          (limbValue lhs : ZMod (limbValue field.modulus)) -
            (limbValue rhs : ZMod (limbValue field.modulus)) :=
        Nat.cast_sub hge
      rw [hcast]
      ring

/-- Flipping the low bit of a value that is either zero or one. -/
theorem ct_xor_one_of_lt_two {a : Nat} (ha : a < 2) : a ^^^ 1 = 1 - a := by
  interval_cases a <;> rfl

/-- The C++ flags that test whether a limb list is zero (`ct_nonzero` followed
by `^ 1`) in the form of an `if`. -/
theorem ct_nonzero_xor_one_eq_ite {count : Nat} {value : List Nat}
    (hlen : value.length = count) (hvalid : ValidLimbs value) :
    ct_nonzero count value ^^^ 1 = if limbValue value = 0 then 1 else 0 := by
  have hlt : ct_nonzero count value < 2 := ct_nonzero_lt_two count hvalid
  have hzero := ct_nonzero_eq_zero_iff hlen hvalid
  have hone := ct_nonzero_eq_one_iff hlen hvalid
  by_cases hv : limbValue value = 0
  · have h0 : ct_nonzero count value = 0 := hzero.mpr hv
    simp [h0, hv]
  · have h1 : ct_nonzero count value = 1 := hone.mpr hv
    simp [h1, hv]

/-- A reduced field value has zero normal-coordinate representative exactly
when its stored limb value is zero. -/
theorem ct_mont_normal_eq_zero_iff {field : ct_mont_context} {value : List Nat}
    (hfield : field.WellFormed) (hvalue : ct_field_value field value) :
    ct_mont_normal field value = 0 ↔ limbValue value = 0 := by
  constructor
  · intro hzero
    let m := limbValue field.modulus
    let R : ZMod m := ((limbBase ^ field.count : Nat) : ZMod m)
    have : Fact (Nat.Prime m) := ⟨hfield.modulus_prime⟩
    have hRne : R ≠ 0 := montR_ne_zero hfield
    have hzero' : (limbValue value : ZMod m) * R⁻¹ = 0 := hzero
    have hA : (limbValue value : ZMod m) = 0 := by
      have hred : ((limbValue value : ZMod m) * R⁻¹) * R =
          (limbValue value : ZMod m) := by
        rw [mul_assoc, inv_mul_cancel₀ hRne, mul_one]
      have h1 := congrArg (fun z : ZMod m => z * R) hzero'
      rwa [hred, zero_mul] at h1
    have hdvd : m ∣ limbValue value :=
      (ZMod.natCast_eq_zero_iff (limbValue value) m).mp hA
    exact Nat.eq_zero_of_dvd_of_lt hdvd hvalue.2.2
  · intro hzero
    simp [ct_mont_normal, hzero]

/-- C++ `ct_point_from_affine`: convert the affine `x`/`y` coordinates into
Montgomery form with `r2` and copy `one_mont` into `z`. -/
def ct_point_from_affine (x y : List Nat) (field : ct_mont_context) : ct_point :=
  { x := ct_mont_mul x field.r2 field,
    y := ct_mont_mul y field.r2 field,
    z := ct_copy field.count field.one_mont }

@[simp] theorem ct_point_from_affine_x (x y : List Nat) (field : ct_mont_context) :
    (ct_point_from_affine x y field).x = ct_mont_mul x field.r2 field := rfl

@[simp] theorem ct_point_from_affine_y (x y : List Nat) (field : ct_mont_context) :
    (ct_point_from_affine x y field).y = ct_mont_mul y field.r2 field := rfl

@[simp] theorem ct_point_from_affine_z (x y : List Nat) (field : ct_mont_context) :
    (ct_point_from_affine x y field).z = ct_copy field.count field.one_mont := rfl

/-- `ct_point_from_affine` is the identity on the Montgomery representation of
one and converts each affine coordinate with `r2`. -/
theorem ct_point_from_affine_spec {x y : List Nat} {field : ct_mont_context}
    (hfield : field.WellFormed)
    (hx_len : x.length = field.count) (hy_len : y.length = field.count)
    (hx_valid : ValidLimbs x) (hy_valid : ValidLimbs y)
    (hx_lt : limbValue x < limbValue field.modulus)
    (hy_lt : limbValue y < limbValue field.modulus) :
    let p := ct_point_from_affine x y field
    p.WellFormed field.count ∧
    limbValue p.x < limbValue field.modulus ∧
    limbValue p.y < limbValue field.modulus ∧
    limbValue p.z < limbValue field.modulus ∧
    limbValue p.z = limbValue field.one_mont ∧
    ((limbValue p.x : ZMod (limbValue field.modulus)) =
      (limbValue x : ZMod (limbValue field.modulus)) *
        ((limbBase ^ field.count : Nat) : ZMod (limbValue field.modulus))) ∧
    ((limbValue p.y : ZMod (limbValue field.modulus)) =
      (limbValue y : ZMod (limbValue field.modulus)) *
        ((limbBase ^ field.count : Nat) : ZMod (limbValue field.modulus))) := by
  intro p
  let m := limbValue field.modulus
  let R : ZMod m := ((limbBase ^ field.count : Nat) : ZMod m)
  have : Fact (Nat.Prime m) := ⟨hfield.modulus_prime⟩
  have hRne : R ≠ 0 := montR_ne_zero hfield
  have hRne_base : ((limbBase ^ field.count : Nat) : ZMod m) ≠ 0 := by
    simpa [R] using hRne
  have hmodpos : 0 < m := by
    have := hfield.modulus_gt_two
    omega
  have hr2_len : field.r2.length = field.count := hfield.r2_length
  have hr2_valid : ValidLimbs field.r2 := hfield.r2_valid
  have hr2_lt : limbValue field.r2 < m := by
    rw [hfield.r2_value]
    exact Nat.mod_lt _ hmodpos
  have hxm := ct_mont_mul_spec (lhs := x) (rhs := field.r2) (ctx := field) hfield
    hx_len hr2_len hx_valid hr2_valid hx_lt hr2_lt
  have hym := ct_mont_mul_spec (lhs := y) (rhs := field.r2) (ctx := field) hfield
    hy_len hr2_len hy_valid hr2_valid hy_lt hr2_lt
  obtain ⟨hxm_len, hxm_valid, hxm_lt, _, hxm_zmod⟩ := hxm
  obtain ⟨hym_len, hym_valid, hym_lt, _, hym_zmod⟩ := hym
  have hpx : p.x = ct_mont_mul x field.r2 field := rfl
  have hpy : p.y = ct_mont_mul y field.r2 field := rfl
  have hpz : p.z = ct_copy field.count field.one_mont := rfl
  have hx_len' : p.x.length = field.count := by rw [hpx]; exact hxm_len
  have hy_len' : p.y.length = field.count := by rw [hpy]; exact hym_len
  have hz_len : p.z.length = field.count := by
    rw [hpz]
    simp [ct_copy, List.length_take, hfield.one_mont_length]
  have hz_valid : ValidLimbs p.z := by
    rw [hpz]
    exact validLimbs_take hfield.one_mont_valid field.count
  have hz_take : p.z = field.one_mont := by
    rw [hpz]
    simp [ct_copy, hfield.one_mont_length]
  have hz_lt : limbValue p.z < m := by
    rw [hz_take, hfield.one_mont_value]
    exact Nat.mod_lt _ hmodpos
  have hz_val : limbValue p.z = limbValue field.one_mont := by rw [hz_take]
  have hr2z : ((limbValue field.r2 : Nat) : ZMod m) = R * R := by
    rw [hfield.r2_value]
    rw [ZMod.natCast_mod]
    simp only [R]
    push_cast
    ring
  refine ⟨⟨hx_len', hy_len', hz_len, hxm_valid, hym_valid, hz_valid⟩,
    hxm_lt, hym_lt, hz_lt, hz_val, ?_, ?_⟩
  · rw [hpx, hxm_zmod]
    have hz_r2 : ((limbValue field.r2 : Nat) : ZMod m) = R * R := hr2z
    rw [hz_r2]
    simp only [R]
    field_simp [hRne_base]
  · rw [hpy, hym_zmod]
    have hz_r2 : ((limbValue field.r2 : Nat) : ZMod m) = R * R := hr2z
    rw [hz_r2]
    simp only [R]
    field_simp [hRne_base]

/-- C++ `ct_point_double`: Jacobian point doubling in Montgomery form.  The
model expands the same sequence of Montgomery multiplications and modular
additions/subtractions as the C++ routine and returns the written coordinate
prefix. -/
def ct_point_double (point : ct_point) (field : ct_mont_context) : ct_point :=
  let count := field.count
  let delta := ct_mont_mul point.z point.z field
  let gamma := ct_mont_mul point.y point.y field
  let beta := ct_mont_mul point.x gamma field
  let temporary := ct_mod_sub count point.x delta field.modulus
  let alpha := ct_mod_add count point.x delta field.modulus
  let alpha := ct_mont_mul temporary alpha field
  let alpha3 := ct_mod_add count alpha alpha field.modulus
  let alpha3 := ct_mod_add count alpha3 alpha field.modulus
  let beta4 := ct_mod_add count beta beta field.modulus
  let beta4 := ct_mod_add count beta4 beta4 field.modulus
  let beta8 := ct_mod_add count beta4 beta4 field.modulus
  let x3 := ct_mont_mul alpha3 alpha3 field
  let x3 := ct_mod_sub count x3 beta8 field.modulus
  let temporary := ct_mod_add count point.y point.z field.modulus
  let z3 := ct_mont_mul temporary temporary field
  let z3 := ct_mod_sub count z3 gamma field.modulus
  let z3 := ct_mod_sub count z3 delta field.modulus
  let gamma2 := ct_mont_mul gamma gamma field
  let gamma8 := ct_mod_add count gamma2 gamma2 field.modulus
  let gamma8 := ct_mod_add count gamma8 gamma8 field.modulus
  let gamma8 := ct_mod_add count gamma8 gamma8 field.modulus
  let temporary := ct_mod_sub count beta4 x3 field.modulus
  let temporary := ct_mont_mul alpha3 temporary field
  let y3 := ct_mod_sub count temporary gamma8 field.modulus
  { x := ct_copy count x3, y := ct_copy count y3, z := ct_copy count z3 }

/-- C++ `ct_point_add_general`: general Jacobian point addition, returning the
written point together with the C++ `h_zero` and `r_zero` flags. -/
def ct_point_add_general (lhs rhs : ct_point) (field : ct_mont_context) :
    ct_point × Nat × Nat :=
  let count := field.count
  let z1z1 := ct_mont_mul lhs.z lhs.z field
  let z2z2 := ct_mont_mul rhs.z rhs.z field
  let u1 := ct_mont_mul lhs.x z2z2 field
  let u2 := ct_mont_mul rhs.x z1z1 field
  let temporary := ct_mont_mul rhs.z z2z2 field
  let s1 := ct_mont_mul lhs.y temporary field
  let temporary := ct_mont_mul lhs.z z1z1 field
  let s2 := ct_mont_mul rhs.y temporary field
  let h := ct_mod_sub count u2 u1 field.modulus
  let r := ct_mod_sub count s2 s1 field.modulus
  let h_zero := ct_nonzero count h ^^^ 1
  let r_zero := ct_nonzero count r ^^^ 1
  let hh := ct_mont_mul h h field
  let hhh := ct_mont_mul hh h field
  let v := ct_mont_mul u1 hh field
  let temporary := ct_mont_mul r r field
  let x3 := ct_mod_sub count temporary hhh field.modulus
  let temporary := ct_mod_add count v v field.modulus
  let x3 := ct_mod_sub count x3 temporary field.modulus
  let s1hhh := ct_mont_mul s1 hhh field
  let temporary := ct_mod_sub count v x3 field.modulus
  let temporary := ct_mont_mul r temporary field
  let y3 := ct_mod_sub count temporary s1hhh field.modulus
  let z3 := ct_mont_mul lhs.z rhs.z field
  let z3 := ct_mont_mul z3 h field
  ({ x := ct_copy count x3, y := ct_copy count y3, z := ct_copy count z3 },
    h_zero, r_zero)

/-- C++ `ct_point_add_complete`: select the general addition or the doubled
left point for equal inputs and handle zero `z` coordinates. -/
def ct_point_add_complete (lhs rhs : ct_point) (field : ct_mont_context) : ct_point :=
  let count := field.count
  let general_result := ct_point_add_general lhs rhs field
  let general := general_result.1
  let h_zero := general_result.2.1
  let r_zero := general_result.2.2
  let doubled := ct_point_double lhs field
  let equal_mask := ct_mask_of
    ((h_zero &&& r_zero &&& ct_nonzero count lhs.z &&& ct_nonzero count rhs.z) != 0)
  let combined := ct_point_select count general doubled equal_mask
  let temporary := ct_point_select count combined rhs
    (ct_mask_of (ct_nonzero count lhs.z == 0))
  ct_point_select count temporary lhs (ct_mask_of (ct_nonzero count rhs.z == 0))

/-- One iteration of the C++ `ct_point_scalar_mul` loop at bit index `bit`:
double both ladder points, add them, and select the next pair with the scalar
bit mask.  Both returned points are the copied `count`-limb coordinate
prefixes. -/
def ct_point_scalar_mul_step (bit : Nat) (scalar : List Nat) (field : ct_mont_context)
    (accumulator candidate : ct_point) : ct_point × ct_point :=
  let doubled0 := ct_point_double accumulator field
  let doubled1 := ct_point_double candidate field
  let sum := ct_point_add_complete accumulator candidate field
  let mask := ct_bit_mask scalar bit
  let selected0 := ct_point_select field.count doubled0 sum mask
  let selected1 := ct_point_select field.count sum doubled1 mask
  (selected0, selected1)

/-- Descending scalar-multiplication loop: `bit + 1` means the next processed
bit is `bit`, followed by bits `bit - 1`, ..., `0`. -/
def ct_point_scalar_mul_loop (scalar : List Nat) (field : ct_mont_context) :
    Nat → ct_point → ct_point → ct_point
  | 0, accumulator, _candidate => accumulator
  | bit + 1, accumulator, candidate =>
      let step := ct_point_scalar_mul_step bit scalar field accumulator candidate
      ct_point_scalar_mul_loop scalar field bit step.1 step.2

/-- C++ `ct_point_scalar_mul`: start from the count-limb prefix of the zeroed
identity point and a count-limb copy of the base, then run the fixed `bits`
iterations of the ladder. -/
def ct_point_scalar_mul (scalar : List Nat) (base : ct_point) (bits : Nat)
    (field : ct_mont_context) : ct_point :=
  let accumulator := ct_point_zero field.count
  let candidate := ct_point_copy field.count base
  ct_point_scalar_mul_loop scalar field bits accumulator candidate

/-- C++ `ct_point_to_affine`: invert `z` with the public `minus_two` exponent
and convert the Montgomery `x`/`y` coordinates back to affine form. -/
def ct_point_to_affine (point : ct_point) (field : ct_mont_context) :
    List Nat × List Nat :=
  let count := field.count
  let z_inverse := ct_mont_pow point.z field.minus_two field
  let z_inverse2 := ct_mont_mul z_inverse z_inverse field
  let x_mont := ct_mont_mul point.x z_inverse2 field
  let z_inverse3 := ct_mont_mul z_inverse2 z_inverse field
  let y_mont := ct_mont_mul point.y z_inverse3 field
  let one := montOne count
  let x := ct_mont_mul x_mont one field
  let y := ct_mont_mul y_mont one field
  (x, y)

/-- Lean model of the C++ `ct_curve_context`: the field and order Montgomery
contexts, the public byte widths, the generator point and the curve constant
`b`. -/
structure ct_curve_context where
  /-- Field arithmetic context. -/
  field : ct_mont_context
  /-- Scalar/order arithmetic context. -/
  order : ct_mont_context
  /-- Public byte width of a field element. -/
  field_bytes : Nat
  /-- Public byte width of a scalar. -/
  order_bytes : Nat
  /-- Curve generator point. -/
  generator : ct_point
  /-- Curve constant `b` limbs. -/
  curve_b : List Nat

/-- `ct_point_double` computes the standard Jacobian doubling formula in the
field's normal coordinates.  If the stored Montgomery coordinates represent
the normal values `x`, `y` and `z`, then the output represents
`(9 (x² - z⁴)² - 8 x y², 3 (x² - z⁴) (4 x y² - (9 (x² - z⁴)² - 8 x y²)) - 8 y⁴,
2 y z)` and every output coordinate is again a reduced field value. -/
theorem ct_point_double_spec {point : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hpoint : point.InField field) :
    let p := ct_point_double point field
    let x := ct_mont_normal field point.x
    let y := ct_mont_normal field point.y
    let z := ct_mont_normal field point.z
    p.InField field ∧
    ct_mont_normal field p.x = 9 * (x ^ 2 - z ^ 4) ^ 2 - 8 * x * y ^ 2 ∧
    ct_mont_normal field p.y =
      3 * (x ^ 2 - z ^ 4) *
          (4 * x * y ^ 2 - (9 * (x ^ 2 - z ^ 4) ^ 2 - 8 * x * y ^ 2)) -
        8 * y ^ 4 ∧
    ct_mont_normal field p.z = 2 * y * z := by
  intro p x y z
  rcases hpoint with ⟨hpx, hpy, hpz⟩
  have hx : ct_mont_normal field point.x = x := rfl
  have hy : ct_mont_normal field point.y = y := rfl
  have hz : ct_mont_normal field point.z = z := rfl
  let count := field.count
  let delta := ct_mont_mul point.z point.z field
  let gamma := ct_mont_mul point.y point.y field
  let beta := ct_mont_mul point.x gamma field
  let t1 := ct_mod_sub count point.x delta field.modulus
  let a0 := ct_mod_add count point.x delta field.modulus
  let a := ct_mont_mul t1 a0 field
  let a3a := ct_mod_add count a a field.modulus
  let a3 := ct_mod_add count a3a a field.modulus
  let b4a := ct_mod_add count beta beta field.modulus
  let b4 := ct_mod_add count b4a b4a field.modulus
  let b8 := ct_mod_add count b4 b4 field.modulus
  let x3a := ct_mont_mul a3 a3 field
  let x3 := ct_mod_sub count x3a b8 field.modulus
  let t2 := ct_mod_add count point.y point.z field.modulus
  let z3a := ct_mont_mul t2 t2 field
  let z3b := ct_mod_sub count z3a gamma field.modulus
  let z3 := ct_mod_sub count z3b delta field.modulus
  let g2 := ct_mont_mul gamma gamma field
  let g8a := ct_mod_add count g2 g2 field.modulus
  let g8b := ct_mod_add count g8a g8a field.modulus
  let g8 := ct_mod_add count g8b g8b field.modulus
  let t3 := ct_mod_sub count b4 x3 field.modulus
  let t4 := ct_mont_mul a3 t3 field
  let y3 := ct_mod_sub count t4 g8 field.modulus
  let result : ct_point :=
    { x := ct_copy count x3, y := ct_copy count y3, z := ct_copy count z3 }
  have hp : p = result := rfl
  obtain ⟨hdelta_good, hdelta_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hpz hpz
  have hdelta_eq : ct_mont_normal field delta = z * z := by
    change ct_mont_normal field (ct_mont_mul point.z point.z field) = z * z
    rw [hdelta_val, hz]
  obtain ⟨hgamma_good, hgamma_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hpy hpy
  have hgamma_eq : ct_mont_normal field gamma = y * y := by
    change ct_mont_normal field (ct_mont_mul point.y point.y field) = y * y
    rw [hgamma_val, hy]
  obtain ⟨hbeta_good, hbeta_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hpx hgamma_good
  have hbeta_eq : ct_mont_normal field beta = x * (y * y) := by
    change ct_mont_normal field (ct_mont_mul point.x gamma field) = x * (y * y)
    rw [hbeta_val, hx, hgamma_eq]
  obtain ⟨ht1_good, ht1_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield hpx hdelta_good
  have ht1_eq : ct_mont_normal field t1 = x - z * z := by
    change ct_mont_normal field
      (ct_mod_sub count point.x delta field.modulus) = x - z * z
    rw [ht1_val, hx, hdelta_eq]
  obtain ⟨ha0_good, ha0_val⟩ :=
    ct_mod_add_fieldValue_normal hfield hpx hdelta_good
  have ha0_eq : ct_mont_normal field a0 = x + z * z := by
    change ct_mont_normal field
      (ct_mod_add count point.x delta field.modulus) = x + z * z
    rw [ha0_val, hx, hdelta_eq]
  obtain ⟨ha_good, ha_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield ht1_good ha0_good
  have ha_eq : ct_mont_normal field a = x ^ 2 - z ^ 4 := by
    have h : ct_mont_normal field a = (x - z * z) * (x + z * z) := by
      change ct_mont_normal field (ct_mont_mul t1 a0 field) =
        (x - z * z) * (x + z * z)
      rw [ha_val, ht1_eq, ha0_eq]
    rw [h]
    ring
  obtain ⟨ha3a_good, ha3a_val⟩ :=
    ct_mod_add_fieldValue_normal hfield ha_good ha_good
  have ha3a_eq : ct_mont_normal field a3a =
      (x ^ 2 - z ^ 4) + (x ^ 2 - z ^ 4) := by
    change ct_mont_normal field (ct_mod_add count a a field.modulus) =
      (x ^ 2 - z ^ 4) + (x ^ 2 - z ^ 4)
    rw [ha3a_val, ha_eq]
  obtain ⟨ha3_good, ha3_val⟩ :=
    ct_mod_add_fieldValue_normal hfield ha3a_good ha_good
  have ha3_eq : ct_mont_normal field a3 = 3 * (x ^ 2 - z ^ 4) := by
    have h : ct_mont_normal field a3 =
        (x ^ 2 - z ^ 4) + (x ^ 2 - z ^ 4) + (x ^ 2 - z ^ 4) := by
      change ct_mont_normal field (ct_mod_add count a3a a field.modulus) =
        (x ^ 2 - z ^ 4) + (x ^ 2 - z ^ 4) + (x ^ 2 - z ^ 4)
      rw [ha3_val, ha3a_eq, ha_eq]
    rw [h]
    ring
  obtain ⟨hb4a_good, hb4a_val⟩ :=
    ct_mod_add_fieldValue_normal hfield hbeta_good hbeta_good
  have hb4a_eq : ct_mont_normal field b4a =
      x * (y * y) + x * (y * y) := by
    change ct_mont_normal field (ct_mod_add count beta beta field.modulus) =
      x * (y * y) + x * (y * y)
    rw [hb4a_val, hbeta_eq]
  obtain ⟨hb4_good, hb4_val⟩ :=
    ct_mod_add_fieldValue_normal hfield hb4a_good hb4a_good
  have hb4_eq : ct_mont_normal field b4 = 4 * (x * (y * y)) := by
    have h : ct_mont_normal field b4 =
        (x * (y * y) + x * (y * y)) + (x * (y * y) + x * (y * y)) := by
      change ct_mont_normal field (ct_mod_add count b4a b4a field.modulus) =
        (x * (y * y) + x * (y * y)) + (x * (y * y) + x * (y * y))
      rw [hb4_val, hb4a_eq]
    rw [h]
    ring
  obtain ⟨hb8_good, hb8_val⟩ :=
    ct_mod_add_fieldValue_normal hfield hb4_good hb4_good
  have hb8_eq : ct_mont_normal field b8 = 8 * (x * (y * y)) := by
    have h : ct_mont_normal field b8 =
        4 * (x * (y * y)) + 4 * (x * (y * y)) := by
      change ct_mont_normal field (ct_mod_add count b4 b4 field.modulus) =
        4 * (x * (y * y)) + 4 * (x * (y * y))
      rw [hb8_val, hb4_eq]
    rw [h]
    ring
  obtain ⟨hx3a_good, hx3a_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield ha3_good ha3_good
  have hx3a_eq : ct_mont_normal field x3a = (3 * (x ^ 2 - z ^ 4)) ^ 2 := by
    change ct_mont_normal field (ct_mont_mul a3 a3 field) =
      (3 * (x ^ 2 - z ^ 4)) ^ 2
    rw [hx3a_val, ha3_eq]
    ring
  obtain ⟨hx3_good, hx3_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield hx3a_good hb8_good
  have hx3_eq : ct_mont_normal field x3 =
      9 * (x ^ 2 - z ^ 4) ^ 2 - 8 * (x * (y * y)) := by
    have h : ct_mont_normal field x3 =
        (3 * (x ^ 2 - z ^ 4)) ^ 2 - 8 * (x * (y * y)) := by
      change ct_mont_normal field (ct_mod_sub count x3a b8 field.modulus) =
        (3 * (x ^ 2 - z ^ 4)) ^ 2 - 8 * (x * (y * y))
      rw [hx3_val, hx3a_eq, hb8_eq]
    rw [h]
    ring
  obtain ⟨ht2_good, ht2_val⟩ :=
    ct_mod_add_fieldValue_normal hfield hpy hpz
  have ht2_eq : ct_mont_normal field t2 = y + z := by
    change ct_mont_normal field
      (ct_mod_add count point.y point.z field.modulus) = y + z
    rw [ht2_val, hy, hz]
  obtain ⟨hz3a_good, hz3a_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield ht2_good ht2_good
  have hz3a_eq : ct_mont_normal field z3a = (y + z) ^ 2 := by
    change ct_mont_normal field (ct_mont_mul t2 t2 field) = (y + z) ^ 2
    rw [hz3a_val, ht2_eq]
    ring
  obtain ⟨hz3b_good, hz3b_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield hz3a_good hgamma_good
  have hz3b_eq : ct_mont_normal field z3b = (y + z) ^ 2 - y * y := by
    change ct_mont_normal field (ct_mod_sub count z3a gamma field.modulus) =
      (y + z) ^ 2 - y * y
    rw [hz3b_val, hz3a_eq, hgamma_eq]
  obtain ⟨hz3_good, hz3_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield hz3b_good hdelta_good
  have hz3_eq : ct_mont_normal field z3 = 2 * y * z := by
    have h : ct_mont_normal field z3 = (y + z) ^ 2 - y * y - z * z := by
      change ct_mont_normal field (ct_mod_sub count z3b delta field.modulus) =
        (y + z) ^ 2 - y * y - z * z
      rw [hz3_val, hz3b_eq, hdelta_eq]
    rw [h]
    ring
  obtain ⟨hg2_good, hg2_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hgamma_good hgamma_good
  have hg2_eq : ct_mont_normal field g2 = y ^ 4 := by
    have h : ct_mont_normal field g2 = (y * y) * (y * y) := by
      change ct_mont_normal field (ct_mont_mul gamma gamma field) =
        (y * y) * (y * y)
      rw [hg2_val, hgamma_eq]
    rw [h]
    ring
  obtain ⟨hg8a_good, hg8a_val⟩ :=
    ct_mod_add_fieldValue_normal hfield hg2_good hg2_good
  have hg8a_eq : ct_mont_normal field g8a = 2 * y ^ 4 := by
    have h : ct_mont_normal field g8a = y ^ 4 + y ^ 4 := by
      change ct_mont_normal field (ct_mod_add count g2 g2 field.modulus) =
        y ^ 4 + y ^ 4
      rw [hg8a_val, hg2_eq]
    rw [h]
    ring
  obtain ⟨hg8b_good, hg8b_val⟩ :=
    ct_mod_add_fieldValue_normal hfield hg8a_good hg8a_good
  have hg8b_eq : ct_mont_normal field g8b = 4 * y ^ 4 := by
    have h : ct_mont_normal field g8b = 2 * y ^ 4 + 2 * y ^ 4 := by
      change ct_mont_normal field (ct_mod_add count g8a g8a field.modulus) =
        2 * y ^ 4 + 2 * y ^ 4
      rw [hg8b_val, hg8a_eq]
    rw [h]
    ring
  obtain ⟨hg8_good, hg8_val⟩ :=
    ct_mod_add_fieldValue_normal hfield hg8b_good hg8b_good
  have hg8_eq : ct_mont_normal field g8 = 8 * y ^ 4 := by
    have h : ct_mont_normal field g8 = 4 * y ^ 4 + 4 * y ^ 4 := by
      change ct_mont_normal field (ct_mod_add count g8b g8b field.modulus) =
        4 * y ^ 4 + 4 * y ^ 4
      rw [hg8_val, hg8b_eq]
    rw [h]
    ring
  obtain ⟨ht3_good, ht3_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield hb4_good hx3_good
  have ht3_eq : ct_mont_normal field t3 =
      4 * (x * (y * y)) - (9 * (x ^ 2 - z ^ 4) ^ 2 - 8 * (x * (y * y))) := by
    change ct_mont_normal field (ct_mod_sub count b4 x3 field.modulus) =
      4 * (x * (y * y)) - (9 * (x ^ 2 - z ^ 4) ^ 2 - 8 * (x * (y * y)))
    rw [ht3_val, hb4_eq, hx3_eq]
  obtain ⟨ht4_good, ht4_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield ha3_good ht3_good
  have ht4_eq : ct_mont_normal field t4 =
      3 * (x ^ 2 - z ^ 4) *
        (4 * (x * (y * y)) - (9 * (x ^ 2 - z ^ 4) ^ 2 - 8 * (x * (y * y)))) := by
    change ct_mont_normal field (ct_mont_mul a3 t3 field) =
      3 * (x ^ 2 - z ^ 4) *
        (4 * (x * (y * y)) - (9 * (x ^ 2 - z ^ 4) ^ 2 - 8 * (x * (y * y))))
    rw [ht4_val, ha3_eq, ht3_eq]
  obtain ⟨hy3_good, hy3_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield ht4_good hg8_good
  have hy3_eq : ct_mont_normal field y3 =
      3 * (x ^ 2 - z ^ 4) *
          (4 * (x * (y * y)) - (9 * (x ^ 2 - z ^ 4) ^ 2 - 8 * (x * (y * y)))) -
        8 * y ^ 4 := by
    change ct_mont_normal field (ct_mod_sub count t4 g8 field.modulus) =
      3 * (x ^ 2 - z ^ 4) *
          (4 * (x * (y * y)) - (9 * (x ^ 2 - z ^ 4) ^ 2 - 8 * (x * (y * y)))) -
        8 * y ^ 4
    rw [hy3_val, ht4_eq, hg8_eq]
  have hx3_copy : ct_copy count x3 = x3 := by
    apply ct_copy_eq_of_length_le
    exact (hx3_good.1).le
  have hy3_copy : ct_copy count y3 = y3 := by
    apply ct_copy_eq_of_length_le
    exact (hy3_good.1).le
  have hz3_copy : ct_copy count z3 = z3 := by
    apply ct_copy_eq_of_length_le
    exact (hz3_good.1).le
  have hresult_x : result.x = x3 := by simp [result, hx3_copy]
  have hresult_y : result.y = y3 := by simp [result, hy3_copy]
  have hresult_z : result.z = z3 := by simp [result, hz3_copy]
  have hresult_in : result.InField field := by
    refine ⟨?_, ?_, ?_⟩
    · rw [hresult_x]
      exact hx3_good
    · rw [hresult_y]
      exact hy3_good
    · rw [hresult_z]
      exact hz3_good
  have hp_in : p.InField field := by
    rw [hp]
    exact hresult_in
  have hp_x : p.x = x3 := by rw [hp, hresult_x]
  have hp_y : p.y = y3 := by rw [hp, hresult_y]
  have hp_z : p.z = z3 := by rw [hp, hresult_z]
  refine ⟨hp_in, ?_, ?_, ?_⟩
  · rw [hp_x, hx3_eq]
    ring
  · rw [hp_y, hy3_eq]
    ring
  · rw [hp_z, hz3_eq]

/-- `ct_point_add_general` computes the standard general Jacobian addition
formula in the field's normal coordinates.  With `U1 = x1 z2²`, `U2 = x2 z1²`,
`S1 = y1 z2³`, `S2 = y2 z1³`, `H = U2 - U1` and `R = S2 - S1`, the output
represents
`(R² - H³ - 2 U1 H²,
R (U1 H² - (R² - H³ - 2 U1 H²)) - S1 H³,
z1 z2 H)`,
and its `h_zero`/`r_zero` flags report whether `H`/`R` is zero. -/
theorem ct_point_add_general_spec {lhs rhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hlhs : lhs.InField field) (hrhs : rhs.InField field) :
    let x1 := ct_mont_normal field lhs.x
    let y1 := ct_mont_normal field lhs.y
    let z1 := ct_mont_normal field lhs.z
    let x2 := ct_mont_normal field rhs.x
    let y2 := ct_mont_normal field rhs.y
    let z2 := ct_mont_normal field rhs.z
    let U1 := x1 * z2 ^ 2
    let U2 := x2 * z1 ^ 2
    let S1 := y1 * z2 ^ 3
    let S2 := y2 * z1 ^ 3
    let H := U2 - U1
    let R := S2 - S1
    let result := ct_point_add_general lhs rhs field
    let p := result.1
    let h_zero := result.2.1
    let r_zero := result.2.2
    p.InField field ∧
    h_zero = (if H = 0 then 1 else 0) ∧
    r_zero = (if R = 0 then 1 else 0) ∧
    ct_mont_normal field p.x = R ^ 2 - H ^ 3 - 2 * U1 * H ^ 2 ∧
    ct_mont_normal field p.y =
      R * (U1 * H ^ 2 - (R ^ 2 - H ^ 3 - 2 * U1 * H ^ 2)) - S1 * H ^ 3 ∧
    ct_mont_normal field p.z = z1 * z2 * H := by
  intro x1 y1 z1 x2 y2 z2 U1 U2 S1 S2 H R result p h_zero r_zero
  rcases hlhs with ⟨hlx, hly, hlz⟩
  rcases hrhs with ⟨hrx, hry, hrz⟩
  have hx1 : ct_mont_normal field lhs.x = x1 := rfl
  have hy1 : ct_mont_normal field lhs.y = y1 := rfl
  have hz1 : ct_mont_normal field lhs.z = z1 := rfl
  have hx2 : ct_mont_normal field rhs.x = x2 := rfl
  have hy2 : ct_mont_normal field rhs.y = y2 := rfl
  have hz2 : ct_mont_normal field rhs.z = z2 := rfl
  let count := field.count
  let z1z1 := ct_mont_mul lhs.z lhs.z field
  let z2z2 := ct_mont_mul rhs.z rhs.z field
  let u1s := ct_mont_mul lhs.x z2z2 field
  let u2s := ct_mont_mul rhs.x z1z1 field
  let tz2 := ct_mont_mul rhs.z z2z2 field
  let s1s := ct_mont_mul lhs.y tz2 field
  let tz1 := ct_mont_mul lhs.z z1z1 field
  let s2s := ct_mont_mul rhs.y tz1 field
  let hlimb := ct_mod_sub count u2s u1s field.modulus
  let rlimb := ct_mod_sub count s2s s1s field.modulus
  let hzero' := ct_nonzero count hlimb ^^^ 1
  let rzero' := ct_nonzero count rlimb ^^^ 1
  let hsq := ct_mont_mul hlimb hlimb field
  let hcub := ct_mont_mul hsq hlimb field
  let v := ct_mont_mul u1s hsq field
  let r2 := ct_mont_mul rlimb rlimb field
  let x3a := ct_mod_sub count r2 hcub field.modulus
  let twoV := ct_mod_add count v v field.modulus
  let x3 := ct_mod_sub count x3a twoV field.modulus
  let s1hcub := ct_mont_mul s1s hcub field
  let t4 := ct_mod_sub count v x3 field.modulus
  let t5 := ct_mont_mul rlimb t4 field
  let y3 := ct_mod_sub count t5 s1hcub field.modulus
  let z3a := ct_mont_mul lhs.z rhs.z field
  let z3 := ct_mont_mul z3a hlimb field
  let result' : ct_point :=
    { x := ct_copy count x3, y := ct_copy count y3, z := ct_copy count z3 }
  have hp : p = result' := rfl
  have hhz : h_zero = hzero' := rfl
  have hrz_eq : r_zero = rzero' := rfl
  obtain ⟨hz1z1_good, hz1z1_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hlz hlz
  have hz1z1_eq : ct_mont_normal field z1z1 = z1 ^ 2 := by
    change ct_mont_normal field (ct_mont_mul lhs.z lhs.z field) = z1 ^ 2
    rw [hz1z1_val, hz1]
    ring
  obtain ⟨hz2z2_good, hz2z2_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hrz hrz
  have hz2z2_eq : ct_mont_normal field z2z2 = z2 ^ 2 := by
    change ct_mont_normal field (ct_mont_mul rhs.z rhs.z field) = z2 ^ 2
    rw [hz2z2_val, hz2]
    ring
  obtain ⟨hu1_good, hu1_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hlx hz2z2_good
  have hu1_eq : ct_mont_normal field u1s = U1 := by
    change ct_mont_normal field (ct_mont_mul lhs.x z2z2 field) = x1 * z2 ^ 2
    rw [hu1_val, hx1, hz2z2_eq]
  obtain ⟨hu2_good, hu2_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hrx hz1z1_good
  have hu2_eq : ct_mont_normal field u2s = U2 := by
    change ct_mont_normal field (ct_mont_mul rhs.x z1z1 field) = x2 * z1 ^ 2
    rw [hu2_val, hx2, hz1z1_eq]
  obtain ⟨htz2_good, htz2_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hrz hz2z2_good
  have htz2_eq : ct_mont_normal field tz2 = z2 ^ 3 := by
    change ct_mont_normal field (ct_mont_mul rhs.z z2z2 field) = z2 ^ 3
    rw [htz2_val, hz2, hz2z2_eq]
    ring
  obtain ⟨hs1_good, hs1_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hly htz2_good
  have hs1_eq : ct_mont_normal field s1s = S1 := by
    change ct_mont_normal field (ct_mont_mul lhs.y tz2 field) = y1 * z2 ^ 3
    rw [hs1_val, hy1, htz2_eq]
  obtain ⟨htz1_good, htz1_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hlz hz1z1_good
  have htz1_eq : ct_mont_normal field tz1 = z1 ^ 3 := by
    change ct_mont_normal field (ct_mont_mul lhs.z z1z1 field) = z1 ^ 3
    rw [htz1_val, hz1, hz1z1_eq]
    ring
  obtain ⟨hs2_good, hs2_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hry htz1_good
  have hs2_eq : ct_mont_normal field s2s = S2 := by
    change ct_mont_normal field (ct_mont_mul rhs.y tz1 field) = y2 * z1 ^ 3
    rw [hs2_val, hy2, htz1_eq]
  obtain ⟨hh_good, hh_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield hu2_good hu1_good
  have hH_eq : ct_mont_normal field hlimb = H := by
    change ct_mont_normal field (ct_mod_sub count u2s u1s field.modulus) = U2 - U1
    rw [hh_val, hu2_eq, hu1_eq]
  obtain ⟨hr_good, hr_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield hs2_good hs1_good
  have hR_eq : ct_mont_normal field rlimb = R := by
    change ct_mont_normal field (ct_mod_sub count s2s s1s field.modulus) = S2 - S1
    rw [hr_val, hs2_eq, hs1_eq]
  have hzero_limb_eq : hzero' = if H = 0 then 1 else 0 := by
    have hflag : hzero' = if limbValue hlimb = 0 then 1 else 0 :=
      ct_nonzero_xor_one_eq_ite (count := count) (value := hlimb) hh_good.1 hh_good.2.1
    have hH0 : H = 0 ↔ limbValue hlimb = 0 := by
      rw [← hH_eq]
      exact ct_mont_normal_eq_zero_iff hfield hh_good
    by_cases hH : H = 0
    · have hval0 : limbValue hlimb = 0 := hH0.mp hH
      simp [hflag, hval0, hH]
    · have hvalne : limbValue hlimb ≠ 0 := fun hv => hH (hH0.mpr hv)
      simp [hflag, hvalne, hH]
  have hrzero_limb_eq : rzero' = if R = 0 then 1 else 0 := by
    have hflag : rzero' = if limbValue rlimb = 0 then 1 else 0 :=
      ct_nonzero_xor_one_eq_ite (count := count) (value := rlimb) hr_good.1 hr_good.2.1
    have hR0 : R = 0 ↔ limbValue rlimb = 0 := by
      rw [← hR_eq]
      exact ct_mont_normal_eq_zero_iff hfield hr_good
    by_cases hRz : R = 0
    · have hval0 : limbValue rlimb = 0 := hR0.mp hRz
      simp [hflag, hval0, hRz]
    · have hvalne : limbValue rlimb ≠ 0 := fun hv => hRz (hR0.mpr hv)
      simp [hflag, hvalne, hRz]
  obtain ⟨hsq_good, hsq_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hh_good hh_good
  have hsq_eq : ct_mont_normal field hsq = H ^ 2 := by
    change ct_mont_normal field (ct_mont_mul hlimb hlimb field) = H ^ 2
    rw [hsq_val, hH_eq]
    ring
  obtain ⟨hcub_good, hcub_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hsq_good hh_good
  have hcub_eq : ct_mont_normal field hcub = H ^ 3 := by
    change ct_mont_normal field (ct_mont_mul hsq hlimb field) = H ^ 3
    rw [hcub_val, hsq_eq, hH_eq]
    ring
  obtain ⟨hv_good, hv_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hu1_good hsq_good
  have hv_eq : ct_mont_normal field v = U1 * H ^ 2 := by
    change ct_mont_normal field (ct_mont_mul u1s hsq field) = U1 * H ^ 2
    rw [hv_val, hu1_eq, hsq_eq]
  obtain ⟨hr2_good, hr2_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hr_good hr_good
  have hr2_eq : ct_mont_normal field r2 = R ^ 2 := by
    change ct_mont_normal field (ct_mont_mul rlimb rlimb field) = R ^ 2
    rw [hr2_val, hR_eq]
    ring
  obtain ⟨hx3a_good, hx3a_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield hr2_good hcub_good
  have hx3a_eq : ct_mont_normal field x3a = R ^ 2 - H ^ 3 := by
    change ct_mont_normal field (ct_mod_sub count r2 hcub field.modulus) =
      R ^ 2 - H ^ 3
    rw [hx3a_val, hr2_eq, hcub_eq]
  obtain ⟨htwoV_good, htwoV_val⟩ :=
    ct_mod_add_fieldValue_normal hfield hv_good hv_good
  have htwoV_eq : ct_mont_normal field twoV = 2 * (U1 * H ^ 2) := by
    change ct_mont_normal field (ct_mod_add count v v field.modulus) =
      2 * (U1 * H ^ 2)
    rw [htwoV_val, hv_eq]
    ring
  obtain ⟨hx3_good, hx3_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield hx3a_good htwoV_good
  have hx3_eq : ct_mont_normal field x3 = R ^ 2 - H ^ 3 - 2 * U1 * H ^ 2 := by
    change ct_mont_normal field (ct_mod_sub count x3a twoV field.modulus) =
      R ^ 2 - H ^ 3 - 2 * U1 * H ^ 2
    rw [hx3_val, hx3a_eq, htwoV_eq]
    ring
  obtain ⟨hs1hcub_good, hs1hcub_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hs1_good hcub_good
  have hs1hcub_eq : ct_mont_normal field s1hcub = S1 * H ^ 3 := by
    change ct_mont_normal field (ct_mont_mul s1s hcub field) = S1 * H ^ 3
    rw [hs1hcub_val, hs1_eq, hcub_eq]
  obtain ⟨ht4_good, ht4_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield hv_good hx3_good
  have ht4_eq : ct_mont_normal field t4 =
      U1 * H ^ 2 - (R ^ 2 - H ^ 3 - 2 * U1 * H ^ 2) := by
    change ct_mont_normal field (ct_mod_sub count v x3 field.modulus) =
      U1 * H ^ 2 - (R ^ 2 - H ^ 3 - 2 * U1 * H ^ 2)
    rw [ht4_val, hv_eq, hx3_eq]
  obtain ⟨ht5_good, ht5_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hr_good ht4_good
  have ht5_eq : ct_mont_normal field t5 =
      R * (U1 * H ^ 2 - (R ^ 2 - H ^ 3 - 2 * U1 * H ^ 2)) := by
    change ct_mont_normal field (ct_mont_mul rlimb t4 field) =
      R * (U1 * H ^ 2 - (R ^ 2 - H ^ 3 - 2 * U1 * H ^ 2))
    rw [ht5_val, hR_eq, ht4_eq]
  obtain ⟨hy3_good, hy3_val⟩ :=
    ct_mod_sub_fieldValue_normal hfield ht5_good hs1hcub_good
  have hy3_eq : ct_mont_normal field y3 =
      R * (U1 * H ^ 2 - (R ^ 2 - H ^ 3 - 2 * U1 * H ^ 2)) - S1 * H ^ 3 := by
    change ct_mont_normal field (ct_mod_sub count t5 s1hcub field.modulus) =
      R * (U1 * H ^ 2 - (R ^ 2 - H ^ 3 - 2 * U1 * H ^ 2)) - S1 * H ^ 3
    rw [hy3_val, ht5_eq, hs1hcub_eq]
  obtain ⟨hz3a_good, hz3a_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hlz hrz
  have hz3a_eq : ct_mont_normal field z3a = z1 * z2 := by
    change ct_mont_normal field (ct_mont_mul lhs.z rhs.z field) = z1 * z2
    rw [hz3a_val, hz1, hz2]
  obtain ⟨hz3_good, hz3_val⟩ :=
    ct_mont_mul_fieldValue_normal hfield hz3a_good hh_good
  have hz3_eq : ct_mont_normal field z3 = z1 * z2 * H := by
    change ct_mont_normal field (ct_mont_mul z3a hlimb field) = z1 * z2 * H
    rw [hz3_val, hz3a_eq, hH_eq]
  have hx3_copy : ct_copy count x3 = x3 := by
    apply ct_copy_eq_of_length_le
    exact (hx3_good.1).le
  have hy3_copy : ct_copy count y3 = y3 := by
    apply ct_copy_eq_of_length_le
    exact (hy3_good.1).le
  have hz3_copy : ct_copy count z3 = z3 := by
    apply ct_copy_eq_of_length_le
    exact (hz3_good.1).le
  have hresult_x : result'.x = x3 := by simp [result', hx3_copy]
  have hresult_y : result'.y = y3 := by simp [result', hy3_copy]
  have hresult_z : result'.z = z3 := by simp [result', hz3_copy]
  have hresult_in : result'.InField field := by
    refine ⟨?_, ?_, ?_⟩
    · rw [hresult_x]
      exact hx3_good
    · rw [hresult_y]
      exact hy3_good
    · rw [hresult_z]
      exact hz3_good
  have hp_in : p.InField field := by
    rw [hp]
    exact hresult_in
  have hp_x : p.x = x3 := by rw [hp, hresult_x]
  have hp_y : p.y = y3 := by rw [hp, hresult_y]
  have hp_z : p.z = z3 := by rw [hp, hresult_z]
  refine ⟨hp_in, ?_, ?_, ?_, ?_, ?_⟩
  · rw [hhz, hzero_limb_eq]
  · rw [hrz_eq, hrzero_limb_eq]
  · rw [hp_x, hx3_eq]
  · rw [hp_y, hy3_eq]
  · rw [hp_z, hz3_eq]

/-- `ct_mont_pow` maps a reduced field value to a reduced field value. -/
theorem ct_mont_pow_fieldValue {base exponent : List Nat} {field : ct_mont_context}
    (hfield : field.WellFormed) (hbase : ct_field_value field base)
    (hexp_len : exponent.length = field.count) (hexp_valid : ValidLimbs exponent)
    (hexp_bits : limbValue exponent < 2 ^ field.bits) :
    ct_field_value field (ct_mont_pow base exponent field) := by
  have h := ct_mont_pow_spec (base := base) (exponent := exponent) (ctx := field)
    hfield hbase.1 hbase.2.1 hbase.2.2 hexp_len hexp_valid hexp_bits
  exact ⟨h.1, h.2.1, h.2.2.1⟩

/-- An `InField` point is well formed at `field.count`. -/
theorem ct_point_inField_wellFormed {field : ct_mont_context} {p : ct_point}
    (hp : p.InField field) : p.WellFormed field.count := by
  rcases hp with ⟨hx, hy, hz⟩
  exact ⟨hx.1, hy.1, hz.1, hx.2.1, hy.2.1, hz.2.1⟩

/-- Selecting two `InField` points with a `ct_mask_of` mask stays `InField`. -/
theorem ct_point_select_inField_of_mask_of {field : ct_mont_context} {lhs rhs : ct_point}
    (hlhs : lhs.InField field) (hrhs : rhs.InField field) (condition : Bool) :
    (ct_point_select field.count lhs rhs (ct_mask_of condition)).InField field := by
  have hsel := ct_point_select_mask_of (count := field.count)
    (ct_point_inField_wellFormed hlhs) (ct_point_inField_wellFormed hrhs) condition
  rw [hsel]
  cases condition
  · exact hlhs
  · exact hrhs

/-- Selecting two `InField` points with a `ct_bit_mask` stays `InField`. -/
theorem ct_point_select_inField_of_bit_mask {field : ct_mont_context} {lhs rhs : ct_point}
    {scalar : List Nat} {bit : Nat}
    (hlhs : lhs.InField field) (hrhs : rhs.InField field) :
    (ct_point_select field.count lhs rhs (ct_bit_mask scalar bit)).InField field := by
  unfold ct_bit_mask
  exact ct_point_select_inField_of_mask_of hlhs hrhs _

/-- The count-limb zero point is `InField`. -/
theorem ct_point_zero_inField {field : ct_mont_context} (hfield : field.WellFormed) :
    (ct_point_zero field.count).InField field := by
  have hmpos : 0 < limbValue field.modulus := by
    have := hfield.modulus_gt_two
    omega
  have hzero : ct_field_value field (ct_zero field.count) :=
    ⟨by simp [ct_zero_length], ct_zero_valid field.count,
      by simpa [ct_zero_value] using hmpos⟩
  refine ⟨?_, ?_, ?_⟩ <;> simpa [ct_point_zero] using hzero

/-- Copying the `field.count` active limbs of an `InField` point stays
`InField`. -/
theorem ct_point_copy_inField {field : ct_mont_context} {p : ct_point}
    (hp : p.InField field) :
    (ct_point_copy field.count p).InField field := by
  rcases hp with ⟨hx, hy, hz⟩
  have hx_copy : ct_copy field.count p.x = p.x :=
    ct_copy_eq_of_length_le (le_of_eq hx.1)
  have hy_copy : ct_copy field.count p.y = p.y :=
    ct_copy_eq_of_length_le (le_of_eq hy.1)
  have hz_copy : ct_copy field.count p.z = p.z :=
    ct_copy_eq_of_length_le (le_of_eq hz.1)
  refine ⟨?_, ?_, ?_⟩
  · simpa [ct_point_copy, hx_copy] using hx
  · simpa [ct_point_copy, hy_copy] using hy
  · simpa [ct_point_copy, hz_copy] using hz

/-- The point part of `ct_point_add_general` is `InField`. -/
theorem ct_point_add_general_inField {lhs rhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hlhs : lhs.InField field) (hrhs : rhs.InField field) :
    (ct_point_add_general lhs rhs field).1.InField field := by
  have h := ct_point_add_general_spec hfield hlhs hrhs
  exact h.1

/-- `ct_point_double` of an `InField` point is `InField`. -/
theorem ct_point_double_inField {point : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hpoint : point.InField field) :
    (ct_point_double point field).InField field := by
  have h := ct_point_double_spec hfield hpoint
  exact h.1

/-- `ct_point_add_complete` maps two `InField` points to an `InField` point. -/
theorem ct_point_add_complete_inField {lhs rhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hlhs : lhs.InField field) (hrhs : rhs.InField field) :
    (ct_point_add_complete lhs rhs field).InField field := by
  let count := field.count
  let generalResult := ct_point_add_general lhs rhs field
  let general := generalResult.1
  let hZero := generalResult.2.1
  let rZero := generalResult.2.2
  let doubled := ct_point_double lhs field
  let equalMask := ct_mask_of
    ((hZero &&& rZero &&& ct_nonzero count lhs.z &&& ct_nonzero count rhs.z) != 0)
  let combined := ct_point_select count general doubled equalMask
  let temporary := ct_point_select count combined rhs
    (ct_mask_of (ct_nonzero count lhs.z == 0))
  let final := ct_point_select count temporary lhs
    (ct_mask_of (ct_nonzero count rhs.z == 0))
  change final.InField field
  have hgeneral : general.InField field := by
    change (ct_point_add_general lhs rhs field).1.InField field
    exact ct_point_add_general_inField hfield hlhs hrhs
  have hdoubled : doubled.InField field := by
    change (ct_point_double lhs field).InField field
    exact ct_point_double_inField hfield hlhs
  have hcombined : combined.InField field := by
    change (ct_point_select count general doubled
      (ct_mask_of ((hZero &&& rZero &&& ct_nonzero count lhs.z &&&
        ct_nonzero count rhs.z) != 0))).InField field
    exact ct_point_select_inField_of_mask_of hgeneral hdoubled _
  have htemporary : temporary.InField field := by
    change (ct_point_select count combined rhs
      (ct_mask_of (ct_nonzero count lhs.z == 0))).InField field
    exact ct_point_select_inField_of_mask_of hcombined hrhs _
  have hfinal : final.InField field := by
    change (ct_point_select count temporary lhs
      (ct_mask_of (ct_nonzero count rhs.z == 0))).InField field
    exact ct_point_select_inField_of_mask_of htemporary hlhs _
  exact hfinal

/-- Complete selection specification of `ct_point_add_complete`.  The C++
routine computes the general Jacobian sum and the doubling of `lhs`, then
applies three limb-level selections in order:

* if `rhs.z` is zero, the result is `lhs`;
* else if `lhs.z` is zero, the result is `rhs`;
* else if the two `z` values are nonzero and `H = 0` and `R = 0` (the equal
  affine point case), the result is `ct_point_double lhs field`;
* otherwise the result is the general sum.

The field values `H` and `R` use the same `U₁`, `U₂`, `S₁`, `S₂` as
`ct_point_add_general_spec`, and `ct_mont_normal` is used only to state the
algebraic equality of the two input points.  When both `z` values are zero the
last selection wins and returns `lhs`, as in the C++ ordering. -/
theorem ct_point_add_complete_spec {lhs rhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hlhs : lhs.InField field) (hrhs : rhs.InField field) :
    let x1 := ct_mont_normal field lhs.x
    let y1 := ct_mont_normal field lhs.y
    let z1 := ct_mont_normal field lhs.z
    let x2 := ct_mont_normal field rhs.x
    let y2 := ct_mont_normal field rhs.y
    let z2 := ct_mont_normal field rhs.z
    let U1 := x1 * z2 ^ 2
    let U2 := x2 * z1 ^ 2
    let S1 := y1 * z2 ^ 3
    let S2 := y2 * z1 ^ 3
    let H := U2 - U1
    let R := S2 - S1
    let result := ct_point_add_complete lhs rhs field
    result.InField field ∧
    result = if limbValue rhs.z = 0 then lhs
             else if limbValue lhs.z = 0 then rhs
             else if H = 0 ∧ R = 0 then ct_point_double lhs field
             else (ct_point_add_general lhs rhs field).1 := by
  intro x1 y1 z1 x2 y2 z2 U1 U2 S1 S2 H R result
  let count := field.count
  let genResult := ct_point_add_general lhs rhs field
  let general := genResult.1
  let hZero := genResult.2.1
  let rZero := genResult.2.2
  let doubled := ct_point_double lhs field
  let equalMask := ct_mask_of
    ((hZero &&& rZero &&& ct_nonzero count lhs.z &&& ct_nonzero count rhs.z) != 0)
  let combined := ct_point_select count general doubled equalMask
  let temporary := ct_point_select count combined rhs
    (ct_mask_of (ct_nonzero count lhs.z == 0))
  let final := ct_point_select count temporary lhs
    (ct_mask_of (ct_nonzero count rhs.z == 0))
  have hgenSpec := ct_point_add_general_spec (lhs := lhs) (rhs := rhs) (field := field)
    hfield hlhs hrhs
  have hgeneralIn : general.InField field := hgenSpec.1
  have hhZero : hZero = (if H = 0 then 1 else 0) := hgenSpec.2.1
  have hrZero : rZero = (if R = 0 then 1 else 0) := hgenSpec.2.2.1
  have hdoubledIn : doubled.InField field := by
    change (ct_point_double lhs field).InField field
    exact ct_point_double_inField hfield hlhs
  have hcombinedIn : combined.InField field := by
    change (ct_point_select count general doubled
      (ct_mask_of ((hZero &&& rZero &&& ct_nonzero count lhs.z &&&
        ct_nonzero count rhs.z) != 0))).InField field
    exact ct_point_select_inField_of_mask_of hgeneralIn hdoubledIn _
  have htempIn : temporary.InField field := by
    change (ct_point_select count combined rhs
      (ct_mask_of (ct_nonzero count lhs.z == 0))).InField field
    exact ct_point_select_inField_of_mask_of hcombinedIn hrhs _
  have hfinalIn : final.InField field := by
    change (ct_point_select count temporary lhs
      (ct_mask_of (ct_nonzero count rhs.z == 0))).InField field
    exact ct_point_select_inField_of_mask_of htempIn hlhs _
  have hfinalSel : final = if (ct_nonzero count rhs.z == 0) then lhs else temporary := by
    change ct_point_select count temporary lhs
      (ct_mask_of (ct_nonzero count rhs.z == 0)) = _
    exact ct_point_select_mask_of (ct_point_inField_wellFormed htempIn)
      (ct_point_inField_wellFormed hlhs) _
  have htempSel : temporary =
      if (ct_nonzero count lhs.z == 0) then rhs else combined := by
    change ct_point_select count combined rhs
      (ct_mask_of (ct_nonzero count lhs.z == 0)) = _
    exact ct_point_select_mask_of (ct_point_inField_wellFormed hcombinedIn)
      (ct_point_inField_wellFormed hrhs) _
  have hcombSel : combined =
      if ((hZero &&& rZero &&& ct_nonzero count lhs.z &&& ct_nonzero count rhs.z) != 0)
      then doubled else general := by
    change ct_point_select count general doubled
      (ct_mask_of ((hZero &&& rZero &&& ct_nonzero count lhs.z &&&
        ct_nonzero count rhs.z) != 0)) = _
    exact ct_point_select_mask_of (ct_point_inField_wellFormed hgeneralIn)
      (ct_point_inField_wellFormed hdoubledIn) _
  have hlz : ct_field_value field lhs.z := hlhs.2.2
  have hrz : ct_field_value field rhs.z := hrhs.2.2
  have hrz_len : rhs.z.length = count := hrz.1
  have hrz_valid : ValidLimbs rhs.z := hrz.2.1
  have hlz_len : lhs.z.length = count := hlz.1
  have hlz_valid : ValidLimbs lhs.z := hlz.2.1
  have hNZR_zero : ct_nonzero count rhs.z = 0 ↔ limbValue rhs.z = 0 :=
    ct_nonzero_eq_zero_iff hrz_len hrz_valid
  have hNZL_zero : ct_nonzero count lhs.z = 0 ↔ limbValue lhs.z = 0 :=
    ct_nonzero_eq_zero_iff hlz_len hlz_valid
  change final.InField field ∧ final = _
  refine ⟨hfinalIn, ?_⟩
  rw [hfinalSel]
  by_cases hrz0 : limbValue rhs.z = 0
  · have hNZR : ct_nonzero count rhs.z = 0 := hNZR_zero.mpr hrz0
    have hcond : (ct_nonzero count rhs.z == 0) = true := by simp [hNZR]
    rw [hcond]
    simp [hrz0]
  · have hNZR : ct_nonzero count rhs.z = 1 := by
      have hne : ct_nonzero count rhs.z ≠ 0 := fun h => hrz0 (hNZR_zero.mp h)
      have hlt := ct_nonzero_lt_two count hrz_valid
      omega
    have hcond : (ct_nonzero count rhs.z == 0) = false := by simp [hNZR]
    rw [hcond]
    simp only [Bool.false_eq_true, ite_false]
    rw [ite_eq_right hrz0]
    rw [htempSel]
    by_cases hlz0 : limbValue lhs.z = 0
    · have hNZL : ct_nonzero count lhs.z = 0 := hNZL_zero.mpr hlz0
      have hcondL : (ct_nonzero count lhs.z == 0) = true := by simp [hNZL]
      rw [hcondL]
      simp [hlz0]
    · have hNZL : ct_nonzero count lhs.z = 1 := by
        have hne : ct_nonzero count lhs.z ≠ 0 := fun h => hlz0 (hNZL_zero.mp h)
        have hlt := ct_nonzero_lt_two count hlz_valid
        omega
      have hcondL : (ct_nonzero count lhs.z == 0) = false := by simp [hNZL]
      rw [hcondL]
      simp only [Bool.false_eq_true, ite_false]
      rw [ite_eq_right hlz0]
      rw [hcombSel]
      by_cases hH : H = 0
      · by_cases hR : R = 0
        · have hz1 : hZero = 1 := by rw [hhZero]; simp [hH]
          have hr1 : rZero = 1 := by rw [hrZero]; simp [hR]
          simp [hz1, hr1, hNZL, hNZR, hH, hR]
          rfl
        · have hz1 : hZero = 1 := by rw [hhZero]; simp [hH]
          have hr0 : rZero = 0 := by rw [hrZero]; simp [hR]
          simp [hz1, hr0, hNZL, hNZR, hH, hR]
          rfl
      · by_cases hR : R = 0
        · have hz0 : hZero = 0 := by rw [hhZero]; simp [hH]
          have hr1 : rZero = 1 := by rw [hrZero]; simp [hR]
          simp [hz0, hr1, hNZL, hNZR, hH, hR]
          rfl
        · have hz0 : hZero = 0 := by rw [hhZero]; simp [hH]
          have hr0 : rZero = 0 := by rw [hrZero]; simp [hR]
          simp [hz0, hr0, hNZL, hNZR, hH, hR]
          rfl

/-- One scalar-multiplication ladder step maps two `InField` points to two
`InField` points. -/
theorem ct_point_scalar_mul_step_inField {bit : Nat} {scalar : List Nat}
    {field : ct_mont_context} {accumulator candidate : ct_point}
    (hfield : field.WellFormed) (hacc : accumulator.InField field)
    (hcand : candidate.InField field) :
    (ct_point_scalar_mul_step bit scalar field accumulator candidate).1.InField field ∧
    (ct_point_scalar_mul_step bit scalar field accumulator candidate).2.InField field := by
  let doubled0 := ct_point_double accumulator field
  let doubled1 := ct_point_double candidate field
  let sum := ct_point_add_complete accumulator candidate field
  let mask := ct_bit_mask scalar bit
  let selected0 := ct_point_select field.count doubled0 sum mask
  let selected1 := ct_point_select field.count sum doubled1 mask
  change selected0.InField field ∧ selected1.InField field
  have hdoubled0 : doubled0.InField field := by
    change (ct_point_double accumulator field).InField field
    exact ct_point_double_inField hfield hacc
  have hdoubled1 : doubled1.InField field := by
    change (ct_point_double candidate field).InField field
    exact ct_point_double_inField hfield hcand
  have hsum : sum.InField field := by
    change (ct_point_add_complete accumulator candidate field).InField field
    exact ct_point_add_complete_inField hfield hacc hcand
  have hselected0 : selected0.InField field := by
    change (ct_point_select field.count doubled0 sum
      (ct_bit_mask scalar bit)).InField field
    exact ct_point_select_inField_of_bit_mask hdoubled0 hsum
  have hselected1 : selected1.InField field := by
    change (ct_point_select field.count sum doubled1
      (ct_bit_mask scalar bit)).InField field
    exact ct_point_select_inField_of_bit_mask hsum hdoubled1
  exact ⟨hselected0, hselected1⟩

/-- Every iteration of the scalar-multiplication loop preserves `InField` for
the accumulator. -/
theorem ct_point_scalar_mul_loop_inField {scalar : List Nat} {field : ct_mont_context}
    (hfield : field.WellFormed) :
    ∀ (bits : Nat) (accumulator candidate : ct_point),
      accumulator.InField field → candidate.InField field →
      (ct_point_scalar_mul_loop scalar field bits accumulator candidate).InField field := by
  intro bits
  induction bits with
  | zero =>
      intro accumulator candidate hacc _hcand
      simpa [ct_point_scalar_mul_loop] using hacc
  | succ bit ih =>
      intro accumulator candidate hacc hcand
      have hstep := ct_point_scalar_mul_step_inField (bit := bit) (scalar := scalar)
        (field := field) hfield hacc hcand
      have hrec := ih (ct_point_scalar_mul_step bit scalar field accumulator candidate).1
        (ct_point_scalar_mul_step bit scalar field accumulator candidate).2 hstep.1 hstep.2
      simpa [ct_point_scalar_mul_loop] using hrec

/-- `ct_point_scalar_mul` of an `InField` base produces an `InField` point. -/
theorem ct_point_scalar_mul_inField {scalar : List Nat} {base : ct_point} {bits : Nat}
    {field : ct_mont_context} (hfield : field.WellFormed) (hbase : base.InField field) :
    (ct_point_scalar_mul scalar base bits field).InField field := by
  have hloop := ct_point_scalar_mul_loop_inField (scalar := scalar) (field := field)
    hfield bits (ct_point_zero field.count) (ct_point_copy field.count base)
    (ct_point_zero_inField hfield) (ct_point_copy_inField hbase)
  change (ct_point_scalar_mul_loop scalar field bits (ct_point_zero field.count)
    (ct_point_copy field.count base)).InField field
  exact hloop

/-- The two affine outputs of `ct_point_to_affine` are reduced field values. -/
theorem ct_point_to_affine_fieldValue {point : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hpoint : point.InField field) :
    ct_field_value field (ct_point_to_affine point field).1 ∧
    ct_field_value field (ct_point_to_affine point field).2 := by
  rcases hpoint with ⟨hx, hy, hz⟩
  let count := field.count
  let zInv := ct_mont_pow point.z field.minus_two field
  let zInv2 := ct_mont_mul zInv zInv field
  let xMont := ct_mont_mul point.x zInv2 field
  let zInv3 := ct_mont_mul zInv2 zInv field
  let yMont := ct_mont_mul point.y zInv3 field
  let one := montOne count
  let xFinal := ct_mont_mul xMont one field
  let yFinal := ct_mont_mul yMont one field
  change ct_field_value field xFinal ∧ ct_field_value field yFinal
  have hzInv : ct_field_value field zInv := by
    change ct_field_value field (ct_mont_pow point.z field.minus_two field)
    exact ct_mont_pow_fieldValue hfield hz hfield.minus_two_length
      hfield.minus_two_valid hfield.bits_covers_minus_two
  have hzInv2 : ct_field_value field zInv2 := by
    change ct_field_value field (ct_mont_mul zInv zInv field)
    exact (ct_mont_mul_fieldValue_normal hfield hzInv hzInv).1
  have hxMont : ct_field_value field xMont := by
    change ct_field_value field (ct_mont_mul point.x zInv2 field)
    exact (ct_mont_mul_fieldValue_normal hfield hx hzInv2).1
  have hzInv3 : ct_field_value field zInv3 := by
    change ct_field_value field (ct_mont_mul zInv2 zInv field)
    exact (ct_mont_mul_fieldValue_normal hfield hzInv2 hzInv).1
  have hyMont : ct_field_value field yMont := by
    change ct_field_value field (ct_mont_mul point.y zInv3 field)
    exact (ct_mont_mul_fieldValue_normal hfield hy hzInv3).1
  have hone : ct_field_value field one := by
    change ct_field_value field (montOne count)
    refine ⟨?_, ?_, ?_⟩
    · exact montOne_length hfield.count_pos
    · exact montOne_valid count
    · rw [montOne_value]
      have := hfield.modulus_gt_two
      omega
  have hxFinal : ct_field_value field xFinal := by
    change ct_field_value field (ct_mont_mul xMont one field)
    exact (ct_mont_mul_fieldValue_normal hfield hxMont hone).1
  have hyFinal : ct_field_value field yFinal := by
    change ct_field_value field (ct_mont_mul yMont one field)
    exact (ct_mont_mul_fieldValue_normal hfield hyMont hone).1
  exact ⟨hxFinal, hyFinal⟩

/-- In `ZMod m` for prime `m > 2`, the public Fermat exponent `m - 2` computes
the multiplicative inverse, including at zero where both sides are zero. -/
private theorem zmod_pow_card_sub_two_eq_inv {m : Nat} [Fact (Nat.Prime m)]
    (hm : 2 < m) (a : ZMod m) : a ^ (m - 2) = a⁻¹ := by
  by_cases ha : a = 0
  · subst ha
    rw [zero_pow (by omega), inv_zero]
  · have h1 : a ^ (m - 1) = 1 := ZMod.pow_card_sub_one_eq_one ha
    have hpow : a ^ (m - 1) = a ^ (m - 2) * a := by
      rw [show m - 1 = m - 2 + 1 by omega, pow_succ]
    rw [hpow] at h1
    have hcomm : a * a ^ (m - 2) = 1 := by rw [mul_comm]; exact h1
    exact (inv_eq_of_mul_eq_one_right hcomm).symm

/-- Squaring commutes with the public Fermat exponent: `a^(2(m-2)) = (a²)⁻¹`. -/
private theorem zmod_pow_two_mul_card_sub_two_eq_inv_sq {m : Nat} [Fact (Nat.Prime m)]
    (hm : 2 < m) (a : ZMod m) : a ^ (2 * (m - 2)) = (a ^ 2)⁻¹ := by
  rw [pow_mul a 2 (m - 2)]
  exact zmod_pow_card_sub_two_eq_inv hm (a ^ 2)

/-- Cubing commutes with the public Fermat exponent: `a^(3(m-2)) = (a³)⁻¹`. -/
private theorem zmod_pow_three_mul_card_sub_two_eq_inv_cube {m : Nat} [Fact (Nat.Prime m)]
    (hm : 2 < m) (a : ZMod m) : a ^ (3 * (m - 2)) = (a ^ 3)⁻¹ := by
  rw [pow_mul a 3 (m - 2)]
  exact zmod_pow_card_sub_two_eq_inv hm (a ^ 3)

/-- The raw value of a limb list is its normal value multiplied by `R`. -/
private theorem ct_mont_normal_mul_R {field : ct_mont_context} {value : List Nat}
    (hfield : field.WellFormed) :
    (limbValue value : ZMod (limbValue field.modulus)) =
      ct_mont_normal field value *
        ((limbBase ^ field.count : Nat) : ZMod (limbValue field.modulus)) := by
  let m := limbValue field.modulus
  let R : ZMod m := ((limbBase ^ field.count : Nat) : ZMod m)
  have : Fact (Nat.Prime m) := ⟨hfield.modulus_prime⟩
  have hRne : R ≠ 0 := montR_ne_zero hfield
  unfold ct_mont_normal
  rw [mul_assoc, inv_mul_cancel₀ hRne, mul_one]

/-- Raising a Montgomery field value to the public `minus_two` exponent computes
the normal-coordinate inverse of its normal value. -/
private theorem ct_mont_pow_minus_two_normal {field : ct_mont_context} {base : List Nat}
    (hfield : field.WellFormed) (hbase : ct_field_value field base) :
    ct_mont_normal field (ct_mont_pow base field.minus_two field) =
      (ct_mont_normal field base) ^ (limbValue field.modulus - 2) := by
  let m := limbValue field.modulus
  let R : ZMod m := ((limbBase ^ field.count : Nat) : ZMod m)
  have : Fact (Nat.Prime m) := ⟨hfield.modulus_prime⟩
  have hRne : R ≠ 0 := montR_ne_zero hfield
  have h := ct_mont_pow_spec (base := base) (exponent := field.minus_two) (ctx := field)
    hfield hbase.1 hbase.2.1 hbase.2.2 hfield.minus_two_length hfield.minus_two_valid
    hfield.bits_covers_minus_two
  obtain ⟨_, _, _, hzmod⟩ := h
  rw [hfield.minus_two_value] at hzmod
  unfold ct_mont_normal
  rw [hzmod]
  rw [mul_assoc, mul_inv_cancel₀ hRne, mul_one]

/-- Complete value specification of `ct_point_to_affine`.  Both outputs are
reduced field values.  As elements of `ZMod (limbValue field.modulus)`, their
raw (normal-form) values are the input's normal-coordinate `x` and `y` divided
by the normal-coordinate `z²` and `z³`; the division is written with `⁻¹` so
that no field instance is needed in the statement.  The statement is
unconditional: when `z = 0` the right-hand sides are zero, which is also the
value produced by the C++ routine.  For nonzero `z` the right-hand sides are
exactly the affine coordinates `x/z²` and `y/z³`. -/
theorem ct_point_to_affine_spec {point : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hpoint : point.InField field) :
    let out := ct_point_to_affine point field
    ct_field_value field out.1 ∧
    ct_field_value field out.2 ∧
    (limbValue out.1 : ZMod (limbValue field.modulus)) =
      ct_mont_normal field point.x * ((ct_mont_normal field point.z) ^ 2)⁻¹ ∧
    (limbValue out.2 : ZMod (limbValue field.modulus)) =
      ct_mont_normal field point.y * ((ct_mont_normal field point.z) ^ 3)⁻¹ := by
  intro out
  rcases hpoint with ⟨hpx, hpy, hpz⟩
  let count := field.count
  let zInv := ct_mont_pow point.z field.minus_two field
  let zInv2 := ct_mont_mul zInv zInv field
  let xMont := ct_mont_mul point.x zInv2 field
  let zInv3 := ct_mont_mul zInv2 zInv field
  let yMont := ct_mont_mul point.y zInv3 field
  let one := montOne count
  let xFinal := ct_mont_mul xMont one field
  let yFinal := ct_mont_mul yMont one field
  let m := limbValue field.modulus
  let R : ZMod m := ((limbBase ^ field.count : Nat) : ZMod m)
  have : Fact (Nat.Prime m) := ⟨hfield.modulus_prime⟩
  have hmgt : 2 < m := hfield.modulus_gt_two
  have hRne : R ≠ 0 := montR_ne_zero hfield
  have houtField := ct_point_to_affine_fieldValue hfield ⟨hpx, hpy, hpz⟩
  obtain ⟨hxval, hyval⟩ := houtField
  have hzInvGood : ct_field_value field zInv := by
    change ct_field_value field (ct_mont_pow point.z field.minus_two field)
    exact ct_mont_pow_fieldValue hfield hpz hfield.minus_two_length
      hfield.minus_two_valid hfield.bits_covers_minus_two
  have hzInvNormal : ct_mont_normal field zInv = (ct_mont_normal field point.z) ^ (m - 2) :=
    ct_mont_pow_minus_two_normal hfield hpz
  have hzInv2Good : ct_field_value field zInv2 := by
    change ct_field_value field (ct_mont_mul zInv zInv field)
    exact (ct_mont_mul_fieldValue_normal hfield hzInvGood hzInvGood).1
  have hzInv2Normal : ct_mont_normal field zInv2 =
      (ct_mont_normal field point.z) ^ (2 * (m - 2)) := by
    have h := (ct_mont_mul_fieldValue_normal hfield hzInvGood hzInvGood).2
    change ct_mont_normal field (ct_mont_mul zInv zInv field) =
      ct_mont_normal field zInv * ct_mont_normal field zInv at h
    rw [h, hzInvNormal, ← pow_add, two_mul]
  have hzInv3Good : ct_field_value field zInv3 := by
    change ct_field_value field (ct_mont_mul zInv2 zInv field)
    exact (ct_mont_mul_fieldValue_normal hfield hzInv2Good hzInvGood).1
  have hzInv3Normal : ct_mont_normal field zInv3 =
      (ct_mont_normal field point.z) ^ (3 * (m - 2)) := by
    have h := (ct_mont_mul_fieldValue_normal hfield hzInv2Good hzInvGood).2
    change ct_mont_normal field (ct_mont_mul zInv2 zInv field) =
      ct_mont_normal field zInv2 * ct_mont_normal field zInv at h
    rw [h, hzInv2Normal, hzInvNormal, ← pow_add]
    congr 1
    omega
  have hxMontGood : ct_field_value field xMont := by
    change ct_field_value field (ct_mont_mul point.x zInv2 field)
    exact (ct_mont_mul_fieldValue_normal hfield hpx hzInv2Good).1
  have hxMontNormal : ct_mont_normal field xMont =
      ct_mont_normal field point.x * (ct_mont_normal field point.z) ^ (2 * (m - 2)) := by
    have h := (ct_mont_mul_fieldValue_normal hfield hpx hzInv2Good).2
    change ct_mont_normal field (ct_mont_mul point.x zInv2 field) =
      ct_mont_normal field point.x * ct_mont_normal field zInv2 at h
    rw [h, hzInv2Normal]
  have hyMontGood : ct_field_value field yMont := by
    change ct_field_value field (ct_mont_mul point.y zInv3 field)
    exact (ct_mont_mul_fieldValue_normal hfield hpy hzInv3Good).1
  have hyMontNormal : ct_mont_normal field yMont =
      ct_mont_normal field point.y * (ct_mont_normal field point.z) ^ (3 * (m - 2)) := by
    have h := (ct_mont_mul_fieldValue_normal hfield hpy hzInv3Good).2
    change ct_mont_normal field (ct_mont_mul point.y zInv3 field) =
      ct_mont_normal field point.y * ct_mont_normal field zInv3 at h
    rw [h, hzInv3Normal]
  have honeGood : ct_field_value field one := by
    change ct_field_value field (montOne count)
    refine ⟨?_, ?_, ?_⟩
    · exact montOne_length hfield.count_pos
    · exact montOne_valid count
    · rw [montOne_value]
      omega
  have honeNormal : ct_mont_normal field one = R⁻¹ := by
    change ct_mont_normal field (montOne count) = R⁻¹
    unfold ct_mont_normal
    rw [montOne_value]
    simp only [Nat.cast_one, one_mul]
    rfl
  have hxFinalGood : ct_field_value field xFinal := by
    change ct_field_value field (ct_mont_mul xMont one field)
    exact (ct_mont_mul_fieldValue_normal hfield hxMontGood honeGood).1
  have hxFinalNormal : ct_mont_normal field xFinal =
      ct_mont_normal field point.x * (ct_mont_normal field point.z) ^ (2 * (m - 2)) * R⁻¹ := by
    have h := (ct_mont_mul_fieldValue_normal hfield hxMontGood honeGood).2
    change ct_mont_normal field (ct_mont_mul xMont one field) =
      ct_mont_normal field xMont * ct_mont_normal field one at h
    rw [h, hxMontNormal, honeNormal]
  have hyFinalGood : ct_field_value field yFinal := by
    change ct_field_value field (ct_mont_mul yMont one field)
    exact (ct_mont_mul_fieldValue_normal hfield hyMontGood honeGood).1
  have hyFinalNormal : ct_mont_normal field yFinal =
      ct_mont_normal field point.y * (ct_mont_normal field point.z) ^ (3 * (m - 2)) * R⁻¹ := by
    have h := (ct_mont_mul_fieldValue_normal hfield hyMontGood honeGood).2
    change ct_mont_normal field (ct_mont_mul yMont one field) =
      ct_mont_normal field yMont * ct_mont_normal field one at h
    rw [h, hyMontNormal, honeNormal]
  have hxRaw : (limbValue xFinal : ZMod m) =
      ct_mont_normal field point.x * (ct_mont_normal field point.z) ^ (2 * (m - 2)) := by
    rw [ct_mont_normal_mul_R hfield]
    rw [hxFinalNormal, mul_assoc, inv_mul_cancel₀ hRne, mul_one]
  have hyRaw : (limbValue yFinal : ZMod m) =
      ct_mont_normal field point.y * (ct_mont_normal field point.z) ^ (3 * (m - 2)) := by
    rw [ct_mont_normal_mul_R hfield]
    rw [hyFinalNormal, mul_assoc, inv_mul_cancel₀ hRne, mul_one]
  have hpow2 := zmod_pow_two_mul_card_sub_two_eq_inv_sq hmgt
    (ct_mont_normal field point.z)
  have hpow3 := zmod_pow_three_mul_card_sub_two_eq_inv_cube hmgt
    (ct_mont_normal field point.z)
  refine ⟨?_, ?_, ?_, ?_⟩
  · change ct_field_value field (ct_point_to_affine point field).1
    exact hxval
  · change ct_field_value field (ct_point_to_affine point field).2
    exact hyval
  · show (limbValue xFinal : ZMod (limbValue field.modulus)) =
      ct_mont_normal field point.x * ((ct_mont_normal field point.z) ^ 2)⁻¹
    rw [← hpow2]
    exact hxRaw
  · show (limbValue yFinal : ZMod (limbValue field.modulus)) =
      ct_mont_normal field point.y * ((ct_mont_normal field point.z) ^ 3)⁻¹
    rw [← hpow3]
    exact hyRaw

/-! ## Affine conversion round trip

The results below connect `ct_point_from_affine` and `ct_point_to_affine`.
They are value-level statements for a `ct_mont_context.WellFormed` context and
reduced (`ct_field_value`) inputs; they do not prove the curve group law. -/

/-- `limbValue` is injective on valid limb lists of the same length. -/
private theorem ct_limbValue_eq_of_length_eq {xs ys : List Nat}
    (hxs : ValidLimbs xs) (hys : ValidLimbs ys)
    (hlen : xs.length = ys.length) (hval : limbValue xs = limbValue ys) : xs = ys := by
  apply List.ext_getElem hlen
  intro i hix hiy
  have hgd : ∀ (l : List Nat) (hl : i < l.length), l.getD i 0 = l[i] := by
    intro l hl
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hl]
    rfl
  rw [← hgd xs hix, ← hgd ys hiy, ← limbValue_digit hxs i, ← limbValue_digit hys i, hval]

/-- Affine round trip: for reduced affine coordinates, converting to Jacobian
Montgomery form with `ct_point_from_affine` and back with
`ct_point_to_affine` returns exactly the input limb lists.  In the C++ model
`ct_point_from_affine` writes `field.count` limbs per coordinate and sets
`z = ct_copy field.count field.one_mont`, while `ct_point_to_affine` writes
`field.count` limbs for each affine coordinate; this theorem recovers those
written lists.  The `x`/`y` arguments must have `field.count` valid limbs below
the modulus, and the context must be `ct_mont_context.WellFormed`. -/
theorem ct_point_to_affine_from_affine {x y : List Nat} {field : ct_mont_context}
    (hfield : field.WellFormed)
    (hx_len : x.length = field.count) (hy_len : y.length = field.count)
    (hx_valid : ValidLimbs x) (hy_valid : ValidLimbs y)
    (hx_lt : limbValue x < limbValue field.modulus)
    (hy_lt : limbValue y < limbValue field.modulus) :
    ct_point_to_affine (ct_point_from_affine x y field) field = (x, y) := by
  let p := ct_point_from_affine x y field
  let m := limbValue field.modulus
  let R : ZMod m := ((limbBase ^ field.count : Nat) : ZMod m)
  have : Fact (Nat.Prime m) := ⟨hfield.modulus_prime⟩
  have hRne : R ≠ 0 := by
    simpa [R, m] using montR_ne_zero hfield
  have hfrom := ct_point_from_affine_spec (x := x) (y := y) (field := field)
    hfield hx_len hy_len hx_valid hy_valid hx_lt hy_lt
  obtain ⟨hwell, hpxlt, hpylt, hpzlt, _hpzval, hpxrel, hpyrel⟩ := hfrom
  have hp_in : p.InField field := by
    rcases hwell with ⟨hxl, hyl, hzl, hvx, hvy, hvz⟩
    exact ⟨⟨hxl, hvx, hpxlt⟩, ⟨hyl, hvy, hpylt⟩, ⟨hzl, hvz, hpzlt⟩⟩
  have hpz_eq : p.z = field.one_mont := by
    change ct_copy field.count field.one_mont = field.one_mont
    exact ct_copy_eq_of_length_le (le_of_eq hfield.one_mont_length)
  have hnx : ct_mont_normal field p.x = (limbValue x : ZMod m) := by
    unfold ct_mont_normal
    rw [hpxrel, mul_assoc, mul_inv_cancel₀ hRne, mul_one]
  have hny : ct_mont_normal field p.y = (limbValue y : ZMod m) := by
    unfold ct_mont_normal
    rw [hpyrel, mul_assoc, mul_inv_cancel₀ hRne, mul_one]
  have hnz : ct_mont_normal field p.z = 1 := by
    unfold ct_mont_normal
    rw [hpz_eq, hfield.one_mont_value, ZMod.natCast_mod]
    simpa [R] using mul_inv_cancel₀ hRne
  have hto := ct_point_to_affine_spec (point := p) (field := field) hfield hp_in
  obtain ⟨hout1, hout2, hout1raw, hout2raw⟩ := hto
  have hout1raw' : (limbValue (ct_point_to_affine p field).1 : ZMod m) =
      (limbValue x : ZMod m) := by
    rw [hout1raw, hnx, hnz]
    simp
  have hout2raw' : (limbValue (ct_point_to_affine p field).2 : ZMod m) =
      (limbValue y : ZMod m) := by
    rw [hout2raw, hny, hnz]
    simp
  have hout1nat : limbValue (ct_point_to_affine p field).1 = limbValue x := by
    have hmod := (ZMod.natCast_eq_natCast_iff' _ _ m).mp hout1raw'
    rw [Nat.mod_eq_of_lt hout1.2.2, Nat.mod_eq_of_lt hx_lt] at hmod
    exact hmod
  have hout2nat : limbValue (ct_point_to_affine p field).2 = limbValue y := by
    have hmod := (ZMod.natCast_eq_natCast_iff' _ _ m).mp hout2raw'
    rw [Nat.mod_eq_of_lt hout2.2.2, Nat.mod_eq_of_lt hy_lt] at hmod
    exact hmod
  have hout1eq : (ct_point_to_affine p field).1 = x :=
    ct_limbValue_eq_of_length_eq hout1.2.1 hx_valid
      (by rw [hout1.1, hx_len]) hout1nat
  have hout2eq : (ct_point_to_affine p field).2 = y :=
    ct_limbValue_eq_of_length_eq hout2.2.1 hy_valid
      (by rw [hout2.1, hy_len]) hout2nat
  change ct_point_to_affine p field = (x, y)
  exact Prod.ext hout1eq hout2eq

/-- Normal-coordinate values produced by `ct_point_from_affine`: the output is
`InField`, its stored `x`/`y` have the affine input values as normal
coordinates, and its `z` has normal value one. -/
private theorem ct_point_from_affine_normal {ox oy : List Nat} {field : ct_mont_context}
    (hfield : field.WellFormed)
    (hox : ct_field_value field ox) (hoy : ct_field_value field oy) :
    let q := ct_point_from_affine ox oy field
    q.InField field ∧
    ct_mont_normal field q.x = (limbValue ox : ZMod (limbValue field.modulus)) ∧
    ct_mont_normal field q.y = (limbValue oy : ZMod (limbValue field.modulus)) ∧
    ct_mont_normal field q.z = 1 := by
  intro q
  let m := limbValue field.modulus
  let R : ZMod m := ((limbBase ^ field.count : Nat) : ZMod m)
  have : Fact (Nat.Prime m) := ⟨hfield.modulus_prime⟩
  have hRne : R ≠ 0 := by
    simpa [R, m] using montR_ne_zero hfield
  have hspec := ct_point_from_affine_spec (x := ox) (y := oy) (field := field)
    hfield hox.1 hoy.1 hox.2.1 hoy.2.1 hox.2.2 hoy.2.2
  obtain ⟨hwell, hqxlt, hqylt, hqzlt, _hqzval, hqxrel, hqyrel⟩ := hspec
  have hq_in : q.InField field := by
    rcases hwell with ⟨hxl, hyl, hzl, hvx, hvy, hvz⟩
    exact ⟨⟨hxl, hvx, hqxlt⟩, ⟨hyl, hvy, hqylt⟩, ⟨hzl, hvz, hqzlt⟩⟩
  have hqz_eq : q.z = field.one_mont := by
    change ct_copy field.count field.one_mont = field.one_mont
    exact ct_copy_eq_of_length_le (le_of_eq hfield.one_mont_length)
  have hnx : ct_mont_normal field q.x = (limbValue ox : ZMod m) := by
    unfold ct_mont_normal
    rw [hqxrel, mul_assoc, mul_inv_cancel₀ hRne, mul_one]
  have hny : ct_mont_normal field q.y = (limbValue oy : ZMod m) := by
    unfold ct_mont_normal
    rw [hqyrel, mul_assoc, mul_inv_cancel₀ hRne, mul_one]
  have hnz : ct_mont_normal field q.z = 1 := by
    unfold ct_mont_normal
    rw [hqz_eq, hfield.one_mont_value, ZMod.natCast_mod]
    simpa [R] using mul_inv_cancel₀ hRne
  exact ⟨hq_in, hnx, hny, hnz⟩

/-- `ct_point_to_affine` depends only on the projective class.  Two `InField`
points whose normal-coordinate affine fractions `x/z²` and `y/z³` agree in
`ZMod (limbValue field.modulus)` produce exactly the same affine limb pair.
This is the value-level form of "to_affine respects projective equivalence";
it does not assert the elliptic-curve group law. -/
theorem ct_point_to_affine_eq_of_projective {p q : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hp : p.InField field) (hq : q.InField field)
    (hx : ct_mont_normal field p.x * ((ct_mont_normal field p.z) ^ 2)⁻¹ =
      ct_mont_normal field q.x * ((ct_mont_normal field q.z) ^ 2)⁻¹)
    (hy : ct_mont_normal field p.y * ((ct_mont_normal field p.z) ^ 3)⁻¹ =
      ct_mont_normal field q.y * ((ct_mont_normal field q.z) ^ 3)⁻¹) :
    ct_point_to_affine p field = ct_point_to_affine q field := by
  let m := limbValue field.modulus
  have hpv := ct_point_to_affine_spec (point := p) (field := field) hfield hp
  have hqv := ct_point_to_affine_spec (point := q) (field := field) hfield hq
  obtain ⟨hp1, hp2, hpx, hpy⟩ := hpv
  obtain ⟨hq1, hq2, hqx, hqy⟩ := hqv
  have hxval : (limbValue (ct_point_to_affine p field).1 : ZMod m) =
      (limbValue (ct_point_to_affine q field).1 : ZMod m) := by
    rw [hpx, hqx]
    exact hx
  have hyval : (limbValue (ct_point_to_affine p field).2 : ZMod m) =
      (limbValue (ct_point_to_affine q field).2 : ZMod m) := by
    rw [hpy, hqy]
    exact hy
  have hxnat : limbValue (ct_point_to_affine p field).1 =
      limbValue (ct_point_to_affine q field).1 := by
    have hmod := (ZMod.natCast_eq_natCast_iff' _ _ m).mp hxval
    rw [Nat.mod_eq_of_lt hp1.2.2, Nat.mod_eq_of_lt hq1.2.2] at hmod
    exact hmod
  have hynat : limbValue (ct_point_to_affine p field).2 =
      limbValue (ct_point_to_affine q field).2 := by
    have hmod := (ZMod.natCast_eq_natCast_iff' _ _ m).mp hyval
    rw [Nat.mod_eq_of_lt hp2.2.2, Nat.mod_eq_of_lt hq2.2.2] at hmod
    exact hmod
  have hxeq : (ct_point_to_affine p field).1 = (ct_point_to_affine q field).1 :=
    ct_limbValue_eq_of_length_eq hp1.2.1 hq1.2.1 (by rw [hp1.1, hq1.1]) hxnat
  have hyeq : (ct_point_to_affine p field).2 = (ct_point_to_affine q field).2 :=
    ct_limbValue_eq_of_length_eq hp2.2.1 hq2.2.1 (by rw [hp2.1, hq2.1]) hynat
  exact Prod.ext hxeq hyeq

/-- Converting an `InField` point to affine and back with
`ct_point_from_affine` yields an `InField` point in the same projective class:
the normalized point has `z = one_mont` and the same normal-coordinate
`x/z²` and `y/z³` values as the input. -/
theorem ct_point_from_affine_to_affine_projective {p : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hp : p.InField field) :
    let out := ct_point_to_affine p field
    let q := ct_point_from_affine out.1 out.2 field
    q.InField field ∧
    ct_mont_normal field q.x * ((ct_mont_normal field q.z) ^ 2)⁻¹ =
      ct_mont_normal field p.x * ((ct_mont_normal field p.z) ^ 2)⁻¹ ∧
    ct_mont_normal field q.y * ((ct_mont_normal field q.z) ^ 3)⁻¹ =
      ct_mont_normal field p.y * ((ct_mont_normal field p.z) ^ 3)⁻¹ := by
  intro out q
  let m := limbValue field.modulus
  have hpv := ct_point_to_affine_spec (point := p) (field := field) hfield hp
  obtain ⟨hout1, hout2, hpx, hpy⟩ := hpv
  have hqnorm := ct_point_from_affine_normal (ox := out.1) (oy := out.2) (field := field)
    hfield hout1 hout2
  obtain ⟨hq_in, hqnx, hqny, hqnz⟩ := hqnorm
  refine ⟨?_, ?_, ?_⟩
  · exact hq_in
  · calc
      ct_mont_normal field q.x * ((ct_mont_normal field q.z) ^ 2)⁻¹
          = (limbValue out.1 : ZMod m) * ((1 : ZMod m) ^ 2)⁻¹ := by
              rw [hqnx, hqnz]
      _ = (limbValue out.1 : ZMod m) := by simp
      _ = ct_mont_normal field p.x * ((ct_mont_normal field p.z) ^ 2)⁻¹ := hpx
  · calc
      ct_mont_normal field q.y * ((ct_mont_normal field q.z) ^ 3)⁻¹
          = (limbValue out.2 : ZMod m) * ((1 : ZMod m) ^ 3)⁻¹ := by
              rw [hqny, hqnz]
      _ = (limbValue out.2 : ZMod m) := by simp
      _ = ct_mont_normal field p.y * ((ct_mont_normal field p.z) ^ 3)⁻¹ := hpy

/-! ## First scalar-multiplication properties

The lemmas below record only the initial, value-level structure of
`ct_point_scalar_mul`: the `bits = 0` result, the recursive expansion of the
loop, and how one ladder step selects its pair from the scalar bit.  They do
not establish the elliptic-curve scalar-multiplication group law. -/

/-- With no bits processed, `ct_point_scalar_mul` returns the count-limb zero
prefix `ct_point_zero field.count` (the active-prefix view of the zeroed
`ct_point_identity`). -/
@[simp] theorem ct_point_scalar_mul_zero_bits (scalar : List Nat) (base : ct_point)
    (field : ct_mont_context) :
    ct_point_scalar_mul scalar base 0 field = ct_point_zero field.count := rfl

/-- Recursive expansion of `ct_point_scalar_mul_loop` at `bit + 1`: process
bit `bit` with `ct_point_scalar_mul_step`, then continue with `bit` bits. -/
theorem ct_point_scalar_mul_loop_succ (bit : Nat) (scalar : List Nat)
    (field : ct_mont_context) (accumulator candidate : ct_point) :
    ct_point_scalar_mul_loop scalar field (bit + 1) accumulator candidate =
      let step := ct_point_scalar_mul_step bit scalar field accumulator candidate
      ct_point_scalar_mul_loop scalar field bit step.1 step.2 := rfl

/-- Point selection with a scalar bit mask follows the scalar bit: a `true`
bit selects the right point and a `false` bit selects the left point. -/
theorem ct_point_select_of_bit_mask {count : Nat} {lhs rhs : ct_point}
    (hl : lhs.WellFormed count) (hr : rhs.WellFormed count)
    {scalar : List Nat} (hscalar : ValidLimbs scalar) (bit : Nat) :
    ct_point_select count lhs rhs (ct_bit_mask scalar bit) =
      if Nat.testBit (limbValue scalar) bit then rhs else lhs := by
  rw [ct_bit_mask_eq hscalar]
  exact ct_point_select_mask_of hl hr (Nat.testBit (limbValue scalar) bit)

/-- One ladder step in bit-selection form: bit `0` keeps the pair
`(2·accumulator, accumulator + candidate)` and bit `1` keeps
`(accumulator + candidate, 2·candidate)`. -/
theorem ct_point_scalar_mul_step_eq_ite {bit : Nat} {scalar : List Nat}
    {field : ct_mont_context} {accumulator candidate : ct_point}
    (hfield : field.WellFormed) (hacc : accumulator.InField field)
    (hcand : candidate.InField field) (hscalar : ValidLimbs scalar) :
    ct_point_scalar_mul_step bit scalar field accumulator candidate =
      if Nat.testBit (limbValue scalar) bit then
        (ct_point_add_complete accumulator candidate field,
         ct_point_double candidate field)
      else
        (ct_point_double accumulator field,
         ct_point_add_complete accumulator candidate field) := by
  dsimp only [ct_point_scalar_mul_step]
  have hdoubled0 : (ct_point_double accumulator field).WellFormed field.count :=
    ct_point_inField_wellFormed (ct_point_double_inField hfield hacc)
  have hdoubled1 : (ct_point_double candidate field).WellFormed field.count :=
    ct_point_inField_wellFormed (ct_point_double_inField hfield hcand)
  have hsum : (ct_point_add_complete accumulator candidate field).WellFormed field.count :=
    ct_point_inField_wellFormed (ct_point_add_complete_inField hfield hacc hcand)
  rw [ct_point_select_of_bit_mask hdoubled0 hsum hscalar bit,
      ct_point_select_of_bit_mask hsum hdoubled1 hscalar bit]
  cases Nat.testBit (limbValue scalar) bit <;> simp

/-! ## Complete-addition corollaries and one-bit scalar multiplication

The lemmas below specialise the completeness selection of
`ct_point_add_complete`: self-addition of a point with nonzero Jacobian `z` is
the doubling branch, the count-limb zero prefix behaves as the identity, and
processing one scalar bit from the initial state returns either the zero prefix
or the base point.  They are value-level consequences of the selection
specification and do not prove the elliptic-curve group law. -/

/-- Copying the `field.count` active limbs of an `InField` point leaves the
point unchanged. -/
theorem ct_point_copy_eq {field : ct_mont_context} {p : ct_point} (hp : p.InField field) :
    ct_point_copy field.count p = p := by
  rcases hp with ⟨hx, hy, hz⟩
  unfold ct_point_copy
  rw [ct_copy_eq_of_length_le (le_of_eq hx.1),
    ct_copy_eq_of_length_le (le_of_eq hy.1),
    ct_copy_eq_of_length_le (le_of_eq hz.1)]

/-- Adding a point with nonzero Jacobian `z` to itself selects the doubling
branch of `ct_point_add_complete`. -/
theorem ct_point_add_complete_self {point : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hpoint : point.InField field)
    (hz : limbValue point.z ≠ 0) :
    ct_point_add_complete point point field = ct_point_double point field := by
  have hspec := ct_point_add_complete_spec (lhs := point) (rhs := point)
    (field := field) hfield hpoint hpoint
  simpa [hz] using hspec.2

/-- If two `InField` points with nonzero Jacobian `z` are equal, complete
addition returns the doubling of that point. -/
theorem ct_point_add_complete_of_eq {lhs rhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hlhs : lhs.InField field)
    (heq : lhs = rhs) (hz : limbValue lhs.z ≠ 0) :
    ct_point_add_complete lhs rhs field = ct_point_double lhs field := by
  subst heq
  exact ct_point_add_complete_self hfield hlhs hz

/-- Adding a point with zero Jacobian `z` to itself selects the `rhs.z = 0`
branch of `ct_point_add_complete`, so the result is the input point. -/
theorem ct_point_add_complete_self_of_z_zero {point : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hpoint : point.InField field)
    (hz : limbValue point.z = 0) :
    ct_point_add_complete point point field = point := by
  have hspec := ct_point_add_complete_spec (lhs := point) (rhs := point)
    (field := field) hfield hpoint hpoint
  simpa [hz] using hspec.2

/-- The count-limb zero prefix is a right identity of
`ct_point_add_complete`: its `z` coordinate is zero, so the first selection
branch returns the left input. -/
theorem ct_point_add_complete_zero_right {lhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hlhs : lhs.InField field) :
    ct_point_add_complete lhs (ct_point_zero field.count) field = lhs := by
  have hspec := ct_point_add_complete_spec (lhs := lhs) (rhs := ct_point_zero field.count)
    (field := field) hfield hlhs (ct_point_zero_inField hfield)
  have hzero : limbValue (ct_point_zero field.count).z = 0 := by
    simp [ct_point_zero]
  simpa [hzero] using hspec.2

/-- The count-limb zero prefix is a left identity of `ct_point_add_complete`
for a right point with nonzero Jacobian `z`.  Without the `z ≠ 0` hypothesis
the `rhs.z = 0` branch wins and returns the zero prefix. -/
theorem ct_point_add_complete_zero_left {rhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hrhs : rhs.InField field)
    (hz : limbValue rhs.z ≠ 0) :
    ct_point_add_complete (ct_point_zero field.count) rhs field = rhs := by
  have hspec := ct_point_add_complete_spec (lhs := ct_point_zero field.count)
    (rhs := rhs) (field := field) hfield (ct_point_zero_inField hfield) hrhs
  have hlzero : limbValue (ct_point_zero field.count).z = 0 := by
    simp [ct_point_zero]
  simpa [hz, hlzero] using hspec.2

/-- Adding two count-limb zero prefixes yields the zero prefix. -/
theorem ct_point_add_complete_zero_zero {field : ct_mont_context}
    (hfield : field.WellFormed) :
    ct_point_add_complete (ct_point_zero field.count) (ct_point_zero field.count) field =
      ct_point_zero field.count := by
  exact ct_point_add_complete_zero_right (lhs := ct_point_zero field.count) hfield
    (ct_point_zero_inField hfield)

/-- Doubling the count-limb zero prefix returns the zero prefix: every
coordinate of a point with all zero normal values doubles to zero. -/
theorem ct_point_double_zero {field : ct_mont_context} (hfield : field.WellFormed) :
    ct_point_double (ct_point_zero field.count) field = ct_point_zero field.count := by
  let zero := ct_point_zero field.count
  have hp : zero.InField field := ct_point_zero_inField hfield
  have hspec := ct_point_double_spec (point := zero) (field := field) hfield hp
  obtain ⟨houtIn, hx, hy, hz⟩ := hspec
  have hx0 : ct_mont_normal field zero.x = 0 := by
    simp [ct_mont_normal, zero, ct_point_zero]
  have hy0 : ct_mont_normal field zero.y = 0 := by
    simp [ct_mont_normal, zero, ct_point_zero]
  have hz0 : ct_mont_normal field zero.z = 0 := by
    simp [ct_mont_normal, zero, ct_point_zero]
  have hpx : limbValue (ct_point_double zero field).x = 0 := by
    apply (ct_mont_normal_eq_zero_iff hfield houtIn.1).mp
    rw [hx]
    simp [hx0, hy0, hz0]
  have hpy : limbValue (ct_point_double zero field).y = 0 := by
    apply (ct_mont_normal_eq_zero_iff hfield houtIn.2.1).mp
    rw [hy]
    simp [hx0, hy0, hz0]
  have hpz : limbValue (ct_point_double zero field).z = 0 := by
    apply (ct_mont_normal_eq_zero_iff hfield houtIn.2.2).mp
    rw [hz]
    simp [hx0, hy0, hz0]
  have hxeq : (ct_point_double zero field).x = zero.x :=
    ct_limbValue_eq_of_length_eq houtIn.1.2.1 hp.1.2.1
      (by rw [houtIn.1.1, hp.1.1]) (by rw [hpx]; simp [zero, ct_point_zero])
  have hyeq : (ct_point_double zero field).y = zero.y :=
    ct_limbValue_eq_of_length_eq houtIn.2.1.2.1 hp.2.1.2.1
      (by rw [houtIn.2.1.1, hp.2.1.1]) (by rw [hpy]; simp [zero, ct_point_zero])
  have hzeq : (ct_point_double zero field).z = zero.z :=
    ct_limbValue_eq_of_length_eq houtIn.2.2.2.1 hp.2.2.2.1
      (by rw [houtIn.2.2.1, hp.2.2.1]) (by rw [hpz]; simp [zero, ct_point_zero])
  have hpeq : ct_point_double zero field = zero := by
    calc
      ct_point_double zero field
          = ⟨(ct_point_double zero field).x, (ct_point_double zero field).y,
              (ct_point_double zero field).z⟩ := rfl
      _ = ⟨zero.x, zero.y, zero.z⟩ := by rw [hxeq, hyeq, hzeq]
      _ = zero := rfl
  simpa [zero] using hpeq

/-- With exactly one scalar bit processed, the result is the zero prefix when
the low bit is `0` and the base point when the low bit is `1`; the `1` branch
requires a base with nonzero Jacobian `z` because otherwise the `rhs.z = 0`
selection branch returns the zero prefix. -/
theorem ct_point_scalar_mul_one_bit {scalar : List Nat} {base : ct_point}
    {field : ct_mont_context} (hfield : field.WellFormed) (hbase : base.InField field)
    (hscalar : ValidLimbs scalar) (hz : limbValue base.z ≠ 0) :
    ct_point_scalar_mul scalar base 1 field =
      if Nat.testBit (limbValue scalar) 0 then base else ct_point_zero field.count := by
  let zero := ct_point_zero field.count
  let candidate := ct_point_copy field.count base
  have hzero : zero.InField field := ct_point_zero_inField hfield
  have hcand : candidate.InField field := ct_point_copy_inField hbase
  have hstep := ct_point_scalar_mul_step_eq_ite
    (bit := 0) (scalar := scalar) (field := field)
    (accumulator := zero) (candidate := candidate) hfield hzero hcand hscalar
  have hcopy : candidate = base := ct_point_copy_eq hbase
  change ct_point_scalar_mul_loop scalar field 1 zero candidate = _
  rw [ct_point_scalar_mul_loop_succ, hstep]
  by_cases hbit : Nat.testBit (limbValue scalar) 0
  · have hbit' : Nat.testBit (limbValue scalar) 0 = true := hbit
    simp [hbit', ct_point_scalar_mul_loop]
    rw [hcopy]
    exact ct_point_add_complete_zero_left hfield hbase hz
  · have hbit' : Nat.testBit (limbValue scalar) 0 = false := by simpa using hbit
    simp [hbit', ct_point_scalar_mul_loop]
    exact ct_point_double_zero hfield

/-- The `bits = 1` result when the low scalar bit is `0`: the doubling branch
of the single ladder step keeps the accumulator, which is the zero prefix. -/
theorem ct_point_scalar_mul_one_bit_zero {scalar : List Nat} {base : ct_point}
    {field : ct_mont_context} (hfield : field.WellFormed) (hbase : base.InField field)
    (hscalar : ValidLimbs scalar) (hbit : Nat.testBit (limbValue scalar) 0 = false) :
    ct_point_scalar_mul scalar base 1 field = ct_point_zero field.count := by
  let zero := ct_point_zero field.count
  let candidate := ct_point_copy field.count base
  have hzero : zero.InField field := ct_point_zero_inField hfield
  have hcand : candidate.InField field := ct_point_copy_inField hbase
  have hstep := ct_point_scalar_mul_step_eq_ite
    (bit := 0) (scalar := scalar) (field := field)
    (accumulator := zero) (candidate := candidate) hfield hzero hcand hscalar
  change ct_point_scalar_mul_loop scalar field 1 zero candidate = _
  rw [ct_point_scalar_mul_loop_succ, hstep, ite_eq_right (by simpa using hbit)]
  simp only [ct_point_scalar_mul_loop]
  exact ct_point_double_zero hfield

/-- The `bits = 1` result when the low scalar bit is `1` and the base has
nonzero Jacobian `z`: the selection branch returns the base point. -/
theorem ct_point_scalar_mul_one_bit_one {scalar : List Nat} {base : ct_point}
    {field : ct_mont_context} (hfield : field.WellFormed) (hbase : base.InField field)
    (hscalar : ValidLimbs scalar) (hz : limbValue base.z ≠ 0)
    (hbit : Nat.testBit (limbValue scalar) 0 = true) :
    ct_point_scalar_mul scalar base 1 field = base := by
  rw [ct_point_scalar_mul_one_bit hfield hbase hscalar hz]
  simp [hbit]

/-! ## Affine commutativity of complete addition

The results below prove value-level affine commutativity of
`ct_point_add_complete`: for `InField` inputs, swapping the two arguments
produces the same pair of affine limb lists after `ct_point_to_affine`, including
the zero-`z`/infinity branches.  They do not assert equality of the projective
limb representations or the elliptic-curve group law.
-/

private def ct_affine_x (field : ct_mont_context) (p : ct_point) :
    ZMod (limbValue field.modulus) :=
  ct_mont_normal field p.x * ((ct_mont_normal field p.z) ^ 2)⁻¹

private def ct_affine_y (field : ct_mont_context) (p : ct_point) :
    ZMod (limbValue field.modulus) :=
  ct_mont_normal field p.y * ((ct_mont_normal field p.z) ^ 3)⁻¹

private theorem ct_point_to_affine_eq_of_normal_z_eq_zero
    {p q : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hp : p.InField field) (hq : q.InField field)
    (hpz : ct_mont_normal field p.z = 0) (hqz : ct_mont_normal field q.z = 0) :
    ct_point_to_affine p field = ct_point_to_affine q field := by
  have _ : Fact (Nat.Prime (limbValue field.modulus)) := ⟨hfield.modulus_prime⟩
  refine ct_point_to_affine_eq_of_projective hfield hp hq ?_ ?_
  · simp [hpz, hqz]
  · simp [hpz, hqz]

private theorem ct_mul_inv_eq_of_mul_eq {F : Type*} [Field F] {a b c d : F}
    (hb : b ≠ 0) (hd : d ≠ 0) (h : a * b = c * d) :
    c * b⁻¹ = a * d⁻¹ := by
  field_simp [hb, hd]
  rw [← h, mul_comm]

private theorem ct_affine_x_eq_of_H_zero {lhs rhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed)
    (hzl : ct_mont_normal field lhs.z ≠ 0) (hzr : ct_mont_normal field rhs.z ≠ 0)
    (hH : ct_mont_normal field rhs.x * (ct_mont_normal field lhs.z) ^ 2 -
      ct_mont_normal field lhs.x * (ct_mont_normal field rhs.z) ^ 2 = 0) :
    ct_affine_x field lhs = ct_affine_x field rhs := by
  have _ : Fact (Nat.Prime (limbValue field.modulus)) := ⟨hfield.modulus_prime⟩
  unfold ct_affine_x
  exact ct_mul_inv_eq_of_mul_eq (pow_ne_zero 2 hzl) (pow_ne_zero 2 hzr)
    (sub_eq_zero.mp hH)

private theorem ct_affine_y_eq_of_R_zero {lhs rhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed)
    (hzl : ct_mont_normal field lhs.z ≠ 0) (hzr : ct_mont_normal field rhs.z ≠ 0)
    (hR : ct_mont_normal field rhs.y * (ct_mont_normal field lhs.z) ^ 3 -
      ct_mont_normal field lhs.y * (ct_mont_normal field rhs.z) ^ 3 = 0) :
    ct_affine_y field lhs = ct_affine_y field rhs := by
  have _ : Fact (Nat.Prime (limbValue field.modulus)) := ⟨hfield.modulus_prime⟩
  unfold ct_affine_y
  exact ct_mul_inv_eq_of_mul_eq (pow_ne_zero 3 hzl) (pow_ne_zero 3 hzr)
    (sub_eq_zero.mp hR)

private theorem ct_point_double_affine_x_formula {field : ct_mont_context} {p : ct_point}
    (hfield : field.WellFormed) (hp : p.InField field)
    (hz : ct_mont_normal field p.z ≠ 0) :
    ct_affine_x field (ct_point_double p field) =
      (9 * (ct_affine_x field p ^ 2 - 1) ^ 2 -
        8 * ct_affine_x field p * ct_affine_y field p ^ 2) *
        (4 * ct_affine_y field p ^ 2)⁻¹ := by
  let m := limbValue field.modulus
  have _ : Fact (Nat.Prime m) := ⟨hfield.modulus_prime⟩
  let X := ct_affine_x field p
  let Y := ct_affine_y field p
  have hX : ct_affine_x field p = ct_mont_normal field p.x *
      ((ct_mont_normal field p.z) ^ 2)⁻¹ := rfl
  have hxX : ct_mont_normal field p.x = X * (ct_mont_normal field p.z) ^ 2 := by
    rw [show X = ct_mont_normal field p.x * ((ct_mont_normal field p.z) ^ 2)⁻¹ from hX,
      mul_assoc, inv_mul_cancel₀ (pow_ne_zero 2 hz), mul_one]
  have hyY : ct_mont_normal field p.y = Y * (ct_mont_normal field p.z) ^ 3 := by
    dsimp only [Y, ct_affine_y]
    rw [mul_assoc, inv_mul_cancel₀ (pow_ne_zero 3 hz), mul_one]
  obtain ⟨_, hdx, _, hdz⟩ := ct_point_double_spec (point := p) (field := field) hfield hp
  have hdx' : ct_mont_normal field (ct_point_double p field).x =
      (ct_mont_normal field p.z) ^ 8 *
        (9 * (X ^ 2 - 1) ^ 2 - 8 * X * Y ^ 2) := by
    rw [hdx, hxX, hyY]
    ring
  have hdz' : ct_mont_normal field (ct_point_double p field).z =
      2 * Y * (ct_mont_normal field p.z) ^ 4 := by
    rw [hdz, hyY]
    ring
  change ct_mont_normal field (ct_point_double p field).x *
      ((ct_mont_normal field (ct_point_double p field).z) ^ 2)⁻¹ =
    (9 * (X ^ 2 - 1) ^ 2 - 8 * X * Y ^ 2) * (4 * Y ^ 2)⁻¹
  rw [hdx', hdz']
  have hz8 : (ct_mont_normal field p.z) ^ 8 ≠ 0 := pow_ne_zero 8 hz
  have hden : (2 * Y * (ct_mont_normal field p.z) ^ 4) ^ 2 =
      (4 * Y ^ 2) * (ct_mont_normal field p.z) ^ 8 := by ring
  rw [hden, mul_inv]
  calc (ct_mont_normal field p.z) ^ 8 *
        (9 * (X ^ 2 - 1) ^ 2 - 8 * X * Y ^ 2) *
        ((4 * Y ^ 2)⁻¹ * ((ct_mont_normal field p.z) ^ 8)⁻¹)
      = (9 * (X ^ 2 - 1) ^ 2 - 8 * X * Y ^ 2) * (4 * Y ^ 2)⁻¹ *
          ((ct_mont_normal field p.z) ^ 8 * ((ct_mont_normal field p.z) ^ 8)⁻¹) := by ring
    _ = (9 * (X ^ 2 - 1) ^ 2 - 8 * X * Y ^ 2) * (4 * Y ^ 2)⁻¹ := by
        rw [mul_inv_cancel₀ hz8, mul_one]

private theorem ct_point_double_affine_y_formula {field : ct_mont_context} {p : ct_point}
    (hfield : field.WellFormed) (hp : p.InField field)
    (hz : ct_mont_normal field p.z ≠ 0) :
    ct_affine_y field (ct_point_double p field) =
      (3 * (ct_affine_x field p ^ 2 - 1) *
          (4 * ct_affine_x field p * ct_affine_y field p ^ 2 -
            (9 * (ct_affine_x field p ^ 2 - 1) ^ 2 -
              8 * ct_affine_x field p * ct_affine_y field p ^ 2)) -
        8 * ct_affine_y field p ^ 4) *
        (8 * ct_affine_y field p ^ 3)⁻¹ := by
  let m := limbValue field.modulus
  have _ : Fact (Nat.Prime m) := ⟨hfield.modulus_prime⟩
  let X := ct_affine_x field p
  let Y := ct_affine_y field p
  have hX : ct_affine_x field p = ct_mont_normal field p.x *
      ((ct_mont_normal field p.z) ^ 2)⁻¹ := rfl
  have hxX : ct_mont_normal field p.x = X * (ct_mont_normal field p.z) ^ 2 := by
    rw [show X = ct_mont_normal field p.x * ((ct_mont_normal field p.z) ^ 2)⁻¹ from hX,
      mul_assoc, inv_mul_cancel₀ (pow_ne_zero 2 hz), mul_one]
  have hyY : ct_mont_normal field p.y = Y * (ct_mont_normal field p.z) ^ 3 := by
    dsimp only [Y, ct_affine_y]
    rw [mul_assoc, inv_mul_cancel₀ (pow_ne_zero 3 hz), mul_one]
  obtain ⟨_, _, hdy, hdz⟩ := ct_point_double_spec (point := p) (field := field) hfield hp
  have hdy' : ct_mont_normal field (ct_point_double p field).y =
      (ct_mont_normal field p.z) ^ 12 *
        (3 * (X ^ 2 - 1) * (4 * X * Y ^ 2 - (9 * (X ^ 2 - 1) ^ 2 - 8 * X * Y ^ 2)) -
          8 * Y ^ 4) := by
    rw [hdy, hxX, hyY]
    ring
  have hdz' : ct_mont_normal field (ct_point_double p field).z =
      2 * Y * (ct_mont_normal field p.z) ^ 4 := by
    rw [hdz, hyY]
    ring
  change ct_mont_normal field (ct_point_double p field).y *
      ((ct_mont_normal field (ct_point_double p field).z) ^ 3)⁻¹ =
    (3 * (X ^ 2 - 1) * (4 * X * Y ^ 2 - (9 * (X ^ 2 - 1) ^ 2 - 8 * X * Y ^ 2)) -
      8 * Y ^ 4) * (8 * Y ^ 3)⁻¹
  rw [hdy', hdz']
  have hz12 : (ct_mont_normal field p.z) ^ 12 ≠ 0 := pow_ne_zero 12 hz
  have hden : (2 * Y * (ct_mont_normal field p.z) ^ 4) ^ 3 =
      (8 * Y ^ 3) * (ct_mont_normal field p.z) ^ 12 := by ring
  rw [hden, mul_inv]
  calc (ct_mont_normal field p.z) ^ 12 *
        (3 * (X ^ 2 - 1) * (4 * X * Y ^ 2 - (9 * (X ^ 2 - 1) ^ 2 - 8 * X * Y ^ 2)) -
          8 * Y ^ 4) *
        ((8 * Y ^ 3)⁻¹ * ((ct_mont_normal field p.z) ^ 12)⁻¹)
      = (3 * (X ^ 2 - 1) * (4 * X * Y ^ 2 - (9 * (X ^ 2 - 1) ^ 2 - 8 * X * Y ^ 2)) -
          8 * Y ^ 4) * (8 * Y ^ 3)⁻¹ *
          ((ct_mont_normal field p.z) ^ 12 * ((ct_mont_normal field p.z) ^ 12)⁻¹) := by ring
    _ = (3 * (X ^ 2 - 1) * (4 * X * Y ^ 2 - (9 * (X ^ 2 - 1) ^ 2 - 8 * X * Y ^ 2)) -
          8 * Y ^ 4) * (8 * Y ^ 3)⁻¹ := by
        rw [mul_inv_cancel₀ hz12, mul_one]

private theorem ct_point_double_affine_eq_of_affine_eq {p q : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hp : p.InField field) (hq : q.InField field)
    (hx : ct_affine_x field p = ct_affine_x field q)
    (hy : ct_affine_y field p = ct_affine_y field q) :
    ct_point_to_affine (ct_point_double p field) field =
    ct_point_to_affine (ct_point_double q field) field := by
  let m := limbValue field.modulus
  have _ : Fact (Nat.Prime m) := ⟨hfield.modulus_prime⟩
  have hdp : (ct_point_double p field).InField field :=
    ct_point_double_inField hfield hp
  have hdq : (ct_point_double q field).InField field :=
    ct_point_double_inField hfield hq
  have hdz_zero_of_z_zero : ∀ {r : ct_point}, r.InField field →
      ct_mont_normal field r.z = 0 →
      ct_mont_normal field (ct_point_double r field).z = 0 := by
    intro r hr hrz
    have hdz := (ct_point_double_spec hfield hr).2.2.2
    rw [hdz, hrz]
    ring
  by_cases hzp : ct_mont_normal field p.z = 0
  · by_cases hzq : ct_mont_normal field q.z = 0
    · exact ct_point_to_affine_eq_of_normal_z_eq_zero hfield hdp hdq
        (hdz_zero_of_z_zero hp hzp) (hdz_zero_of_z_zero hq hzq)
    · have hpzd : ct_mont_normal field (ct_point_double p field).z = 0 :=
        hdz_zero_of_z_zero hp hzp
      have hpx0 : ct_affine_x field p = 0 := by simp [ct_affine_x, hzp]
      have hpy0 : ct_affine_y field p = 0 := by simp [ct_affine_y, hzp]
      have hqx0 : ct_affine_x field q = 0 := by rw [← hx, hpx0]
      have hqy0 : ct_affine_y field q = 0 := by rw [← hy, hpy0]
      have hpxd : ct_affine_x field (ct_point_double p field) = 0 := by
        unfold ct_affine_x
        rw [hpzd]
        simp
      have hpyd : ct_affine_y field (ct_point_double p field) = 0 := by
        unfold ct_affine_y
        rw [hpzd]
        simp
      have hqxd : ct_affine_x field (ct_point_double q field) = 0 := by
        rw [ct_point_double_affine_x_formula hfield hq hzq, hqx0, hqy0]
        simp
      have hqyd : ct_affine_y field (ct_point_double q field) = 0 := by
        rw [ct_point_double_affine_y_formula hfield hq hzq, hqx0, hqy0]
        simp
      refine ct_point_to_affine_eq_of_projective hfield hdp hdq ?_ ?_
      · change ct_affine_x field (ct_point_double p field) =
          ct_affine_x field (ct_point_double q field)
        rw [hpxd, hqxd]
      · change ct_affine_y field (ct_point_double p field) =
          ct_affine_y field (ct_point_double q field)
        rw [hpyd, hqyd]
  · by_cases hzq : ct_mont_normal field q.z = 0
    · have hqzd : ct_mont_normal field (ct_point_double q field).z = 0 :=
        hdz_zero_of_z_zero hq hzq
      have hqx0 : ct_affine_x field q = 0 := by simp [ct_affine_x, hzq]
      have hqy0 : ct_affine_y field q = 0 := by simp [ct_affine_y, hzq]
      have hpx0 : ct_affine_x field p = 0 := by rw [hx, hqx0]
      have hpy0 : ct_affine_y field p = 0 := by rw [hy, hqy0]
      have hqxd : ct_affine_x field (ct_point_double q field) = 0 := by
        unfold ct_affine_x
        rw [hqzd]
        simp
      have hqyd : ct_affine_y field (ct_point_double q field) = 0 := by
        unfold ct_affine_y
        rw [hqzd]
        simp
      have hpxd : ct_affine_x field (ct_point_double p field) = 0 := by
        rw [ct_point_double_affine_x_formula hfield hp hzp, hpx0, hpy0]
        simp
      have hpyd : ct_affine_y field (ct_point_double p field) = 0 := by
        rw [ct_point_double_affine_y_formula hfield hp hzp, hpx0, hpy0]
        simp
      refine ct_point_to_affine_eq_of_projective hfield hdp hdq ?_ ?_
      · change ct_affine_x field (ct_point_double p field) =
          ct_affine_x field (ct_point_double q field)
        rw [hpxd, hqxd]
      · change ct_affine_y field (ct_point_double p field) =
          ct_affine_y field (ct_point_double q field)
        rw [hpyd, hqyd]
    · have hpxd : ct_affine_x field (ct_point_double p field) =
          (9 * (ct_affine_x field p ^ 2 - 1) ^ 2 -
            8 * ct_affine_x field p * ct_affine_y field p ^ 2) *
            (4 * ct_affine_y field p ^ 2)⁻¹ :=
        ct_point_double_affine_x_formula hfield hp hzp
      have hqxd : ct_affine_x field (ct_point_double q field) =
          (9 * (ct_affine_x field q ^ 2 - 1) ^ 2 -
            8 * ct_affine_x field q * ct_affine_y field q ^ 2) *
            (4 * ct_affine_y field q ^ 2)⁻¹ :=
        ct_point_double_affine_x_formula hfield hq hzq
      have hpyd : ct_affine_y field (ct_point_double p field) =
          (3 * (ct_affine_x field p ^ 2 - 1) *
              (4 * ct_affine_x field p * ct_affine_y field p ^ 2 -
                (9 * (ct_affine_x field p ^ 2 - 1) ^ 2 -
                  8 * ct_affine_x field p * ct_affine_y field p ^ 2)) -
            8 * ct_affine_y field p ^ 4) *
            (8 * ct_affine_y field p ^ 3)⁻¹ :=
        ct_point_double_affine_y_formula hfield hp hzp
      have hqyd : ct_affine_y field (ct_point_double q field) =
          (3 * (ct_affine_x field q ^ 2 - 1) *
              (4 * ct_affine_x field q * ct_affine_y field q ^ 2 -
                (9 * (ct_affine_x field q ^ 2 - 1) ^ 2 -
                  8 * ct_affine_x field q * ct_affine_y field q ^ 2)) -
            8 * ct_affine_y field q ^ 4) *
            (8 * ct_affine_y field q ^ 3)⁻¹ :=
        ct_point_double_affine_y_formula hfield hq hzq
      refine ct_point_to_affine_eq_of_projective hfield hdp hdq ?_ ?_
      · change ct_affine_x field (ct_point_double p field) =
          ct_affine_x field (ct_point_double q field)
        rw [hpxd, hqxd, hx, hy]
      · change ct_affine_y field (ct_point_double p field) =
          ct_affine_y field (ct_point_double q field)
        rw [hpyd, hqyd, hx, hy]

private theorem ct_point_add_general_affine_comm {lhs rhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hlhs : lhs.InField field) (hrhs : rhs.InField field) :
    ct_point_to_affine (ct_point_add_general lhs rhs field).1 field =
    ct_point_to_affine (ct_point_add_general rhs lhs field).1 field := by
  have _ : Fact (Nat.Prime (limbValue field.modulus)) := ⟨hfield.modulus_prime⟩
  have hA := ct_point_add_general_spec (lhs := lhs) (rhs := rhs) (field := field) hfield hlhs hrhs
  have hB := ct_point_add_general_spec (lhs := rhs) (rhs := lhs) (field := field) hfield hrhs hlhs
  obtain ⟨hAin, _, _, hAx, hAy, hAz⟩ := hA
  obtain ⟨hBin, _, _, hBx, hBy, hBz⟩ := hB
  have hxB : ct_mont_normal field (ct_point_add_general rhs lhs field).1.x =
      ct_mont_normal field (ct_point_add_general lhs rhs field).1.x := by
    rw [hAx, hBx]; ring
  have hyB : ct_mont_normal field (ct_point_add_general rhs lhs field).1.y =
      - ct_mont_normal field (ct_point_add_general lhs rhs field).1.y := by
    rw [hAy, hBy]; ring
  have hzB : ct_mont_normal field (ct_point_add_general rhs lhs field).1.z =
      - ct_mont_normal field (ct_point_add_general lhs rhs field).1.z := by
    rw [hAz, hBz]; ring
  refine ct_point_to_affine_eq_of_projective hfield hAin hBin ?_ ?_
  · rw [hxB, hzB]
    ring
  · rw [hyB, hzB]
    have hneg : ((- ct_mont_normal field (ct_point_add_general lhs rhs field).1.z) ^ 3)⁻¹ =
        - ((ct_mont_normal field (ct_point_add_general lhs rhs field).1.z) ^ 3)⁻¹ := by
      rw [show (- ct_mont_normal field (ct_point_add_general lhs rhs field).1.z) ^ 3 =
        - ((ct_mont_normal field (ct_point_add_general lhs rhs field).1.z) ^ 3) by ring,
        inv_neg]
    rw [hneg]
    ring

private theorem ct_zero_sub_pair_iff_swap {F : Type*} [AddGroup F] (a b c d : F) :
    (a - b = 0 ∧ c - d = 0) ↔ (b - a = 0 ∧ d - c = 0) := by
  simp only [sub_eq_zero]
  constructor <;> rintro ⟨h1, h2⟩ <;> exact ⟨h1.symm, h2.symm⟩

/-- `ct_point_add_complete` commutes at the affine value level: for two
`InField` points, adding them in either order and converting to affine form with
`ct_point_to_affine` returns exactly the same affine limb pair.  When both
Jacobian `z` coordinates are zero, both affine outputs are the zero pair; when
both are nonzero, the proof follows the complete-addition selection, using the
projective symmetry of the general addition formula and the affine invariance of
doubling.  This is a value-level statement and does not assert equality of the
projective limb representations, the elliptic-curve group law or associativity. -/
theorem ct_point_add_complete_affine_comm {lhs rhs : ct_point} {field : ct_mont_context}
    (hfield : field.WellFormed) (hlhs : lhs.InField field) (hrhs : rhs.InField field) :
    ct_point_to_affine (ct_point_add_complete lhs rhs field) field =
    ct_point_to_affine (ct_point_add_complete rhs lhs field) field := by
  have _ : Fact (Nat.Prime (limbValue field.modulus)) := ⟨hfield.modulus_prime⟩
  let A := ct_point_add_complete lhs rhs field
  let B := ct_point_add_complete rhs lhs field
  change ct_point_to_affine A field = ct_point_to_affine B field
  have hA := (ct_point_add_complete_spec (lhs := lhs) (rhs := rhs) (field := field)
    hfield hlhs hrhs).2
  have hB := (ct_point_add_complete_spec (lhs := rhs) (rhs := lhs) (field := field)
    hfield hrhs hlhs).2
  by_cases hzr : limbValue rhs.z = 0
  · have hAeq : A = lhs := by simpa [hzr] using hA
    by_cases hzl : limbValue lhs.z = 0
    · have hBeq : B = rhs := by simpa [hzl] using hB
      have hlzN : ct_mont_normal field lhs.z = 0 :=
        (ct_mont_normal_eq_zero_iff hfield hlhs.2.2).mpr hzl
      have hrzN : ct_mont_normal field rhs.z = 0 :=
        (ct_mont_normal_eq_zero_iff hfield hrhs.2.2).mpr hzr
      rw [hAeq, hBeq]
      exact ct_point_to_affine_eq_of_normal_z_eq_zero hfield hlhs hrhs hlzN hrzN
    · have hBeq : B = lhs := by simpa [hzl, hzr] using hB
      rw [hAeq, hBeq]
  · by_cases hzl : limbValue lhs.z = 0
    · have hAeq : A = rhs := by simpa [hzr, hzl] using hA
      have hBeq : B = rhs := by simpa [hzl] using hB
      rw [hAeq, hBeq]
    · have hlzN : ct_mont_normal field lhs.z ≠ 0 := fun h =>
        hzl ((ct_mont_normal_eq_zero_iff hfield hlhs.2.2).mp h)
      have hrzN : ct_mont_normal field rhs.z ≠ 0 := fun h =>
        hzr ((ct_mont_normal_eq_zero_iff hfield hrhs.2.2).mp h)
      let H := ct_mont_normal field rhs.x * (ct_mont_normal field lhs.z) ^ 2 -
        ct_mont_normal field lhs.x * (ct_mont_normal field rhs.z) ^ 2
      let R := ct_mont_normal field rhs.y * (ct_mont_normal field lhs.z) ^ 3 -
        ct_mont_normal field lhs.y * (ct_mont_normal field rhs.z) ^ 3
      have hA' : A = if H = 0 ∧ R = 0 then ct_point_double lhs field else
          (ct_point_add_general lhs rhs field).1 := by
        simpa [hzr, hzl, H, R] using hA
      have hB' : B = if H = 0 ∧ R = 0 then ct_point_double rhs field else
          (ct_point_add_general rhs lhs field).1 := by
        have hB0 := hB
        simp only [hzr, hzl] at hB0
        have hswap : (ct_mont_normal field lhs.x * (ct_mont_normal field rhs.z) ^ 2 -
              ct_mont_normal field rhs.x * (ct_mont_normal field lhs.z) ^ 2 = 0 ∧
            ct_mont_normal field lhs.y * (ct_mont_normal field rhs.z) ^ 3 -
              ct_mont_normal field rhs.y * (ct_mont_normal field lhs.z) ^ 3 = 0) ↔
            (H = 0 ∧ R = 0) := by
          dsimp only [H, R]
          exact (ct_zero_sub_pair_iff_swap _ _ _ _).symm
        simpa [hswap] using hB0
      by_cases hHR : H = 0 ∧ R = 0
      · have hAeq : A = ct_point_double lhs field := by rw [hA', ite_eq_left hHR]
        have hBeq : B = ct_point_double rhs field := by rw [hB', ite_eq_left hHR]
        rw [hAeq, hBeq]
        exact ct_point_double_affine_eq_of_affine_eq hfield hlhs hrhs
          (ct_affine_x_eq_of_H_zero hfield hlzN hrzN hHR.1)
          (ct_affine_y_eq_of_R_zero hfield hlzN hrzN hHR.2)
      · have hAeq : A = (ct_point_add_general lhs rhs field).1 := by rw [hA', ite_eq_right hHR]
        have hBeq : B = (ct_point_add_general rhs lhs field).1 := by rw [hB', ite_eq_right hHR]
        rw [hAeq, hBeq]
        exact ct_point_add_general_affine_comm hfield hlhs hrhs

end NexusForce.Crypto
