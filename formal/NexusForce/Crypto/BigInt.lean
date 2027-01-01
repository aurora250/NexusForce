import Mathlib
import NexusForce.Crypto.CtArith

/-!
# NexusForce big integer value model

This module is the Lean 4 reference model for the unsigned arbitrary-precision
integer declared in `include/NeForce/core/crypto/bigint.hpp`.  It models the
*value-level* semantics of the public API: the numeric value, the public limb
width, the byte conversions, the documented error cases, and the value
relations of the modular and conditional operations.

The model deliberately does not model the C++ limb algorithms (carry loops,
Montgomery reduction, the thread-local modulus cache, scrubbing, or masking).
Those are implementation and side-channel concerns.  There is no refinement
theorem from `src/core/crypto/bigint.cpp` to this model yet and no claim that
the implementation is verified; see
`docs/design/CRYPTO_FORMAL_VERIFICATION.md` and
`docs/design/CRYPTO_VERIFICATION_STATUS.md` for the current status.

The representation carries the public width in 32-bit limbs.  A `BigInt` is a
value together with a limb width `w` satisfying `value < (2^32)^w`.  All
public constructors and operations keep `1 ≤ w ≤ 512`, which is the width
bound implied by the 2 KiB / 16384-bit limit of the C++ API.  Empty (moved
from) C++ states are not part of the API contract and are not represented.
Every modeled value has a canonical little-endian limb view `limbsOf x`:
`limbsOf_length`, `limbsOf_valid`, and `limbValue_limbsOf` show that it has
length `x.width`, consists of valid 32-bit limbs, and evaluates to `x.value`
under the shared `limbValue` function of `CtArith`/`Limb`.

## Coverage summary

Machine-checked value, width, and error specifications are provided for:

* constructors `zero` and `fromUInt64` (`zero_value`, `zero_width`,
  `fromUInt64_value`, `fromUInt64_width`);
* `from_bytes`/`to_bytes`/`to_fixed_bytes` (`fromBytes`, `toBytes`,
  `toFixedBytes`; the byte order is given by `byteValueLE`, `byteValueBE`,
  and `readBytes`, and the truncation equation is
  `byteValueLE_bytesLE`);
* `is_zero`/`is_odd`/`bit_length`/`bit`/`compare` (`isZero`, `isOdd`,
  `bitLength`, `bit`, `compare` and their `*_iff` specifications);
* `add`/`sub`/`mul`/`shl`/`shr` (`*_error_iff`, `*_value_of_ok`,
  `*_width_of_ok`, plus `shr_value`/`shr_width`);
* `div_mod`/`mod`/`mod_add`/`mod_sub`/`mod_mul`/`mod_exp` and
  `mod_exp_public` (`divMod_*`, `mod_*`, `modAdd_*`, `modSub_*`,
  `modMul_*`, `modExp_*`, `modExpPublic_*`; the value operands are reduced
  before the modular operation as in the C++ code, and for exponentiation
  only the base is reduced);
* `mod_inverse` (`modInverse_error_iff`, `modInverse_none_iff_gcd`,
  `modInverse_some_iff_gcd`, `modInverse_some_spec`, and the canonicality
  lemma `modInverse_unique`);
* `conditional_assign` (`conditionalAssign_value`, `conditionalAssign_width`)
  and `clear` (`clear_value`, `clear_width`).

The module does not model the limb-level algorithms (carry loops, masking,
Montgomery reduction, the thread-local modulus cache), memory scrubbing,
copy/move lifetimes, or any secret-dependent timing.  In particular, the C++
API contract that moduli and the exponent of `mod_exp_public` are public
values is not enforced as a Lean precondition here, and `mod_exp` and
`mod_exp_public` deliberately share the same value specification.  There is
no refinement theorem: every statement above concerns the Lean model only.
-/

namespace NexusForce.Crypto

/-- Maximum number of 32-bit limbs: 2048 bytes / 4 = 512. -/
def maxLimbs : Nat := 512

/-- Maximum number of input or output bytes: 2 KiB, i.e. 16384 bits. -/
def maxBytes : Nat := 2048

/-- Maximum number of significant bits: 512 limbs * 32 bits. -/
def maxBits : Nat := limbBits * maxLimbs

/-- The largest admissible magnitude, `2^16384`. -/
def maxValue : Nat := limbBase ^ maxLimbs

/-- The largest admissible magnitude is `2^16384`. -/
theorem maxValue_eq : maxValue = 2 ^ maxBits := by
  unfold maxValue maxBits
  rw [limbBase_pow_eq]

/-- Error results mirroring the documented `value_exception` conditions of the
C++ public API. -/
inductive BigIntError where
  | inputTooLarge
  | outputTooLarge
  | outputTooSmall
  | fixedLengthOutOfRange
  | addOverflow
  | subUnderflow
  | mulOverflow
  | shlOverflow
  | divisionByZero
  | modulusZero
  deriving Repr, DecidableEq

/-- An unsigned arbitrary-precision integer together with its public width.

The field `width` counts 32-bit limbs, matching the C++ `limbs_.size()`
metadata.  The bound `value_lt` is the normalized-limb invariant: a value of
width `w` occupies at most `32 * w` bits.  The C++ object always has at least
one limb in every state reachable through the public API, hence `width_pos`.
-/
structure BigInt where
  /-- Numeric value of the unsigned integer. -/
  value : Nat
  /-- Public limb width (number of 32-bit limbs). -/
  width : Nat
  /-- The width is positive. -/
  width_pos : 0 < width
  /-- The width is within the 16384-bit limit. -/
  width_le : width ≤ maxLimbs
  /-- The value fits in the public width. -/
  value_lt : value < limbBase ^ width

namespace BigInt

/-- Every power of the limb base is positive. -/
lemma pow_limbBase_pos (w : Nat) : 0 < limbBase ^ w :=
  Nat.pow_pos (n := w) limbBase_pos

/-- Two `BigInt`s are equal when their value and public width agree.  The
proof fields are proof-irrelevant. -/
@[ext] theorem ext {a b : BigInt} (hval : a.value = b.value) (hw : a.width = b.width) :
    a = b := by
  cases a with
  | mk av aw ap al alt =>
    cases b with
    | mk bv bw bp bl blt =>
      simp only at hval hw
      subst hval
      subst hw
      rfl

/-- Constructor keeping the width bounds explicit. -/
protected def withWidth (value width : Nat) (hpos : 0 < width) (hle : width ≤ maxLimbs)
    (hval : value < limbBase ^ width) : BigInt :=
  { value := value, width := width, width_pos := hpos, width_le := hle, value_lt := hval }

/-- Every represented value is below `2^16384`. -/
theorem value_lt_maxValue (x : BigInt) : x.value < maxValue :=
  lt_of_lt_of_le x.value_lt (Nat.pow_le_pow_right limbBase_pos x.width_le)

/-- The default C++ constructor: zero with one limb. -/
def zero : BigInt :=
  BigInt.withWidth 0 1 (by decide) (by decide) (pow_limbBase_pos 1)

/-- The `bigint(uint64_t)` constructor, truncated to the 64 bits carried by
the two limbs of the C++ constructor. -/
def fromUInt64 (n : Nat) : BigInt :=
  BigInt.withWidth (n % limbBase ^ 2) 2 (by decide) (by decide)
    (Nat.mod_lt n (pow_limbBase_pos 2))

/-- `is_zero` returns true exactly for value zero. -/
def isZero (x : BigInt) : Bool := x.value == 0

/-- `is_odd` returns true exactly for odd values. -/
def isOdd (x : BigInt) : Bool := x.value % 2 == 1

/-- Bit length: the index of the highest set bit plus one, or zero for zero.
This is the specification of the C++ `bit_length` loop. -/
def bitLength (x : BigInt) : Nat :=
  if x.value = 0 then 0 else Nat.log2 x.value + 1

/-- Bit access: the `i`-th bit of the numeric value.  Reading a bit beyond
the significant bits yields `false`. -/
def bit (x : BigInt) (i : Nat) : Bool :=
  x.value / 2 ^ i % 2 == 1

/-- Three-way value comparison with result `-1`, `0`, or `1`. -/
def compare (a b : BigInt) : Int :=
  if a.value < b.value then (-1 : Int) else if a.value = b.value then 0 else 1

/-- Value semantics of `conditional_assign`: when `condition` is true the
candidate value is selected, otherwise the current value; the public width is
always the larger of the two widths.  The C++ code updates the width through
`conditional_assign_mask` even when the condition is false. -/
def conditionalAssign (x other : BigInt) (condition : Bool) : BigInt :=
  BigInt.withWidth (if condition then other.value else x.value) (max x.width other.width)
    (lt_of_lt_of_le x.width_pos (le_max_left _ _))
    (max_le x.width_le other.width_le)
    (by
      cases condition
      · simpa using lt_of_lt_of_le x.value_lt
          (Nat.pow_le_pow_right limbBase_pos (le_max_left (a := x.width) (b := other.width)))
      · simpa using lt_of_lt_of_le other.value_lt
          (Nat.pow_le_pow_right limbBase_pos (le_max_right (a := x.width) (b := other.width))))

/-- Post-state of `clear`: value zero with one zero limb.  The C++ method also
scrubs previously allocated limb memory, which is not a value-level property. -/
def clear (_x : BigInt) : BigInt := zero

lemma limbBase_sq : limbBase ^ 2 = 2 ^ 64 := by
  rw [limbBase_pow_eq]
  norm_num [limbBits]

/-- A byte count rounded up to whole 32-bit limbs. -/
lemma two_pow_le_limbBase_ceil (bits : Nat) :
    2 ^ bits ≤ limbBase ^ ((bits + 31) / 32) := by
  have hbits : bits ≤ 32 * ((bits + 31) / 32) := by omega
  calc
    2 ^ bits ≤ 2 ^ (32 * ((bits + 31) / 32)) :=
      Nat.pow_le_pow_right (by decide) hbits
    _ = (2 ^ 32) ^ ((bits + 31) / 32) := by rw [Nat.pow_mul]
    _ = limbBase ^ ((bits + 31) / 32) := rfl

/-- Width of an addition result: the wider operand plus one limb, capped at
512 limbs.  This is `min(operand_width + 1, max_limbs)` in the C++ code. -/
def addWidth (a b : BigInt) : Nat := min (max a.width b.width + 1) maxLimbs

/-- Width of a subtraction result: the wider operand. -/
def subWidth (a b : BigInt) : Nat := max a.width b.width

/-- Width of a multiplication result: the sum of the operand widths, capped
at 512 limbs. -/
def mulWidth (a b : BigInt) : Nat := min (a.width + b.width) maxLimbs

/-- Width of a left-shift result: the input width plus the number of whole
limbs touched by the shift (`ceil(bits / 32)`), capped at 512 limbs. -/
def shlWidth (a : BigInt) (bits : Nat) : Nat :=
  min (a.width + (bits + 31) / 32) maxLimbs

lemma addWidth_pos (a b : BigInt) : 0 < addWidth a b := by
  unfold addWidth
  exact lt_min (by have := a.width_pos; omega) (by decide)

lemma addWidth_le (a b : BigInt) : addWidth a b ≤ maxLimbs :=
  Nat.min_le_right _ _

lemma subWidth_pos (a b : BigInt) : 0 < subWidth a b :=
  lt_of_lt_of_le a.width_pos (Nat.le_max_left _ _)

lemma subWidth_le (a b : BigInt) : subWidth a b ≤ maxLimbs :=
  max_le a.width_le b.width_le

lemma mulWidth_pos (a b : BigInt) : 0 < mulWidth a b := by
  unfold mulWidth
  exact lt_min (by have := a.width_pos; omega) (by decide)

lemma mulWidth_le (a b : BigInt) : mulWidth a b ≤ maxLimbs :=
  Nat.min_le_right _ _

lemma shlWidth_pos (a : BigInt) (bits : Nat) : 0 < shlWidth a bits := by
  unfold shlWidth
  exact lt_min (by have := a.width_pos; omega) (by decide)

lemma shlWidth_le (a : BigInt) (bits : Nat) : shlWidth a bits ≤ maxLimbs :=
  Nat.min_le_right _ _

/-- If an addition does not overflow, the sum fits in the result width. -/
lemma add_lt_pow_addWidth (a b : BigInt) (h : a.value + b.value < maxValue) :
    a.value + b.value < limbBase ^ addWidth a b := by
  unfold addWidth
  by_cases hm : max a.width b.width + 1 ≤ maxLimbs
  · rw [Nat.min_eq_left hm]
    have ha : a.value < limbBase ^ max a.width b.width :=
      lt_of_lt_of_le a.value_lt
        (Nat.pow_le_pow_right limbBase_pos (Nat.le_max_left _ _))
    have hb : b.value < limbBase ^ max a.width b.width :=
      lt_of_lt_of_le b.value_lt
        (Nat.pow_le_pow_right limbBase_pos (Nat.le_max_right _ _))
    have hle : limbBase ^ max a.width b.width + limbBase ^ max a.width b.width ≤
        limbBase ^ (max a.width b.width + 1) := by
      calc
        limbBase ^ max a.width b.width + limbBase ^ max a.width b.width =
            (2 : Nat) * limbBase ^ max a.width b.width := by ring
        _ ≤ limbBase * limbBase ^ max a.width b.width :=
          Nat.mul_le_mul_right _ (Nat.succ_le_of_lt limbBase_gt_one)
        _ = limbBase ^ (max a.width b.width + 1) := by
          rw [Nat.pow_succ, Nat.mul_comm]
    calc
      a.value + b.value <
          limbBase ^ max a.width b.width + limbBase ^ max a.width b.width :=
        Nat.add_lt_add ha hb
      _ ≤ limbBase ^ (max a.width b.width + 1) := hle
  · have hm' : maxLimbs ≤ max a.width b.width + 1 := by omega
    rw [Nat.min_eq_right hm']
    simpa [maxValue] using h

/-- If a product does not overflow, it fits in the result width. -/
lemma mul_lt_pow_mulWidth (a b : BigInt) (h : a.value * b.value < maxValue) :
    a.value * b.value < limbBase ^ mulWidth a b := by
  unfold mulWidth
  by_cases hm : a.width + b.width ≤ maxLimbs
  · rw [Nat.min_eq_left hm]
    calc
      a.value * b.value ≤ a.value * limbBase ^ b.width :=
        Nat.mul_le_mul_left _ (le_of_lt b.value_lt)
      _ < limbBase ^ a.width * limbBase ^ b.width :=
        Nat.mul_lt_mul_of_pos_right a.value_lt (pow_limbBase_pos _)
      _ = limbBase ^ (a.width + b.width) := by rw [Nat.pow_add]
  · have hm' : maxLimbs ≤ a.width + b.width := by omega
    rw [Nat.min_eq_right hm']
    simpa [maxValue] using h

/-- A subtraction that does not underflow fits in the result width. -/
lemma sub_lt_pow_subWidth (a b : BigInt) :
    a.value - b.value < limbBase ^ subWidth a b := by
  unfold subWidth
  exact lt_of_le_of_lt (Nat.sub_le _ _)
    (lt_of_lt_of_le a.value_lt
      (Nat.pow_le_pow_right limbBase_pos (Nat.le_max_left _ _)))

/-- If a left shift does not overflow, the shifted value fits in the result
width. -/
lemma shl_lt_pow_shlWidth (a : BigInt) (bits : Nat)
    (h : a.value * 2 ^ bits < maxValue) :
    a.value * 2 ^ bits < limbBase ^ shlWidth a bits := by
  unfold shlWidth
  by_cases hw : a.width + (bits + 31) / 32 ≤ maxLimbs
  · rw [Nat.min_eq_left hw]
    have h2 : 2 ^ bits ≤ limbBase ^ ((bits + 31) / 32) :=
      two_pow_le_limbBase_ceil bits
    calc
      a.value * 2 ^ bits < limbBase ^ a.width * 2 ^ bits :=
        Nat.mul_lt_mul_of_pos_right a.value_lt (Nat.two_pow_pos bits)
      _ ≤ limbBase ^ a.width * limbBase ^ ((bits + 31) / 32) :=
        Nat.mul_le_mul_left _ h2
      _ = limbBase ^ (a.width + (bits + 31) / 32) := by rw [Nat.pow_add]
  · have hw' : maxLimbs ≤ a.width + (bits + 31) / 32 := by omega
    rw [Nat.min_eq_right hw']
    simpa [maxValue] using h

@[simp] theorem zero_value : zero.value = 0 := rfl

@[simp] theorem zero_width : zero.width = 1 := rfl

@[simp] theorem fromUInt64_width (n : Nat) : (fromUInt64 n).width = 2 := rfl

theorem fromUInt64_value (n : Nat) : (fromUInt64 n).value = n % 2 ^ 64 := by
  show n % limbBase ^ 2 = n % 2 ^ 64
  rw [limbBase_sq]

theorem fromUInt64_value_of_lt {n : Nat} (h : n < 2 ^ 64) : (fromUInt64 n).value = n := by
  rw [fromUInt64_value, Nat.mod_eq_of_lt h]

lemma isZero_eq_true_iff (x : BigInt) : x.isZero = true ↔ x.value = 0 := by
  simp [isZero]

lemma isZero_eq_false_iff (x : BigInt) : x.isZero = false ↔ x.value ≠ 0 := by
  simp [isZero]

lemma isOdd_eq_true_iff (x : BigInt) : x.isOdd = true ↔ x.value % 2 = 1 := by
  simp [isOdd]

lemma isOdd_eq_false_iff (x : BigInt) : x.isOdd = false ↔ x.value % 2 = 0 := by
  have hle : x.value % 2 < 2 := Nat.mod_lt _ (by decide)
  by_cases h : x.value % 2 = 1
  · have h' : x.value % 2 ≠ 0 := by omega
    simp [isOdd, h]
  · have h' : x.value % 2 = 0 := by omega
    simp [isOdd, h']

lemma bitLength_eq_zero_iff (x : BigInt) : x.bitLength = 0 ↔ x.value = 0 := by
  by_cases h : x.value = 0 <;> simp [bitLength, h]

lemma bitLength_pos_iff (x : BigInt) : 0 < x.bitLength ↔ x.value ≠ 0 := by
  by_cases h : x.value = 0 <;> simp [bitLength, h]

lemma value_lt_two_pow_bitLength (x : BigInt) : x.value < 2 ^ x.bitLength := by
  by_cases h : x.value = 0
  · simp [bitLength, h]
  · have hlt := (Nat.log2_lt h).mp (Nat.lt_succ_self x.value.log2)
    simpa [bitLength, h] using hlt

lemma bitLength_le_of_lt_two_pow (x : BigInt) {k : Nat} (h : x.value < 2 ^ k) :
    x.bitLength ≤ k := by
  by_cases hz : x.value = 0
  · simp [bitLength, hz]
  · rw [bitLength, ite_eq_right hz]
    have hlt : x.value.log2 < k := (Nat.log2_lt hz).mpr h
    omega

lemma lt_two_pow_iff_bitLength_le (x : BigInt) (k : Nat) :
    x.value < 2 ^ k ↔ x.bitLength ≤ k := by
  constructor
  · exact x.bitLength_le_of_lt_two_pow
  · intro h
    exact lt_of_lt_of_le x.value_lt_two_pow_bitLength
      (Nat.pow_le_pow_right (by decide) h)

lemma bit_eq_true_iff (x : BigInt) (i : Nat) :
    x.bit i = true ↔ x.value / 2 ^ i % 2 = 1 := by
  simp [bit]

lemma bit_eq_false_of_bitLength_le (x : BigInt) {i : Nat} (h : x.bitLength ≤ i) :
    x.bit i = false := by
  have hlt : x.value < 2 ^ i :=
    lt_of_lt_of_le x.value_lt_two_pow_bitLength (Nat.pow_le_pow_right (by decide) h)
  have hdiv : x.value / 2 ^ i = 0 := Nat.div_eq_of_lt hlt
  simp [bit, hdiv]

lemma bit_eq_true_top (x : BigInt) (h : x.value ≠ 0) :
    x.bit (x.bitLength - 1) = true := by
  have hbl : x.bitLength = Nat.log2 x.value + 1 := by
    simp [bitLength, h]
  have hpred : x.bitLength - 1 = Nat.log2 x.value := by omega
  rw [hpred, bit_eq_true_iff]
  set q := x.value / 2 ^ Nat.log2 x.value
  have hdpos : 0 < 2 ^ Nat.log2 x.value := Nat.two_pow_pos _
  have hlo : 2 ^ Nat.log2 x.value ≤ x.value :=
    (Nat.le_log2 h).mp (le_refl x.value.log2)
  have hhi : x.value < 2 * 2 ^ Nat.log2 x.value := by
    have hlt := x.value_lt_two_pow_bitLength
    rw [hbl, Nat.pow_succ] at hlt
    simpa [Nat.mul_comm] using hlt
  have hq1 : 1 ≤ q := by
    rw [Nat.le_div_iff_mul_le hdpos]
    simpa using hlo
  have hq2 : q < 2 := by
    rw [Nat.div_lt_iff_lt_mul hdpos]
    simpa [Nat.mul_comm] using hhi
  have hq : q = 1 := by omega
  rw [hq]

lemma compare_eq_zero_iff (a b : BigInt) : a.compare b = 0 ↔ a.value = b.value := by
  unfold compare
  by_cases h1 : a.value < b.value
  · simp [h1]
    omega
  · by_cases h2 : a.value = b.value
    · simp [h2]
    · simp [h1, h2]

lemma compare_eq_neg_one_iff (a b : BigInt) : a.compare b = -1 ↔ a.value < b.value := by
  unfold compare
  by_cases h1 : a.value < b.value
  · simp [h1]
  · by_cases h2 : a.value = b.value
    · simp [h2]
    · have h3 : b.value < a.value := by omega
      simp [h1, h2]

lemma compare_eq_one_iff (a b : BigInt) : a.compare b = 1 ↔ b.value < a.value := by
  unfold compare
  by_cases h1 : a.value < b.value
  · have h3 : ¬ b.value < a.value := by omega
    simp [h1, h3]
  · by_cases h2 : a.value = b.value
    · have h3 : ¬ b.value < a.value := by omega
      simp [h2]
    · have h3 : b.value < a.value := by omega
      simp [h1, h2, h3]

lemma compare_eq_zero_of_eq {a b : BigInt} (h : a.value = b.value) : a.compare b = 0 :=
  (a.compare_eq_zero_iff b).mpr h

@[simp] theorem conditionalAssign_value (x other : BigInt) (condition : Bool) :
    (conditionalAssign x other condition).value = if condition then other.value else x.value :=
  rfl

@[simp] theorem conditionalAssign_width (x other : BigInt) (condition : Bool) :
    (conditionalAssign x other condition).width = max x.width other.width :=
  rfl

theorem conditionalAssign_value_false (x other : BigInt) :
    (conditionalAssign x other false).value = x.value := by
  simp

theorem conditionalAssign_value_true (x other : BigInt) :
    (conditionalAssign x other true).value = other.value := by
  simp

@[simp] theorem clear_value (x : BigInt) : (clear x).value = 0 := rfl

@[simp] theorem clear_width (x : BigInt) : (clear x).width = 1 := rfl

/-- Value model of `bigint::add`.  Overflow is reported exactly when the sum
reaches `2^16384`. -/
def add (a b : BigInt) : Except BigIntError BigInt :=
  if h : a.value + b.value < maxValue then
    .ok (BigInt.withWidth (a.value + b.value) (addWidth a b) (addWidth_pos a b)
      (addWidth_le a b) (add_lt_pow_addWidth a b h))
  else
    .error .addOverflow

/-- Value model of `bigint::sub`.  Underflow is reported exactly when the
left operand is smaller than the right operand. -/
def sub (a b : BigInt) : Except BigIntError BigInt :=
  if a.value < b.value then
    .error .subUnderflow
  else
    .ok (BigInt.withWidth (a.value - b.value) (subWidth a b) (subWidth_pos a b)
      (subWidth_le a b) (sub_lt_pow_subWidth a b))

/-- Value model of `bigint::mul`.  Overflow is reported exactly when the
product reaches `2^16384`. -/
def mul (a b : BigInt) : Except BigIntError BigInt :=
  if h : a.value * b.value < maxValue then
    .ok (BigInt.withWidth (a.value * b.value) (mulWidth a b) (mulWidth_pos a b)
      (mulWidth_le a b) (mul_lt_pow_mulWidth a b h))
  else
    .error .mulOverflow

/-- Value model of `bigint::shl`.  A shift wider than 16384 bits is rejected
before the value is inspected; otherwise overflow is exactly the condition
`a.value * 2^bits >= 2^16384`. -/
def shl (a : BigInt) (bits : Nat) : Except BigIntError BigInt :=
  if maxBits < bits then
    .error .shlOverflow
  else if h : a.value * 2 ^ bits < maxValue then
    .ok (BigInt.withWidth (a.value * 2 ^ bits) (shlWidth a bits) (shlWidth_pos a bits)
      (shlWidth_le a bits) (shl_lt_pow_shlWidth a bits h))
  else
    .error .shlOverflow

/-- Value model of `bigint::shr`: value floor division by `2^bits` with the
public width preserved. -/
def shr (a : BigInt) (bits : Nat) : BigInt :=
  BigInt.withWidth (a.value / 2 ^ bits) a.width a.width_pos a.width_le
    (lt_of_le_of_lt (Nat.div_le_self _ _) a.value_lt)

/-- Value model of `bigint::div_mod`.  The quotient keeps the dividend width
and the remainder keeps the divisor width, matching the fixed-width outputs of
the C++ routine. -/
def divMod (a b : BigInt) : Except BigIntError (BigInt × BigInt) :=
  if hb : b.value = 0 then
    .error .divisionByZero
  else
    .ok
      (BigInt.withWidth (a.value / b.value) a.width a.width_pos a.width_le
        (lt_of_le_of_lt (Nat.div_le_self _ _) a.value_lt),
       BigInt.withWidth (a.value % b.value) b.width b.width_pos b.width_le
        (lt_trans (Nat.mod_lt _ (Nat.pos_of_ne_zero hb)) b.value_lt))

/-- Value model of `bigint::mod`: the remainder in `[0, modulus)` with the
modulus width. -/
def mod (a m : BigInt) : Except BigIntError BigInt :=
  if hm : m.value = 0 then
    .error .modulusZero
  else
    .ok (BigInt.withWidth (a.value % m.value) m.width m.width_pos m.width_le
      (lt_trans (Nat.mod_lt _ (Nat.pos_of_ne_zero hm)) m.value_lt))

/-- Value model of `bigint::mod_add`.  The internal limbs are reduced before
the addition; the value is the C++ expression `(a % m + b % m) % m`. -/
def modAdd (a b m : BigInt) : Except BigIntError BigInt :=
  if hm : m.value = 0 then
    .error .modulusZero
  else
    let v := (a.value % m.value + b.value % m.value) % m.value
    .ok (BigInt.withWidth v m.width m.width_pos m.width_le
      (lt_trans (Nat.mod_lt _ (Nat.pos_of_ne_zero hm)) m.value_lt))

/-- Value model of `bigint::mod_sub`.  The value is the C++ expression
`(a % m + m - b % m) % m`, i.e. subtraction followed by a conditional
addition of the modulus. -/
def modSub (a b m : BigInt) : Except BigIntError BigInt :=
  if hm : m.value = 0 then
    .error .modulusZero
  else
    let v := (a.value % m.value + m.value - b.value % m.value) % m.value
    .ok (BigInt.withWidth v m.width m.width_pos m.width_le
      (lt_trans (Nat.mod_lt _ (Nat.pos_of_ne_zero hm)) m.value_lt))

/-- Value model of `bigint::mod_mul`.  Both operands are reduced first, as in
the C++ fixed-width implementation. -/
def modMul (a b m : BigInt) : Except BigIntError BigInt :=
  if hm : m.value = 0 then
    .error .modulusZero
  else
    let v := a.value % m.value * (b.value % m.value) % m.value
    .ok (BigInt.withWidth v m.width m.width_pos m.width_le
      (lt_trans (Nat.mod_lt _ (Nat.pos_of_ne_zero hm)) m.value_lt))

/-- Value model of the secret-exponent `bigint::mod_exp`.  The C++ choice of a
fixed number of square-and-multiply rounds based on the exponent width is not
value-visible; the value specification is `base^exponent mod modulus`. -/
def modExp (base exponent modulus : BigInt) : Except BigIntError BigInt :=
  if hm : modulus.value = 0 then
    .error .modulusZero
  else
    let v := (base.value % modulus.value) ^ exponent.value % modulus.value
    .ok (BigInt.withWidth v modulus.width modulus.width_pos modulus.width_le
      (lt_trans (Nat.mod_lt _ (Nat.pos_of_ne_zero hm)) modulus.value_lt))

/-- Value model of the public-exponent `bigint::mod_exp_public`.  The public
and secret interfaces have the same value semantics; the C++ difference in
round-count policy is a side-channel concern outside this value model. -/
def modExpPublic (base exponent modulus : BigInt) : Except BigIntError BigInt :=
  modExp base exponent modulus

/-- A canonical representative of the inverse of `a` modulo `m`, taken from
the executable `ZMod` inverse (extended Euclidean algorithm).  It is only
used by `modInverse` when `m > 1` and `gcd (a % m) m = 1`. -/
def zmodInvValue (a m : Nat) : Nat :=
  ((a % m : ZMod m)⁻¹).val

/-- Value/specification model of `bigint::mod_inverse`.  `modulus = 0` is an
error; `modulus = 1` has no inverse in this API; otherwise a canonical inverse
`x` with `0 ≤ x < modulus` is returned exactly when `gcd(value, modulus) = 1`.
The representative is obtained from the executable `ZMod` inverse, which is
computed by the extended Euclidean algorithm. -/
def modInverse (a m : BigInt) : Except BigIntError (Option BigInt) :=
  if hm : m.value = 0 then
    .error .modulusZero
  else
    if _h : 1 < m.value ∧ Nat.gcd (a.value % m.value) m.value = 1 then
      .ok (some (BigInt.withWidth (zmodInvValue a.value m.value) m.width m.width_pos m.width_le
        (by
          have : NeZero m.value := ⟨hm⟩
          exact lt_trans (ZMod.val_lt (a := ((a.value % m.value : ZMod m.value)⁻¹)))
            m.value_lt)))
    else
      .ok none

/-! ## Byte conversion -/

/-- Normalize an input digit to a byte.  C++ `byte_view` elements are
`uint8_t`, so this normalization is the identity on all representable input. -/
def byteOf (n : Nat) : Nat := n % 256

/-- Interpret a byte list as a little-endian unsigned integer. -/
def byteValueLE (bs : List Nat) : Nat :=
  Nat.ofDigits 256 (bs.map byteOf)

/-- Interpret a byte list as a big-endian unsigned integer. -/
def byteValueBE (bs : List Nat) : Nat :=
  byteValueLE bs.reverse

/-- Numeric value read from bytes in the selected byte order. -/
def readBytes (bigEndian : Bool) (bs : List Nat) : Nat :=
  if bigEndian then byteValueBE bs else byteValueLE bs

lemma byteValueLE_lt_256_pow (bs : List Nat) : byteValueLE bs < 256 ^ bs.length := by
  unfold byteValueLE
  rw [← List.length_map (f := byteOf) (as := bs)]
  exact Nat.ofDigits_lt_base_pow_length (by decide) (by
    intro x hx
    obtain ⟨b, _hb, rfl⟩ := List.mem_map.mp hx
    exact Nat.mod_lt b (by decide))

lemma byteValueBE_lt_256_pow (bs : List Nat) : byteValueBE bs < 256 ^ bs.length := by
  unfold byteValueBE
  simpa [List.length_reverse] using byteValueLE_lt_256_pow bs.reverse

lemma pow256_eq_two_pow (n : Nat) : 256 ^ n = 2 ^ (8 * n) := by
  rw [show (256 : Nat) = 2 ^ 8 by norm_num, Nat.pow_mul]

lemma pow256_le_limbBase_width (n : Nat) :
    256 ^ n ≤ limbBase ^ max 1 ((n + 3) / 4) := by
  by_cases h0 : n = 0
  · subst n
    have hw : max 1 ((0 + 3) / 4) = 1 := by norm_num
    rw [hw, pow256_eq_two_pow, Nat.mul_zero, Nat.pow_zero, Nat.pow_one]
    exact le_of_lt limbBase_gt_one
  · have hceil : 1 ≤ (n + 3) / 4 := by omega
    rw [Nat.max_eq_right hceil]
    have hbits : 8 * n ≤ 32 * ((n + 3) / 4) := by omega
    calc
      256 ^ n = 2 ^ (8 * n) := pow256_eq_two_pow n
      _ ≤ 2 ^ (32 * ((n + 3) / 4)) := Nat.pow_le_pow_right (by decide) hbits
      _ = limbBase ^ ((n + 3) / 4) := by
          rw [limbBase_pow_eq]
          rfl

lemma byteValueLE_lt_limbBase_width (bs : List Nat) :
    byteValueLE bs < limbBase ^ max 1 ((bs.length + 3) / 4) :=
  lt_of_lt_of_le (byteValueLE_lt_256_pow bs) (pow256_le_limbBase_width bs.length)

lemma byteValueBE_lt_limbBase_width (bs : List Nat) :
    byteValueBE bs < limbBase ^ max 1 ((bs.length + 3) / 4) :=
  lt_of_lt_of_le (byteValueBE_lt_256_pow bs) (pow256_le_limbBase_width bs.length)

/-- The limb width selected by `from_bytes` from an input length. -/
def fromBytesWidth (n : Nat) : Nat := max 1 ((n + 3) / 4)

lemma fromBytesWidth_pos (n : Nat) : 0 < fromBytesWidth n := by
  unfold fromBytesWidth
  omega

lemma fromBytesWidth_le (n : Nat) (h : n ≤ maxBytes) : fromBytesWidth n ≤ maxLimbs := by
  unfold fromBytesWidth maxLimbs
  unfold maxBytes at h
  omega

/-- Fixed-width little-endian byte extraction: the least-significant `len`
bytes of `v`, padded with zero high bytes. -/
def bytesLE (v len : Nat) : List Nat :=
  (Nat.digits 256 v).take len ++
    List.replicate (len - (Nat.digits 256 v).length) 0

lemma bytesLE_length (v len : Nat) : (bytesLE v len).length = len := by
  unfold bytesLE
  rw [List.length_append, List.length_take, List.length_replicate]
  by_cases hle : len ≤ (Nat.digits 256 v).length
  · rw [Nat.min_eq_left hle]
    omega
  · have hlt : (Nat.digits 256 v).length ≤ len := by omega
    rw [Nat.min_eq_right hlt]
    omega

lemma bytesLE_isBytes (v len : Nat) : ∀ b ∈ bytesLE v len, b < 256 := by
  intro b hb
  unfold bytesLE at hb
  rw [List.mem_append] at hb
  rcases hb with htake | hrep
  · exact Nat.digits_lt_base (by decide) (List.mem_of_mem_take htake)
  · rw [List.mem_replicate] at hrep
    rcases hrep with ⟨_, rfl⟩
    decide

lemma map_byteOf_eq_self_of_lt {bs : List Nat} (h : ∀ b ∈ bs, b < 256) :
    bs.map byteOf = bs := by
  induction bs with
  | nil => rfl
  | cons b tl ih =>
      simp only [List.map_cons, List.cons.injEq]
      refine ⟨?_, ?_⟩
      · unfold byteOf
        exact Nat.mod_eq_of_lt (h b (by simp))
      · apply ih
        intro x hx
        exact h x (by simp [hx])

lemma byteValueLE_bytesLE (v len : Nat) :
    byteValueLE (bytesLE v len) = v % 256 ^ len := by
  unfold byteValueLE
  rw [map_byteOf_eq_self_of_lt (bytesLE_isBytes v len)]
  unfold bytesLE
  rw [Nat.ofDigits_append_replicate_zero]
  exact (Nat.self_mod_pow_eq_ofDigits_take len v (by decide)).symm

/-- A high-order zero byte does not change a little-endian value. -/
lemma byteValueLE_append_zero (bs : List Nat) :
    byteValueLE (bs ++ [0]) = byteValueLE bs := by
  unfold byteValueLE
  rw [List.map_append]
  simp [byteOf, Nat.ofDigits_append]

/-- A leading zero byte does not change a big-endian value. -/
lemma byteValueBE_cons_zero (bs : List Nat) :
    byteValueBE (0 :: bs) = byteValueBE bs := by
  unfold byteValueBE
  rw [List.reverse_cons, byteValueLE_append_zero]

/-- Canonical little-endian 32-bit limb list of a model value.  It has exactly
the public width and pads the high limbs with zero. -/
def limbsOf (x : BigInt) : List Nat :=
  (Nat.digits limbBase x.value).take x.width ++
    List.replicate (x.width - (Nat.digits limbBase x.value).length) 0

lemma limbsOf_length (x : BigInt) : (limbsOf x).length = x.width := by
  unfold limbsOf
  rw [List.length_append, List.length_take, List.length_replicate]
  by_cases hle : x.width ≤ (Nat.digits limbBase x.value).length
  · rw [Nat.min_eq_left hle]
    omega
  · have hlt : (Nat.digits limbBase x.value).length ≤ x.width := by omega
    rw [Nat.min_eq_right hlt]
    omega

lemma limbValue_eq_ofDigits (ls : List Nat) :
    limbValue ls = Nat.ofDigits limbBase ls := by
  induction ls with
  | nil => rfl
  | cons head tail ih =>
      rw [limbValue_cons, Nat.ofDigits_cons, ih]

lemma limbsOf_valid (x : BigInt) : ValidLimbs (limbsOf x) := by
  intro b hb
  unfold limbsOf at hb
  rw [List.mem_append] at hb
  rcases hb with htake | hrep
  · exact Nat.digits_lt_base limbBase_gt_one (List.mem_of_mem_take htake)
  · rw [List.mem_replicate] at hrep
    rcases hrep with ⟨_, rfl⟩
    exact limbBase_pos

lemma limbValue_limbsOf (x : BigInt) : limbValue (limbsOf x) = x.value := by
  rw [limbValue_eq_ofDigits]
  unfold limbsOf
  rw [Nat.ofDigits_append_replicate_zero]
  conv_rhs => rw [← Nat.mod_eq_of_lt x.value_lt]
  exact (Nat.self_mod_pow_eq_ofDigits_take x.width x.value
    (Nat.succ_le_of_lt limbBase_gt_one)).symm

/-- Minimal positive byte length needed to represent `x`; zero reads as one
byte, matching `to_bytes(0)`. -/
def neededBytes (x : BigInt) : Nat :=
  max 1 ((x.bitLength + 7) / 8)

/-- Output length selected by `to_bytes`: an explicit nonzero length, or the
minimal length when the caller passes zero. -/
def toBytesTarget (x : BigInt) (length : Nat) : Nat :=
  if length = 0 then neededBytes x else length

/-- Value model of `bigint::from_bytes`.  Input longer than 2048 bytes is
rejected; otherwise the public width is fixed purely by the input length and
the value is the little-endian or big-endian interpretation of the bytes. -/
def fromBytes (data : List Nat) (bigEndian : Bool) : Except BigIntError BigInt :=
  if h : maxBytes < data.length then
    .error .inputTooLarge
  else
    let w := fromBytesWidth data.length
    let v := readBytes bigEndian data
    .ok (BigInt.withWidth v w (fromBytesWidth_pos data.length)
      (fromBytesWidth_le data.length (Nat.le_of_not_gt h))
      (by
        cases bigEndian
        · change byteValueLE data < limbBase ^ fromBytesWidth data.length
          simpa [fromBytesWidth] using byteValueLE_lt_limbBase_width data
        · change byteValueBE data < limbBase ^ fromBytesWidth data.length
          simpa [fromBytesWidth] using byteValueBE_lt_limbBase_width data))

/-- Value model of `bigint::to_fixed_bytes`: exactly `length` bytes, low bytes
of the value, high bytes zero-padded, or the high bytes dropped when the
requested length is smaller than the shortest representation. -/
def toFixedBytes (x : BigInt) (length : Nat) (bigEndian : Bool) :
    Except BigIntError (List Nat) :=
  if length = 0 ∨ maxBytes < length then
    .error .fixedLengthOutOfRange
  else
    .ok (if bigEndian then (bytesLE x.value length).reverse else bytesLE x.value length)

/-- Value model of `bigint::to_bytes`: `length = 0` selects the minimal
representation; otherwise the exact requested length is produced.  A length
below the minimum is an error, as is a length above 2048 bytes. -/
def toBytes (x : BigInt) (length : Nat) (bigEndian : Bool) :
    Except BigIntError (List Nat) :=
  if toBytesTarget x length < neededBytes x then
    .error .outputTooSmall
  else if maxBytes < toBytesTarget x length then
    .error .outputTooLarge
  else
    .ok (if bigEndian then (bytesLE x.value (toBytesTarget x length)).reverse
      else bytesLE x.value (toBytesTarget x length))

/-! ## Value and width specifications of the arithmetic operations -/

theorem add_error_iff (a b : BigInt) :
    add a b = .error .addOverflow ↔ maxValue ≤ a.value + b.value := by
  unfold add
  by_cases hsum : a.value + b.value < maxValue
  · simp [hsum]
  · have hge : maxValue ≤ a.value + b.value := by omega
    simp [hsum, hge]

theorem add_value_of_ok {a b c : BigInt} (h : add a b = .ok c) :
    c.value = a.value + b.value := by
  unfold add at h
  by_cases hsum : a.value + b.value < maxValue
  · rw [dite_eq_left hsum] at h
    injection h with hc
    rw [← hc]
    rfl
  · simp [hsum] at h

theorem add_width_of_ok {a b c : BigInt} (h : add a b = .ok c) :
    c.width = addWidth a b := by
  unfold add at h
  by_cases hsum : a.value + b.value < maxValue
  · rw [dite_eq_left hsum] at h
    injection h with hc
    rw [← hc]
    rfl
  · simp [hsum] at h

theorem sub_error_iff (a b : BigInt) :
    sub a b = .error .subUnderflow ↔ a.value < b.value := by
  unfold sub
  by_cases hlt : a.value < b.value <;> simp [hlt]

theorem sub_value_of_ok {a b c : BigInt} (h : sub a b = .ok c) :
    c.value = a.value - b.value := by
  unfold sub at h
  by_cases hlt : a.value < b.value
  · simp [hlt] at h
  · rw [ite_eq_right hlt] at h
    injection h with hc
    rw [← hc]
    rfl

theorem sub_width_of_ok {a b c : BigInt} (h : sub a b = .ok c) :
    c.width = subWidth a b := by
  unfold sub at h
  by_cases hlt : a.value < b.value
  · simp [hlt] at h
  · rw [ite_eq_right hlt] at h
    injection h with hc
    rw [← hc]
    rfl

theorem mul_error_iff (a b : BigInt) :
    mul a b = .error .mulOverflow ↔ maxValue ≤ a.value * b.value := by
  unfold mul
  by_cases hprod : a.value * b.value < maxValue
  · simp [hprod]
  · have hge : maxValue ≤ a.value * b.value := by omega
    simp [hprod, hge]

theorem mul_value_of_ok {a b c : BigInt} (h : mul a b = .ok c) :
    c.value = a.value * b.value := by
  unfold mul at h
  by_cases hprod : a.value * b.value < maxValue
  · rw [dite_eq_left hprod] at h
    injection h with hc
    rw [← hc]
    rfl
  · simp [hprod] at h

theorem mul_width_of_ok {a b c : BigInt} (h : mul a b = .ok c) :
    c.width = mulWidth a b := by
  unfold mul at h
  by_cases hprod : a.value * b.value < maxValue
  · rw [dite_eq_left hprod] at h
    injection h with hc
    rw [← hc]
    rfl
  · simp [hprod] at h

theorem shl_error_iff (a : BigInt) (bits : Nat) :
    shl a bits = .error .shlOverflow ↔
      maxBits < bits ∨ maxValue ≤ a.value * 2 ^ bits := by
  unfold shl
  by_cases hbits : maxBits < bits
  · simp [hbits]
  · by_cases hprod : a.value * 2 ^ bits < maxValue
    · have hnot : ¬ maxValue ≤ a.value * 2 ^ bits := by omega
      simp [hbits, hprod, hnot]
    · have hge : maxValue ≤ a.value * 2 ^ bits := by omega
      simp [hbits, hprod, hge]

theorem shl_value_of_ok {a c : BigInt} {bits : Nat} (h : shl a bits = .ok c) :
    c.value = a.value * 2 ^ bits := by
  unfold shl at h
  by_cases hbits : maxBits < bits
  · simp [hbits] at h
  · by_cases hprod : a.value * 2 ^ bits < maxValue
    · rw [ite_eq_right hbits, dite_eq_left hprod] at h
      injection h with hc
      subst hc
      rfl
    · simp [hbits, hprod] at h

theorem shl_width_of_ok {a c : BigInt} {bits : Nat} (h : shl a bits = .ok c) :
    c.width = shlWidth a bits := by
  unfold shl at h
  by_cases hbits : maxBits < bits
  · simp [hbits] at h
  · by_cases hprod : a.value * 2 ^ bits < maxValue
    · rw [ite_eq_right hbits, dite_eq_left hprod] at h
      injection h with hc
      subst hc
      rfl
    · simp [hbits, hprod] at h

theorem shr_value (a : BigInt) (bits : Nat) :
    (shr a bits).value = a.value / 2 ^ bits := rfl

theorem shr_width (a : BigInt) (bits : Nat) :
    (shr a bits).width = a.width := rfl

theorem divMod_error_iff (a b : BigInt) :
    divMod a b = .error .divisionByZero ↔ b.value = 0 := by
  unfold divMod
  by_cases hb : b.value = 0 <;> simp [hb]

theorem divMod_ok_spec {a b q r : BigInt} (h : divMod a b = .ok (q, r)) :
    q.value = a.value / b.value ∧ q.width = a.width ∧
      r.value = a.value % b.value ∧ r.width = b.width := by
  unfold divMod at h
  by_cases hb : b.value = 0
  · simp [hb] at h
  · rw [dite_eq_right hb] at h
    injection h with hpair
    injection hpair with hq hr
    rw [← hq, ← hr]
    exact ⟨rfl, rfl, rfl, rfl⟩

theorem mod_error_iff (a m : BigInt) :
    mod a m = .error .modulusZero ↔ m.value = 0 := by
  unfold mod
  by_cases hm : m.value = 0 <;> simp [hm]

theorem mod_value_of_ok {a m c : BigInt} (h : mod a m = .ok c) :
    c.value = a.value % m.value := by
  unfold mod at h
  by_cases hm : m.value = 0
  · simp [hm] at h
  · rw [dite_eq_right hm] at h
    injection h with hc
    rw [← hc]
    rfl

theorem mod_width_of_ok {a m c : BigInt} (h : mod a m = .ok c) :
    c.width = m.width := by
  unfold mod at h
  by_cases hm : m.value = 0
  · simp [hm] at h
  · rw [dite_eq_right hm] at h
    injection h with hc
    rw [← hc]
    rfl

theorem modAdd_error_iff (a b m : BigInt) :
    modAdd a b m = .error .modulusZero ↔ m.value = 0 := by
  unfold modAdd
  by_cases hm : m.value = 0 <;> simp [hm]

theorem modAdd_value_cpp_of_ok {a b m c : BigInt} (h : modAdd a b m = .ok c) :
    c.value = (a.value % m.value + b.value % m.value) % m.value := by
  unfold modAdd at h
  by_cases hm : m.value = 0
  · simp [hm] at h
  · rw [dite_eq_right hm] at h
    injection h with hc
    rw [← hc]
    rfl

theorem modAdd_value_of_ok {a b m c : BigInt} (h : modAdd a b m = .ok c) :
    c.value = (a.value + b.value) % m.value := by
  rw [modAdd_value_cpp_of_ok h, ← Nat.add_mod]

theorem modAdd_width_of_ok {a b m c : BigInt} (h : modAdd a b m = .ok c) :
    c.width = m.width := by
  unfold modAdd at h
  by_cases hm : m.value = 0
  · simp [hm] at h
  · rw [dite_eq_right hm] at h
    injection h with hc
    rw [← hc]
    rfl

theorem modSub_error_iff (a b m : BigInt) :
    modSub a b m = .error .modulusZero ↔ m.value = 0 := by
  unfold modSub
  by_cases hm : m.value = 0 <;> simp [hm]

theorem modSub_value_cpp_of_ok {a b m c : BigInt} (h : modSub a b m = .ok c) :
    c.value = (a.value % m.value + m.value - b.value % m.value) % m.value := by
  unfold modSub at h
  by_cases hm : m.value = 0
  · simp [hm] at h
  · rw [dite_eq_right hm] at h
    injection h with hc
    rw [← hc]
    rfl

theorem modSub_width_of_ok {a b m c : BigInt} (h : modSub a b m = .ok c) :
    c.width = m.width := by
  unfold modSub at h
  by_cases hm : m.value = 0
  · simp [hm] at h
  · rw [dite_eq_right hm] at h
    injection h with hc
    rw [← hc]
    rfl

/-- The value produced for modular subtraction is a residue of `a - b`:
adding back `b % m` yields `a % m` modulo `m`. -/
theorem modSub_mod_eq_of_ok {a b m c : BigInt} (h : modSub a b m = .ok c) :
    (c.value + b.value % m.value) % m.value = a.value % m.value := by
  have hm : m.value ≠ 0 := by
    intro h0
    have herr : modSub a b m = .error .modulusZero := (modSub_error_iff a b m).mpr h0
    rw [herr] at h
    cases h
  have hpos : 0 < m.value := Nat.pos_of_ne_zero hm
  set A := a.value % m.value with hAdef
  set B := b.value % m.value with hBdef
  have hA : A < m.value := Nat.mod_lt _ hpos
  have hB : B < m.value := Nat.mod_lt _ hpos
  have hc := modSub_value_cpp_of_ok h
  have hXB : (A + m.value - B) + B = A + m.value := by omega
  calc
    (c.value + B) % m.value =
        ((A + m.value - B) % m.value + B) % m.value := by rw [hc]
    _ = ((A + m.value - B) % m.value + B % m.value) % m.value := by
      rw [Nat.mod_eq_of_lt hB]
    _ = ((A + m.value - B) + B) % m.value := (Nat.add_mod _ _ _).symm
    _ = (A + m.value) % m.value := by rw [hXB]
    _ = A % m.value := Nat.add_mod_right A m.value
    _ = A := Nat.mod_eq_of_lt hA

theorem modMul_error_iff (a b m : BigInt) :
    modMul a b m = .error .modulusZero ↔ m.value = 0 := by
  unfold modMul
  by_cases hm : m.value = 0 <;> simp [hm]

theorem modMul_value_cpp_of_ok {a b m c : BigInt} (h : modMul a b m = .ok c) :
    c.value = a.value % m.value * (b.value % m.value) % m.value := by
  unfold modMul at h
  by_cases hm : m.value = 0
  · simp [hm] at h
  · rw [dite_eq_right hm] at h
    injection h with hc
    rw [← hc]
    rfl

theorem modMul_value_of_ok {a b m c : BigInt} (h : modMul a b m = .ok c) :
    c.value = a.value * b.value % m.value := by
  rw [modMul_value_cpp_of_ok h, ← Nat.mul_mod]

theorem modMul_width_of_ok {a b m c : BigInt} (h : modMul a b m = .ok c) :
    c.width = m.width := by
  unfold modMul at h
  by_cases hm : m.value = 0
  · simp [hm] at h
  · rw [dite_eq_right hm] at h
    injection h with hc
    rw [← hc]
    rfl

theorem modExp_error_iff (base exponent modulus : BigInt) :
    modExp base exponent modulus = .error .modulusZero ↔ modulus.value = 0 := by
  unfold modExp
  by_cases hm : modulus.value = 0 <;> simp [hm]

theorem modExp_value_cpp_of_ok {base exponent modulus c : BigInt}
    (h : modExp base exponent modulus = .ok c) :
    c.value = (base.value % modulus.value) ^ exponent.value % modulus.value := by
  unfold modExp at h
  by_cases hm : modulus.value = 0
  · simp [hm] at h
  · rw [dite_eq_right hm] at h
    injection h with hc
    rw [← hc]
    rfl

theorem modExp_value_of_ok {base exponent modulus c : BigInt}
    (h : modExp base exponent modulus = .ok c) :
    c.value = base.value ^ exponent.value % modulus.value := by
  rw [modExp_value_cpp_of_ok h, ← Nat.pow_mod]

theorem modExp_width_of_ok {base exponent modulus c : BigInt}
    (h : modExp base exponent modulus = .ok c) :
    c.width = modulus.width := by
  unfold modExp at h
  by_cases hm : modulus.value = 0
  · simp [hm] at h
  · rw [dite_eq_right hm] at h
    injection h with hc
    rw [← hc]
    rfl

theorem modExpPublic_eq_modExp (base exponent modulus : BigInt) :
    modExpPublic base exponent modulus = modExp base exponent modulus := rfl

theorem modExpPublic_error_iff (base exponent modulus : BigInt) :
    modExpPublic base exponent modulus = .error .modulusZero ↔ modulus.value = 0 :=
  modExp_error_iff base exponent modulus

theorem modExpPublic_value_of_ok {base exponent modulus c : BigInt}
    (h : modExpPublic base exponent modulus = .ok c) :
    c.value = base.value ^ exponent.value % modulus.value :=
  modExp_value_of_ok h

theorem modExpPublic_width_of_ok {base exponent modulus c : BigInt}
    (h : modExpPublic base exponent modulus = .ok c) :
    c.width = modulus.width :=
  modExp_width_of_ok h

/-! ## Modular inverse -/

/-- Reducing the left operand modulo the modulus does not change the gcd with
the modulus. -/
lemma gcd_mod_eq (a m : Nat) : Nat.gcd (a % m) m = Nat.gcd a m := by
  have h := Nat.gcd_rec m a
  rw [Nat.gcd_comm m a] at h
  exact h.symm

lemma zmod_inv_val_lt {a m : Nat} (hm : 1 < m) : zmodInvValue a m < m := by
  have : NeZero m := ⟨by omega⟩
  unfold zmodInvValue
  exact ZMod.val_lt _

lemma zmod_inv_val_mul_mod {a m : Nat} (hm : 1 < m)
    (hcop : Nat.gcd (a % m) m = 1) :
    a * zmodInvValue a m % m = 1 := by
  have : NeZero m := ⟨by omega⟩
  unfold zmodInvValue
  have hcoprime : Nat.Coprime (a % m) m := Nat.coprime_iff_gcd_eq_one.mpr hcop
  have h1 : ((a % m : ZMod m) * (a % m : ZMod m)⁻¹) = 1 :=
    ZMod.coe_mul_inv_eq_one (a % m) hcoprime
  have hval := congrArg ZMod.val h1
  rw [ZMod.val_mul, ZMod.val_natCast, ZMod.val_one_eq_one_mod,
    Nat.mod_eq_of_lt (Nat.mod_lt _ (by omega)), Nat.mod_eq_of_lt hm] at hval
  have hxlt : ((a % m : ZMod m)⁻¹).val < m := ZMod.val_lt _
  rw [Nat.mul_mod, Nat.mod_eq_of_lt hxlt]
  exact hval

/-- The canonical inverse in `[0, m)` is unique. -/
lemma modInverse_unique {a m x y : Nat} (_hm : 1 < m) (hgcd : Nat.gcd a m = 1)
    (hx : x < m) (hy : y < m) (hxinv : a * x % m = 1) (hyinv : a * y % m = 1) :
    x = y := by
  have hmod : a * x ≡ a * y [MOD m] := by
    rw [Nat.ModEq, hxinv, hyinv]
  have hcancel : x ≡ y [MOD m] :=
    Nat.ModEq.cancel_left_of_coprime (by rwa [Nat.gcd_comm]) hmod
  have hxy : x % m = y % m := hcancel
  rwa [Nat.mod_eq_of_lt hx, Nat.mod_eq_of_lt hy] at hxy

theorem modInverse_error_iff (a m : BigInt) :
    modInverse a m = .error .modulusZero ↔ m.value = 0 := by
  unfold modInverse
  by_cases hm : m.value = 0
  · rw [dite_eq_left hm]
    simp [hm]
  · rw [dite_eq_right hm]
    by_cases hcond : 1 < m.value ∧ Nat.gcd (a.value % m.value) m.value = 1
    · rw [dite_eq_left hcond]
      simpa using hm
    · rw [dite_eq_right hcond]
      simpa using hm

theorem modInverse_none_iff (a m : BigInt) :
    modInverse a m = .ok none ↔
      m.value ≠ 0 ∧ ¬ (1 < m.value ∧ Nat.gcd (a.value % m.value) m.value = 1) := by
  unfold modInverse
  by_cases hm : m.value = 0
  · rw [dite_eq_left hm]
    constructor
    · intro h
      cases h
    · intro h
      exact (h.1 hm).elim
  · rw [dite_eq_right hm]
    by_cases hcond : 1 < m.value ∧ Nat.gcd (a.value % m.value) m.value = 1
    · rw [dite_eq_left hcond]
      constructor
      · intro h
        cases h
      · intro h
        exact (h.2 hcond).elim
    · rw [dite_eq_right hcond]
      constructor
      · intro _
        exact ⟨hm, hcond⟩
      · intro _
        rfl

theorem modInverse_some_iff (a m : BigInt) :
    (∃ x, modInverse a m = .ok (some x)) ↔
      m.value ≠ 0 ∧ 1 < m.value ∧ Nat.gcd (a.value % m.value) m.value = 1 := by
  unfold modInverse
  by_cases hm : m.value = 0
  · rw [dite_eq_left hm]
    constructor
    · intro h
      obtain ⟨_x, hx⟩ := h
      simp at hx
    · intro h
      exact (h.1 hm).elim
  · rw [dite_eq_right hm]
    by_cases hcond : 1 < m.value ∧ Nat.gcd (a.value % m.value) m.value = 1
    · constructor
      · intro _
        exact ⟨hm, hcond.1, hcond.2⟩
      · intro _
        refine ⟨BigInt.withWidth (zmodInvValue a.value m.value) m.width m.width_pos m.width_le ?_, ?_⟩
        · exact lt_of_lt_of_le (zmod_inv_val_lt hcond.1) (le_of_lt m.value_lt)
        · rw [dite_eq_left hcond]
    · constructor
      · intro h
        obtain ⟨_x, hx⟩ := h
        rw [dite_eq_right hcond] at hx
        simp at hx
      · intro h
        exact (hcond ⟨h.2.1, h.2.2⟩).elim

/-- Existence of a modular inverse is exactly coprimality (with modulus > 1);
the left operand is effectively reduced modulo the modulus. -/
theorem modInverse_some_iff_gcd (a m : BigInt) :
    (∃ x, modInverse a m = .ok (some x)) ↔
      m.value ≠ 0 ∧ 1 < m.value ∧ Nat.gcd a.value m.value = 1 := by
  rw [modInverse_some_iff]
  constructor
  · rintro ⟨hm, hm1, hg⟩
    refine ⟨hm, hm1, ?_⟩
    rw [← gcd_mod_eq a.value m.value]
    exact hg
  · rintro ⟨hm, hm1, hg⟩
    refine ⟨hm, hm1, ?_⟩
    rw [gcd_mod_eq]
    exact hg

theorem modInverse_none_iff_gcd (a m : BigInt) :
    modInverse a m = .ok none ↔
      m.value ≠ 0 ∧ (m.value = 1 ∨ Nat.gcd a.value m.value ≠ 1) := by
  rw [modInverse_none_iff]
  constructor
  · rintro ⟨hm, hnot⟩
    refine ⟨hm, ?_⟩
    by_cases hg : Nat.gcd a.value m.value = 1
    · left
      have hg' : Nat.gcd (a.value % m.value) m.value = 1 := by
        rw [gcd_mod_eq]
        exact hg
      by_contra hm1
      exact hnot ⟨by omega, hg'⟩
    · right
      exact hg
  · rintro ⟨hm, hdisj⟩
    refine ⟨hm, ?_⟩
    intro hcond
    rcases hdisj with h1 | hg
    · omega
    · have hg' : Nat.gcd a.value m.value = 1 := by
        rw [← gcd_mod_eq a.value m.value]
        exact hcond.2
      exact hg hg'

theorem modInverse_some_spec {a m x : BigInt} (h : modInverse a m = .ok (some x)) :
    x.width = m.width ∧ x.value < m.value ∧ 1 < m.value ∧
      a.value * x.value % m.value = 1 := by
  unfold modInverse at h
  by_cases hm : m.value = 0
  · simp [hm] at h
  · by_cases hcond : 1 < m.value ∧ Nat.gcd (a.value % m.value) m.value = 1
    · rw [dite_eq_right hm] at h
      rw [dite_eq_left hcond] at h
      injection h with hsome
      injection hsome with hx
      rw [← hx]
      refine ⟨rfl, zmod_inv_val_lt hcond.1, hcond.1, ?_⟩
      exact zmod_inv_val_mul_mod hcond.1 hcond.2
    · rw [dite_eq_right hm] at h
      rw [dite_eq_right hcond] at h
      simp at h

/-! ## Byte conversion specifications -/

theorem fromBytes_error_iff (data : List Nat) (bigEndian : Bool) :
    fromBytes data bigEndian = .error .inputTooLarge ↔ maxBytes < data.length := by
  unfold fromBytes
  by_cases hbig : maxBytes < data.length <;> simp [hbig]

theorem fromBytes_ok_spec {data : List Nat} {bigEndian : Bool} {x : BigInt}
    (h : fromBytes data bigEndian = .ok x) :
    x.width = fromBytesWidth data.length ∧ x.value = readBytes bigEndian data := by
  unfold fromBytes at h
  by_cases hbig : maxBytes < data.length
  · simp [hbig] at h
  · rw [dite_eq_right hbig] at h
    injection h with hx
    rw [← hx]
    exact ⟨rfl, rfl⟩

theorem fromBytes_ok_value_bigEndian {data : List Nat} {x : BigInt}
    (h : fromBytes data true = .ok x) : x.value = byteValueBE data := by
  simpa [readBytes] using (fromBytes_ok_spec h).2

theorem fromBytes_ok_value_littleEndian {data : List Nat} {x : BigInt}
    (h : fromBytes data false = .ok x) : x.value = byteValueLE data := by
  simpa [readBytes] using (fromBytes_ok_spec h).2

theorem toFixedBytes_error_iff (x : BigInt) (length : Nat) (bigEndian : Bool) :
    toFixedBytes x length bigEndian = .error .fixedLengthOutOfRange ↔
      length = 0 ∨ maxBytes < length := by
  unfold toFixedBytes
  by_cases hbad : length = 0 ∨ maxBytes < length <;> simp [hbad]

theorem toFixedBytes_ok_spec {x : BigInt} {length : Nat} {bigEndian : Bool}
    {out : List Nat} (h : toFixedBytes x length bigEndian = .ok out) :
    out.length = length ∧
      out = (if bigEndian then (bytesLE x.value length).reverse else bytesLE x.value length) ∧
      readBytes bigEndian out = x.value % 256 ^ length := by
  unfold toFixedBytes at h
  by_cases hbad : length = 0 ∨ maxBytes < length
  · simp [hbad] at h
  · rw [ite_eq_right hbad] at h
    injection h with hout
    rw [← hout]
    cases bigEndian <;> simp [bytesLE_length, readBytes, byteValueBE, byteValueLE_bytesLE]

lemma neededBytes_pos (x : BigInt) : 0 < neededBytes x := by
  unfold neededBytes
  omega

lemma value_lt_256_pow_neededBytes (x : BigInt) :
    x.value < 256 ^ neededBytes x := by
  have hbits : x.bitLength ≤ 8 * neededBytes x := by
    unfold neededBytes
    omega
  calc
    x.value < 2 ^ x.bitLength := x.value_lt_two_pow_bitLength
    _ ≤ 2 ^ (8 * neededBytes x) := Nat.pow_le_pow_right (by decide) hbits
    _ = 256 ^ neededBytes x := by rw [pow256_eq_two_pow]

lemma neededBytes_le_of_lt_256_pow {x : BigInt} {n : Nat} (hn : 1 ≤ n)
    (h : x.value < 256 ^ n) : neededBytes x ≤ n := by
  have hval : x.value < 2 ^ (8 * n) := by
    simpa [pow256_eq_two_pow] using h
  have hbits : x.bitLength ≤ 8 * n := x.bitLength_le_of_lt_two_pow hval
  unfold neededBytes
  omega

lemma value_lt_256_pow_iff_neededBytes_le (x : BigInt) {n : Nat} (hn : 1 ≤ n) :
    x.value < 256 ^ n ↔ neededBytes x ≤ n := by
  constructor
  · exact neededBytes_le_of_lt_256_pow hn
  · intro hle
    calc
      x.value < 256 ^ neededBytes x := value_lt_256_pow_neededBytes x
      _ ≤ 256 ^ n := Nat.pow_le_pow_right (by decide) hle

lemma neededBytes_le_maxBytes (x : BigInt) : neededBytes x ≤ maxBytes := by
  have hlt : x.value < 2 ^ maxBits := by
    simpa [maxValue_eq] using x.value_lt_maxValue
  have hbits : x.bitLength ≤ maxBits := x.bitLength_le_of_lt_two_pow hlt
  unfold neededBytes maxBytes
  unfold maxBits limbBits maxLimbs at hbits
  omega

lemma toBytesTarget_pos (x : BigInt) (length : Nat) : 0 < toBytesTarget x length := by
  unfold toBytesTarget
  by_cases h0 : length = 0
  · simp [h0, neededBytes_pos]
  · simp [h0]
    omega

theorem toBytes_error_outputTooSmall_iff (x : BigInt) (length : Nat) (bigEndian : Bool) :
    toBytes x length bigEndian = .error .outputTooSmall ↔
      length ≠ 0 ∧ length < neededBytes x := by
  have hneeded : neededBytes x ≤ maxBytes := neededBytes_le_maxBytes x
  unfold toBytes
  by_cases h0 : length = 0
  · have htarget : toBytesTarget x length = neededBytes x := by simp [toBytesTarget, h0]
    rw [htarget]
    have hbig : ¬ maxBytes < neededBytes x := by omega
    simp [h0, hbig]
  · have htarget : toBytesTarget x length = length := by simp [toBytesTarget, h0]
    rw [htarget]
    by_cases hlt : length < neededBytes x
    · simp [h0, hlt]
    · by_cases hbig : maxBytes < length
      · simp [h0, hlt, hbig]
      · simp [h0, hlt, hbig]

theorem toBytes_error_outputTooLarge_iff (x : BigInt) (length : Nat) (bigEndian : Bool) :
    toBytes x length bigEndian = .error .outputTooLarge ↔ maxBytes < length := by
  have hneeded : neededBytes x ≤ maxBytes := neededBytes_le_maxBytes x
  unfold toBytes
  by_cases h0 : length = 0
  · have htarget : toBytesTarget x length = neededBytes x := by simp [toBytesTarget, h0]
    rw [htarget]
    have hbig : ¬ maxBytes < neededBytes x := by omega
    simp [h0, hbig]
  · have htarget : toBytesTarget x length = length := by simp [toBytesTarget, h0]
    rw [htarget]
    by_cases hbig : maxBytes < length
    · have hnotsmall : ¬ length < neededBytes x := by omega
      simp [hbig, hnotsmall]
    · by_cases hsmall : length < neededBytes x
      · simp [hbig, hsmall]
      · simp [hbig, hsmall]

theorem toBytes_ok_spec {x : BigInt} {length : Nat} {bigEndian : Bool} {out : List Nat}
    (h : toBytes x length bigEndian = .ok out) :
    out.length = toBytesTarget x length ∧
      out = (if bigEndian then (bytesLE x.value (toBytesTarget x length)).reverse
        else bytesLE x.value (toBytesTarget x length)) ∧
      readBytes bigEndian out = x.value := by
  unfold toBytes at h
  by_cases hsmall : toBytesTarget x length < neededBytes x
  · simp [hsmall] at h
  · by_cases hbig : maxBytes < toBytesTarget x length
    · simp [hsmall, hbig] at h
    · have hnot : ¬ toBytesTarget x length < neededBytes x := hsmall
      rw [ite_eq_right hsmall, ite_eq_right hbig] at h
      injection h with hout
      rw [← hout]
      have hle : neededBytes x ≤ toBytesTarget x length := by omega
      have htarget1 : 1 ≤ toBytesTarget x length :=
        le_trans (neededBytes_pos x) hle
      have hval : x.value < 256 ^ toBytesTarget x length :=
        (value_lt_256_pow_iff_neededBytes_le x htarget1).mpr hle
      cases bigEndian <;>
        simp [bytesLE_length, readBytes, byteValueBE, byteValueLE_bytesLE,
          Nat.mod_eq_of_lt hval]

theorem toBytes_zero_ok (x : BigInt) (bigEndian : Bool) :
    toBytes x 0 bigEndian =
      .ok (if bigEndian then (bytesLE x.value (neededBytes x)).reverse
        else bytesLE x.value (neededBytes x)) := by
  have hnotbig : ¬ maxBytes < neededBytes x := by
    have := neededBytes_le_maxBytes x
    omega
  simp [toBytes, toBytesTarget, hnotbig]

theorem toBytes_zero_ok_spec (x : BigInt) (bigEndian : Bool) :
    ∃ out, toBytes x 0 bigEndian = .ok out ∧ out.length = neededBytes x ∧
      readBytes bigEndian out = x.value := by
  refine ⟨if bigEndian then (bytesLE x.value (neededBytes x)).reverse
      else bytesLE x.value (neededBytes x), toBytes_zero_ok x bigEndian, ?_, ?_⟩
  · cases bigEndian <;> simp [bytesLE_length]
  · have hval : x.value < 256 ^ neededBytes x := value_lt_256_pow_neededBytes x
    cases bigEndian <;>
      simp [readBytes, byteValueBE, byteValueLE_bytesLE, Nat.mod_eq_of_lt hval]

theorem toBytes_short_error (x : BigInt) (bigEndian : Bool) {length : Nat}
    (hpos : 1 ≤ length) (hshort : length < neededBytes x) :
    toBytes x length bigEndian = .error .outputTooSmall :=
  (toBytes_error_outputTooSmall_iff x length bigEndian).mpr ⟨by omega, hshort⟩

@[simp] theorem fromBytesWidth_zero : fromBytesWidth 0 = 1 := by
  norm_num [fromBytesWidth]

@[simp] theorem readBytes_true (bs : List Nat) : readBytes true bs = byteValueBE bs := rfl

@[simp] theorem readBytes_false (bs : List Nat) : readBytes false bs = byteValueLE bs := rfl

@[simp] theorem neededBytes_zero : neededBytes zero = 1 := by
  have h : zero.bitLength = 0 := by
    simp [bitLength]
  simp [neededBytes, h]

end BigInt

end NexusForce.Crypto
