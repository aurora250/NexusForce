import Mathlib
import NexusForce.Crypto.HashSpec
import NexusForce.Crypto.Sha512

set_option exponentiation.threshold 1000
set_option maxRecDepth 10000

/-!
# Curve25519, X25519 and Ed25519 model layer

This module starts the M2 L1 model for the `curve25519` API in
`include/NeForce/core/crypto/curve25519.hpp` and its implementation in
`src/core/crypto/curve25519.cpp`: the Curve25519 base field, the X25519
Montgomery ladder and the Ed25519 signature equations.

## What is modelled

* The prime field `Curve25519Field = ZMod curve25519P` with
  `curve25519P = 2 ^ 255 - 19`.  Primality of `curve25519P` is proved by a
  kernel-checked Lucas certificate (`curve25519P_prime`), so the `ZMod`
  `Field` instance is available.
* A 32-byte little-endian serialization layer (`Bytes32`, `fieldToBytes`,
  `natToBytes`, `decodeU`) and its value round-trip
  `fieldToBytes`/`bytesToNat`.
* The twisted Edwards model with `a = -1` for the Ed25519 curve, its affine
  point operations, and the natural-number scalar multiplication recursion.
* The X25519 Montgomery ladder, following the C++ control flow: scalar
  clamping, the conditional-swap accumulator, the field step and the final
  `x2 / z2`.  The accumulator implementation is proved equal to the logical
  per-bit conditional-swap ladder, and the field step is locked to the
  C++/RFC 7748 formulas by `ladderStep_x3_z3`.
* The Montgomery curve `v² = u³ + A u² + u` as a Mathlib Weierstrass curve
  (`MontgomeryCurve.weierstrass`), its group law, and the x-coordinate
  doubling and differential-addition formulas
  (`MontgomeryCurve.double_xCoord`,
  `MontgomeryCurve.add_xCoord_of_sub_xCoord`).
* The quadratic twist `d v² = u³ + A u² + u` by the nonsquare
  `d = ed25519D`, its Weierstrass model `Y² = X³ + (A d) X² + d² X` with the
  Mathlib group law (`Curve25519TwistPoint`), and point-set coverage: every
  field element `u` is the u-coordinate of a point on the curve or its twist
  (`curve25519_curve_or_twist`, `curve25519_curve_or_twistPoint`).
* The group-level semantics of one ladder step: on affine and projective
  representatives, when the nondegeneracy hypotheses of the Montgomery
  formulas hold, the step computes the x-coordinates of `2Q` and `Q + R`
  (`ladderStep_affine_group_semantics`,
  `ladderStep_projective_group_semantics`).
* A conditional 255-bit ladder loop invariant: for a 255-bit scalar `k` with
  bit 254 set (so `k < 2^255`) and a point `P` whose x-coordinate is the
  ladder input, if every intermediate prefix satisfies `StepGood`, then the
  logical ladder computes `(kP, (k+1)P)` (`ladderLoop_correct`).  The step
  from the initial `(O, P)` state is proved separately
  (`ladderStepBit_true_init_rep`), and the concrete `x25519Core` is connected
  to the affine x-coordinate of `kP` (`x25519Core_eq_xCoord_of_good`).
* An extended conditional 255-bit ladder loop invariant under `StepGoodNZ`:
  the point-at-infinity branches and the equal-x / `Q = -R` branch are
  handled (the latter with the explicit condition `x(Q)² ≠ 1`), and
  `x25519Core_eq_xCoord_of_goodNZ` connects the loop to `x25519Core`.
  For an odd-order point the nonzero 2-torsion clauses are automatic
  (`StepGoodNZ_of_odd_order`, `ladderLoop_correctNZ_of_odd_order`,
  `x25519Core_eq_xCoord_of_odd_order`).
* Birational coordinate maps between Ed25519 and the Montgomery curve
  (`ed25519ToMontgomery`, `montgomeryToEd25519`), their curve-preservation
  and mutual-inverse laws, and the fact that the standard Ed25519 base point
  maps to the standard Curve25519 base point
  (`ed25519BasePoint_toMontgomery`).
* Partial group-law compatibility for the Ed25519↔Montgomery map: the generic
  `a = 1` `u`-coordinate addition identity
  (`edwardsOneMontgomery_u_add`), the concrete Kummer compatibility theorem
  (`ed25519ToMontgomeryPoint_xCoord_add`), negation compatibility
  (`ed25519ToMontgomeryPoint_neg`), and the concrete base-point doubling
  `x`-coordinate (`ed25519ToMontgomeryPoint_double_base`).
* Odd-order subgroup facts for the Ed25519 base point: its order is `L`
  (`ed25519CurveBasePoint_addOrderOf`), `L` and the base-point order are odd,
  nonzero subgroup points have nonzero `x`, `y ≠ ±1`, `u ≠ 0, ±1`
  (`ed25519_x_ne_zero_of_mem_odd`, `ed25519U_ne_zero_of_mem_odd`,
  `ed25519U_ne_one_of_mem_odd`, `ed25519U_ne_neg_one_of_mem_odd`), and
  `u(P) = u(Q)` forces `P = ±Q` (`ed25519_u_eq_imp_eq_or_neg`).
* The standard Montgomery base point.  The image of the Ed25519 base point is
  a Montgomery point with x-coordinate `9` and exact order `L`
  (`ed25519BaseMontgomeryPoint_xCoord_baseU`,
  `ed25519BaseMontgomeryPoint_exact_order`,
  `ed25519BaseMontgomeryPoint_odd`).  All its multiples have x-coordinate
  `u(mB)` for `1 ≤ m < L` (`xCoord_nsmul_base`), and every nonzero point in
  the generated subgroup has `x² ≠ 1`
  (`xCoord_sq_ne_one_of_mem_zmultiples_base`).  Consequently every prefix
  pair of the standard base point satisfies `StepGoodNZ` without extra
  hypotheses (`x25519Base_prefix_StepGoodNZ`), the concrete 255-bit ladder
  loop is `ladderLoop_correctNZ_base`, and `x25519Core_eq_xCoord_base` gives
  the standard-base-point X25519 core semantics.
* General odd-order reduction and twist Kummer step.  For any odd-order point,
  every nonzero multiple avoids `x² = 1`
  (`xCoord_sq_ne_one_of_mem_zmultiples_of_odd`), so the equal-x condition is
  removed from the general odd-order step, loop and core theorems
  (`StepGoodNZ_of_odd_order_strong`, `ladderLoop_correctNZ_of_odd_order_strong`,
  `x25519Core_eq_xCoord_of_odd_order_strong`).  For the quadratic twist, the
  `u`-coordinate is `X / d` (`curve25519TwistU?_some`) and satisfies the
  standard Montgomery doubling and differential-addition formulas
  (`curve25519Twist_double_uCoord`,
  `curve25519Twist_add_uCoord_of_sub_uCoord`); the non-degenerate projective
  ladder step semantics is `curve25519Twist_ladderStep_projX`.
* Twist `StepGoodNZ`, 2-power torsion and arbitrary-`u` core semantics.  The
  twist representation predicates `curve25519TwistRep`/`curve25519TwistRepNZ`
  and the twist analogue `curve25519TwistStepGoodNZ` of `StepGoodNZ` are
  defined; the point-at-infinity and equal-x edge cases, all bit steps, the
  255-step loop invariant (`curve25519Twist_ladderLoop_correctNZ`) and the
  twist `x25519Core` semantics (`curve25519Twist_x25519Core_eq_xCoord`) are
  proved.  The discriminant `A² - 4` is proved nonsquare, so the curve and twist
  each have a unique nonzero rational 2-torsion point with coordinate `0`.  The
  `StepGoodAll` predicates and their prefix lemmas eliminate the equal-x and
  nonzero 2-torsion prefix conditions, and `x25519Core_eq_xCoord_any_u` gives
  the unconditional arbitrary-`u` core semantics by selecting a curve or twist
  lift via `curve25519_curve_or_twistPoint`.
* Byte-level X25519 outputs.  The public wrappers `x25519` and `x25519Public`
  are characterized by their all-zero rejection and canonical output:
  `x25519_eq_none_iff`, `x25519_eq_some_iff`, `x25519_some_nonzero`,
  `x25519_some_eq_xCoord`, and the corresponding `x25519Public_*` theorems
  (`x25519Public_eq_none_iff`, `x25519Public_eq_some_iff`,
  `x25519Public_some_nonzero`, `x25519Public_some_eq_xCoord`).  These transfer
  the unconditional core semantics to the byte-level API.
* The Ed25519 hash interface use.  SHA-512 is the explicit external
  dependency `HashSpec.SHA512Interface`; the digest bytes are never
  identified with a concrete FIPS 180-4 function.  The concrete
  `NexusForce.Crypto.Sha512.sha512Interface` is injected into the
  hash-to-scalar, challenge and sign/verify completeness theorems
  (`ed25519HashToScalar_sha512`, `ed25519Challenge_sha512`,
  `ed25519VerifyPoint_signSeed_sha512`,
  `ed25519VerifyBytes_sign_sha512`, and the fully concrete
  `ed25519VerifyPoint_signSeed_concrete`,
  `ed25519VerifyBytes_sign_concrete` using `ed25519PointLayer`).
* The Ed25519 subgroup order `L` is proved prime by a kernel-checked Lucas
  certificate (`ed25519Order_prime`), so `Ed25519Scalar` is a field.
* The exact order of the concrete Ed25519 base point is proved
  (`ed25519CurveBasePoint_exact_order`); the certificate `[L]B = 0`
  (`ed25519CurveBasePoint_nsmul_order`) is evaluated in projective Edwards
  coordinates.
* The quadratic-character facts `d` nonsquare and `-1` square are proved
  (`ed25519D_not_isSquare`, `ed25519_neg_one_isSquare`).  They imply that
  the affine Edwards addition is complete and associative on curve points,
  and the on-curve points form an `AddCommGroup` (`Ed25519CurvePoint`).
* A `PointLayer` interface for the Ed25519 group action: base point, its
  order facts, point encoding/decoding, and the signer/verifier scalar
  equations.  The interface carries both `decodePoint_encode` and
  `decodePoint_sound`; `PointLayer.decodePoint_eq_some_iff` states that
  decoding succeeds exactly for canonical encodings.  The concrete instance
  `ed25519PointLayer` supplies `Ed25519CurvePoint`, the standard base point,
  its proved exact order, and the canonical 32-byte encoding/decoding
  (`ed25519PointEncode`, `ed25519PointDecode`, `ed25519PointDecode_encode`,
  `ed25519PointDecode_sound`, `ed25519PointLayer_decodePoint_eq_some_iff`).
  The byte-level verifier follows the C++ rejection order.
* The canonical 32-byte Ed25519 point encoding and decompression decoder,
  including the computable square-root candidate `ed25519Sqrt`
  (`ed25519Sqrt_sq`), canonical-decoding completeness
  (`ed25519PointDecode_encode`) and soundness/strict rejection
  (`ed25519PointDecode_sound`, `ed25519PointDecode_eq_some_iff`,
  `ed25519PointDecode_eq_none_iff`).  The decoder rejects non-canonical sign
  bits, including the `x = 0` sign-bit case.
* The Edwards identity, closure, inverse, commutativity and
  scalar-recursion laws are proved both for a generic field and for the
  concrete Ed25519 curve over `ZMod curve25519P`.

## What is *not* proved

* The coordinate-level birational maps between Ed25519 and the Montgomery
  curve, the `u`-coordinate addition compatibility and negation
  compatibility are proved, but the full pair-coordinate group isomorphism
  (in particular the `v`-coordinate sign) is not proved here.  The
  Montgomery base-point order is nevertheless transferred by the
  x-coordinate induction `xCoord_nsmul_base`, so the missing
  `v`-coordinate compatibility is not needed for the standard-base-point
  order and ladder-prefix results.
* Seed validity checks (`ed25519::is_valid_private_key`) and exception
  behavior are not modelled; a seed is just a byte string here.
* SHA-512 is provided by the concrete `NexusForce.Crypto.Sha512.sha512` and
  injected into the Ed25519 theorems, but no FIPS 180-4 compliance model
  (padding rule, compression function or digest vector) is proved; the hash
  content remains an external functional parameter of the abstract model.
* There is no C++ refinement (L2), no machine-code constant-time claim (L3)
  and no cryptographic security claim (unforgeability etc.).

## Regression note

An earlier version of this file transcribed the Montgomery ladder step as
`x3 = x1 * (da - cb)^2`, `z3 = x1 * (da + cb)^2`, which does not match
`src/core/crypto/curve25519.cpp` / RFC 7748 (`x3 = (da + cb)^2`,
`z3 = x1 * (da - cb)^2`).  A small-field check over `ZMod 1009` with
`u = 9` already separated the two formulas at scalar `1`, and the public
X25519 clamping did not remove the discrepancy.  The definition has been
corrected to the C++/RFC 7748 formulas, and `ladderStep_x3_z3` locks the
corrected `x3`/`z3` expressions as a regression guard.  This is a
model-level correction, not a C++ refinement.

The statements here are L1 model facts only.
-/

namespace NexusForce.Crypto.Curve25519

open NexusForce.Crypto.HashSpec

/-! ## 32-byte little-endian strings -/

/-- A 32-byte little-endian string.  The bytes are `UInt8` values, so each
byte is automatically in `[0, 255]`. -/
structure Bytes32 where
  /-- The payload bytes, least significant byte first. -/
  bytes : ByteString
  /-- The payload is exactly 32 bytes long. -/
  length_eq : bytes.length = 32

@[ext] theorem Bytes32.ext {b c : Bytes32} (h : b.bytes = c.bytes) : b = c := by
  cases b
  cases c
  simp_all

/-- The numeric value of a byte string in little-endian order. -/
def Bytes32.toNat (b : Bytes32) : Nat := byteStringValueLE b.bytes

/-- `byteStringValueLE` agrees with `Nat.ofDigits` on bytes. -/
theorem byteStringValueLE_eq_ofDigits (bs : ByteString) :
    byteStringValueLE bs = Nat.ofDigits 256 (bs.map UInt8.toNat) := by
  induction bs with
  | nil => simp
  | cons u us ih => simp [byteStringValueLE_cons, Nat.ofDigits, ih]

/-- Every 32-byte string has value below `2^256`. -/
theorem Bytes32.toNat_lt (b : Bytes32) : b.toNat < 2 ^ 256 := by
  have h := byteStringValueLE_lt_pow b.bytes
  rw [b.length_eq] at h
  norm_num at h ⊢
  exact h

/-- Map natural-number digits below 256 to bytes. -/
theorem byteStringValueLE_map_ofNat (ds : List Nat) (h : ∀ d ∈ ds, d < 256) :
    byteStringValueLE (ds.map (fun d => UInt8.ofNat d)) = Nat.ofDigits 256 ds := by
  induction ds with
  | nil => simp
  | cons d ds ih =>
      have hd : d < 256 := h d (by simp)
      have hds : ∀ x ∈ ds, x < 256 := fun x hx => h x (by simp [hx])
      have hdto : (UInt8.ofNat d).toNat = d := UInt8.toNat_ofNat_of_lt' hd
      rw [List.map_cons, byteStringValueLE_cons, hdto, ih hds]
      simp [Nat.ofDigits]

/-- The unique 32-byte little-endian representation of `n < 2^256` as a
`Bytes32`. -/
def natToBytes32 (n : Nat) (h : n < 2 ^ 256) : Bytes32 :=
  { bytes := (Nat.digitsAppend 256 32 n).map (fun d => UInt8.ofNat d)
    length_eq := by
      rw [List.length_map, Nat.length_digitsAppend (by decide)]
      norm_num at h ⊢
      exact h }

/-- `natToBytes32` returns the numeric value of its input. -/
theorem natToBytes32_toNat (n : Nat) (h : n < 2 ^ 256) :
    (natToBytes32 n h).toNat = n := by
  unfold natToBytes32 Bytes32.toNat
  rw [byteStringValueLE_map_ofNat]
  · simp [Nat.digitsAppend, Nat.ofDigits_append_replicate_zero, Nat.ofDigits_digits]
  · intro d hd
    exact Nat.lt_of_mem_digitsAppend (by decide) 32 d hd

/-- The raw byte string of the 32-byte little-endian encoding of `n`. -/
abbrev natToBytes (n : Nat) (h : n < 2 ^ 256) : ByteString := (natToBytes32 n h).bytes

theorem natToBytes_length (n : Nat) (h : n < 2 ^ 256) :
    (natToBytes n h).length = 32 := (natToBytes32 n h).length_eq

theorem byteStringValueLE_natToBytes (n : Nat) (h : n < 2 ^ 256) :
    byteStringValueLE (natToBytes n h) = n := natToBytes32_toNat n h

/-- `byteStringValueLE` is injective on byte strings of equal length. -/
theorem byteStringValueLE_injective_of_length {a b : ByteString}
    (hlen : a.length = b.length) (hval : byteStringValueLE a = byteStringValueLE b) :
    a = b := by
  have ha_map : ∀ x ∈ a.map UInt8.toNat, x < 256 := by
    intro x hx
    rw [List.mem_map] at hx
    obtain ⟨u, hu, rfl⟩ := hx
    exact u.toNat_lt
  have hb_map : ∀ x ∈ b.map UInt8.toNat, x < 256 := by
    intro x hx
    rw [List.mem_map] at hx
    obtain ⟨u, hu, rfl⟩ := hx
    exact u.toNat_lt
  have hof : Nat.ofDigits 256 (a.map UInt8.toNat) = Nat.ofDigits 256 (b.map UInt8.toNat) := by
    rw [← byteStringValueLE_eq_ofDigits, ← byteStringValueLE_eq_ofDigits]
    exact hval
  have hmap : a.map UInt8.toNat = b.map UInt8.toNat :=
    Nat.ofDigits_inj_of_len_eq (by decide : 1 < 256) (by simpa using hlen) ha_map hb_map hof
  have hmap' := congrArg (List.map (fun n : Nat => UInt8.ofNat n)) hmap
  rw [List.map_map, List.map_map] at hmap'
  simp only [Function.comp_def, UInt8.ofNat_toNat] at hmap'
  simpa using hmap'

/-! ## The Curve25519 base field -/

/-- The Curve25519 prime modulus `p = 2^255 - 19`. -/
def curve25519P : Nat := 2 ^ 255 - 19

/-- The Curve25519 base field. -/
abbrev Curve25519Field := ZMod curve25519P

instance curve25519P_neZero : NeZero curve25519P := ⟨by norm_num [curve25519P]⟩

/-- The Curve25519 modulus is prime.

The witness list is a Lucas primality certificate: each entry records a
primitive root and the distinct prime factors of `q - 1` for a prime `q`.
Mathlib's `primality` tactic builds the certificate and the Lean kernel
checks the resulting proof term; this is not compiled evaluation
(`native_decide` is not used). -/
theorem curve25519P_prime : Nat.Prime curve25519P := by
  unfold curve25519P
  primality (cert := .witnesses [
    .lucas { root := 2, primeFactors := [2, 3, 65147, 74058212732561358302231226437062788676166966415465897661863160754340907] },
    .lucas { root := 2, primeFactors := [2, 32573] },
    .lucas { root := 2, primeFactors := [2, 17, 479] },
    .lucas { root := 2, primeFactors := [2, 3, 353, 57467, 132049, 1923133, 31757755568855353, 75445702479781427272750846543864801] },
    .lucas { root := 2, primeFactors := [2, 59, 487] },
    .lucas { root := 26, primeFactors := [2, 3, 7, 131] },
    .lucas { root := 2, primeFactors := [2, 3, 43, 3727] },
    .lucas { root := 3, primeFactors := [2, 3, 23] },
    .lucas { root := 10, primeFactors := [2, 3, 31, 107, 223, 4153, 430751] },
    .lucas { root := 5, primeFactors := [2, 3, 173] },
    .lucas { root := 17, primeFactors := [2, 5, 1723] },
    .lucas { root := 3, primeFactors := [2, 3, 7, 41] },
    .lucas { root := 7, primeFactors := [2, 3, 5, 75707, 72106336199, 1919519569386763] },
    .lucas { root := 2, primeFactors := [2, 37853] },
    .lucas { root := 2, primeFactors := [2, 9463] },
    .lucas { root := 3, primeFactors := [2, 3, 19, 83] },
    .lucas { root := 7, primeFactors := [2, 13, 2773320623] },
    .lucas { root := 5, primeFactors := [2, 2437, 569003] },
    .lucas { root := 2, primeFactors := [2, 3, 7, 29] },
    .lucas { root := 2, primeFactors := [2, 7, 97, 419] },
    .lucas { root := 2, primeFactors := [2, 3, 7, 19, 47, 127, 8574133] },
    .lucas { root := 2, primeFactors := [2, 3, 7, 103, 991] }
  ])

instance curve25519P_fact : Fact (Nat.Prime curve25519P) := ⟨curve25519P_prime⟩

theorem curve25519P_pos : 0 < curve25519P := by norm_num [curve25519P]

theorem curve25519P_eq : curve25519P = 2 ^ 255 - 19 := rfl

theorem curve25519P_lt_two_pow_256 : curve25519P < 2 ^ 256 := by
  norm_num [curve25519P]

theorem curve25519P_lt_two_pow_255 : curve25519P < 2 ^ 255 := by
  norm_num [curve25519P]

/-- The Curve25519 base field has characteristic different from `2`. -/
theorem curve25519Field_two_ne_zero : (2 : Curve25519Field) ≠ 0 := by
  change ((2 : Nat) : Curve25519Field) ≠ 0
  rw [Ne, ZMod.natCast_eq_zero_iff]
  norm_num [curve25519P]

/-- The Montgomery coefficient `A = 486662`. -/
def curve25519A : Curve25519Field := 486662

/-- The ladder constant `(A - 2) / 4 = 121665`. -/
def curve25519A24 : Curve25519Field := 121665

/-- Encode a field element as 32 little-endian bytes. -/
def fieldToBytes (x : Curve25519Field) : Bytes32 :=
  natToBytes32 x.val (lt_trans (ZMod.val_lt x) curve25519P_lt_two_pow_256)

theorem fieldToBytes_toNat (x : Curve25519Field) :
    (fieldToBytes x).toNat = x.val := natToBytes32_toNat x.val _

theorem fieldToBytes_injective : Function.Injective fieldToBytes := by
  intro x y h
  have hx := fieldToBytes_toNat x
  have hy := fieldToBytes_toNat y
  have hv : x.val = y.val := by rw [← hx, ← hy, h]
  exact ZMod.val_injective curve25519P hv

/-- Decode the u-coordinate bytes of X25519: take the little-endian value,
clear bit 255 (the C++ `unpack25519` masks the top bit) and reduce modulo
`p`. -/
def decodeU (b : Bytes32) : Curve25519Field :=
  ((b.toNat % 2 ^ 255 : Nat) : Curve25519Field)

theorem decodeU_fieldToBytes (x : Curve25519Field) :
    decodeU (fieldToBytes x) = x := by
  unfold decodeU
  rw [fieldToBytes_toNat]
  have hx : x.val < 2 ^ 255 := lt_trans (ZMod.val_lt x) curve25519P_lt_two_pow_255
  rw [Nat.mod_eq_of_lt hx, ZMod.natCast_zmod_val]

/-- The all-zero 32-byte string. -/
def zeroBytes32 : Bytes32 := natToBytes32 0 (by norm_num)

theorem zeroBytes32_toNat : zeroBytes32.toNat = 0 := natToBytes32_toNat 0 _

theorem decodeU_zeroBytes32 : decodeU zeroBytes32 = (0 : Curve25519Field) := by
  simp [decodeU, zeroBytes32_toNat]

/-- The X25519 base point u-coordinate `9`, as bytes. -/
def x25519BasePointBytes : Bytes32 := fieldToBytes 9

/-! ## The Ed25519 base-field constants -/

/-- The Ed25519 coefficient `d = -121665 / 121666` in the base field,
written as its canonical residue. -/
def ed25519D : Curve25519Field :=
  37095705934669439343138083508754565189542113879843219016388785533085940283555

/-- The Ed25519 base point x-coordinate. -/
def ed25519BaseX : Curve25519Field :=
  15112221349535400772501151409588531511454012693041857206046113283949847762202

/-- The Ed25519 base point y-coordinate `4/5`. -/
def ed25519BaseY : Curve25519Field :=
  46316835694926478169428394003475163141307993866256225615783033603165251855960

theorem ed25519D_mul_121666 :
    (121666 : Curve25519Field) * ed25519D = -121665 := by decide

/-! ### Quadratic character of `d` and a square root of `-1`

The Ed25519 addition law is complete because `-1` is a square in the base
field and `d` is not.  The nonsquare fact is proved by a kernel-checked
repeated-squaring certificate for the Euler criterion `d^((p-1)/2) = -1`.
No compiled evaluation (`native_decide`) is used. -/

/-- Repeated squaring modulo `p`, used to express a huge power as a short
computable certificate. -/
private def sqIter (p : Nat) : Nat → Nat → Nat
  | 0, x => x
  | n + 1, x => sqIter p n (x * x % p)

/-- Iterated squaring computes `x ^ (2 ^ n)` in `ZMod p`. -/
private theorem sqIter_spec (p : Nat) [Fact p.Prime] (x : ZMod p) (n : Nat) :
    x ^ (2 ^ n) = (sqIter p n x.val : ZMod p) := by
  induction n generalizing x with
  | zero => simp [sqIter]
  | succ n ih =>
      rw [show (2 : Nat) ^ (n + 1) = 2 * 2 ^ n by ring]
      rw [pow_mul]
      rw [ih (x ^ 2)]
      rw [show sqIter p (n + 1) x.val = sqIter p n (x.val * x.val % p) from rfl]
      congr 1
      rw [sq, ZMod.val_mul]

/-- `d ^ (2 ^ 254) = -d ^ 10`, checked by a kernel reduction over the
repeated-squaring certificate. -/
private theorem ed25519D_pow_two_pow :
    ed25519D ^ (2 ^ 254) =
      - ed25519D ^ 10 := by
  rw [sqIter_spec]
  rw [show sqIter curve25519P 254 ed25519D.val =
      889920400462501498708299868911053926068429937200151155151818170413692626273 by decide]
  decide

/-- Euler's criterion value for `d`: `d^((p-1)/2) = -1`. -/
private theorem ed25519D_pow_half :
    ed25519D ^ ((curve25519P - 1) / 2) = -1 := by
  have he : (curve25519P - 1) / 2 = 2 ^ 254 - 10 := by norm_num [curve25519P]
  rw [he]
  have hd0 : ed25519D ≠ 0 := by decide
  rw [pow_sub₀ ed25519D hd0 (by norm_num : 10 ≤ 2 ^ 254)]
  rw [ed25519D_pow_two_pow]
  have h10 : ed25519D ^ 10 ≠ 0 := pow_ne_zero 10 hd0
  field_simp [h10]

/-- The Ed25519 curve coefficient `d` is not a square in the base field. -/
theorem ed25519D_not_isSquare : ¬ IsSquare ed25519D := by
  rintro ⟨a, ha⟩
  have hd0 : ed25519D ≠ 0 := by decide
  have ha0 : a ≠ 0 := by
    intro h
    apply hd0
    rw [ha, h]
    ring
  have hsq : a ^ 2 = ed25519D := by rw [sq, ← ha]
  have h1 : (a ^ 2) ^ ((curve25519P - 1) / 2) = -1 := by
    rw [hsq]
    exact ed25519D_pow_half
  have h2 : (a ^ 2) ^ ((curve25519P - 1) / 2) = a ^ (curve25519P - 1) := by
    rw [← pow_mul]
    rw [show 2 * ((curve25519P - 1) / 2) = curve25519P - 1 by norm_num [curve25519P]]
  have h3 : a ^ (curve25519P - 1) = 1 := ZMod.pow_card_sub_one_eq_one ha0
  have h4 : (-1 : Curve25519Field) = 1 := by rw [← h1, h2, h3]
  have hzero : (2 : Curve25519Field) = 0 := by
    calc
      (2 : Curve25519Field) = 1 - (-1) := by ring
      _ = 1 - 1 := by rw [h4]
      _ = 0 := by ring
  exact curve25519Field_two_ne_zero hzero

/-- `-1` is a square in the Curve25519 base field (the standard `sqrt(-1)`
used by Ed25519 point decompression). -/
theorem ed25519_neg_one_isSquare : IsSquare (-1 : Curve25519Field) := by
  refine ⟨19681161376707505956807079304988542015446066515923890162744021073123829784752, ?_⟩
  decide

/-- The Ed25519 subgroup order
`L = 2^252 + 27742317777372353535851937790883648493`. -/
def ed25519Order : Nat :=
  2 ^ 252 + 27742317777372353535851937790883648493

theorem ed25519Order_pos : 0 < ed25519Order := by norm_num [ed25519Order]

theorem ed25519Order_lt_two_pow_256 : ed25519Order < 2 ^ 256 := by
  norm_num [ed25519Order]

/-- The Ed25519 subgroup order is prime.

The witness list is a Lucas primality certificate, as for
`curve25519P_prime`: each entry records a primitive root and the distinct
prime factors of `q - 1`.  The factorizations were computed externally and
the Lean kernel checks every modular-exponentiation certificate. -/
theorem ed25519Order_prime : Nat.Prime ed25519Order := by
  unfold ed25519Order
  primality (cert := .witnesses [
    .lucas { root := 2, primeFactors := [2, 3, 11, 198211423230930754013084525763697, 276602624281642239937218680557139826668747] },
    .lucas { root := 3, primeFactors := [2, 5, 17] },
    .lucas { root := 3, primeFactors := [2, 3, 7, 41] },
    .lucas { root := 6, primeFactors := [2, 3, 5, 17] },
    .lucas { root := 2, primeFactors := [2, 3, 5, 19] },
    .lucas { root := 2, primeFactors := [2, 13, 113] },
    .lucas { root := 2, primeFactors := [2, 13, 73] },
    .lucas { root := 11, primeFactors := [2, 2939] },
    .lucas { root := 13, primeFactors := [2, 5, 1723] },
    .lucas { root := 6, primeFactors := [2, 3, 5, 11, 67] },
    .lucas { root := 3, primeFactors := [2, 3, 7, 17, 43] },
    .lucas { root := 2, primeFactors := [2, 3, 11, 47] },
    .lucas { root := 3, primeFactors := [2, 5, 13, 79] },
    .lucas { root := 2, primeFactors := [2, 41081] },
    .lucas { root := 5, primeFactors := [2, 3, 22111] },
    .lucas { root := 3, primeFactors := [2, 17231] },
    .lucas { root := 2, primeFactors := [2, 3, 34123] },
    .lucas { root := 2, primeFactors := [2, 5, 7, 3797] },
    .lucas { root := 13, primeFactors := [2, 3, 5, 2551] },
    .lucas { root := 2, primeFactors := [2, 3, 409477] },
    .lucas { root := 2, primeFactors := [2, 14741173] },
    .lucas { root := 2, primeFactors := [2, 3, 307, 5879] },
    .lucas { root := 13, primeFactors := [2, 5, 73, 292386187] },
    .lucas { root := 2, primeFactors := [2, 3, 7, 23, 531581, 1224481] },
    .lucas { root := 17, primeFactors := [2, 41, 43, 1257559732178653] },
    .lucas { root := 5, primeFactors := [2, 3, 11, 30703, 82163, 132667, 137849] },
    .lucas { root := 2, primeFactors := [2, 5, 1361, 2851, 4434155615661930479] },
    .lucas { root := 5, primeFactors := [2, 3, 23, 58964693, 3044861653679985063343] },
    .lucas { root := 2, primeFactors := [2, 269, 213441916511, 172054593956031949258510691] },
    .lucas { root := 2, primeFactors := [2, 7, 19757330305831588566944191468367130476339] }
  ])

instance ed25519Order_fact : Fact (Nat.Prime ed25519Order) := ⟨ed25519Order_prime⟩

/-- The Ed25519 scalar field.  The subgroup order is prime by
`ed25519Order_prime`, so `ZMod ed25519Order` is a field. -/
abbrev Ed25519Scalar := ZMod ed25519Order

/-! ## Twisted Edwards affine points with `a = -1` -/

/-- An affine point on a twisted Edwards curve. -/
structure EdPoint (K : Type*) where
  /-- x-coordinate. -/
  x : K
  /-- y-coordinate. -/
  y : K

@[ext] theorem EdPoint.ext {K : Type*} {P Q : EdPoint K}
    (hx : P.x = Q.x) (hy : P.y = Q.y) : P = Q := by
  cases P
  cases Q
  simp_all

namespace EdPoint

section RingModel

variable {K : Type*} [CommRing K]

/-- The identity `(0, 1)`. -/
def zero : EdPoint K := ⟨0, 1⟩

/-- Negation `(-x, y)`. -/
def neg (P : EdPoint K) : EdPoint K := ⟨-P.x, P.y⟩

/-- The twisted Edwards curve with `a = -1`, i.e.
`-x^2 + y^2 = 1 + d x^2 y^2`. -/
def onCurve (d : K) (P : EdPoint K) : Prop :=
  -P.x ^ 2 + P.y ^ 2 = 1 + d * P.x ^ 2 * P.y ^ 2

@[simp] theorem zero_x : (zero (K := K)).x = 0 := rfl

@[simp] theorem zero_y : (zero (K := K)).y = 1 := rfl

@[simp] theorem neg_x (P : EdPoint K) : (neg P).x = -P.x := rfl

@[simp] theorem neg_y (P : EdPoint K) : (neg P).y = P.y := rfl

theorem onCurve_zero (d : K) : onCurve d (zero (K := K)) := by
  simp [onCurve, zero]

theorem onCurve_neg (d : K) {P : EdPoint K} (hP : onCurve d P) :
    onCurve d (neg P) := by
  simpa [onCurve, neg] using hP

theorem neg_neg (P : EdPoint K) : neg (neg P) = P := by
  ext <;> simp [neg]

end RingModel

section InvModel

variable {K : Type*} [CommRing K] [Inv K]

/-- The affine Edwards addition law, with the two denominators of the C++
formula.  If a denominator is zero, field division returns zero; the lemmas
below state the conditions under which the group-law facts hold. -/
def add (d : K) (P Q : EdPoint K) : EdPoint K :=
  let den1 := 1 + d * P.x * Q.x * P.y * Q.y
  let den2 := 1 - d * P.x * Q.x * P.y * Q.y
  { x := (P.x * Q.y + P.y * Q.x) * den1⁻¹
    y := (P.y * Q.y + P.x * Q.x) * den2⁻¹ }

/-- Natural-number scalar multiplication by repeated affine addition. -/
def smul (d : K) (P : EdPoint K) : Nat → EdPoint K
  | 0 => zero
  | n + 1 => add d (smul d P n) P

@[simp] theorem smul_zero (d : K) (P : EdPoint K) : smul d P 0 = zero := rfl

theorem smul_succ (d : K) (P : EdPoint K) (n : Nat) :
    smul d P (n + 1) = add d (smul d P n) P := rfl

end InvModel

section FieldModel

variable {K : Type*} [Field K]

theorem add_comm (d : K) (P Q : EdPoint K) : add d P Q = add d Q P := by
  ext <;> simp only [add] <;> ring_nf

theorem add_zero_right (d : K) (P : EdPoint K) : add d P zero = P := by
  ext <;> simp [add, zero]

theorem add_zero_left (d : K) (P : EdPoint K) : add d zero P = P := by
  rw [add_comm, add_zero_right]

theorem add_onCurve (d : K) {P Q : EdPoint K}
    (hP : onCurve d P) (hQ : onCurve d Q)
    (h1 : 1 + d * P.x * Q.x * P.y * Q.y ≠ 0)
    (h2 : 1 - d * P.x * Q.x * P.y * Q.y ≠ 0) :
    onCurve d (add d P Q) := by
  unfold onCurve add at *
  dsimp only
  grind

theorem add_neg_left (d : K) {P : EdPoint K} (hP : onCurve d P)
    (h1 : 1 - d * P.x * P.x * P.y * P.y ≠ 0)
    (h2 : 1 + d * P.x * P.x * P.y * P.y ≠ 0) :
    add d P (neg P) = zero := by
  unfold onCurve add neg zero at *
  dsimp only at *
  grind

theorem add_neg_right (d : K) {P : EdPoint K} (hP : onCurve d P)
    (h1 : 1 - d * P.x * P.x * P.y * P.y ≠ 0)
    (h2 : 1 + d * P.x * P.x * P.y * P.y ≠ 0) :
    add d (neg P) P = zero := by
  rw [add_comm]
  exact add_neg_left d hP h1 h2

theorem smul_one (d : K) (P : EdPoint K) : smul d P 1 = P := by
  rw [show (1 : Nat) = 0 + 1 from rfl, smul_succ, smul_zero, add_zero_left]

theorem smul_two (d : K) (P : EdPoint K) : smul d P 2 = add d P P := by
  rw [show (2 : Nat) = 1 + 1 from rfl, smul_succ, smul_one]

theorem smul_zero_point (d : K) (n : Nat) :
    smul d (zero : EdPoint K) n = zero := by
  induction n with
  | zero => rfl
  | succ n ih => rw [smul_succ, ih, add_zero_right]

end FieldModel

end EdPoint

/-! ### Complete Edwards addition and group law

The affine Edwards addition is complete when `a = -1` is a square and
`d` is not a square in the base field (Bernstein--Lange).  The proof
below first establishes the completeness of the `a = 1` law, including
associativity, and then transports it along the isomorphism
`(x, y) ↦ (√(-1) * x, y)` from `a = -1` to `a = 1`.

The `a = 1` group-law algebra is a standard polynomial certificate.  It
is kept private here; the public results are the `a = -1` completeness
and associativity theorems in `EdPoint`.
-/

namespace EdPoint

namespace EdwardsOne

variable {F : Type*} [Field F]

/-- The curve `x² + y² = 1 + d x² y²`. -/
private def OnCurve (d x y : F) : Prop := x ^ 2 + y ^ 2 = 1 + d * x ^ 2 * y ^ 2

/-- What makes the addition law complete. -/
private structure Params (d : F) : Prop where
  two : (2 : F) ≠ 0
  nonsq : ∀ r : F, r ^ 2 ≠ d

/-- The affine addition law (RFC 8032 §5.2.4, divided out). -/
private def addX (d x1 y1 x2 y2 : F) : F := (x1 * y2 + y1 * x2) / (1 + d * x1 * x2 * y1 * y2)

private def addY (d x1 y1 x2 y2 : F) : F := (y1 * y2 - x1 * x2) / (1 - d * x1 * x2 * y1 * y2)

section
variable {d x1 y1 x2 y2 : F}

private theorem sq_ne_one (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2) :
    (d * x1 * x2 * y1 * y2) ^ 2 ≠ 1 := by
  intro he2
  set e := d * x1 * x2 * y1 * y2 with he
  have e0 : e ≠ 0 := by rintro h; rw [h] at he2; simp at he2
  have hx1 : x1 ≠ 0 := by rintro rfl; apply e0; rw [he]; ring
  have hy1 : y1 ≠ 0 := by rintro rfl; apply e0; rw [he]; ring
  have hy2 : y2 ≠ 0 := by rintro rfl; apply e0; rw [he]; ring
  have key (σ : F) (hσ : σ ^ 2 = 1) :
      (x1 + σ * e * y1) ^ 2 = d * x1 ^ 2 * y1 ^ 2 * (x2 + σ * y2) ^ 2 := by
    unfold OnCurve at h1 h2
    linear_combination (y1 ^ 2 * e ^ 2 - d * x1 ^ 2 * y1 ^ 2 * y2 ^ 2) * hσ + (y1 ^ 2 - 1) * he2 +
      h1 - d * x1 ^ 2 * y1 ^ 2 * h2 + (e + d * x1 * x2 * y1 * y2 + 2 * σ * x1 * y1) * he
  have sq (σ : F) (hσ : σ ^ 2 = 1) (hne : x2 + σ * y2 ≠ 0) : False := by
    apply hP.nonsq ((x1 + σ * e * y1) / (x1 * y1 * (x2 + σ * y2)))
    rw [div_pow, key σ hσ]
    field_simp
  by_cases hp : x2 + 1 * y2 = 0
  · by_cases hm : x2 + (-1) * y2 = 0
    · apply hy2
      have : (2 : F) * y2 = 0 := by linear_combination hp - hm
      exact (mul_eq_zero.mp this).resolve_left hP.two
    · exact sq (-1) (by ring) hm
  · exact sq 1 (by ring) hp

private theorem den_add_ne (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2) :
    1 + d * x1 * x2 * y1 * y2 ≠ 0 := by
  intro h
  apply sq_ne_one hP h1 h2
  linear_combination (d * x1 * x2 * y1 * y2 - 1) * h

private theorem den_sub_ne (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2) :
    1 - d * x1 * x2 * y1 * y2 ≠ 0 := by
  intro h
  apply sq_ne_one hP h1 h2
  linear_combination (-1 - d * x1 * x2 * y1 * y2) * h

private theorem onCurve_add (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2) :
    OnCurve d (addX d x1 y1 x2 y2) (addY d x1 y1 x2 y2) := by
  have a := den_add_ne hP h1 h2
  have b := den_sub_ne hP h1 h2
  have key : (x1 * y2 + y1 * x2) ^ 2 * (1 - d * x1 * x2 * y1 * y2) ^ 2 +
      (y1 * y2 - x1 * x2) ^ 2 * (1 + d * x1 * x2 * y1 * y2) ^ 2 =
      (1 + d * x1 * x2 * y1 * y2) ^ 2 * (1 - d * x1 * x2 * y1 * y2) ^ 2 +
        d * (x1 * y2 + y1 * x2) ^ 2 * (y1 * y2 - x1 * x2) ^ 2 := by
    unfold OnCurve at h1 h2
    linear_combination (x2^2*(x2^2*(y2^2*(d*y2^2*(d*(d*x1^2*y1^2 + x1^2 + y1^2 - 1) + 2) + d*(-x1^2
      - y1^2) - 2) + 1) + y2^2*(-2*d + y2^2*(d*(-x1^2 - y1^2) - 2) + 4)) + y2^4) * h1 + (x2^2*(-x1^2
      - y1^2 + y2^2*(d + x1^2*(d*x1^2 - 2*d + 2) + y1^2*(d*y1^2 - 2*d + 2) - 2) + 1) + y2^2*(-x1^2 -
      y1^2 + 1) + 1) * h2
  unfold OnCurve addX addY
  rw [div_eq_mul_inv, div_eq_mul_inv]
  have h1 := mul_inv_cancel₀ a
  have h2 := mul_inv_cancel₀ b
  set u := (1 + d * x1 * x2 * y1 * y2)⁻¹
  set v := (1 - d * x1 * x2 * y1 * y2)⁻¹
  set X := x1 * y2 + y1 * x2
  set Y := y1 * y2 - x1 * x2
  set D1 := 1 + d * x1 * x2 * y1 * y2
  set D2 := 1 - d * x1 * x2 * y1 * y2
  linear_combination u ^ 2 * v ^ 2 * key + (D1*D2^2*u*v^2 - D1*Y^2*u*v^2 + D2^2*v^2 - Y^2*v^2) * h1
      + (-D2*X^2*u^2*v + D2*v - X^2*u^2 + 1) * h2

end

/-! ## Associativity -/

section
variable (d : F) {X Y δx δy a b : F}

private theorem frac_num (hx : δx ≠ 0) (hy : δy ≠ 0) (p q : F) :
    X / δx * p + Y / δy * q = (X * δy * p + Y * δx * q) / (δx * δy) := by
  field_simp

private theorem frac_den (hx : δx ≠ 0) (hy : δy ≠ 0) (c : F) :
    1 + c * (X / δx) * (Y / δy) = (δx * δy + c * X * Y) / (δx * δy) := by
  field_simp

private theorem addX_div_left (hx : δx ≠ 0) (hy : δy ≠ 0) :
    addX d (X / δx) (Y / δy) a b = (X * δy * b + Y * δx * a) / (δx * δy + d * X * Y * a * b) := by
  have hk : δx * δy ≠ 0 := mul_ne_zero hx hy
  unfold addX
  rw [frac_num hx hy, show 1 + d * (X / δx) * a * (Y / δy) * b = 1 + (d * a * b) * (X / δx) * (Y / δy)
    by ring, frac_den hx hy, div_div_div_cancel_right₀ hk]
  ring

private theorem addX_div_right (hx : δx ≠ 0) (hy : δy ≠ 0) :
    addX d a b (X / δx) (Y / δy) = (a * Y * δx + b * X * δy) / (δx * δy + d * a * X * b * Y) := by
  have hk : δx * δy ≠ 0 := mul_ne_zero hx hy
  unfold addX
  rw [show a * (Y / δy) + b * (X / δx) = X / δx * b + Y / δy * a by ring, frac_num hx hy,
    show 1 + d * a * (X / δx) * b * (Y / δy) = 1 + (d * a * b) * (X / δx) * (Y / δy) by ring,
    frac_den hx hy, div_div_div_cancel_right₀ hk]
  ring

end

section
variable {d x1 y1 x2 y2 x3 y3 : F}

private theorem add_assoc_x (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2)
    (h3 : OnCurve d x3 y3) :
    addX d (addX d x1 y1 x2 y2) (addY d x1 y1 x2 y2) x3 y3 =
      addX d x1 y1 (addX d x2 y2 x3 y3) (addY d x2 y2 x3 y3) := by
  have a12 := den_add_ne hP h1 h2
  have b12 := den_sub_ne hP h1 h2
  have a23 := den_add_ne hP h2 h3
  have b23 := den_sub_ne hP h2 h3
  have hL := den_add_ne hP (onCurve_add hP h1 h2) h3
  have hR := den_add_ne hP h1 (onCurve_add hP h2 h3)
  rw [show addX d (addX d x1 y1 x2 y2) (addY d x1 y1 x2 y2) x3 y3 = _ from addX_div_left d a12 b12,
    show addX d x1 y1 (addX d x2 y2 x3 y3) (addY d x2 y2 x3 y3) = _ from addX_div_right d a23 b23]
  unfold addX at hL hR
  unfold addY at hL hR
  rw [show 1 + d * ((x1 * y2 + y1 * x2) / (1 + d * x1 * x2 * y1 * y2)) * x3 *
      ((y1 * y2 - x1 * x2) / (1 - d * x1 * x2 * y1 * y2)) * y3 = 1 + (d * x3 * y3) *
      ((x1 * y2 + y1 * x2) / (1 + d * x1 * x2 * y1 * y2)) *
      ((y1 * y2 - x1 * x2) / (1 - d * x1 * x2 * y1 * y2)) by ring, frac_den a12 b12] at hL
  rw [show 1 + d * x1 * ((x2 * y3 + y2 * x3) / (1 + d * x2 * x3 * y2 * y3)) * y1 *
      ((y2 * y3 - x2 * x3) / (1 - d * x2 * x3 * y2 * y3)) = 1 + (d * x1 * y1) *
      ((x2 * y3 + y2 * x3) / (1 + d * x2 * x3 * y2 * y3)) *
      ((y2 * y3 - x2 * x3) / (1 - d * x2 * x3 * y2 * y3)) by ring, frac_den a23 b23] at hR
  have hL' := (div_ne_zero_iff.mp hL).1
  have hR' := (div_ne_zero_iff.mp hR).1
  rw [div_eq_div_iff (by convert hL' using 1; ring) (by convert hR' using 1; ring)]
  unfold OnCurve at h1 h2 h3
  linear_combination (d*(d*y2^3*(x2^4*x3*(x1*x3*y3 + y1*y3^2) + x2^3*x3*y2*(-x1*y3^2 + x3*y1*y3)) +
    y2*(x2^4*x3*(-x1*x3*y3 - y1*y3^2) + y2*(x2^3*(x3*(-x1*x3^2 + x1) + y1*y3*(y3^2 - 1)) +
    y2*(x2^2*(x3*(x3^2*y1 - y1) + y3*(x1*y3^2 - x1)) + x2*x3*y2*(x1*y3^2 - x3*y1*y3)))))) * h1 +
    (x3*(x1*x2*(x1^2 + y1^2 - 1) + x3^2*(x1*x2*(-x1^2 - y1^2 + 1) + y2*(x1^2*y1 + y1*(y1^2 - 1))) +
    y2*(-x1^2*y1 + y1*(1 - y1^2))) + y3*(x1*y2*(-x1^2 - y1^2 + 1) + x2*(-x1^2*y1 + y1*(1 - y1^2)) +
    x3^2*(d*y2*(x1*x2^2*(x1^2 + y1^2 - 1) + x2*y2*(x1^2*y1 + y1*(y1^2 - 1))) + x1*y2*(x1^2 + y1^2 -
    1) + x2*(x1^2*y1 + y1*(y1^2 - 1))) + y3*(x3*(d*x3^2*(d*y2*(-x1^2*x2^2*y1 + x1*x2*y1^2*y2) +
    x1*x2*(x1^2 + y1^2 - 1) + y2*(-x1^2*y1 + y1*(1 - y1^2))) + d*y2*(x1*x2*y2*(-x1^2 - y1^2 + 1) +
    x2^2*(x1^2*y1 + y1*(y1^2 - 1))) + x1*x2*(-x1^2 - y1^2 + 1) + y2*(x1^2*y1 + y1*(y1^2 - 1))) +
    y3*(d*x3^2*(d*y2*(-x1^2*x2*y1*y2 - x1*x2^2*y1^2) + x1*y2*(-x1^2 - y1^2 + 1) + x2*(-x1^2*y1 +
    y1*(1 - y1^2))) + x1*y2*(x1^2 + y1^2 - 1) + x2*(x1^2*y1 + y1*(y1^2 - 1)))))) * h2 +
    (x3*(x2*(x1*x2^2*(x1^2 + y1^2 - 1) + x1*(-x1^2 - y1^2 + 1)) + y2*(x1^2*y1 + x2^2*(x1^2*y1*(d -
    1) + y1*(1 - y1^2)) + y1*(y1^2 - 1) + y2*(x1*x2*(x1^2 + y1^2*(1 - d) - 1) + y2*(-x1^2*y1 + y1*(1
    - y1^2))))) + y3*(x2*(x1^2*y1 + x2^2*(-x1^2*y1 + y1*(1 - y1^2)) + y1*(y1^2 - 1)) +
    y2*(x1*x2^2*(-x1^2 + y1^2*(d - 1) + 1) + x1*(x1^2 + y1^2 - 1) + y2*(x1*y2*(-x1^2 - y1^2 + 1) +
    x2*(x1^2*y1*(d - 1) + y1*(1 - y1^2)))))) * h3

/-- `addY` is `addX` with the second point turned by `(x, y) ↦ (y, -x)`, the
translation by the point `(1, 0)`. -/
private theorem addY_eq_addX : addY d x1 y1 x2 y2 = addX d x1 y1 y2 (-x2) := by
  unfold addX addY
  rw [show x1 * -x2 + y1 * y2 = y1 * y2 - x1 * x2 by ring,
    show 1 + d * x1 * y2 * y1 * -x2 = 1 - d * x1 * x2 * y1 * y2 by ring]

private theorem addY_turn : addY d x1 y1 y2 (-x2) = -addX d x1 y1 x2 y2 := by
  unfold addX addY
  rw [show y1 * -x2 - x1 * y2 = -(x1 * y2 + y1 * x2) by ring,
    show 1 - d * x1 * y2 * y1 * -x2 = 1 + d * x1 * x2 * y1 * y2 by ring, neg_div]

private theorem onCurve_turn (h : OnCurve d x1 y1) : OnCurve d y1 (-x1) := by
  unfold OnCurve at *; linear_combination h

/-- Associativity of `addY`, from that of `addX` with the third point turned
(`addY_eq_addX`): turning commutes with adding (`addY_turn`). -/
private theorem add_assoc_y (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2)
    (h3 : OnCurve d x3 y3) :
    addY d (addX d x1 y1 x2 y2) (addY d x1 y1 x2 y2) x3 y3 =
      addY d x1 y1 (addX d x2 y2 x3 y3) (addY d x2 y2 x3 y3) := by
  rw [addY_eq_addX, add_assoc_x hP h1 h2 (onCurve_turn h3), ← addY_eq_addX, addY_turn,
    addY_eq_addX (x2 := addX d x2 y2 x3 y3)]

end
end EdwardsOne

private theorem onCurve_transform {K : Type*} [Field K] {d r : K} (hr : r ^ 2 = -1)
    {P : EdPoint K} (hP : onCurve d P) :
    EdwardsOne.OnCurve (-d) (r * P.x) P.y := by
  have h := hP
  unfold EdPoint.onCurve at h
  unfold EdwardsOne.OnCurve
  rw [show (r * P.x) ^ 2 = -P.x ^ 2 by rw [mul_pow, hr]; ring]
  linear_combination h

private theorem not_isSquare_neg {K : Type*} [Field K] {d : K}
    (hneg : IsSquare (-1 : K)) (hd : ¬ IsSquare d) : ¬ IsSquare (-d) := by
  intro h
  obtain ⟨r, hr⟩ := hneg
  obtain ⟨s, hs⟩ := h
  refine hd ⟨r * s, ?_⟩
  calc
    d = -(-d) := by ring
    _ = -(s * s) := by rw [hs]
    _ = (r * r) * (s * s) := by rw [← hr]; ring
    _ = (r * s) * (r * s) := by ring

theorem add_denominators_ne_zero {K : Type*} [Field K] {d : K}
    (hneg : IsSquare (-1 : K)) (hd : ¬ IsSquare d) (h2 : (2 : K) ≠ 0)
    {P Q : EdPoint K} (hP : onCurve d P) (hQ : onCurve d Q) :
    1 + d * P.x * Q.x * P.y * Q.y ≠ 0 ∧
    1 - d * P.x * Q.x * P.y * Q.y ≠ 0 := by
  have hnd := not_isSquare_neg hneg hd
  obtain ⟨r, hr0⟩ := hneg
  have hr : r ^ 2 = -1 := by rw [sq, ← hr0]
  have hpar : EdwardsOne.Params (-d) := by
    refine ⟨h2, ?_⟩
    intro s hs
    apply hnd
    refine ⟨s, ?_⟩
    rw [sq] at hs
    exact hs.symm
  have hP' := onCurve_transform (d := d) (r := r) hr hP
  have hQ' := onCurve_transform (d := d) (r := r) hr hQ
  have h1 := EdwardsOne.den_add_ne hpar hP' hQ'
  have h2' := EdwardsOne.den_sub_ne hpar hP' hQ'
  constructor
  · have heq : 1 + (-d) * (r * P.x) * (r * Q.x) * P.y * Q.y =
        1 + d * P.x * Q.x * P.y * Q.y := by
      calc
        _ = 1 + (-d) * (r * r) * (P.x * Q.x * P.y * Q.y) := by ring
        _ = 1 + d * P.x * Q.x * P.y * Q.y := by rw [← hr0]; ring
    rw [heq] at h1
    exact h1
  · have heq : 1 - (-d) * (r * P.x) * (r * Q.x) * P.y * Q.y =
        1 - d * P.x * Q.x * P.y * Q.y := by
      calc
        _ = 1 - (-d) * (r * r) * (P.x * Q.x * P.y * Q.y) := by ring
        _ = 1 - d * P.x * Q.x * P.y * Q.y := by rw [← hr0]; ring
    rw [heq] at h2'
    exact h2'

theorem add_onCurve_complete {K : Type*} [Field K] {d : K}
    (hneg : IsSquare (-1 : K)) (hd : ¬ IsSquare d) (h2 : (2 : K) ≠ 0)
    {P Q : EdPoint K} (hP : onCurve d P) (hQ : onCurve d Q) :
    onCurve d (add d P Q) := by
  obtain ⟨hden1, hden2⟩ := add_denominators_ne_zero hneg hd h2 hP hQ
  exact add_onCurve d hP hQ hden1 hden2

private theorem add_denominators_ne_zero_root {K : Type*} [Field K] {d : K}
    (r : K) (hr : r ^ 2 = -1) (hd : ¬ IsSquare d) (h2 : (2 : K) ≠ 0)
    {P Q : EdPoint K} (hP : onCurve d P) (hQ : onCurve d Q) :
    1 + d * P.x * Q.x * P.y * Q.y ≠ 0 ∧
    1 - d * P.x * Q.x * P.y * Q.y ≠ 0 := by
  have hneg : IsSquare (-1 : K) := by
    refine ⟨r, ?_⟩
    rw [sq] at hr
    exact hr.symm
  exact add_denominators_ne_zero hneg hd h2 hP hQ

private theorem transform_add_root {K : Type*} [Field K] {d : K}
    (r : K) (hr : r ^ 2 = -1) (hd : ¬ IsSquare d) (h2 : (2 : K) ≠ 0)
    {P Q : EdPoint K} (hP : onCurve d P) (hQ : onCurve d Q) :
    r * (add d P Q).x =
      EdwardsOne.addX (-d) (r * P.x) P.y (r * Q.x) Q.y ∧
    (add d P Q).y =
      EdwardsOne.addY (-d) (r * P.x) P.y (r * Q.x) Q.y := by
  have hneg : IsSquare (-1 : K) := by
    refine ⟨r, ?_⟩
    rw [sq] at hr
    exact hr.symm
  have hden := add_denominators_ne_zero hneg hd h2 hP hQ
  constructor
  · have heq : 1 + (-d) * (r * P.x) * (r * Q.x) * P.y * Q.y =
        1 + d * P.x * Q.x * P.y * Q.y := by
      calc
        _ = 1 + (-d) * (r * r) * (P.x * Q.x * P.y * Q.y) := by ring
        _ = 1 + d * P.x * Q.x * P.y * Q.y := by rw [sq] at hr; rw [hr]; ring
    unfold EdPoint.add EdwardsOne.addX
    dsimp only
    rw [heq]
    field_simp [hden.1]
  · have heq : 1 - (-d) * (r * P.x) * (r * Q.x) * P.y * Q.y =
        1 - d * P.x * Q.x * P.y * Q.y := by
      calc
        _ = 1 - (-d) * (r * r) * (P.x * Q.x * P.y * Q.y) := by ring
        _ = 1 - d * P.x * Q.x * P.y * Q.y := by rw [sq] at hr; rw [hr]; ring
    unfold EdPoint.add EdwardsOne.addY
    dsimp only
    rw [heq]
    field_simp [hden.2]
    rw [hr]
    ring

theorem add_assoc {K : Type*} [Field K] {d : K}
    (hneg : IsSquare (-1 : K)) (hd : ¬ IsSquare d) (h2 : (2 : K) ≠ 0)
    {P Q R : EdPoint K} (hP : onCurve d P) (hQ : onCurve d Q) (hR : onCurve d R) :
    add d (add d P Q) R = add d P (add d Q R) := by
  obtain ⟨r, hr0⟩ := hneg
  have hr : r ^ 2 = -1 := by rw [sq, ← hr0]
  have hrne : r ≠ 0 := by
    intro hzero
    have : (-1 : K) = 0 := by rw [hr0, hzero]; ring
    exact (neg_ne_zero.mpr one_ne_zero) this
  have hneg0 : IsSquare (-1 : K) := ⟨r, hr0⟩
  have hnd := not_isSquare_neg hneg0 hd
  have hpar : EdwardsOne.Params (-d) := by
    refine ⟨h2, ?_⟩
    intro s hs
    apply hnd
    refine ⟨s, ?_⟩
    rw [sq] at hs
    exact hs.symm
  have hP' := onCurve_transform (d := d) (r := r) hr hP
  have hQ' := onCurve_transform (d := d) (r := r) hr hQ
  have hR' := onCurve_transform (d := d) (r := r) hr hR
  have hPQden := add_denominators_ne_zero_root r hr hd h2 hP hQ
  have hPQon : onCurve d (add d P Q) := add_onCurve d hP hQ hPQden.1 hPQden.2
  have hQRden := add_denominators_ne_zero_root r hr hd h2 hQ hR
  have hQRon : onCurve d (add d Q R) := add_onCurve d hQ hR hQRden.1 hQRden.2
  have hA := transform_add_root r hr hd h2 hP hQ
  have hB := transform_add_root r hr hd h2 hPQon hR
  have hC := transform_add_root r hr hd h2 hQ hR
  have hD := transform_add_root r hr hd h2 hP hQRon
  have hx : r * (add d (add d P Q) R).x = r * (add d P (add d Q R)).x := by
    rw [hB.1, hD.1, hA.1, hA.2, hC.1, hC.2]
    exact EdwardsOne.add_assoc_x hpar hP' hQ' hR'
  have hy : (add d (add d P Q) R).y = (add d P (add d Q R)).y := by
    rw [hB.2, hD.2, hA.1, hA.2, hC.1, hC.2]
    exact EdwardsOne.add_assoc_y hpar hP' hQ' hR'
  ext
  · exact mul_left_cancel₀ hrne hx
  · exact hy


theorem add_neg_left_complete {K : Type*} [Field K] {d : K}
    (hneg : IsSquare (-1 : K)) (hd : ¬ IsSquare d) (h2 : (2 : K) ≠ 0)
    {P : EdPoint K} (hP : onCurve d P) :
    add d P (neg P) = zero := by
  have hden := add_denominators_ne_zero hneg hd h2 hP (onCurve_neg d hP)
  apply add_neg_left d hP
  · intro h1
    apply hden.1
    simp only [neg_x, neg_y]
    linear_combination h1
  · intro h2'
    apply hden.2
    simp only [neg_x, neg_y]
    linear_combination h2'

theorem add_neg_right_complete {K : Type*} [Field K] {d : K}
    (hneg : IsSquare (-1 : K)) (hd : ¬ IsSquare d) (h2 : (2 : K) ≠ 0)
    {P : EdPoint K} (hP : onCurve d P) :
    add d (neg P) P = zero := by
  rw [EdPoint.add_comm d (neg P) P]
  exact add_neg_left_complete hneg hd h2 hP

end EdPoint

/-- An affine point in the Ed25519 model. -/
abbrev Ed25519Point := EdPoint Curve25519Field

/-- The Ed25519 twisted Edwards curve equation with `a = -1`. -/
def ed25519OnCurve (P : Ed25519Point) : Prop :=
  -P.x ^ 2 + P.y ^ 2 = 1 + ed25519D * P.x ^ 2 * P.y ^ 2

/-- The Ed25519 identity point. -/
def ed25519Zero : Ed25519Point := EdPoint.zero

/-- The Ed25519 affine negation. -/
def ed25519Neg (P : Ed25519Point) : Ed25519Point := EdPoint.neg P

/-- The Ed25519 affine addition. -/
def ed25519Add (P Q : Ed25519Point) : Ed25519Point := EdPoint.add ed25519D P Q

/-- The Ed25519 doubling formula. -/
def ed25519Double (P : Ed25519Point) : Ed25519Point := ed25519Add P P

/-- Ed25519 natural-number scalar multiplication by repeated addition. -/
def ed25519Smul (n : Nat) (P : Ed25519Point) : Ed25519Point := EdPoint.smul ed25519D P n

/-- The standard Ed25519 base point. -/
def ed25519BasePoint : Ed25519Point := ⟨ed25519BaseX, ed25519BaseY⟩

theorem ed25519BasePoint_onCurve : ed25519OnCurve ed25519BasePoint := by
  unfold ed25519OnCurve ed25519BasePoint
  decide

theorem ed25519OnCurve_zero : ed25519OnCurve ed25519Zero := by
  simp [ed25519OnCurve, ed25519Zero, EdPoint.zero]

theorem ed25519OnCurve_neg {P : Ed25519Point} (hP : ed25519OnCurve P) :
    ed25519OnCurve (ed25519Neg P) := by
  simpa [ed25519OnCurve, ed25519Neg, EdPoint.neg] using hP

theorem ed25519Neg_neg (P : Ed25519Point) : ed25519Neg (ed25519Neg P) = P :=
  EdPoint.neg_neg P

theorem ed25519Add_comm (P Q : Ed25519Point) : ed25519Add P Q = ed25519Add Q P :=
  by
    ext <;> simp only [ed25519Add, EdPoint.add] <;> ring_nf

theorem ed25519Smul_zero (P : Ed25519Point) : ed25519Smul 0 P = ed25519Zero := rfl

theorem ed25519Smul_succ (n : Nat) (P : Ed25519Point) :
    ed25519Smul (n + 1) P = ed25519Add (ed25519Smul n P) P := rfl

/-! ### Concrete Ed25519 curve laws

The primality proof `curve25519P_prime` gives the `Field` instance, so the
generic field results specialize to the concrete Ed25519 curve.  The
quadratic-character proofs `ed25519D_not_isSquare` and
`ed25519_neg_one_isSquare` discharge the completeness hypotheses of the
generic group-law theorems.  The on-curve points therefore form the
`AddCommGroup` `Ed25519CurvePoint` defined below.
-/

theorem ed25519Add_zero_right (P : Ed25519Point) :
    ed25519Add P ed25519Zero = P := EdPoint.add_zero_right ed25519D P

theorem ed25519Add_zero_left (P : Ed25519Point) :
    ed25519Add ed25519Zero P = P := EdPoint.add_zero_left ed25519D P

theorem ed25519Add_onCurve {P Q : Ed25519Point}
    (hP : ed25519OnCurve P) (hQ : ed25519OnCurve Q)
    (h1 : 1 + ed25519D * P.x * Q.x * P.y * Q.y ≠ 0)
    (h2 : 1 - ed25519D * P.x * Q.x * P.y * Q.y ≠ 0) :
    ed25519OnCurve (ed25519Add P Q) :=
  EdPoint.add_onCurve ed25519D hP hQ h1 h2

/-- The two denominators of the Ed25519 addition law never vanish.  The
completeness conditions are supplied by `ed25519D_not_isSquare` and
`ed25519_neg_one_isSquare`. -/
theorem ed25519Add_denominators_ne_zero {P Q : Ed25519Point}
    (hP : ed25519OnCurve P) (hQ : ed25519OnCurve Q) :
    1 + ed25519D * P.x * Q.x * P.y * Q.y ≠ 0 ∧
    1 - ed25519D * P.x * Q.x * P.y * Q.y ≠ 0 :=
  EdPoint.add_denominators_ne_zero ed25519_neg_one_isSquare ed25519D_not_isSquare
    curve25519Field_two_ne_zero hP hQ

/-- Closure of the Ed25519 affine addition without denominator hypotheses. -/
theorem ed25519Add_onCurve_complete {P Q : Ed25519Point}
    (hP : ed25519OnCurve P) (hQ : ed25519OnCurve Q) :
    ed25519OnCurve (ed25519Add P Q) :=
  EdPoint.add_onCurve_complete ed25519_neg_one_isSquare ed25519D_not_isSquare
    curve25519Field_two_ne_zero hP hQ

/-- The affine Ed25519 addition is associative on curve points. -/
theorem ed25519Add_assoc {P Q R : Ed25519Point}
    (hP : ed25519OnCurve P) (hQ : ed25519OnCurve Q) (hR : ed25519OnCurve R) :
    ed25519Add (ed25519Add P Q) R = ed25519Add P (ed25519Add Q R) :=
  EdPoint.add_assoc ed25519_neg_one_isSquare ed25519D_not_isSquare
    curve25519Field_two_ne_zero hP hQ hR

theorem ed25519Add_neg_left {P : Ed25519Point} (hP : ed25519OnCurve P)
    (h1 : 1 - ed25519D * P.x * P.x * P.y * P.y ≠ 0)
    (h2 : 1 + ed25519D * P.x * P.x * P.y * P.y ≠ 0) :
    ed25519Add P (ed25519Neg P) = ed25519Zero :=
  EdPoint.add_neg_left ed25519D hP h1 h2

/-- The inverse law without denominator hypotheses. -/
theorem ed25519Add_neg_left_complete {P : Ed25519Point} (hP : ed25519OnCurve P) :
    ed25519Add P (ed25519Neg P) = ed25519Zero :=
  EdPoint.add_neg_left_complete ed25519_neg_one_isSquare ed25519D_not_isSquare
    curve25519Field_two_ne_zero hP

theorem ed25519Add_neg_right_complete {P : Ed25519Point} (hP : ed25519OnCurve P) :
    ed25519Add (ed25519Neg P) P = ed25519Zero :=
  EdPoint.add_neg_right_complete ed25519_neg_one_isSquare ed25519D_not_isSquare
    curve25519Field_two_ne_zero hP

theorem ed25519BasePoint_add_neg :
    ed25519Add ed25519BasePoint (ed25519Neg ed25519BasePoint) = ed25519Zero := by
  apply ed25519Add_neg_left ed25519BasePoint_onCurve
  · decide
  · decide

theorem ed25519Smul_one (P : Ed25519Point) : ed25519Smul 1 P = P :=
  EdPoint.smul_one ed25519D P

theorem ed25519Smul_two (P : Ed25519Point) :
    ed25519Smul 2 P = ed25519Double P :=
  EdPoint.smul_two ed25519D P

theorem ed25519Smul_zero_point (n : Nat) :
    ed25519Smul n ed25519Zero = ed25519Zero :=
  EdPoint.smul_zero_point ed25519D n

/-! ### The complete group of Ed25519 affine points

The affine addition is complete and associative on the points of the
Ed25519 curve, so the on-curve points form an `AddCommGroup`.  This is the
concrete instantiation that was previously left as an assumption in the
`PointLayer` interface; the base-point order and the point encoding are
still separate hypotheses of that interface. -/

/-- An affine point of the Ed25519 curve, carrying its curve-equation proof. -/
abbrev Ed25519CurvePoint := {P : Ed25519Point // ed25519OnCurve P}

namespace Ed25519CurvePoint

instance : Zero Ed25519CurvePoint :=
  ⟨⟨ed25519Zero, ed25519OnCurve_zero⟩⟩

instance : Neg Ed25519CurvePoint :=
  ⟨fun P => ⟨ed25519Neg P.1, ed25519OnCurve_neg P.2⟩⟩

instance : Add Ed25519CurvePoint :=
  ⟨fun P Q => ⟨ed25519Add P.1 Q.1, ed25519Add_onCurve_complete P.2 Q.2⟩⟩

@[simp] theorem zero_val : (0 : Ed25519CurvePoint).1 = ed25519Zero := rfl

@[simp] theorem neg_val (P : Ed25519CurvePoint) :
    (-P).1 = ed25519Neg P.1 := rfl

@[simp] theorem add_val (P Q : Ed25519CurvePoint) :
    (P + Q).1 = ed25519Add P.1 Q.1 := rfl

instance : AddCommGroup Ed25519CurvePoint where
  add_assoc P Q R := by
    apply Subtype.ext
    exact ed25519Add_assoc P.2 Q.2 R.2
  zero_add P := by
    apply Subtype.ext
    exact ed25519Add_zero_left P.1
  add_zero P := by
    apply Subtype.ext
    exact ed25519Add_zero_right P.1
  add_comm P Q := by
    apply Subtype.ext
    exact ed25519Add_comm P.1 Q.1
  neg_add_cancel P := by
    apply Subtype.ext
    exact ed25519Add_neg_right_complete P.2
  nsmul := nsmulRec
  zsmul := zsmulRec

end Ed25519CurvePoint

/-! ## Ed25519 base-point order

The scalar multiplication in the certificate below is carried out in
projective Edwards coordinates, so the kernel only performs field
multiplications and additions (no field inversions).  The final `decide`
checks `[L]B` has projective coordinates `(0 : 1 : 1)`, i.e. the identity.
-/

private structure ProjPoint where
  X : Curve25519Field
  Y : Curve25519Field
  Z : Curve25519Field

private def projAdd (P Q : ProjPoint) : ProjPoint :=
  let C := P.Z * Q.Z
  let D := ed25519D * P.X * Q.X * P.Y * Q.Y
  let Z2 := C ^ 2
  ⟨(P.X * Q.Y + P.Y * Q.X) * C * (Z2 - D),
   (P.Y * Q.Y + P.X * Q.X) * C * (Z2 + D),
   Z2 * Z2 - D * D⟩

private lemma ed25519Add_x (P Q : Ed25519Point) :
    (ed25519Add P Q).x =
      (P.x * Q.y + P.y * Q.x) / (1 + ed25519D * P.x * Q.x * P.y * Q.y) := by
  rfl

private lemma ed25519Add_y (P Q : Ed25519Point) :
    (ed25519Add P Q).y =
      (P.y * Q.y + P.x * Q.x) / (1 - ed25519D * P.x * Q.x * P.y * Q.y) := by
  rfl

private lemma projAdd_spec {P Q : ProjPoint} {A B : Ed25519CurvePoint}
    (hZP : P.Z ≠ 0) (hZQ : Q.Z ≠ 0)
    (hxA : A.1.x = P.X / P.Z) (hyA : A.1.y = P.Y / P.Z)
    (hxB : B.1.x = Q.X / Q.Z) (hyB : B.1.y = Q.Y / Q.Z) :
    (projAdd P Q).Z ≠ 0 ∧
      (A + B).1.x = (projAdd P Q).X / (projAdd P Q).Z ∧
      (A + B).1.y = (projAdd P Q).Y / (projAdd P Q).Z := by
  have hPXA : P.X = A.1.x * P.Z := by
    rw [hxA]
    exact (div_mul_cancel₀ P.X hZP).symm
  have hPYA : P.Y = A.1.y * P.Z := by
    rw [hyA]
    exact (div_mul_cancel₀ P.Y hZP).symm
  have hQXB : Q.X = B.1.x * Q.Z := by
    rw [hxB]
    exact (div_mul_cancel₀ Q.X hZQ).symm
  have hQYB : Q.Y = B.1.y * Q.Z := by
    rw [hyB]
    exact (div_mul_cancel₀ Q.Y hZQ).symm
  let C := P.Z * Q.Z
  let D := ed25519D * P.X * Q.X * P.Y * Q.Y
  have hC : C ≠ 0 := mul_ne_zero hZP hZQ
  have hden1 : 1 + ed25519D * A.1.x * B.1.x * A.1.y * B.1.y ≠ 0 :=
    (ed25519Add_denominators_ne_zero A.2 B.2).1
  have hden2 : 1 - ed25519D * A.1.x * B.1.x * A.1.y * B.1.y ≠ 0 :=
    (ed25519Add_denominators_ne_zero A.2 B.2).2
  have hC2 : C ^ 2 ≠ 0 := pow_ne_zero 2 hC
  have hminus : C ^ 2 - D =
      C ^ 2 * (1 - ed25519D * A.1.x * B.1.x * A.1.y * B.1.y) := by
    dsimp [C, D]
    rw [hPXA, hPYA, hQXB, hQYB]
    ring
  have hplus : C ^ 2 + D =
      C ^ 2 * (1 + ed25519D * A.1.x * B.1.x * A.1.y * B.1.y) := by
    dsimp [C, D]
    rw [hPXA, hPYA, hQXB, hQYB]
    ring
  have hRX : (projAdd P Q).X =
      (A.1.x * B.1.y + A.1.y * B.1.x) * C ^ 4 *
        (1 - ed25519D * A.1.x * B.1.x * A.1.y * B.1.y) := by
    dsimp [projAdd, C, D]
    rw [hPXA, hPYA, hQXB, hQYB]
    ring
  have hRY : (projAdd P Q).Y =
      (A.1.y * B.1.y + A.1.x * B.1.x) * C ^ 4 *
        (1 + ed25519D * A.1.x * B.1.x * A.1.y * B.1.y) := by
    dsimp [projAdd, C, D]
    rw [hPXA, hPYA, hQXB, hQYB]
    ring
  have hRZ : (projAdd P Q).Z =
      C ^ 4 * (1 - ed25519D * A.1.x * B.1.x * A.1.y * B.1.y) *
        (1 + ed25519D * A.1.x * B.1.x * A.1.y * B.1.y) := by
    dsimp [projAdd, C, D]
    rw [hPXA, hPYA, hQXB, hQYB]
    ring
  have hZneq : (projAdd P Q).Z ≠ 0 := by
    rw [hRZ]
    exact mul_ne_zero (mul_ne_zero (pow_ne_zero 4 hC) hden2) hden1
  refine ⟨hZneq, ?_, ?_⟩
  · rw [Ed25519CurvePoint.add_val, ed25519Add_x]
    apply (div_eq_div_iff hden1 hZneq).mpr
    rw [hRX, hRZ]
    ring
  · rw [Ed25519CurvePoint.add_val, ed25519Add_y]
    apply (div_eq_div_iff hden2 hZneq).mpr
    rw [hRY, hRZ]
    ring

private def projBase : ProjPoint := ⟨ed25519BaseX, ed25519BaseY, 1⟩

private def projSmulBits (P : ProjPoint) : List Nat → ProjPoint
  | [] => ⟨0, 1, 1⟩
  | b :: bs =>
      let P2 := projAdd P P
      let rest := projSmulBits P2 bs
      if b = 1 then projAdd rest P else rest

private def affineSmulBits (A : Ed25519CurvePoint) : List Nat → Ed25519CurvePoint
  | [] => 0
  | b :: bs =>
      let A2 := A + A
      let rest := affineSmulBits A2 bs
      if b = 1 then rest + A else rest

private lemma projSmulBits_spec (P : ProjPoint) (A : Ed25519CurvePoint)
    (hZ : P.Z ≠ 0) (hxA : A.1.x = P.X / P.Z) (hyA : A.1.y = P.Y / P.Z)
    (bits : List Nat) :
    (projSmulBits P bits).Z ≠ 0 ∧
      (affineSmulBits A bits).1.x =
        (projSmulBits P bits).X / (projSmulBits P bits).Z ∧
      (affineSmulBits A bits).1.y =
        (projSmulBits P bits).Y / (projSmulBits P bits).Z := by
  induction bits generalizing P A with
  | nil =>
      refine ⟨by simp [projSmulBits], ?_, ?_⟩
      · simp [affineSmulBits, projSmulBits, ed25519Zero]
      · simp [affineSmulBits, projSmulBits, ed25519Zero]
  | cons b bs ih =>
      have hstep := projAdd_spec (P := P) (Q := P) (A := A) (B := A) hZ hZ hxA hyA hxA hyA
      have hspec2 := ih (P := projAdd P P) (A := A + A) hstep.1 hstep.2.1 hstep.2.2
      by_cases hb : b = 1
      · have hstep2 := projAdd_spec (P := projSmulBits (projAdd P P) bs)
          (Q := P) (A := affineSmulBits (A + A) bs) (B := A)
          hspec2.1 hZ hspec2.2.1 hspec2.2.2 hxA hyA
        simpa [projSmulBits, affineSmulBits, hb] using hstep2
      · simpa [projSmulBits, affineSmulBits, hb] using hspec2

private lemma affineSmulBits_eq_ofDigits (A : Ed25519CurvePoint) :
    ∀ (bits : List Nat), (∀ b ∈ bits, b = 0 ∨ b = 1) →
      affineSmulBits A bits = (Nat.ofDigits 2 bits) • A := by
  intro bits
  induction bits generalizing A with
  | nil =>
      intro _
      simp [affineSmulBits]
  | cons b bs ih =>
      intro hb
      have hbb : b = 0 ∨ b = 1 := hb b (by simp)
      have hbs : ∀ x ∈ bs, x = 0 ∨ x = 1 := fun x hx => hb x (by simp [hx])
      have ih' := ih (A + A) hbs
      simp only [affineSmulBits]
      rw [ih']
      rcases hbb with rfl | rfl
      · simp [Nat.ofDigits_cons, ← add_nsmul, two_mul]
      · simp [Nat.ofDigits_cons, two_mul]
        rw [add_nsmul, one_nsmul]
        rw [add_nsmul]
        abel

private def ed25519OrderBits : List Nat := Nat.digits 2 ed25519Order

private lemma ed25519OrderBits_binary : ∀ b ∈ ed25519OrderBits, b = 0 ∨ b = 1 := by
  intro b hb
  have hb' : b ∈ Nat.digits 2 ed25519Order := by
    simpa [ed25519OrderBits] using hb
  have h := Nat.digits_lt_base (by decide : 1 < 2) hb'
  omega

/-- The standard Ed25519 base point as an element of the complete group
`Ed25519CurvePoint`. -/
def ed25519CurveBasePoint : Ed25519CurvePoint :=
  ⟨ed25519BasePoint, ed25519BasePoint_onCurve⟩

/-- The concrete Ed25519 base point is not the identity. -/
theorem ed25519CurveBasePoint_ne_zero : ed25519CurveBasePoint ≠ 0 := by
  intro h
  have hx := congrArg (fun P : Ed25519CurvePoint => P.1.x) h
  have hx' : (ed25519BaseX : Curve25519Field) = 0 := by
    simpa [ed25519CurveBasePoint, ed25519BasePoint, ed25519Zero] using hx
  exact (by decide : (ed25519BaseX : Curve25519Field) ≠ 0) hx'

private lemma ed25519OrderBits_ofDigits : Nat.ofDigits 2 ed25519OrderBits = ed25519Order := by
  simp [ed25519OrderBits, Nat.ofDigits_digits]

/-- The Ed25519 base point has order dividing `ed25519Order`: `[L]B = 0`. -/
theorem ed25519CurveBasePoint_nsmul_order :
    ed25519Order • ed25519CurveBasePoint = 0 := by
  have hZ : projBase.Z ≠ 0 := by norm_num [projBase]
  have hx : ed25519CurveBasePoint.1.x = projBase.X / projBase.Z := by
    simp [projBase, ed25519CurveBasePoint, ed25519BasePoint]
  have hy : ed25519CurveBasePoint.1.y = projBase.Y / projBase.Z := by
    simp [projBase, ed25519CurveBasePoint, ed25519BasePoint]
  have hspec := projSmulBits_spec projBase ed25519CurveBasePoint hZ hx hy ed25519OrderBits
  have hX0 : (projSmulBits projBase ed25519OrderBits).X = 0 := by decide
  have hYZ : (projSmulBits projBase ed25519OrderBits).Y =
      (projSmulBits projBase ed25519OrderBits).Z := by decide
  have hAeq : affineSmulBits ed25519CurveBasePoint ed25519OrderBits = 0 := by
    apply Subtype.ext
    rw [Ed25519CurvePoint.zero_val]
    unfold ed25519Zero
    apply EdPoint.ext
    · simp only [EdPoint.zero_x]
      rw [hspec.2.1, hX0]
      simp
    · simp only [EdPoint.zero_y]
      rw [hspec.2.2, hYZ]
      exact div_self hspec.1
  have hsmul := affineSmulBits_eq_ofDigits ed25519CurveBasePoint ed25519OrderBits
    ed25519OrderBits_binary
  rw [ed25519OrderBits_ofDigits] at hsmul
  rw [← hsmul]
  exact hAeq

/-- The Ed25519 base point has exact order `ed25519Order`. -/
theorem ed25519CurveBasePoint_exact_order :
    ∀ k : Nat, 1 ≤ k → k < ed25519Order → k • ed25519CurveBasePoint ≠ 0 := by
  have hL := ed25519CurveBasePoint_nsmul_order
  have horder_dvd : addOrderOf ed25519CurveBasePoint ∣ ed25519Order :=
    addOrderOf_dvd_of_nsmul_eq_zero hL
  have horder_ne1 : addOrderOf ed25519CurveBasePoint ≠ 1 := by
    intro h
    have hzero : ed25519CurveBasePoint = 0 := AddMonoid.addOrderOf_eq_one_iff.mp h
    exact ed25519CurveBasePoint_ne_zero hzero
  have horder_eq : addOrderOf ed25519CurveBasePoint = ed25519Order := by
    rcases (Nat.dvd_prime ed25519Order_prime).mp horder_dvd with h | h
    · exact absurd h horder_ne1
    · exact h
  intro k hk hlt hk0
  have hkdvd : ed25519Order ∣ k := by
    rw [← horder_eq]
    exact addOrderOf_dvd_of_nsmul_eq_zero hk0
  have hle : ed25519Order ≤ k := Nat.le_of_dvd (by omega) hkdvd
  omega


/-! ## The Montgomery curve model -/

/-- An affine point on the Montgomery curve `v^2 = u^3 + A u^2 + u`. -/
structure MontgomeryPoint (K : Type*) where
  /-- u-coordinate (the x-coordinate of X25519). -/
  u : K
  /-- v-coordinate. -/
  v : K

@[ext] theorem MontgomeryPoint.ext {K : Type*} {P Q : MontgomeryPoint K}
    (hu : P.u = Q.u) (hv : P.v = Q.v) : P = Q := by
  cases P
  cases Q
  simp_all

/-- The Montgomery curve equation with `B = 1`. -/
def montgomeryOnCurve {K : Type*} [CommRing K] (A : K) (P : MontgomeryPoint K) : Prop :=
  P.v ^ 2 = P.u ^ 3 + A * P.u ^ 2 + P.u

/-- Montgomery negation `(u, -v)`. -/
def montgomeryNeg {K : Type*} [Neg K] (P : MontgomeryPoint K) : MontgomeryPoint K :=
  ⟨P.u, -P.v⟩

theorem montgomeryOnCurve_neg {K : Type*} [CommRing K] {A : K}
    {P : MontgomeryPoint K} (hP : montgomeryOnCurve A P) :
    montgomeryOnCurve A (montgomeryNeg P) := by
  unfold montgomeryOnCurve montgomeryNeg at *
  simpa [neg_sq] using hP

/-- The Curve25519 Montgomery base point u-coordinate `9`. -/
def curve25519BaseU : Curve25519Field := 9

/-- The Curve25519 Montgomery base point v-coordinate (the positive square
root of `9^3 + 486662 * 9^2 + 9` modulo `p`). -/
def curve25519BaseV : Curve25519Field :=
  14781619447589544791020593568409986887264606134616475288964881837755586237401

/-- The standard Curve25519 Montgomery base point. -/
def curve25519MontgomeryBasePoint : MontgomeryPoint Curve25519Field :=
  ⟨curve25519BaseU, curve25519BaseV⟩

theorem curve25519MontgomeryBasePoint_onCurve :
    montgomeryOnCurve curve25519A curve25519MontgomeryBasePoint := by
  unfold montgomeryOnCurve curve25519MontgomeryBasePoint curve25519BaseU curve25519BaseV
  decide

/-! ### The Montgomery curve as a Mathlib Weierstrass curve

This section connects the affine Montgomery model to the Mathlib
Weierstrass group law and proves the x-coordinate formulas used by the
X25519 ladder: the doubling formula and the differential-addition
formula.  These are the algebraic and group-level foundation for the
conditional 255-bit loop invariant proved later (`ladderLoop_correct`).
-/

namespace MontgomeryCurve


/-- The Montgomery curve `v² = u³ + A u² + u`, viewed as a Mathlib Weierstrass
curve. -/
def weierstrass {K : Type*} [CommRing K] (A : K) : WeierstrassCurve K :=
  { a₁ := 0, a₂ := A, a₃ := 0, a₄ := 1, a₆ := 0 }

/-- The affine point type of the Montgomery curve. -/
abbrev Point {K : Type*} [CommRing K] (A : K) := (weierstrass A).toAffine.Point

namespace Point

/-- The `x`-coordinate of a Montgomery curve point; `none` for the point at
infinity. -/
def xCoord? {K : Type*} [CommRing K] {A : K} : Point A → Option K
  | .zero => none
  | .some x _ _ => some x

@[simp] theorem xCoord?_zero {K : Type*} [CommRing K] {A : K} :
    xCoord? (0 : Point A) = none := rfl

@[simp] theorem xCoord?_some {K : Type*} [CommRing K] {A : K} {x y : K}
    (h : (weierstrass A).toAffine.Nonsingular x y) :
    xCoord? (WeierstrassCurve.Affine.Point.some x y h) = some x := rfl

end Point

theorem equation_iff {K : Type*} [CommRing K] (A u v : K) :
    (weierstrass A).toAffine.Equation u v ↔ v ^ 2 = u ^ 3 + A * u ^ 2 + u := by
  rw [WeierstrassCurve.Affine.equation_iff]
  simp [weierstrass]

theorem delta {K : Type*} [CommRing K] (A : K) :
    (weierstrass A).Δ = 16 * (A ^ 2 - 4) := by
  simp [weierstrass, WeierstrassCurve.Δ, WeierstrassCurve.b₂, WeierstrassCurve.b₄,
    WeierstrassCurve.b₆, WeierstrassCurve.b₈]
  ring_nf

theorem doubling_identity {K : Type*} [Field K] {A x y : K}
    (h2 : (2 : K) ≠ 0)
    (h : y ^ 2 = x ^ 3 + A * x ^ 2 + x) (hy : y ≠ 0) :
    (3 * x ^ 2 + 2 * A * x + 1) ^ 2 / (4 * y ^ 2) - A - 2 * x =
      (x ^ 2 - 1) ^ 2 / (4 * x * (x ^ 2 + A * x + 1)) := by
  have hEq : y ^ 2 = x * (x ^ 2 + A * x + 1) := by linear_combination h
  have h4 : (4 : K) ≠ 0 := by
    have : (4 : K) = 2 * 2 := by norm_num
    rw [this]
    exact mul_ne_zero h2 h2
  have hEq4 : 4 * y ^ 2 = 4 * x * (x ^ 2 + A * x + 1) := by
    rw [hEq]
    ring
  rw [← hEq4]
  field_simp [hy, h4]
  ring_nf
  rw [hEq]
  ring

theorem differential_identity {K : Type*} [Field K] {A x1 y1 x2 y2 : K}
    (h1 : y1 ^ 2 = x1 ^ 3 + A * x1 ^ 2 + x1)
    (h2 : y2 ^ 2 = x2 ^ 3 + A * x2 ^ 2 + x2)
    (hx : x1 ≠ x2) :
    (((y1 - y2) / (x1 - x2)) ^ 2 - A - x1 - x2) *
    (((y1 + y2) / (x1 - x2)) ^ 2 - A - x1 - x2) =
      (x1 * x2 - 1) ^ 2 / (x1 - x2) ^ 2 := by
  have hne : x1 - x2 ≠ 0 := sub_ne_zero.mpr hx
  field_simp [hne]
  ring_nf
  grind

theorem xCoord_add_of_X_ne {K : Type*} [Field K] [DecidableEq K] {A x1 y1 x2 y2 : K}
    (h1 : (weierstrass A).toAffine.Nonsingular x1 y1)
    (h2 : (weierstrass A).toAffine.Nonsingular x2 y2) (hx : x1 ≠ x2) :
    Point.xCoord? (WeierstrassCurve.Affine.Point.some x1 y1 h1 +
        WeierstrassCurve.Affine.Point.some x2 y2 h2) =
      some ((weierstrass A).toAffine.slope x1 x2 y1 y2 ^ 2 - A - x1 - x2) := by
  rw [WeierstrassCurve.Affine.Point.add_of_X_ne hx]
  simp only [Point.xCoord?, WeierstrassCurve.Affine.addX, weierstrass, zero_mul]
  ring_nf

theorem xCoord_sub_of_X_ne {K : Type*} [Field K] [DecidableEq K] {A x1 y1 x2 y2 : K}
    (h1 : (weierstrass A).toAffine.Nonsingular x1 y1)
    (h2 : (weierstrass A).toAffine.Nonsingular x2 y2) (hx : x1 ≠ x2) :
    Point.xCoord? (WeierstrassCurve.Affine.Point.some x1 y1 h1 -
        WeierstrassCurve.Affine.Point.some x2 y2 h2) =
      some (((y1 + y2) / (x1 - x2)) ^ 2 - A - x1 - x2) := by
  rw [sub_eq_add_neg, WeierstrassCurve.Affine.Point.neg_some]
  rw [xCoord_add_of_X_ne h1
    ((WeierstrassCurve.Affine.nonsingular_neg (W' := (weierstrass A).toAffine) x2 y2).mpr h2) hx]
  simp only [WeierstrassCurve.Affine.negY, WeierstrassCurve.Affine.slope_of_X_ne hx, weierstrass,
    zero_mul, sub_zero]
  ring_nf

theorem double_xCoord {K : Type*} [Field K] [DecidableEq K] {A x y : K}
    (h : (weierstrass A).toAffine.Nonsingular x y)
    (hy : y ≠ (weierstrass A).toAffine.negY x y) :
    Point.xCoord? (WeierstrassCurve.Affine.Point.some x y h +
        WeierstrassCurve.Affine.Point.some x y h) =
      some ((x ^ 2 - 1) ^ 2 / (4 * x * (x ^ 2 + A * x + 1))) := by
  rw [WeierstrassCurve.Affine.Point.add_self_of_Y_ne hy]
  simp only [Point.xCoord?]
  congr 1
  rw [WeierstrassCurve.Affine.addX, WeierstrassCurve.Affine.slope_of_Y_ne rfl hy]
  simp only [weierstrass, WeierstrassCurve.Affine.negY, zero_mul, sub_zero]
  have hy' : y ≠ -y := by
    simpa [weierstrass, WeierstrassCurve.Affine.negY] using hy
  have h2 : (2 : K) ≠ 0 := by
    have h2y : (2 : K) * y ≠ 0 := by
      have hs := sub_ne_zero.mpr hy'
      convert hs using 1
      ring
    intro h2
    apply h2y
    rw [h2]
    ring
  have hy0 : y ≠ 0 := by
    intro h0
    apply hy'
    rw [h0]
    ring
  have h4 : (4 : K) ≠ 0 := by
    have : (4 : K) = 2 * 2 := by norm_num
    rw [this]
    exact mul_ne_zero h2 h2
  have hEq : y ^ 2 = x ^ 3 + A * x ^ 2 + x :=
    (equation_iff A x y).mp h.left
  have hL : ((3 * x ^ 2 + 2 * A * x + 1) / (y - -y)) ^ 2 + 0 - A - x - x =
      (3 * x ^ 2 + 2 * A * x + 1) ^ 2 / (4 * y ^ 2) - A - 2 * x := by
    rw [show y - -y = 2 * y by ring]
    field_simp [h2, hy0, h4]
    ring
  rw [hL]
  exact doubling_identity (A := A) (x := x) (y := y) h2 hEq hy0

private theorem eq_div_of_mul_eq {K : Type*} [Field K] {X D N sq : K}
    (hsq : sq ≠ 0) (hD : D ≠ 0) (hprod : X * D = N / sq) :
    X = N / (D * sq) := by
  rw [eq_div_iff (mul_ne_zero hD hsq)]
  have hprod' := hprod
  field_simp [hsq] at hprod'
  linear_combination hprod'

theorem add_xCoord_of_sub_xCoord {K : Type*} [Field K] [DecidableEq K] {A x1 y1 x2 y2 : K}
    (h1 : (weierstrass A).toAffine.Nonsingular x1 y1)
    (h2 : (weierstrass A).toAffine.Nonsingular x2 y2) (hx : x1 ≠ x2)
    (hd : ((y1 + y2) / (x1 - x2)) ^ 2 - A - x1 - x2 ≠ 0) :
    Point.xCoord? (WeierstrassCurve.Affine.Point.some x1 y1 h1 +
        WeierstrassCurve.Affine.Point.some x2 y2 h2) =
      some ((x1 * x2 - 1) ^ 2 /
        ((((y1 + y2) / (x1 - x2)) ^ 2 - A - x1 - x2) * (x1 - x2) ^ 2)) := by
  rw [xCoord_add_of_X_ne h1 h2 hx]
  rw [WeierstrassCurve.Affine.slope_of_X_ne hx]
  congr 1
  have hEq1 : y1 ^ 2 = x1 ^ 3 + A * x1 ^ 2 + x1 := (equation_iff A x1 y1).mp h1.left
  have hEq2 : y2 ^ 2 = x2 ^ 3 + A * x2 ^ 2 + x2 := (equation_iff A x2 y2).mp h2.left
  have hne : x1 - x2 ≠ 0 := sub_ne_zero.mpr hx
  exact eq_div_of_mul_eq (pow_ne_zero 2 hne) hd
    (differential_identity hEq1 hEq2 hx)


end MontgomeryCurve

/-- The concrete Curve25519 Montgomery curve has nonzero discriminant. -/
theorem curve25519Montgomery_delta_ne_zero :
    (MontgomeryCurve.weierstrass curve25519A).Δ ≠ 0 := by
  rw [MontgomeryCurve.delta]
  decide

/-! ### The quadratic twist of Curve25519

The quadratic twist by the nonsquare `d = ed25519D` is the Weierstrass curve
`Y² = X³ + (A d) X² + d² X`.  The map `(u, v) ↦ (d u, d² v)` identifies its
affine points with the twist equation `d v² = u³ + A u² + u`.  Every `u`
occurs as an `x`-coordinate on either the curve or its twist; the twist point
type below carries the Mathlib Weierstrass group law.  The twist representation
predicates, the `StepGoodNZ` analogue, the point-at-infinity and equal-x edge
cases, and the 255-step loop invariant are proved in the final sections; the
final section also removes the nonzero 2-torsion and equal-x prefix
conditions and proves the unconditional arbitrary-`u` core semantics.
-/

/-- The quadratic twist parameter: the nonsquare `d = ed25519D`. -/
def curve25519TwistD : Curve25519Field := ed25519D

/-- The affine twist equation `d v² = u³ + A u² + u`. -/
def curve25519TwistOnCurve (P : MontgomeryPoint Curve25519Field) : Prop :=
  curve25519TwistD * P.v ^ 2 = P.u ^ 3 + curve25519A * P.u ^ 2 + P.u

/-- The twist as a Weierstrass curve `Y² = X³ + (A d) X² + d² X`. -/
def curve25519TwistWeierstrass : WeierstrassCurve Curve25519Field :=
  { a₁ := 0, a₂ := curve25519A * curve25519TwistD, a₃ := 0,
    a₄ := curve25519TwistD ^ 2, a₆ := 0 }

/-- The affine point type of the quadratic twist, with the Mathlib
Weierstrass group law. -/
abbrev Curve25519TwistPoint := curve25519TwistWeierstrass.toAffine.Point

private theorem curve25519TwistD_ne_zero : curve25519TwistD ≠ 0 := by
  intro hd
  apply ed25519D_not_isSquare
  rw [curve25519TwistD] at hd
  rw [hd]
  exact ⟨0, by simp⟩

private theorem curve25519TwistD_not_isSquare : ¬ IsSquare curve25519TwistD := by
  simpa [curve25519TwistD] using ed25519D_not_isSquare

private theorem curve25519A_sq_sub_four_ne_zero : curve25519A ^ 2 - 4 ≠ 0 := by
  have h := curve25519Montgomery_delta_ne_zero
  rw [MontgomeryCurve.delta] at h
  intro hA
  apply h
  rw [hA]
  ring

private theorem curve25519TwistWeierstrass_delta :
    curve25519TwistWeierstrass.Δ =
      16 * curve25519TwistD ^ 6 * (curve25519A ^ 2 - 4) := by
  simp [curve25519TwistWeierstrass, WeierstrassCurve.Δ, WeierstrassCurve.b₂,
    WeierstrassCurve.b₄, WeierstrassCurve.b₆, WeierstrassCurve.b₈]
  ring

private theorem curve25519TwistWeierstrass_delta_ne_zero :
    curve25519TwistWeierstrass.Δ ≠ 0 := by
  rw [curve25519TwistWeierstrass_delta]
  refine mul_ne_zero ?_ curve25519A_sq_sub_four_ne_zero
  have h16 : (16 : Curve25519Field) ≠ 0 := by
    have h2 := curve25519Field_two_ne_zero
    have h16eq : (16 : Curve25519Field) = 2 ^ 4 := by norm_num
    rw [h16eq]
    exact pow_ne_zero 4 h2
  exact mul_ne_zero h16 (pow_ne_zero 6 curve25519TwistD_ne_zero)

/-- The quadratic twist is an elliptic curve (its discriminant is nonzero). -/
instance curve25519TwistWeierstrass_isElliptic :
    curve25519TwistWeierstrass.IsElliptic :=
  ⟨isUnit_iff_ne_zero.mpr curve25519TwistWeierstrass_delta_ne_zero⟩

private theorem curve25519TwistWeierstrass_equation_iff (u v : Curve25519Field) :
    curve25519TwistWeierstrass.toAffine.Equation u v ↔
      v ^ 2 = u ^ 3 +
        (curve25519A * curve25519TwistD) * u ^ 2 + curve25519TwistD ^ 2 * u := by
  rw [WeierstrassCurve.Affine.equation_iff]
  simp [curve25519TwistWeierstrass]

/-- The map from a point of the affine twist equation to the twist
Weierstrass curve: `(u, v) ↦ (d u, d² v)`. -/
def curve25519TwistToPoint (P : MontgomeryPoint Curve25519Field)
    (hP : curve25519TwistOnCurve P) : Curve25519TwistPoint :=
  WeierstrassCurve.Affine.Point.some (curve25519TwistD * P.u)
    (curve25519TwistD ^ 2 * P.v) <|
    (WeierstrassCurve.Affine.equation_iff_nonsingular).mp <| by
      rw [curve25519TwistWeierstrass_equation_iff]
      have h := hP
      unfold curve25519TwistOnCurve at h
      ring_nf at h ⊢
      linear_combination (curve25519TwistD ^ 3) * h

/-- The `u`-coordinate of a point on the twist Weierstrass curve (the
`X`-coordinate divided by `d`); `none` for the point at infinity. -/
def curve25519TwistU? : Curve25519TwistPoint → Option Curve25519Field
  | .zero => none
  | .some X _ _ => some (X / curve25519TwistD)

/-- The Weierstrass twist model recovers the twist `u`-coordinate. -/
theorem curve25519TwistToPoint_uCoord (P : MontgomeryPoint Curve25519Field)
    (hP : curve25519TwistOnCurve P) :
    curve25519TwistU? (curve25519TwistToPoint P hP) = some P.u := by
  unfold curve25519TwistToPoint curve25519TwistU?
  field_simp [curve25519TwistD_ne_zero]

private theorem curve25519_ringChar_ne_two : ringChar Curve25519Field ≠ 2 := by
  rw [ZMod.ringChar_zmod_n]
  unfold curve25519P
  norm_num

private theorem curve25519_pow_half_eq_neg_one_of_not_isSquare {a : Curve25519Field}
    (ha : a ≠ 0) (hns : ¬ IsSquare a) :
    a ^ (Fintype.card Curve25519Field / 2) = -1 := by
  have hring := curve25519_ringChar_ne_two
  rcases FiniteField.pow_dichotomy hring ha with h1 | h1
  · exfalso
    exact hns ((FiniteField.isSquare_iff hring ha).mpr h1)
  · exact h1

/-- Curve/twist x-coordinate coverage: every field element `u` is the
`u`-coordinate of an affine point on the Curve25519 Montgomery curve or on
its quadratic twist. -/
theorem curve25519_curve_or_twist (u : Curve25519Field) :
    (∃ v, montgomeryOnCurve curve25519A ⟨u, v⟩) ∨
    (∃ v, curve25519TwistOnCurve ⟨u, v⟩) := by
  let a : Curve25519Field := u ^ 3 + curve25519A * u ^ 2 + u
  by_cases ha0 : a = 0
  · left
    refine ⟨0, ?_⟩
    unfold montgomeryOnCurve
    simp [a] at ha0 ⊢
    exact ha0.symm
  · by_cases hsq : IsSquare a
    · left
      rcases hsq with ⟨v, hv⟩
      refine ⟨v, ?_⟩
      unfold montgomeryOnCurve
      rw [sq]
      exact hv.symm
    · have hquot_pow :
          (a / curve25519TwistD) ^ (Fintype.card Curve25519Field / 2) = 1 := by
        have ha_pow :=
          curve25519_pow_half_eq_neg_one_of_not_isSquare ha0 hsq
        have hd_pow :=
          curve25519_pow_half_eq_neg_one_of_not_isSquare curve25519TwistD_ne_zero
            curve25519TwistD_not_isSquare
        rw [div_pow, ha_pow, hd_pow]
        field_simp
      have hquot_ne : a / curve25519TwistD ≠ 0 :=
        div_ne_zero ha0 curve25519TwistD_ne_zero
      obtain ⟨v, hv⟩ :=
        (FiniteField.isSquare_iff curve25519_ringChar_ne_two hquot_ne).mpr hquot_pow
      right
      refine ⟨v, ?_⟩
      unfold curve25519TwistOnCurve
      have hav : a = curve25519TwistD * v ^ 2 := by
        have h := congrArg (fun x => x * curve25519TwistD) hv
        field_simp [curve25519TwistD_ne_zero] at h
        simpa [mul_comm] using h
      rw [show u ^ 3 + curve25519A * u ^ 2 + u = a from rfl]
      exact hav.symm

/-- Point-level curve/twist coverage: every `u` is represented by either a
point of the Curve25519 Montgomery group or a point of the twist
Weierstrass group. -/
theorem curve25519_curve_or_twistPoint (u : Curve25519Field) :
    (∃ P : MontgomeryCurve.Point curve25519A,
      MontgomeryCurve.Point.xCoord? P = some u) ∨
    (∃ Q : Curve25519TwistPoint, curve25519TwistU? Q = some u) := by
  rcases curve25519_curve_or_twist u with ⟨v, hv⟩ | ⟨v, hv⟩
  · left
    have hEq : (MontgomeryCurve.weierstrass curve25519A).toAffine.Equation u v :=
      (MontgomeryCurve.equation_iff curve25519A u v).mpr hv
    have hNon := (WeierstrassCurve.Affine.equation_iff_nonsingular_of_Δ_ne_zero
      (W := (MontgomeryCurve.weierstrass curve25519A).toAffine)
      curve25519Montgomery_delta_ne_zero).mp hEq
    exact ⟨WeierstrassCurve.Affine.Point.some u v hNon, rfl⟩
  · right
    refine ⟨curve25519TwistToPoint ⟨u, v⟩ hv, ?_⟩
    exact curve25519TwistToPoint_uCoord ⟨u, v⟩ hv

/-! ### Rational maps between the `a = 1` Edwards and Montgomery curves

The standard birational correspondence between an `a = 1` Edwards curve
`x² + y² = 1 + d x² y²` and the Montgomery curve with
`A = 2(1+d)/(1-d)` is recorded at the level of coordinates.  The maps
preserve the curve equation and are mutually inverse on their domains.
For Ed25519 the parameter is `d' = -d` after the substitution
`(x, y) ↦ (sqrt(-1) * x, y)`; the concrete Ed25519 maps are below.
-/

namespace EdwardsMontgomery

def edwardsOneOnCurve {K : Type*} [Field K] (d : K) (P : EdPoint K) : Prop :=
  P.x ^ 2 + P.y ^ 2 = 1 + d * P.x ^ 2 * P.y ^ 2

def edwardsOneToMontgomery {K : Type*} [Field K] (s : K) (P : EdPoint K) : MontgomeryPoint K :=
  let u := (1 + P.y) / (1 - P.y)
  { u := u, v := 2 * u / (s * P.x) }

def montgomeryToEdwardsOne {K : Type*} [Field K] (s : K) (Q : MontgomeryPoint K) : EdPoint K :=
  let y := (Q.u - 1) / (Q.u + 1)
  { x := 2 * Q.u / (s * Q.v), y := y }

theorem edwardsOneToMontgomery_onCurve {K : Type*} [Field K] {d A s : K}
    (hs : s ^ 2 = 1 - d) (hA : A = 2 * (1 + d) / (1 - d)) (hd : 1 - d ≠ 0)
    {P : EdPoint K} (hP : edwardsOneOnCurve d P) (hy : P.y ≠ 1) (hx : P.x ≠ 0) (hs0 : s ≠ 0) :
    montgomeryOnCurve A (edwardsOneToMontgomery s P) := by
  unfold edwardsOneToMontgomery montgomeryOnCurve edwardsOneOnCurve at *
  dsimp only
  rw [hA]
  have hy' : 1 - P.y ≠ 0 := sub_ne_zero.mpr (Ne.symm hy)
  field_simp [hd, hy', hx, hs0]
  ring_nf
  grind

theorem montgomeryToEdwardsOne_onCurve {K : Type*} [Field K] {d A s : K}
    (hs : s ^ 2 = 1 - d) (hA : A = 2 * (1 + d) / (1 - d)) (hd : 1 - d ≠ 0)
    {Q : MontgomeryPoint K} (hQ : montgomeryOnCurve A Q)
    (hu : Q.u + 1 ≠ 0) (hv : Q.v ≠ 0) (hs0 : s ≠ 0) :
    edwardsOneOnCurve d (montgomeryToEdwardsOne s Q) := by
  unfold montgomeryToEdwardsOne montgomeryOnCurve edwardsOneOnCurve at *
  dsimp only
  rw [hA] at hQ
  field_simp [hd, hu, hv, hs0]
  ring_nf
  grind

theorem edwardsOneToMontgomery_comp {K : Type*} [Field K] {s : K} {P : EdPoint K}
    (h2 : (2 : K) ≠ 0) (hs0 : s ≠ 0) (hx : P.x ≠ 0)
    (hy1 : P.y ≠ 1) (hy2 : P.y ≠ -1) :
    montgomeryToEdwardsOne s (edwardsOneToMontgomery s P) = P := by
  ext
  · simp only [montgomeryToEdwardsOne, edwardsOneToMontgomery]
    have hy1' : 1 - P.y ≠ 0 := sub_ne_zero.mpr (Ne.symm hy1)
    have hy2' : 1 + P.y ≠ 0 := by
      intro h
      apply hy2
      linear_combination h
    field_simp [hs0, hx, hy1', hy2']
  · simp only [montgomeryToEdwardsOne, edwardsOneToMontgomery]
    have hy1' : 1 - P.y ≠ 0 := sub_ne_zero.mpr (Ne.symm hy1)
    have hy2' : 1 + P.y ≠ 0 := by
      intro h
      apply hy2
      linear_combination h
    field_simp [h2, hy1', hy2']
    ring_nf
    field_simp [h2]

theorem montgomeryToEdwardsOne_comp {K : Type*} [Field K] {s : K} {Q : MontgomeryPoint K}
    (h2 : (2 : K) ≠ 0) (hs0 : s ≠ 0) (hv : Q.v ≠ 0) (hu0 : Q.u ≠ 0)
    (hu1 : Q.u + 1 ≠ 0) :
    edwardsOneToMontgomery s (montgomeryToEdwardsOne s Q) = Q := by
  ext
  · simp only [montgomeryToEdwardsOne, edwardsOneToMontgomery]
    field_simp [h2, hu1]
    ring_nf
    field_simp [h2]
  · simp only [montgomeryToEdwardsOne, edwardsOneToMontgomery]
    field_simp [hs0, hv, hu0, hu1, h2]
    rw [show Q.u + 1 + (Q.u - 1) = 2 * Q.u by ring,
      show Q.u + 1 - (Q.u - 1) = 2 by ring]
    field_simp [h2]

end EdwardsMontgomery

set_option maxHeartbeats 0 in
/-- Generic `u`-coordinate addition identity for the `a = 1`
Edwards-to-Montgomery map.  The variables `u₁, u₂` are Montgomery
`u`-coordinates, `c = v₁ v₂` is the product of the two Montgomery
`v`-coordinates, and `e` is the Edwards parameter with `A = 2(1+e)/(1-e)`.
The hypothesis `h` is `c² = f(u₁) f(u₂)` for the Montgomery polynomial
`f(u) = u³ + A u² + u`. -/
theorem edwardsOneMontgomery_u_add
    {K : Type*} [Field K] {e u1 u2 c : K}
    (hs : (1 - e) ≠ 0)
    (hu1 : u1 + 1 ≠ 0) (hu2 : u2 + 1 ≠ 0)
    (hc : c ≠ 0)
    (hden : u1 - u2 ≠ 0)
    (h : c ^ 2 =
      (u1 ^ 3 + (2 * (1 + e) / (1 - e)) * u1 ^ 2 + u1) *
      (u2 ^ 3 + (2 * (1 + e) / (1 - e)) * u2 ^ 2 + u2))
    (hD : let a := 4 * u1 * u2 / ((1 - e) * c)
          let b := ((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1))
          1 - b + a - e * a * b ≠ 0) :
    let a := 4 * u1 * u2 / ((1 - e) * c)
    let b := ((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1))
    (1 + b - a - e * a * b) / (1 - b + a - e * a * b)
      = (u1 ^ 3 + (2 * (1 + e) / (1 - e)) * u1 ^ 2 + u1 +
          (u2 ^ 3 + (2 * (1 + e) / (1 - e)) * u2 ^ 2 + u2) - 2 * c) /
            (u2 - u1) ^ 2
          - (2 * (1 + e) / (1 - e)) - u1 - u2 := by
  dsimp only at hD ⊢
  have hse : e ≠ 1 := by
    intro he
    apply hs
    rw [he]; ring
  have hden' : u2 - u1 ≠ 0 := by
    intro hh
    apply hden
    linear_combination -hh
  rw [div_eq_iff hD]
  field_simp [hs, hse, hu1, hu2, hc, hden, hden']
  ring_nf
  rw [h]
  field_simp [hs, hse]
  ring_nf

/-! ### Concrete Ed25519–Montgomery maps

The maps below are the composition of the `a = -1` to `a = 1` change of
coordinates `(x, y) ↦ (sqrt(-1) * x, y)` with the generic maps above.
`ed25519SqrtNegOne` is the standard square root of `-1`;
`ed25519MontgomeryScale` is the square root of `1 + d` chosen so that the
standard Ed25519 base point maps to the standard Montgomery base point
(proved in `ed25519BasePoint_toMontgomery`). -/

def ed25519SqrtNegOne : Curve25519Field :=
  19681161376707505956807079304988542015446066515923890162744021073123829784752

theorem ed25519SqrtNegOne_sq : ed25519SqrtNegOne ^ 2 = -1 := by decide

private theorem ed25519SqrtNegOne_ne_zero : ed25519SqrtNegOne ≠ 0 := by
  intro h
  have hs := ed25519SqrtNegOne_sq
  rw [h] at hs
  norm_num at hs

def ed25519MontgomeryScale : Curve25519Field :=
  29211135797516667952872944588131720012451054005016861071534465705161565118763

theorem ed25519MontgomeryScale_sq : ed25519MontgomeryScale ^ 2 = 1 + ed25519D := by decide

private theorem ed25519_one_plus_d_ne_zero : (1 + ed25519D) ≠ 0 := by decide

private theorem ed25519MontgomeryScale_ne_zero : ed25519MontgomeryScale ≠ 0 := by
  intro h
  have hs := ed25519MontgomeryScale_sq
  rw [h, zero_pow two_ne_zero] at hs
  exact ed25519_one_plus_d_ne_zero hs.symm

theorem curve25519A_birational : curve25519A = 2 * (1 - ed25519D) / (1 + ed25519D) := by
  rw [eq_div_iff ed25519_one_plus_d_ne_zero]
  decide

def ed25519ToMontgomery (P : Ed25519Point) : MontgomeryPoint Curve25519Field :=
  EdwardsMontgomery.edwardsOneToMontgomery ed25519MontgomeryScale ⟨ed25519SqrtNegOne * P.x, P.y⟩

theorem ed25519ToMontgomery_onCurve {P : Ed25519Point} (hP : ed25519OnCurve P)
    (hy : P.y ≠ 1) (hx : P.x ≠ 0) :
    montgomeryOnCurve curve25519A (ed25519ToMontgomery P) := by
  have hP' : EdwardsMontgomery.edwardsOneOnCurve (-ed25519D)
      ⟨ed25519SqrtNegOne * P.x, P.y⟩ := by
    unfold EdwardsMontgomery.edwardsOneOnCurve
    dsimp only
    have h := hP
    unfold ed25519OnCurve at h
    rw [show (ed25519SqrtNegOne * P.x) ^ 2 = -P.x ^ 2 by rw [mul_pow, ed25519SqrtNegOne_sq]; ring]
    linear_combination h
  have hs : ed25519MontgomeryScale ^ 2 = 1 - (-ed25519D) := by
    rw [show 1 - (-ed25519D) = 1 + ed25519D by ring]
    exact ed25519MontgomeryScale_sq
  have hA : curve25519A = 2 * (1 + (-ed25519D)) / (1 - (-ed25519D)) := by
    rw [show 1 + (-ed25519D) = 1 - ed25519D by ring,
      show 1 - (-ed25519D) = 1 + ed25519D by ring]
    exact curve25519A_birational
  have hd : 1 - (-ed25519D) ≠ 0 := by
    rw [show 1 - (-ed25519D) = 1 + ed25519D by ring]
    exact ed25519_one_plus_d_ne_zero
  have hx' : ed25519SqrtNegOne * P.x ≠ 0 := mul_ne_zero ed25519SqrtNegOne_ne_zero hx
  exact EdwardsMontgomery.edwardsOneToMontgomery_onCurve (d := -ed25519D) (A := curve25519A)
    (s := ed25519MontgomeryScale) hs hA hd hP' hy hx' ed25519MontgomeryScale_ne_zero

/-- The standard Ed25519 base point maps to the standard Curve25519
Montgomery base point under `ed25519ToMontgomery`. -/
theorem ed25519BasePoint_toMontgomery :
    ed25519ToMontgomery ed25519BasePoint = curve25519MontgomeryBasePoint := by
  apply MontgomeryPoint.ext
  · unfold ed25519ToMontgomery EdwardsMontgomery.edwardsOneToMontgomery curve25519MontgomeryBasePoint
      curve25519BaseU ed25519BasePoint
    dsimp only
    rw [div_eq_iff (by decide : (1 - ed25519BaseY) ≠ 0)]
    decide
  · unfold ed25519ToMontgomery EdwardsMontgomery.edwardsOneToMontgomery curve25519MontgomeryBasePoint
      curve25519BaseV ed25519BasePoint
    dsimp only
    rw [div_eq_iff (by decide :
      (ed25519MontgomeryScale * (ed25519SqrtNegOne * ed25519BaseX)) ≠ 0)]
    field_simp [show (1 - ed25519BaseY) ≠ 0 by decide]
    decide

def montgomeryToEd25519 (Q : MontgomeryPoint Curve25519Field) : Ed25519Point :=
  let P' := EdwardsMontgomery.montgomeryToEdwardsOne ed25519MontgomeryScale Q
  ⟨-ed25519SqrtNegOne * P'.x, P'.y⟩

theorem montgomeryToEd25519_onCurve {Q : MontgomeryPoint Curve25519Field}
    (hQ : montgomeryOnCurve curve25519A Q) (hu : Q.u + 1 ≠ 0) (hv : Q.v ≠ 0) :
    ed25519OnCurve (montgomeryToEd25519 Q) := by
  have hs : ed25519MontgomeryScale ^ 2 = 1 - (-ed25519D) := by
    rw [show 1 - (-ed25519D) = 1 + ed25519D by ring]
    exact ed25519MontgomeryScale_sq
  have hA : curve25519A = 2 * (1 + (-ed25519D)) / (1 - (-ed25519D)) := by
    rw [show 1 + (-ed25519D) = 1 - ed25519D by ring,
      show 1 - (-ed25519D) = 1 + ed25519D by ring]
    exact curve25519A_birational
  have hd : 1 - (-ed25519D) ≠ 0 := by
    rw [show 1 - (-ed25519D) = 1 + ed25519D by ring]
    exact ed25519_one_plus_d_ne_zero
  have hP' : EdwardsMontgomery.edwardsOneOnCurve (-ed25519D)
      (EdwardsMontgomery.montgomeryToEdwardsOne ed25519MontgomeryScale Q) :=
    EdwardsMontgomery.montgomeryToEdwardsOne_onCurve (d := -ed25519D) (A := curve25519A)
      (s := ed25519MontgomeryScale) hs hA hd hQ hu hv ed25519MontgomeryScale_ne_zero
  unfold EdwardsMontgomery.edwardsOneOnCurve at hP'
  unfold ed25519OnCurve montgomeryToEd25519
  dsimp only
  have hsq : (-ed25519SqrtNegOne * (EdwardsMontgomery.montgomeryToEdwardsOne ed25519MontgomeryScale Q).x) ^ 2 =
      - (EdwardsMontgomery.montgomeryToEdwardsOne ed25519MontgomeryScale Q).x ^ 2 := by
    rw [mul_pow]
    rw [show (-ed25519SqrtNegOne) ^ 2 = ed25519SqrtNegOne ^ 2 by ring, ed25519SqrtNegOne_sq]
    ring
  rw [hsq]
  linear_combination hP'



theorem montgomeryToEd25519_ed25519ToMontgomery {P : Ed25519Point}
    (hy1 : P.y ≠ 1) (hy2 : P.y ≠ -1) (hx : P.x ≠ 0) :
    montgomeryToEd25519 (ed25519ToMontgomery P) = P := by
  have hcomp := EdwardsMontgomery.edwardsOneToMontgomery_comp (s := ed25519MontgomeryScale)
    (P := (⟨ed25519SqrtNegOne * P.x, P.y⟩ : EdPoint Curve25519Field))
    curve25519Field_two_ne_zero ed25519MontgomeryScale_ne_zero
    (mul_ne_zero ed25519SqrtNegOne_ne_zero hx) hy1 hy2
  unfold montgomeryToEd25519 ed25519ToMontgomery
  dsimp only
  rw [hcomp]
  ext
  · dsimp only
    rw [show -ed25519SqrtNegOne * (ed25519SqrtNegOne * P.x) = -(ed25519SqrtNegOne ^ 2) * P.x by ring,
      ed25519SqrtNegOne_sq]
    ring
  · rfl

theorem ed25519ToMontgomery_montgomeryToEd25519 {Q : MontgomeryPoint Curve25519Field}
    (hu : Q.u + 1 ≠ 0) (hv : Q.v ≠ 0) (hu0 : Q.u ≠ 0) :
    ed25519ToMontgomery (montgomeryToEd25519 Q) = Q := by
  have hcomp := EdwardsMontgomery.montgomeryToEdwardsOne_comp (s := ed25519MontgomeryScale) (Q := Q)
    curve25519Field_two_ne_zero ed25519MontgomeryScale_ne_zero hv hu0 hu
  unfold ed25519ToMontgomery montgomeryToEd25519
  dsimp only
  have hr_mul : ∀ X : Curve25519Field, ed25519SqrtNegOne * (-ed25519SqrtNegOne * X) = X := by
    intro X
    rw [show ed25519SqrtNegOne * (-ed25519SqrtNegOne * X) = -(ed25519SqrtNegOne ^ 2) * X by ring,
      ed25519SqrtNegOne_sq]
    ring
  rw [hr_mul]
  exact hcomp


/-! ### Ed25519–Montgomery x-coordinate compatibility and odd-order subgroup facts

This section records the completed part of the Edwards↔Montgomery group-law
compatibility: the concrete `u`-coordinate (Kummer) addition theorem
`ed25519ToMontgomeryPoint_xCoord_add`, the odd-order subgroup properties of
the Ed25519 base point, and the base-point doubling x-coordinate.  The full
pair-coordinate group homomorphism (including the `v`-coordinate sign) is not
proved here; the Montgomery base-point order is transferred later in the file
by the x-coordinate differential-addition induction.
-/


def ed25519U (P : Ed25519Point) : Curve25519Field :=
  (1 + P.y) / (1 - P.y)

def ed25519ToMontgomeryPoint (P : Ed25519CurvePoint) (hy : P.1.y ≠ 1)
    (hx : P.1.x ≠ 0) : MontgomeryCurve.Point curve25519A :=
  let Q := ed25519ToMontgomery P.1
  WeierstrassCurve.Affine.Point.some Q.u Q.v <|
    (WeierstrassCurve.Affine.equation_iff_nonsingular_of_Δ_ne_zero
      (W := (MontgomeryCurve.weierstrass curve25519A).toAffine)
      curve25519Montgomery_delta_ne_zero).mp <|
      (MontgomeryCurve.equation_iff curve25519A Q.u Q.v).mpr
        (ed25519ToMontgomery_onCurve P.2 hy hx)

private lemma ed25519SqrtNegOne_ne_zero' : ed25519SqrtNegOne ≠ 0 := by
  intro h
  have hs := ed25519SqrtNegOne_sq
  rw [h] at hs
  norm_num at hs

private lemma ed25519_one_plus_d_ne_zero' : (1 + ed25519D) ≠ 0 := by
  intro h
  have hD : ed25519D = -1 := by linear_combination h
  apply ed25519D_not_isSquare
  rw [hD]
  exact ed25519_neg_one_isSquare

private lemma ed25519MontgomeryScale_ne_zero' : ed25519MontgomeryScale ≠ 0 := by
  intro h
  have hs := ed25519MontgomeryScale_sq
  rw [h] at hs
  exact ed25519_one_plus_d_ne_zero' (by simpa using hs.symm)

theorem ed25519_y_eq_one_imp_zero {P : Ed25519Point} (hP : ed25519OnCurve P)
    (hy : P.y = 1) : P = ed25519Zero := by
  have h := hP
  unfold ed25519OnCurve at h
  rw [hy] at h
  have hx2 : P.x ^ 2 = 0 := by
    have hxeq : P.x ^ 2 * (1 + ed25519D) = 0 := by
      linear_combination -h
    exact (mul_eq_zero.mp hxeq).resolve_right ed25519_one_plus_d_ne_zero'
  have hx : P.x = 0 := sq_eq_zero_iff.mp hx2
  ext
  · exact hx
  · exact hy

private lemma ed25519_x_eq_zero_of_y_eq_neg_one {P : Ed25519Point} (hP : ed25519OnCurve P)
    (hy : P.y = -1) : P.x = 0 := by
  have h := hP
  unfold ed25519OnCurve at h
  rw [hy] at h
  norm_num at h
  have hx2 : P.x ^ 2 = 0 := by
    have hxeq : P.x ^ 2 * (1 + ed25519D) = 0 := by
      linear_combination -h
    exact (mul_eq_zero.mp hxeq).resolve_right ed25519_one_plus_d_ne_zero'
  exact sq_eq_zero_iff.mp hx2

private lemma ed25519_add_self_eq_zero_of_x_eq_zero {P : Ed25519Point}
    (hP : ed25519OnCurve P) (hx : P.x = 0) : ed25519Add P P = ed25519Zero := by
  have hy2 : P.y ^ 2 = 1 := by
    have h := hP
    unfold ed25519OnCurve at h
    rw [hx] at h
    linear_combination h
  unfold ed25519Add EdPoint.add ed25519Zero
  ext
  · simp [hx]
  · simp [hx]
    simpa [sq] using hy2



private lemma ed25519Add_x_val (P Q : Ed25519Point) :
    (ed25519Add P Q).x =
      (P.x * Q.y + P.y * Q.x) / (1 + ed25519D * P.x * Q.x * P.y * Q.y) := by
  unfold ed25519Add EdPoint.add
  rfl

private lemma ed25519Add_y_val (P Q : Ed25519Point) :
    (ed25519Add P Q).y =
      (P.y * Q.y + P.x * Q.x) / (1 - ed25519D * P.x * Q.x * P.y * Q.y) := by
  unfold ed25519Add EdPoint.add
  rfl

private lemma ed25519_add_self_of_y_eq_zero {P : Ed25519Point} (hP : ed25519OnCurve P)
    (hy : P.y = 0) : (ed25519Add P P).x = 0 ∧ (ed25519Add P P).y = -1 := by
  have hx2 : P.x ^ 2 = -1 := by
    have h := hP
    unfold ed25519OnCurve at h
    rw [hy] at h
    norm_num at h
    linear_combination -h
  constructor
  · rw [ed25519Add_x_val]
    simp [hy]
  · rw [ed25519Add_y_val]
    simp [hy]
    simpa [sq] using hx2

private lemma ed25519CurvePoint_nsmul_val (n : Nat) (P : Ed25519CurvePoint) :
    (n • P).1 = ed25519Smul n P.1 := by
  induction n with
  | zero => rfl
  | succ n ih =>
    rw [succ_nsmul, Ed25519CurvePoint.add_val, ih, ed25519Smul_succ]

private lemma ed25519_four_smul_eq_zero_of_y_eq_zero {P : Ed25519Point}
    (hP : ed25519OnCurve P) (hy : P.y = 0) : ed25519Smul 4 P = ed25519Zero := by
  let Pc : Ed25519CurvePoint := ⟨P, hP⟩
  have h2val : (2 • Pc).1 = ed25519Add P P := by
    rw [two_nsmul]
    rfl
  have h2x : (2 • Pc).1.x = 0 := by
    rw [h2val, (ed25519_add_self_of_y_eq_zero hP hy).1]
  have h22 : (2 • Pc) + (2 • Pc) = 0 := by
    apply Subtype.ext
    rw [Ed25519CurvePoint.add_val, Ed25519CurvePoint.zero_val]
    exact ed25519_add_self_eq_zero_of_x_eq_zero (2 • Pc).2 h2x
  have h4 : 4 • Pc = 0 := by
    rw [show (4 : Nat) = 2 + 2 by norm_num, add_nsmul]
    exact h22
  have hval := ed25519CurvePoint_nsmul_val 4 Pc
  rw [h4] at hval
  simpa [Pc, Ed25519CurvePoint.zero_val] using hval.symm



theorem ed25519CurveBasePoint_addOrderOf :
    addOrderOf ed25519CurveBasePoint = ed25519Order := by
  have hL := ed25519CurveBasePoint_nsmul_order
  have horder_dvd : addOrderOf ed25519CurveBasePoint ∣ ed25519Order :=
    addOrderOf_dvd_of_nsmul_eq_zero hL
  have horder_ne1 : addOrderOf ed25519CurveBasePoint ≠ 1 := by
    intro h
    have hzero : ed25519CurveBasePoint = 0 := AddMonoid.addOrderOf_eq_one_iff.mp h
    exact ed25519CurveBasePoint_ne_zero hzero
  rcases (Nat.dvd_prime ed25519Order_prime).mp horder_dvd with h | h
  · exact absurd h horder_ne1
  · exact h

theorem ed25519Order_odd : Odd ed25519Order := by
  norm_num [ed25519Order]

private lemma add_self_ne_zero_of_mem_zmultiples_of_odd_gen
    {G : Type*} [AddCommGroup G] {P Q : G}
    (hodd : Odd (addOrderOf P))
    (hQ : Q ∈ AddSubgroup.zmultiples P) (hQ0 : Q ≠ 0) :
    Q + Q ≠ 0 := by
  intro hQQ
  have h2Q : 2 • Q = 0 := by
    simpa [two_nsmul] using hQQ
  have h2dvd : addOrderOf Q ∣ 2 := (addOrderOf_dvd_iff_nsmul_eq_zero).mpr h2Q
  rcases (Nat.dvd_prime (by norm_num : Nat.Prime 2)).mp h2dvd with h1 | h2
  · exact hQ0 (AddMonoid.addOrderOf_eq_one_iff.mp h1)
  · have hdvd : addOrderOf Q ∣ addOrderOf P := addOrderOf_dvd_of_mem_zmultiples hQ
    have h2div : 2 ∣ addOrderOf P := by
      rw [← h2]
      exact hdvd
    have hmod0 : addOrderOf P % 2 = 0 := Nat.mod_eq_zero_of_dvd h2div
    have hmod1 : addOrderOf P % 2 = 1 := Nat.odd_iff.mp hodd
    omega

theorem eq_zero_of_four_nsmul_eq_zero_of_mem_zmultiples_of_odd
    {G : Type*} [AddCommGroup G] {P Q : G}
    (hodd : Odd (addOrderOf P))
    (hQ : Q ∈ AddSubgroup.zmultiples P) (h4 : 4 • Q = 0) : Q = 0 := by
  have hdvd4 : addOrderOf Q ∣ 4 := (addOrderOf_dvd_iff_nsmul_eq_zero).mpr h4
  have hdvd4' : addOrderOf Q ∣ 2 ^ 2 := by simpa using hdvd4
  rcases (Nat.dvd_prime_pow Nat.prime_two).mp hdvd4' with ⟨k, hk, hk_eq⟩
  have hk_le : k ≤ 2 := hk
  have hdvdL : addOrderOf Q ∣ addOrderOf P := addOrderOf_dvd_of_mem_zmultiples hQ
  have hmodL : addOrderOf P % 2 = 1 := Nat.odd_iff.mp hodd
  interval_cases k
  · have h1 : addOrderOf Q = 1 := by simpa using hk_eq
    exact AddMonoid.addOrderOf_eq_one_iff.mp h1
  · have h2 : addOrderOf Q = 2 := by norm_num at hk_eq; exact hk_eq
    have h2dvd : 2 ∣ addOrderOf P := by
      rw [← h2]
      exact hdvdL
    have hmod0 : addOrderOf P % 2 = 0 := Nat.mod_eq_zero_of_dvd h2dvd
    omega
  · have h4' : addOrderOf Q = 4 := by norm_num at hk_eq; exact hk_eq
    have h4dvd : 4 ∣ addOrderOf P := by
      rw [← h4']
      exact hdvdL
    have h2dvd : 2 ∣ addOrderOf P := dvd_trans (by norm_num : 2 ∣ 4) h4dvd
    have hmod0 : addOrderOf P % 2 = 0 := Nat.mod_eq_zero_of_dvd h2dvd
    omega

private lemma ed25519U_eq_zero_imp_y_eq_neg_one {y : Curve25519Field} (hy : y ≠ 1)
    (h : (1 + y) / (1 - y) = 0) : y = -1 := by
  have h1y : 1 - y ≠ 0 := sub_ne_zero.mpr (Ne.symm hy)
  rcases (div_eq_zero_iff.mp h) with h1 | h1
  · linear_combination h1
  · exact (h1y h1).elim

private lemma ed25519U_eq_one_imp_y_eq_zero {y : Curve25519Field} (hy : y ≠ 1)
    (h : (1 + y) / (1 - y) = 1) : y = 0 := by
  have h1y : 1 - y ≠ 0 := sub_ne_zero.mpr (Ne.symm hy)
  have h1 : 1 + y = 1 - y := (div_eq_one_iff_eq h1y).mp h
  have h2 : 2 * y = 0 := by linear_combination h1
  rcases mul_eq_zero.mp h2 with h3 | h3
  · exact (curve25519Field_two_ne_zero h3).elim
  · exact h3



theorem ed25519_y_ne_one_of_ne_zero {P : Ed25519CurvePoint} (hP0 : P ≠ 0) :
    P.1.y ≠ 1 := by
  intro hy
  have h0 : P.1 = ed25519Zero := ed25519_y_eq_one_imp_zero P.2 hy
  apply hP0
  apply Subtype.ext
  exact h0

theorem ed25519CurveBasePoint_odd : Odd (addOrderOf ed25519CurveBasePoint) := by
  rw [ed25519CurveBasePoint_addOrderOf]
  exact ed25519Order_odd

private lemma ed25519_two_nsmul_ne_zero_of_mem_odd {P : Ed25519CurvePoint}
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint) (hP0 : P ≠ 0) :
    2 • P ≠ 0 := by
  have h := add_self_ne_zero_of_mem_zmultiples_of_odd_gen
    ed25519CurveBasePoint_odd hPmem hP0
  simpa [two_nsmul] using h

private lemma ed25519_two_nsmul_eq_zero_of_x_eq_zero {P : Ed25519CurvePoint}
    (hx : P.1.x = 0) : 2 • P = 0 := by
  apply Subtype.ext
  rw [Ed25519CurvePoint.zero_val]
  have h2val : (2 • P).1 = ed25519Add P.1 P.1 := by
    rw [two_nsmul]
    rfl
  rw [h2val]
  exact ed25519_add_self_eq_zero_of_x_eq_zero P.2 hx

theorem ed25519_x_ne_zero_of_mem_odd {P : Ed25519CurvePoint}
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint) (hP0 : P ≠ 0) :
    P.1.x ≠ 0 := by
  intro hx
  exact ed25519_two_nsmul_ne_zero_of_mem_odd hPmem hP0
    (ed25519_two_nsmul_eq_zero_of_x_eq_zero hx)

theorem ed25519_y_ne_neg_one_of_mem_odd {P : Ed25519CurvePoint}
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint) (hP0 : P ≠ 0) :
    P.1.y ≠ -1 := by
  intro hy
  have hx : P.1.x = 0 := ed25519_x_eq_zero_of_y_eq_neg_one P.2 hy
  exact ed25519_two_nsmul_ne_zero_of_mem_odd hPmem hP0
    (ed25519_two_nsmul_eq_zero_of_x_eq_zero hx)

private lemma ed25519U_add_one_ne_zero {y : Curve25519Field} (hy : y ≠ 1) :
    (1 + y) / (1 - y) + 1 ≠ 0 := by
  have h1y : 1 - y ≠ 0 := sub_ne_zero.mpr (Ne.symm hy)
  have h2 : (1 + y) / (1 - y) + 1 = 2 / (1 - y) := by
    field_simp [h1y]
    ring
  rw [h2]
  exact div_ne_zero curve25519Field_two_ne_zero h1y

theorem ed25519U_ne_zero_of_mem_odd {P : Ed25519CurvePoint}
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint) (hP0 : P ≠ 0) :
    ed25519U P.1 ≠ 0 := by
  intro hu
  have hy : P.1.y ≠ 1 := ed25519_y_ne_one_of_ne_zero hP0
  have hyneg : P.1.y = -1 := by
    unfold ed25519U at hu
    exact ed25519U_eq_zero_imp_y_eq_neg_one hy hu
  exact ed25519_y_ne_neg_one_of_mem_odd hPmem hP0 hyneg

theorem ed25519U_ne_one_of_mem_odd {P : Ed25519CurvePoint}
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint) (hP0 : P ≠ 0) :
    ed25519U P.1 ≠ 1 := by
  intro hu
  have hy : P.1.y ≠ 1 := ed25519_y_ne_one_of_ne_zero hP0
  have hy0 : P.1.y = 0 := by
    unfold ed25519U at hu
    exact ed25519U_eq_one_imp_y_eq_zero hy hu
  have h4smul : ed25519Smul 4 P.1 = ed25519Zero :=
    ed25519_four_smul_eq_zero_of_y_eq_zero P.2 hy0
  have h4 : 4 • P = 0 := by
    apply Subtype.ext
    rw [Ed25519CurvePoint.zero_val]
    rw [ed25519CurvePoint_nsmul_val 4 P]
    exact h4smul
  have hPzero : P = 0 :=
    eq_zero_of_four_nsmul_eq_zero_of_mem_zmultiples_of_odd
      ed25519CurveBasePoint_odd hPmem h4
  exact hP0 hPzero

theorem ed25519U_ne_neg_one_of_mem_odd {P : Ed25519CurvePoint} (hP0 : P ≠ 0) :
    ed25519U P.1 ≠ -1 := by
  have hy : P.1.y ≠ 1 := ed25519_y_ne_one_of_ne_zero hP0
  intro h
  have h1 := ed25519U_add_one_ne_zero hy
  have h2 : (1 + P.1.y) / (1 - P.1.y) = -1 := by simpa [ed25519U] using h
  rw [h2] at h1
  norm_num at h1



theorem ed25519_u_eq_imp_eq_or_neg {P Q : Ed25519CurvePoint}
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint)
    (hQmem : Q ∈ AddSubgroup.zmultiples ed25519CurveBasePoint)
    (hP0 : P ≠ 0) (hQ0 : Q ≠ 0)
    (hu : ed25519U P.1 = ed25519U Q.1) : P = Q ∨ P = -Q := by
  have hyP1 : P.1.y ≠ 1 := ed25519_y_ne_one_of_ne_zero hP0
  have hyQ1 : Q.1.y ≠ 1 := ed25519_y_ne_one_of_ne_zero hQ0
  have h1P : 1 - P.1.y ≠ 0 := sub_ne_zero.mpr (Ne.symm hyP1)
  have h1Q : 1 - Q.1.y ≠ 0 := sub_ne_zero.mpr (Ne.symm hyQ1)
  have hy_eq : P.1.y = Q.1.y := by
    have h := hu
    unfold ed25519U at h
    rw [div_eq_div_iff h1P h1Q] at h
    have h2 : 2 * (P.1.y - Q.1.y) = 0 := by linear_combination h
    rcases mul_eq_zero.mp h2 with h3 | h3
    · exact (curve25519Field_two_ne_zero h3).elim
    · linear_combination h3
  have hden : 1 + ed25519D * P.1.y ^ 2 ≠ 0 := by
    intro hzero
    have hDy2 : ed25519D * P.1.y ^ 2 = -1 := by linear_combination hzero
    have hcurve := P.2
    unfold ed25519OnCurve at hcurve
    have h' : -P.1.x ^ 2 + P.1.y ^ 2 =
        1 + (ed25519D * P.1.y ^ 2) * P.1.x ^ 2 := by
      simpa [mul_comm, mul_left_comm, mul_assoc] using hcurve
    rw [hDy2] at h'
    have hy2 : P.1.y ^ 2 = 1 := by linear_combination h'
    rcases (sq_eq_one_iff.mp hy2) with hy1 | hyneg
    · exact hyP1 hy1
    · exact ed25519_y_ne_neg_one_of_mem_odd hPmem hP0 hyneg
  have hx2P : P.1.x ^ 2 * (1 + ed25519D * P.1.y ^ 2) = P.1.y ^ 2 - 1 := by
    have h := P.2
    unfold ed25519OnCurve at h
    linear_combination -h
  have hx2Q : Q.1.x ^ 2 * (1 + ed25519D * Q.1.y ^ 2) = Q.1.y ^ 2 - 1 := by
    have h := Q.2
    unfold ed25519OnCurve at h
    linear_combination -h
  have hx2 : P.1.x ^ 2 = Q.1.x ^ 2 := by
    have h := hx2P
    rw [hy_eq] at h
    have hmul : (P.1.x ^ 2 - Q.1.x ^ 2) * (1 + ed25519D * Q.1.y ^ 2) = 0 := by
      linear_combination h - hx2Q
    rcases mul_eq_zero.mp hmul with h3 | h3
    · linear_combination h3
    · rw [hy_eq] at hden
      exact (hden h3).elim
  rcases (sq_eq_sq_iff_eq_or_eq_neg.mp hx2) with hxeq | hxneg
  · left
    apply Subtype.ext
    ext
    · exact hxeq
    · exact hy_eq
  · right
    apply Subtype.ext
    rw [Ed25519CurvePoint.neg_val]
    ext
    · simpa [ed25519Neg, EdPoint.neg] using hxneg
    · simpa [ed25519Neg, EdPoint.neg] using hy_eq




theorem ed25519ToMontgomery_v_ne_zero {P : Ed25519CurvePoint}
    (hx : P.1.x ≠ 0) (hu : ed25519U P.1 ≠ 0) :
    (ed25519ToMontgomery P.1).v ≠ 0 := by
  unfold ed25519ToMontgomery EdwardsMontgomery.edwardsOneToMontgomery
  have hX : ed25519SqrtNegOne * P.1.x ≠ 0 :=
    mul_ne_zero ed25519SqrtNegOne_ne_zero' hx
  have hden : ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x) ≠ 0 :=
    mul_ne_zero ed25519MontgomeryScale_ne_zero' hX
  have hnum : 2 * ((1 + P.1.y) / (1 - P.1.y)) ≠ 0 := by
    have : (1 + P.1.y) / (1 - P.1.y) = ed25519U P.1 := rfl
    rw [this]
    exact mul_ne_zero curve25519Field_two_ne_zero hu
  exact div_ne_zero hnum hden



private lemma ed25519Add_y_eq_edwardsOne (P Q : Ed25519Point) :
    (P.y * Q.y + P.x * Q.x) / (1 - ed25519D * P.x * Q.x * P.y * Q.y)
      = (P.y * Q.y - (ed25519SqrtNegOne * P.x) * (ed25519SqrtNegOne * Q.x)) /
        (1 - (-ed25519D) * (ed25519SqrtNegOne * P.x) *
          (ed25519SqrtNegOne * Q.x) * P.y * Q.y) := by
  have hs : ed25519SqrtNegOne * ed25519SqrtNegOne = -1 := by
    rw [← sq]; exact ed25519SqrtNegOne_sq
  have hprod : (ed25519SqrtNegOne * P.x) * (ed25519SqrtNegOne * Q.x) =
      -(P.x * Q.x) := by
    rw [show (ed25519SqrtNegOne * P.x) * (ed25519SqrtNegOne * Q.x) =
        (ed25519SqrtNegOne * ed25519SqrtNegOne) * (P.x * Q.x) by ring]
    rw [hs]; ring
  have hden2 : (-ed25519D) * (ed25519SqrtNegOne * P.x) *
      (ed25519SqrtNegOne * Q.x) * P.y * Q.y =
      ed25519D * P.x * Q.x * P.y * Q.y := by
    calc
      (-ed25519D) * (ed25519SqrtNegOne * P.x) * (ed25519SqrtNegOne * Q.x) * P.y * Q.y
          = (-ed25519D) * (ed25519SqrtNegOne * ed25519SqrtNegOne) *
              (P.x * Q.x) * P.y * Q.y := by ring
      _ = (-ed25519D) * (-1) * (P.x * Q.x) * P.y * Q.y := by rw [hs]
      _ = ed25519D * P.x * Q.x * P.y * Q.y := by ring
  rw [hprod, hden2]
  ring

private lemma u_sub_one_div_add_one {y : Curve25519Field} (hy : y ≠ 1) :
    ((1 + y) / (1 - y) - 1) / ((1 + y) / (1 - y) + 1) = y := by
  have h1y : 1 - y ≠ 0 := sub_ne_zero.mpr (Ne.symm hy)
  have h2 : (1 + y) / (1 - y) + 1 = 2 / (1 - y) := by
    field_simp [h1y]
    ring
  have h1 : (1 + y) / (1 - y) - 1 = 2 * y / (1 - y) := by
    field_simp [h1y]
    ring
  rw [h1, h2]
  field_simp [h1y, curve25519Field_two_ne_zero]

private lemma ed25519_hD_factor (e a b : Curve25519Field) (hden : 1 - e * a * b ≠ 0) :
    1 - b + a - e * a * b = (1 - e * a * b) * (1 - (b - a) / (1 - e * a * b)) := by
  have hden' : 1 - b * a * e ≠ 0 := by
    simpa [mul_comm, mul_left_comm, mul_assoc] using hden
  field_simp [hden, hden']
  ring

set_option maxHeartbeats 0 in
theorem ed25519ToMontgomery_hD
    (P Q : Ed25519CurvePoint)
    (hyP : P.1.y ≠ 1) (hxP : P.1.x ≠ 0)
    (hyQ : Q.1.y ≠ 1) (hxQ : Q.1.x ≠ 0)
    (hv1 : (ed25519ToMontgomery P.1).v ≠ 0)
    (hv2 : (ed25519ToMontgomery Q.1).v ≠ 0)
    (hsum : P + Q ≠ 0) :
    let u1 := (ed25519ToMontgomery P.1).u
    let u2 := (ed25519ToMontgomery Q.1).u
    let c := (ed25519ToMontgomery P.1).v * (ed25519ToMontgomery Q.1).v
    let a := 4 * u1 * u2 / ((1 - (-ed25519D)) * c)
    let b := ((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1))
    1 - b + a - (-ed25519D) * a * b ≠ 0 := by
  let Q1 := ed25519ToMontgomery P.1
  let Q2 := ed25519ToMontgomery Q.1
  let u1 := Q1.u
  let u2 := Q2.u
  let v1 := Q1.v
  let v2 := Q2.v
  let c := v1 * v2
  have hu1' : u1 = (1 + P.1.y) / (1 - P.1.y) := by
    dsimp only [u1, Q1]
    unfold ed25519ToMontgomery
    simp [EdwardsMontgomery.edwardsOneToMontgomery]
  have hu2' : u2 = (1 + Q.1.y) / (1 - Q.1.y) := by
    dsimp only [u2, Q2]
    unfold ed25519ToMontgomery
    simp [EdwardsMontgomery.edwardsOneToMontgomery]
  have hX1 : ed25519SqrtNegOne * P.1.x ≠ 0 :=
    mul_ne_zero ed25519SqrtNegOne_ne_zero' hxP
  have hX2 : ed25519SqrtNegOne * Q.1.x ≠ 0 :=
    mul_ne_zero ed25519SqrtNegOne_ne_zero' hxQ
  have hv1def : v1 = 2 * u1 / (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x)) := by
    rw [hu1']
    unfold v1 Q1 ed25519ToMontgomery
    simp [EdwardsMontgomery.edwardsOneToMontgomery]
  have hv2def : v2 = 2 * u2 / (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x)) := by
    rw [hu2']
    unfold v2 Q2 ed25519ToMontgomery
    simp [EdwardsMontgomery.edwardsOneToMontgomery]
  have hprod1 : v1 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x)) = 2 * u1 := by
    rw [hv1def]
    exact div_mul_cancel₀ (2 * u1) (mul_ne_zero ed25519MontgomeryScale_ne_zero' hX1)
  have hprod2 : v2 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x)) = 2 * u2 := by
    rw [hv2def]
    exact div_mul_cancel₀ (2 * u2) (mul_ne_zero ed25519MontgomeryScale_ne_zero' hX2)
  have hs2 : ed25519MontgomeryScale ^ 2 = 1 - (-ed25519D) := by
    rw [show 1 - (-ed25519D) = 1 + ed25519D by ring]
    exact ed25519MontgomeryScale_sq
  have hprod : v1 * v2 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x)) *
      (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x)) = 4 * u1 * u2 := by
    calc
      v1 * v2 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x)) *
          (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x)) =
          (v1 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x))) *
            (v2 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x))) := by ring
      _ = (2 * u1) * (2 * u2) := by rw [hprod1, hprod2]
      _ = 4 * u1 * u2 := by ring
  have hprod' : v1 * v2 * ((1 - (-ed25519D)) *
      ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x))) = 4 * u1 * u2 := by
    calc
      v1 * v2 * ((1 - (-ed25519D)) *
          ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x))) =
          v1 * v2 * (ed25519MontgomeryScale ^ 2 *
            ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x))) := by rw [← hs2]
      _ = v1 * v2 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x)) *
            (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x)) := by ring
      _ = 4 * u1 * u2 := hprod
  have hX1X2 : (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x) =
      4 * u1 * u2 / ((1 - (-ed25519D)) * (v1 * v2)) := by
    have h1e : 1 - (-ed25519D) ≠ 0 := by
      rw [show 1 - (-ed25519D) = 1 + ed25519D by ring]
      exact ed25519_one_plus_d_ne_zero'
    have hcv : v1 * v2 ≠ 0 := mul_ne_zero hv1 hv2
    rw [eq_div_iff (mul_ne_zero h1e hcv)]
    calc
      (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x) *
          ((1 - (-ed25519D)) * (v1 * v2)) =
          v1 * v2 * ((1 - (-ed25519D)) *
            ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x))) := by ring
      _ = 4 * u1 * u2 := hprod'
  have hX1X2' : 4 * u1 * u2 / ((1 - (-ed25519D)) * c) =
      (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x) := by
    dsimp only [c]
    exact hX1X2.symm
  have hb : ((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1)) = P.1.y * Q.1.y := by
    rw [hu1', hu2']
    rw [u_sub_one_div_add_one hyP, u_sub_one_div_add_one hyQ]
  have hi2 : ed25519SqrtNegOne * ed25519SqrtNegOne = -1 := by
    rw [← sq]; exact ed25519SqrtNegOne_sq
  have hprod_x : (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x) =
      -(P.1.x * Q.1.x) := by
    calc
      (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x) =
          (ed25519SqrtNegOne * ed25519SqrtNegOne) * (P.1.x * Q.1.x) := by ring
      _ = -(P.1.x * Q.1.x) := by rw [hi2]; ring
  have hden_ed : 1 - (-ed25519D) *
      ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x)) *
      (P.1.y * Q.1.y) ≠ 0 := by
    rw [hprod_x]
    have hEq : 1 - (-ed25519D) * (-(P.1.x * Q.1.x)) * (P.1.y * Q.1.y) =
        1 - ed25519D * P.1.x * Q.1.x * P.1.y * Q.1.y := by ring
    rw [hEq]
    exact (ed25519Add_denominators_ne_zero P.2 Q.2).2
  have hy3 : (P.1.y * Q.1.y -
      (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x)) /
      (1 - (-ed25519D) * ((ed25519SqrtNegOne * P.1.x) *
        (ed25519SqrtNegOne * Q.1.x)) * (P.1.y * Q.1.y)) =
      (ed25519Add P.1 Q.1).y := by
    rw [ed25519Add_y_val]
    have h := (ed25519Add_y_eq_edwardsOne P.1 Q.1).symm
    simpa [mul_assoc] using h
  dsimp only
  rw [hX1X2', hb]
  have hsum_y : (ed25519Add P.1 Q.1).y ≠ 1 := by
    have h := ed25519_y_ne_one_of_ne_zero hsum
    simpa [Ed25519CurvePoint.add_val] using h
  rw [ed25519_hD_factor (-ed25519D)
    ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x))
    (P.1.y * Q.1.y) hden_ed]
  rw [hy3]
  exact mul_ne_zero hden_ed (sub_ne_zero.mpr (Ne.symm hsum_y))




theorem ed25519ToMontgomeryPoint_neg (P : Ed25519CurvePoint)
    (hy : P.1.y ≠ 1) (hx : P.1.x ≠ 0)
    (hyNeg : (-P).1.y ≠ 1) (hxNeg : (-P).1.x ≠ 0) :
    ed25519ToMontgomeryPoint (-P) hyNeg hxNeg = - ed25519ToMontgomeryPoint P hy hx := by
  unfold ed25519ToMontgomeryPoint
  rw [WeierstrassCurve.Affine.Point.neg_some]
  rw [WeierstrassCurve.Affine.Point.some.injEq]
  constructor
  · simp [ed25519ToMontgomery, EdwardsMontgomery.edwardsOneToMontgomery,
      Ed25519CurvePoint.neg_val, ed25519Neg, EdPoint.neg]
  · simp [ed25519ToMontgomery, EdwardsMontgomery.edwardsOneToMontgomery,
      Ed25519CurvePoint.neg_val, ed25519Neg, EdPoint.neg, MontgomeryCurve.weierstrass]
    rw [div_neg]



set_option maxHeartbeats 0 in
private lemma ed25519U_two_base :
    ed25519U (2 • ed25519CurveBasePoint).1 =
      (curve25519BaseU ^ 2 - 1) ^ 2 /
        (4 * curve25519BaseU *
          (curve25519BaseU ^ 2 + curve25519A * curve25519BaseU + 1)) := by
  have h2 : (2 • ed25519CurveBasePoint).1 =
      ed25519Add ed25519BasePoint ed25519BasePoint := by
    rw [two_nsmul]
    rfl
  have h2ne0 : 2 • ed25519CurveBasePoint ≠ 0 := by
    apply ed25519CurveBasePoint_exact_order 2 (by norm_num)
    norm_num [ed25519Order]
  have hy2 : (2 • ed25519CurveBasePoint).1.y ≠ 1 := ed25519_y_ne_one_of_ne_zero h2ne0
  have hy2' : (ed25519Add ed25519BasePoint ed25519BasePoint).y ≠ 1 := by
    simpa [h2] using hy2
  rw [h2]
  unfold ed25519U
  rw [ed25519Add_y_val]
  have hden_add : 1 - ed25519D * ed25519BasePoint.x * ed25519BasePoint.x *
      ed25519BasePoint.y * ed25519BasePoint.y ≠ 0 := by
    exact (ed25519Add_denominators_ne_zero
      ed25519BasePoint_onCurve ed25519BasePoint_onCurve).2
  have h1y2 : 1 - (ed25519Add ed25519BasePoint ed25519BasePoint).y ≠ 0 :=
    sub_ne_zero.mpr (Ne.symm hy2')
  have hden_rhs : 4 * curve25519BaseU *
      (curve25519BaseU ^ 2 + curve25519A * curve25519BaseU + 1) ≠ 0 := by decide
  have hden_add' : 1 - ed25519BasePoint.y ^ 2 * ed25519BasePoint.x ^ 2 *
      ed25519D ≠ 0 := by
    simpa [pow_two, mul_comm, mul_left_comm, mul_assoc] using hden_add
  have h1y2' : 1 - (ed25519BasePoint.y ^ 2 + ed25519BasePoint.x ^ 2) /
      (1 - ed25519BasePoint.y ^ 2 * ed25519BasePoint.x ^ 2 * ed25519D) ≠ 0 := by
    simpa [pow_two, mul_comm, mul_left_comm, mul_assoc, ed25519Add_y_val] using h1y2
  have hLden : 1 - ed25519BasePoint.y ^ 2 * ed25519BasePoint.x ^ 2 *
      ed25519D - (ed25519BasePoint.y ^ 2 + ed25519BasePoint.x ^ 2) ≠ 0 := by
    intro hzero
    apply h1y2'
    field_simp [hden_add']
    ring_nf
    exact hzero
  have hdenR' : curve25519BaseU * 4 *
      (curve25519BaseU * (curve25519BaseU + curve25519A) + 1) ≠ 0 := by decide
  field_simp [hden_add', hLden, hdenR']
  rw [eq_div_iff hdenR']
  decide



set_option maxHeartbeats 0 in
set_option maxRecDepth 100000 in
theorem ed25519ToMontgomeryPoint_double_base :
    MontgomeryCurve.Point.xCoord?
      (ed25519ToMontgomeryPoint ed25519CurveBasePoint
          (ed25519_y_ne_one_of_ne_zero ed25519CurveBasePoint_ne_zero)
          (ed25519_x_ne_zero_of_mem_odd
            (AddSubgroup.mem_zmultiples_iff.mpr ⟨1, by simp⟩)
            ed25519CurveBasePoint_ne_zero) +
        ed25519ToMontgomeryPoint ed25519CurveBasePoint
          (ed25519_y_ne_one_of_ne_zero ed25519CurveBasePoint_ne_zero)
          (ed25519_x_ne_zero_of_mem_odd
            (AddSubgroup.mem_zmultiples_iff.mpr ⟨1, by simp⟩)
            ed25519CurveBasePoint_ne_zero))
      = some (ed25519U (2 • ed25519CurveBasePoint).1) := by
  let hyB : ed25519CurveBasePoint.1.y ≠ 1 :=
    ed25519_y_ne_one_of_ne_zero ed25519CurveBasePoint_ne_zero
  let hxB : ed25519CurveBasePoint.1.x ≠ 0 :=
    ed25519_x_ne_zero_of_mem_odd
      (AddSubgroup.mem_zmultiples_iff.mpr ⟨1, by simp⟩)
      ed25519CurveBasePoint_ne_zero
  have hEq : (MontgomeryCurve.weierstrass curve25519A).toAffine.Equation 9
      curve25519BaseV := by
    apply (MontgomeryCurve.equation_iff curve25519A 9 curve25519BaseV).mpr
    have hOn := curve25519MontgomeryBasePoint_onCurve
    unfold montgomeryOnCurve at hOn
    simpa [curve25519MontgomeryBasePoint, curve25519BaseU] using hOn
  have hNon : (MontgomeryCurve.weierstrass curve25519A).toAffine.Nonsingular 9
      curve25519BaseV :=
    (WeierstrassCurve.Affine.equation_iff_nonsingular_of_Δ_ne_zero
      (W := (MontgomeryCurve.weierstrass curve25519A).toAffine)
      curve25519Montgomery_delta_ne_zero).mp hEq
  have hM : ed25519ToMontgomeryPoint ed25519CurveBasePoint hyB hxB =
      WeierstrassCurve.Affine.Point.some 9 curve25519BaseV hNon := by
    unfold ed25519ToMontgomeryPoint
    rw [WeierstrassCurve.Affine.Point.some.injEq]
    constructor
    · change (ed25519ToMontgomery ed25519BasePoint).u = 9
      rw [ed25519BasePoint_toMontgomery]
      rfl
    · change (ed25519ToMontgomery ed25519BasePoint).v = curve25519BaseV
      rw [ed25519BasePoint_toMontgomery]
      rfl
  have hV0 : curve25519BaseV ≠ 0 := by decide
  have hVne : curve25519BaseV ≠
      (MontgomeryCurve.weierstrass curve25519A).toAffine.negY 9 curve25519BaseV := by
    simp [MontgomeryCurve.weierstrass, WeierstrassCurve.Affine.negY]
    intro h
    have h2 : (2 : Curve25519Field) * curve25519BaseV = 0 := by linear_combination h
    rcases mul_eq_zero.mp h2 with h2' | h2'
    · exact curve25519Field_two_ne_zero h2'
    · exact hV0 h2'
  rw [hM, MontgomeryCurve.double_xCoord hNon hVne]
  rw [ed25519U_two_base]
  rfl


private lemma ed25519_u_of_addY (e a b : Curve25519Field)
    (hden : 1 - e * a * b ≠ 0) (hD : 1 - b + a - e * a * b ≠ 0) :
    (1 + (b - a) / (1 - e * a * b)) / (1 - (b - a) / (1 - e * a * b))
      = (1 + b - a - e * a * b) / (1 - b + a - e * a * b) := by
  have hden' : 1 - b * a * e ≠ 0 := by
    simpa [mul_comm, mul_left_comm, mul_assoc] using hden
  have h1 : 1 + (b - a) / (1 - e * a * b) =
      (1 + b - a - e * a * b) / (1 - e * a * b) := by
    rw [eq_div_iff hden]
    field_simp [hden, hden']
    ring
  have h2 : 1 - (b - a) / (1 - e * a * b) =
      (1 - b + a - e * a * b) / (1 - e * a * b) := by
    rw [eq_div_iff hden]
    field_simp [hden, hden']
    ring
  rw [h1, h2]
  have hD' : 1 - b + a - b * a * e ≠ 0 := by
    simpa [mul_comm, mul_left_comm, mul_assoc] using hD
  field_simp [hden', hD']

theorem ed25519ToMontgomeryPoint_xCoord (P : Ed25519CurvePoint)
    (hy : P.1.y ≠ 1) (hx : P.1.x ≠ 0) :
    MontgomeryCurve.Point.xCoord? (ed25519ToMontgomeryPoint P hy hx) = some (ed25519U P.1) := by
  unfold ed25519ToMontgomeryPoint ed25519U ed25519ToMontgomery
  simp [EdwardsMontgomery.edwardsOneToMontgomery, MontgomeryCurve.Point.xCoord?]


set_option maxHeartbeats 0 in
theorem ed25519ToMontgomeryPoint_xCoord_add
    (P Q : Ed25519CurvePoint)
    (hyP : P.1.y ≠ 1) (hxP : P.1.x ≠ 0)
    (hyQ : Q.1.y ≠ 1) (hxQ : Q.1.x ≠ 0)
    (hsum : P + Q ≠ 0)
    (hx : (ed25519ToMontgomery P.1).u ≠ (ed25519ToMontgomery Q.1).u)
    (hv1 : (ed25519ToMontgomery P.1).v ≠ 0)
    (hv2 : (ed25519ToMontgomery Q.1).v ≠ 0)
    (hD : let u1 := (ed25519ToMontgomery P.1).u
          let u2 := (ed25519ToMontgomery Q.1).u
          let c := (ed25519ToMontgomery P.1).v * (ed25519ToMontgomery Q.1).v
          let a := 4 * u1 * u2 / ((1 - (-ed25519D)) * c)
          let b := ((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1))
          1 - b + a - (-ed25519D) * a * b ≠ 0) :
    MontgomeryCurve.Point.xCoord?
        (ed25519ToMontgomeryPoint P hyP hxP + ed25519ToMontgomeryPoint Q hyQ hxQ)
      = some (ed25519U (P + Q).1) := by
  let Q1 := ed25519ToMontgomery P.1
  let Q2 := ed25519ToMontgomery Q.1
  let u1 := Q1.u
  let u2 := Q2.u
  let v1 := Q1.v
  let v2 := Q2.v
  let c := v1 * v2
  have h1D : (1 + ed25519D) ≠ 0 := by
    intro h
    have hD : ed25519D = -1 := by linear_combination h
    apply ed25519D_not_isSquare
    rw [hD]
    exact ed25519_neg_one_isSquare
  have hi0 : ed25519SqrtNegOne ≠ 0 := by
    intro h
    have hs := ed25519SqrtNegOne_sq
    rw [h] at hs
    norm_num at hs
  have hs0 : ed25519MontgomeryScale ≠ 0 := by
    intro h
    have hs := ed25519MontgomeryScale_sq
    rw [h] at hs
    exact h1D (by simpa using hs.symm)
  have hQ1u : Q1.u = ed25519U P.1 := by
    unfold ed25519U Q1 ed25519ToMontgomery
    rfl
  have hQ2u : Q2.u = ed25519U Q.1 := by
    unfold ed25519U Q2 ed25519ToMontgomery
    rfl
  have hu1' : u1 = (1 + P.1.y) / (1 - P.1.y) := by
    dsimp only [u1, Q1]
    unfold ed25519ToMontgomery
    simp [EdwardsMontgomery.edwardsOneToMontgomery]
  have hu2' : u2 = (1 + Q.1.y) / (1 - Q.1.y) := by
    dsimp only [u2, Q2]
    unfold ed25519ToMontgomery
    simp [EdwardsMontgomery.edwardsOneToMontgomery]
  have hA : 2 * (1 + (-ed25519D)) / (1 - (-ed25519D)) = curve25519A := by
    rw [show 1 + (-ed25519D) = 1 - ed25519D by ring,
      show 1 - (-ed25519D) = 1 + ed25519D by ring]
    exact curve25519A_birational.symm
  have h1 : v1 ^ 2 = u1 ^ 3 + curve25519A * u1 ^ 2 + u1 := by
    have h := ed25519ToMontgomery_onCurve P.2 hyP hxP
    unfold montgomeryOnCurve at h
    simpa [v1, u1, Q1, ed25519ToMontgomery] using h
  have h2 : v2 ^ 2 = u2 ^ 3 + curve25519A * u2 ^ 2 + u2 := by
    have h := ed25519ToMontgomery_onCurve Q.2 hyQ hxQ
    unfold montgomeryOnCurve at h
    simpa [v2, u2, Q2, ed25519ToMontgomery] using h
  have h1' : v1 ^ 2 = u1 ^ 3 + (2 * (1 + (-ed25519D)) / (1 - (-ed25519D))) * u1 ^ 2 + u1 := by
    rw [hA]; exact h1
  have h2' : v2 ^ 2 = u2 ^ 3 + (2 * (1 + (-ed25519D)) / (1 - (-ed25519D))) * u2 ^ 2 + u2 := by
    rw [hA]; exact h2
  have hc : c ^ 2 =
      (u1 ^ 3 + (2 * (1 + (-ed25519D)) / (1 - (-ed25519D))) * u1 ^ 2 + u1) *
      (u2 ^ 3 + (2 * (1 + (-ed25519D)) / (1 - (-ed25519D))) * u2 ^ 2 + u2) := by
    dsimp only [c]
    rw [mul_pow, h1', h2']
  have hsum_ne : u1 - u2 ≠ 0 := by
    dsimp only [u1, u2]; exact sub_ne_zero.mpr hx
  have hD' : let a := 4 * u1 * u2 / ((1 - (-ed25519D)) * c)
      let b := ((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1))
      1 - b + a - (-ed25519D) * a * b ≠ 0 := by
    simpa [u1, u2, c, v1, v2, Q1, Q2] using hD
  have hgen := edwardsOneMontgomery_u_add
    (e := -ed25519D) (u1 := u1) (u2 := u2) (c := c)
    (by simpa using h1D)
    (by rw [hu1']; exact ed25519U_add_one_ne_zero hyP)
    (by rw [hu2']; exact ed25519U_add_one_ne_zero hyQ)
    (by dsimp only [c]; exact mul_ne_zero hv1 hv2)
    hsum_ne hc hD'
  dsimp only at hgen
  have hX1 : ed25519SqrtNegOne * P.1.x ≠ 0 := mul_ne_zero hi0 hxP
  have hX2 : ed25519SqrtNegOne * Q.1.x ≠ 0 := mul_ne_zero hi0 hxQ
  have hv1def : v1 = 2 * u1 / (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x)) := by
    rw [hu1']
    unfold v1 Q1 ed25519ToMontgomery
    simp [EdwardsMontgomery.edwardsOneToMontgomery]
  have hv2def : v2 = 2 * u2 / (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x)) := by
    rw [hu2']
    unfold v2 Q2 ed25519ToMontgomery
    simp [EdwardsMontgomery.edwardsOneToMontgomery]
  have hprod1 : v1 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x)) = 2 * u1 := by
    rw [hv1def]
    field_simp [mul_ne_zero hs0 hX1]
  have hprod2 : v2 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x)) = 2 * u2 := by
    rw [hv2def]
    field_simp [mul_ne_zero hs0 hX2]
  have hs2 : ed25519MontgomeryScale ^ 2 = 1 - (-ed25519D) := by
    rw [show 1 - (-ed25519D) = 1 + ed25519D by ring]
    exact ed25519MontgomeryScale_sq
  have hprod : v1 * v2 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x)) *
      (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x)) = 4 * u1 * u2 := by
    calc
      v1 * v2 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x)) *
          (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x)) =
          (v1 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x))) *
            (v2 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x))) := by ring
      _ = (2 * u1) * (2 * u2) := by rw [hprod1, hprod2]
      _ = 4 * u1 * u2 := by ring
  have hprod' : v1 * v2 * ((1 - (-ed25519D)) *
      ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x))) = 4 * u1 * u2 := by
    calc
      v1 * v2 * ((1 - (-ed25519D)) *
          ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x))) =
          v1 * v2 * (ed25519MontgomeryScale ^ 2 *
            ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x))) := by rw [← hs2]
      _ = v1 * v2 * (ed25519MontgomeryScale * (ed25519SqrtNegOne * P.1.x)) *
            (ed25519MontgomeryScale * (ed25519SqrtNegOne * Q.1.x)) := by ring
      _ = 4 * u1 * u2 := hprod
  have hX1X2 : (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x) =
      4 * u1 * u2 / ((1 - (-ed25519D)) * (v1 * v2)) := by
    have h1e : 1 - (-ed25519D) ≠ 0 := by simpa using h1D
    have hcv : v1 * v2 ≠ 0 := mul_ne_zero hv1 hv2
    rw [eq_div_iff (mul_ne_zero h1e hcv)]
    calc
      (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x) *
          ((1 - (-ed25519D)) * (v1 * v2)) =
          v1 * v2 * ((1 - (-ed25519D)) *
            ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x))) := by ring
      _ = 4 * u1 * u2 := hprod'
  have hX1X2' : 4 * u1 * u2 / ((1 - (-ed25519D)) * c) =
      (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x) := by
    dsimp only [c]
    exact hX1X2.symm
  have hb : ((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1)) = P.1.y * Q.1.y := by
    rw [hu1', hu2']
    rw [u_sub_one_div_add_one hyP, u_sub_one_div_add_one hyQ]
  have hi2 : ed25519SqrtNegOne * ed25519SqrtNegOne = -1 := by
    rw [← sq]; exact ed25519SqrtNegOne_sq
  have hprod_x : (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x) =
      -(P.1.x * Q.1.x) := by
    calc
      (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x) =
          (ed25519SqrtNegOne * ed25519SqrtNegOne) * (P.1.x * Q.1.x) := by ring
      _ = -(P.1.x * Q.1.x) := by rw [hi2]; ring
  have hden_ed : 1 - (-ed25519D) *
      ((ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x)) *
      (P.1.y * Q.1.y) ≠ 0 := by
    rw [hprod_x]
    have hEq : 1 - (-ed25519D) * (-(P.1.x * Q.1.x)) * (P.1.y * Q.1.y) =
        1 - ed25519D * P.1.x * Q.1.x * P.1.y * Q.1.y := by ring
    rw [hEq]
    exact (ed25519Add_denominators_ne_zero P.2 Q.2).2
  have hy3 : (P.1.y * Q.1.y -
      (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x)) /
      (1 - (-ed25519D) * ((ed25519SqrtNegOne * P.1.x) *
        (ed25519SqrtNegOne * Q.1.x)) * (P.1.y * Q.1.y)) =
      (ed25519Add P.1 Q.1).y := by
    rw [ed25519Add_y_val]
    have h := (ed25519Add_y_eq_edwardsOne P.1 Q.1).symm
    simpa [mul_assoc] using h
  have hD'' := hD'
  dsimp only at hD''
  rw [hX1X2', hb] at hD''
  have hLHS : (1 + ((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1)) -
        4 * u1 * u2 / ((1 - (-ed25519D)) * c) -
        (-ed25519D) * (4 * u1 * u2 / ((1 - (-ed25519D)) * c)) *
          (((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1)))) /
      (1 - ((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1)) +
        4 * u1 * u2 / ((1 - (-ed25519D)) * c) -
        (-ed25519D) * (4 * u1 * u2 / ((1 - (-ed25519D)) * c)) *
          (((u1 - 1) / (u1 + 1)) * ((u2 - 1) / (u2 + 1)))) =
      ed25519U (P + Q).1 := by
    rw [hX1X2', hb]
    rw [← ed25519_u_of_addY (e := -ed25519D)
      (a := (ed25519SqrtNegOne * P.1.x) * (ed25519SqrtNegOne * Q.1.x))
      (b := P.1.y * Q.1.y) hden_ed hD'']
    rw [hy3]
    rw [← Ed25519CurvePoint.add_val P Q]
    unfold ed25519U
    rfl
  have hgenR := hLHS.symm.trans hgen
  have hRHS : ed25519U (P + Q).1 =
      ((v2 - v1) / (u2 - u1)) ^ 2 - curve25519A - u1 - u2 := by
    rw [hgenR]
    rw [← h1', ← h2']
    rw [show v1 ^ 2 + v2 ^ 2 - 2 * c = (v2 - v1) ^ 2 by
      dsimp only [c]; ring]
    rw [show (v2 - v1) ^ 2 / (u2 - u1) ^ 2 =
      ((v2 - v1) / (u2 - u1)) ^ 2 by rw [div_pow]]
    rw [hA]
  have h21 : u2 - u1 ≠ 0 := by
    intro h
    apply hsum_ne
    linear_combination -h
  have hfrac : (v1 - v2) / (u1 - u2) = (v2 - v1) / (u2 - u1) := by
    rw [div_eq_div_iff hsum_ne h21]
    ring
  have hxsum : MontgomeryCurve.Point.xCoord?
      (ed25519ToMontgomeryPoint P hyP hxP + ed25519ToMontgomeryPoint Q hyQ hxQ)
      = some (((v1 - v2) / (u1 - u2)) ^ 2 - curve25519A - u1 - u2) := by
    unfold ed25519ToMontgomeryPoint
    rw [MontgomeryCurve.xCoord_add_of_X_ne (hx := hx)]
    simp [WeierstrassCurve.Affine.slope_of_X_ne hx, MontgomeryCurve.weierstrass]
    dsimp only [u1, u2, v1, v2, Q1, Q2]
  have hRHS1 : ((v1 - v2) / (u1 - u2)) ^ 2 - curve25519A - u1 - u2 =
      ed25519U (P + Q).1 := by
    rw [hfrac]
    exact hRHS.symm
  rw [hRHS1] at hxsum
  exact hxsum

/-! ## X25519: clamping and the Montgomery ladder -/

/-- X25519 scalar clamping: clear bits 0, 1, 2 and 255, set bit 254. -/
def clampScalar (n : Nat) : Nat := (n &&& (2 ^ 255 - 8)) ||| 2 ^ 254

theorem clampScalar_lt (n : Nat) : clampScalar n < 2 ^ 255 := by
  unfold clampScalar
  apply Nat.or_lt_two_pow
  · exact Nat.and_lt_two_pow _ (by norm_num)
  · norm_num

theorem clampScalar_testBit_254 (n : Nat) : (clampScalar n).testBit 254 = true := by
  unfold clampScalar
  rw [Nat.testBit_or, Nat.testBit_and]
  have hmask : (2 ^ 255 - 8 : Nat).testBit 254 = true := by
    rw [show (2 : Nat) ^ 255 - 8 = 2 ^ 255 - (7 + 1) by norm_num]
    rw [Nat.testBit_two_pow_sub_succ (by norm_num : 7 < 2 ^ 255) 254]
    have h7 : Nat.testBit 7 254 = false :=
      Nat.testBit_lt_two_pow (by norm_num : 7 < 2 ^ 254)
    simp [h7]
  have hpow : (2 ^ 254 : Nat).testBit 254 = true := Nat.testBit_two_pow_self
  simp only [hmask, hpow, Bool.and_true, Bool.or_true]

/-- A projective Montgomery ladder state `(x2, z2, x3, z3)`. -/
structure LadderState (K : Type*) where
  x2 : K
  z2 : K
  x3 : K
  z3 : K

@[ext] theorem LadderState.ext {K : Type*} {s t : LadderState K}
    (h2 : s.x2 = t.x2) (hz2 : s.z2 = t.z2) (h3 : s.x3 = t.x3) (hz3 : s.z3 = t.z3) :
    s = t := by
  cases s
  cases t
  simp_all

/-- Initial ladder state `(1, 0, u, 1)`. -/
def ladderInit {K : Type*} [Zero K] [One K] (u : K) : LadderState K := ⟨1, 0, u, 1⟩

/-- The state `(1, 0, 0, 0)`, a fixed state of the zero-`u` ladder after its
first step. -/
def ladderZeroState {K : Type*} [Zero K] [One K] : LadderState K := ⟨1, 0, 0, 0⟩

/-- The all-zero state, an absorbing state of the zero-`u` ladder. -/
def ladderAbsorbingState {K : Type*} [Zero K] : LadderState K := ⟨0, 0, 0, 0⟩

/-- C++ `sel25519` pair exchange, as a Boolean conditional swap. -/
def ladderCswap {K : Type*} (s : LadderState K) (b : Bool) : LadderState K :=
  if b then ⟨s.x3, s.z3, s.x2, s.z2⟩ else s

/-- One field step of the Montgomery ladder, matching the C++ implementation
and RFC 7748.  The `x3`/`z3` regression is locked by `ladderStep_x3_z3`. -/
def ladderStep {K : Type*} [CommRing K] (a24 x1 : K) (s : LadderState K) :
    LadderState K :=
  let a := s.x2 + s.z2
  let b := s.x2 - s.z2
  let aa := a * a
  let bb := b * b
  let e := aa - bb
  let c := s.x3 + s.z3
  let d := s.x3 - s.z3
  let da := d * a
  let cb := c * b
  { x2 := aa * bb
    z2 := e * (aa + a24 * e)
    x3 := (da + cb) * (da + cb)
    z3 := x1 * (da - cb) * (da - cb) }

/-- Regression lock for the corrected `x3`/`z3` formulas (C++ implementation
and RFC 7748): `x3 = (da + cb)^2` and `z3 = x1 * (da - cb)^2`.  An earlier
version of this file multiplied both coordinates by `x1` and had the signs
swapped; this theorem makes the intended formula explicit. -/
theorem ladderStep_x3_z3 {K : Type*} [CommRing K] (a24 x1 : K) (s : LadderState K) :
    (ladderStep a24 x1 s).x3 =
      ((s.x3 - s.z3) * (s.x2 + s.z2) + (s.x3 + s.z3) * (s.x2 - s.z2)) ^ 2 ∧
    (ladderStep a24 x1 s).z3 =
      x1 * ((s.x3 - s.z3) * (s.x2 + s.z2) - (s.x3 + s.z3) * (s.x2 - s.z2)) ^ 2 := by
  constructor <;> simp only [ladderStep] <;> ring

/-- `ladderStep` is homogeneous in the two projective coordinate pairs:
scaling `(x2, z2)` by `λ` and `(x3, z3)` by `μ` scales the new `(x2, z2)` by
`λ ^ 4` and the new `(x3, z3)` by `λ ^ 2 * μ ^ 2`. -/
theorem ladderStep_scale {K : Type*} [CommRing K] (a24 x1 : K)
    (s : LadderState K) (l μ : K) :
    ladderStep a24 x1 ⟨l * s.x2, l * s.z2, μ * s.x3, μ * s.z3⟩ =
      ⟨l ^ 4 * (ladderStep a24 x1 s).x2,
       l ^ 4 * (ladderStep a24 x1 s).z2,
       l ^ 2 * μ ^ 2 * (ladderStep a24 x1 s).x3,
       l ^ 2 * μ ^ 2 * (ladderStep a24 x1 s).z3⟩ := by
  ext <;> simp only [ladderStep] <;> ring

/-- The ladder constant satisfies `4 * 121665 = 486662 - 2` in the
Curve25519 base field. -/
theorem curve25519A24_mul_four :
    (4 : Curve25519Field) * curve25519A24 = curve25519A - 2 := by
  decide

/-- On affine representatives `(x2, 1)` and `(x3, 1)`, `ladderStep` computes
the Montgomery doubling and differential-addition coordinates explicitly. -/
theorem ladderStep_affine {K : Type*} [CommRing K] (A a24 x1 x2 x3 : K)
    (hA : 4 * a24 = A - 2) :
    let s := ladderStep a24 x1 ⟨x2, 1, x3, 1⟩
    s.x2 = (x2 ^ 2 - 1) ^ 2 ∧
    s.z2 = 4 * x2 * (x2 ^ 2 + A * x2 + 1) ∧
    s.x3 = 4 * (x2 * x3 - 1) ^ 2 ∧
    s.z3 = 4 * x1 * (x3 - x2) ^ 2 := by
  simp only [ladderStep]
  refine ⟨?_, ?_, ?_, ?_⟩
  · ring_nf
  · ring_nf
    linear_combination (4 * x2 ^ 2) * hA
  · ring_nf
  · ring_nf

/-- The affine step ratios are exactly the Montgomery doubling and
differential-addition `x`-coordinates. -/
theorem ladderStep_affine_ratios {K : Type*} [Field K] (A a24 x1 x2 x3 : K)
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2)
    (hx1 : x1 ≠ 0) (hΔ : x3 - x2 ≠ 0) :
    (ladderStep a24 x1 ⟨x2, 1, x3, 1⟩).x2 /
        (ladderStep a24 x1 ⟨x2, 1, x3, 1⟩).z2 =
      (x2 ^ 2 - 1) ^ 2 / (4 * x2 * (x2 ^ 2 + A * x2 + 1)) ∧
    (ladderStep a24 x1 ⟨x2, 1, x3, 1⟩).x3 /
        (ladderStep a24 x1 ⟨x2, 1, x3, 1⟩).z3 =
      (x2 * x3 - 1) ^ 2 / (x1 * (x3 - x2) ^ 2) := by
  have h := ladderStep_affine A a24 x1 x2 x3 hA
  dsimp only at h
  rcases h with ⟨hx2eq, hz2eq, hx3eq, hz3eq⟩
  have h4 : (4 : K) ≠ 0 := by
    have : (4 : K) = 2 * 2 := by norm_num
    rw [this]
    exact mul_ne_zero h2 h2
  constructor
  · rw [hx2eq, hz2eq]
  · rw [hx3eq, hz3eq]
    field_simp [hx1, hΔ, h4]

/-- Group-level semantics of the affine ladder step: for finite points
`Q = (xQ, yQ)` and `R = (xR, yR)` with distinct x-coordinates, whose
difference has x-coordinate `x1 ≠ 0`, the step outputs the x-coordinates
of `2Q` and `Q + R` in the Montgomery group law. -/
theorem ladderStep_affine_group_semantics
    {K : Type*} [Field K] [DecidableEq K] {A a24 xQ yQ xR yR x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2)
    (hQ : (MontgomeryCurve.weierstrass A).toAffine.Nonsingular xQ yQ)
    (hR : (MontgomeryCurve.weierstrass A).toAffine.Nonsingular xR yR)
    (hyQ : yQ ≠ (MontgomeryCurve.weierstrass A).toAffine.negY xQ yQ)
    (hx : xQ ≠ xR)
    (hDsub : MontgomeryCurve.Point.xCoord?
        (WeierstrassCurve.Affine.Point.some xQ yQ hQ -
          WeierstrassCurve.Affine.Point.some xR yR hR) = some x1)
    (h1 : x1 ≠ 0) :
    MontgomeryCurve.Point.xCoord?
        (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
          WeierstrassCurve.Affine.Point.some xQ yQ hQ) =
      some ((ladderStep a24 x1 ⟨xQ, 1, xR, 1⟩).x2 /
        (ladderStep a24 x1 ⟨xQ, 1, xR, 1⟩).z2) ∧
    MontgomeryCurve.Point.xCoord?
        (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
          WeierstrassCurve.Affine.Point.some xR yR hR) =
      some ((ladderStep a24 x1 ⟨xQ, 1, xR, 1⟩).x3 /
        (ladderStep a24 x1 ⟨xQ, 1, xR, 1⟩).z3) := by
  have hDsub_expr := MontgomeryCurve.xCoord_sub_of_X_ne hQ hR hx
  have hD : ((yQ + yR) / (xQ - xR)) ^ 2 - A - xQ - xR = x1 := by
    have hDsub' := hDsub
    rw [hDsub_expr] at hDsub'
    exact Option.some.inj hDsub'
  have hDne : ((yQ + yR) / (xQ - xR)) ^ 2 - A - xQ - xR ≠ 0 := by
    rw [hD]
    exact h1
  have hadd := MontgomeryCurve.add_xCoord_of_sub_xCoord hQ hR hx hDne
  have hdouble := MontgomeryCurve.double_xCoord hQ hyQ
  have hΔ : xR - xQ ≠ 0 := sub_ne_zero.mpr (Ne.symm hx)
  have hstep := ladderStep_affine_ratios A a24 x1 xQ xR h2 hA h1 hΔ
  constructor
  · rw [hdouble, hstep.1]
  · rw [hadd, hD]
    rw [show (xQ - xR) ^ 2 = (xR - xQ) ^ 2 by ring]
    rw [hstep.2]

/-- The same group-level semantics for arbitrary nonzero projective
representatives of `Q` and `R`. -/
theorem ladderStep_projective_group_semantics
    {K : Type*} [Field K] [DecidableEq K] {A a24 xQ yQ xR yR x1 zQ zR : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2)
    (hQ : (MontgomeryCurve.weierstrass A).toAffine.Nonsingular xQ yQ)
    (hR : (MontgomeryCurve.weierstrass A).toAffine.Nonsingular xR yR)
    (hyQ : yQ ≠ (MontgomeryCurve.weierstrass A).toAffine.negY xQ yQ)
    (hx : xQ ≠ xR)
    (hDsub : MontgomeryCurve.Point.xCoord?
        (WeierstrassCurve.Affine.Point.some xQ yQ hQ -
          WeierstrassCurve.Affine.Point.some xR yR hR) = some x1)
    (h1 : x1 ≠ 0) (hzQ : zQ ≠ 0) (hzR : zR ≠ 0) :
    MontgomeryCurve.Point.xCoord?
        (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
          WeierstrassCurve.Affine.Point.some xQ yQ hQ) =
      some ((ladderStep a24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩).x2 /
        (ladderStep a24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩).z2) ∧
    MontgomeryCurve.Point.xCoord?
        (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
          WeierstrassCurve.Affine.Point.some xR yR hR) =
      some ((ladderStep a24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩).x3 /
        (ladderStep a24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩).z3) := by
  have haff := ladderStep_affine_group_semantics h2 hA hQ hR hyQ hx hDsub h1
  have hscale := ladderStep_scale a24 x1 ⟨xQ, 1, xR, 1⟩ zQ zR
  dsimp only at hscale
  simp only [mul_one] at hscale
  have hzQ4 : zQ ^ 4 ≠ 0 := pow_ne_zero 4 hzQ
  have hzQR : zQ ^ 2 * zR ^ 2 ≠ 0 :=
    mul_ne_zero (pow_ne_zero 2 hzQ) (pow_ne_zero 2 hzR)
  constructor
  · rw [haff.1]
    rw [hscale]
    rw [mul_div_mul_left _ _ hzQ4]
  · rw [haff.2]
    rw [hscale]
    rw [mul_div_mul_left _ _ hzQR]


/-- One logical bit of the ladder: swap, field step, swap back. -/
def ladderStepBit {K : Type*} [CommRing K] (a24 x1 : K) (b : Bool)
    (s : LadderState K) : LadderState K :=
  ladderCswap (ladderStep a24 x1 (ladderCswap s b)) b

/-- Logical ladder loop over bits `n-1` down to `0`. -/
def ladderLoop {K : Type*} [CommRing K] (a24 x1 : K) (k : Nat) :
    Nat → LadderState K → LadderState K
  | 0, s => s
  | n + 1, s => ladderLoop a24 x1 k n (ladderStepBit a24 x1 (Nat.testBit k n) s)

/-- C++ accumulator ladder loop.  `sw` is the pending swap flag. -/
def ladderLoopOpt {K : Type*} [CommRing K] (a24 x1 : K) (k : Nat) :
    Nat → LadderState K → Bool → LadderState K × Bool
  | 0, s, sw => (s, sw)
  | n + 1, s, sw =>
      let b := Nat.testBit k n
      let sw' := xor sw b
      ladderLoopOpt a24 x1 k n (ladderStep a24 x1 (ladderCswap s sw')) b

/-- The C++ X25519 ladder for a 255-bit scalar. -/
def ladderCore {K : Type*} [CommRing K] (a24 x1 : K) (k : Nat) : LadderState K :=
  let r := ladderLoopOpt a24 x1 k 255 (ladderInit x1) false
  ladderCswap r.1 r.2

theorem ladderLoopOpt_succ {K : Type*} [CommRing K] (a24 x1 : K) (k n : Nat)
    (s : LadderState K) (sw : Bool) :
    ladderLoopOpt a24 x1 k (n + 1) s sw =
      ladderLoopOpt a24 x1 k n
        (ladderStep a24 x1 (ladderCswap s (xor sw (Nat.testBit k n))))
        (Nat.testBit k n) := rfl

theorem ladderCswap_involutive {K : Type*} (s : LadderState K) (b : Bool) :
    ladderCswap (ladderCswap s b) b = s := by
  cases b <;> simp [ladderCswap]

theorem ladderCswap_xor {K : Type*} (s : LadderState K) (a b : Bool) :
    ladderCswap (ladderCswap s a) b = ladderCswap s (xor a b) := by
  cases a <;> cases b <;> simp [ladderCswap, xor]

/-- The accumulator loop is the logical ladder loop: carrying the pending
swap flag avoids the second conditional swap of every bit. -/
theorem ladderLoopOpt_cswap_eq {K : Type*} [CommRing K] (a24 x1 : K) (k n : Nat)
    (s : LadderState K) (sw : Bool) :
    let r := ladderLoopOpt a24 x1 k n s sw
    ladderCswap r.1 r.2 = ladderLoop a24 x1 k n (ladderCswap s sw) := by
  induction n generalizing s sw with
  | zero => simp [ladderLoopOpt, ladderLoop]
  | succ n ih =>
      simp only [ladderLoopOpt, ladderLoop]
      let b := Nat.testBit k n
      have h := ih (ladderStep a24 x1 (ladderCswap s (xor sw b))) b
      rw [h]
      simp only [ladderStepBit]
      rw [ladderCswap_xor]

/-- The C++ ladder is the logical bit ladder. -/
theorem ladderCore_eq_ladderLoop {K : Type*} [CommRing K] (a24 x1 : K) (k : Nat) :
    ladderCore a24 x1 k = ladderLoop a24 x1 k 255 (ladderInit x1) := by
  have h := ladderLoopOpt_cswap_eq a24 x1 k 255 (ladderInit x1) false
  simpa [ladderCore, ladderCswap] using h

/-! ### The zero-`u` ladder -/

theorem ladderStep_zero_init {K : Type*} [CommRing K] (a24 : K) (b : Bool) :
    ladderStep a24 (0 : K) (ladderCswap (ladderInit (0 : K)) b) =
      ladderZeroState (K := K) := by
  cases b <;> simp [ladderStep, ladderCswap, ladderInit, ladderZeroState]

theorem ladderStep_zero_zeroState_false {K : Type*} [CommRing K] (a24 : K) :
    ladderStep a24 (0 : K) (ladderZeroState (K := K)) = ladderZeroState := by
  simp [ladderStep, ladderZeroState]

theorem ladderStep_zero_zeroState_true {K : Type*} [CommRing K] (a24 : K) :
    ladderStep a24 (0 : K) (ladderCswap (ladderZeroState (K := K)) true) =
      ladderAbsorbingState (K := K) := by
  simp [ladderStep, ladderCswap, ladderZeroState, ladderAbsorbingState]

theorem ladderStep_zero_absorbing {K : Type*} [CommRing K] (a24 : K) (b : Bool) :
    ladderStep a24 (0 : K) (ladderCswap (ladderAbsorbingState (K := K)) b) =
      ladderAbsorbingState := by
  cases b <;> simp [ladderStep, ladderCswap, ladderAbsorbingState]

/-- States reached by the zero-`u` ladder after its first step. -/
def IsZeroUState {K : Type*} [Zero K] [One K] (s : LadderState K) : Prop :=
  s = ladderZeroState ∨ s = ladderAbsorbingState

theorem ladderStep_zero_stable {K : Type*} [CommRing K] (a24 : K)
    (s : LadderState K) (b : Bool) (h : IsZeroUState s) :
    IsZeroUState (ladderStep a24 (0 : K) (ladderCswap s b)) := by
  rcases h with rfl | rfl
  · cases b
    · left
      simpa [ladderCswap] using ladderStep_zero_zeroState_false a24
    · right
      simpa [ladderCswap] using ladderStep_zero_zeroState_true a24
  · right
    exact ladderStep_zero_absorbing a24 b

theorem ladderLoopOpt_zero_invariant {K : Type*} [CommRing K] (a24 : K) (k n : Nat)
    (s : LadderState K) (sw : Bool) (h : IsZeroUState s) :
    IsZeroUState (ladderLoopOpt a24 0 k n s sw).1 := by
  induction n generalizing s sw with
  | zero => simpa [ladderLoopOpt] using h
  | succ n ih =>
      simp only [ladderLoopOpt]
      apply ih
      exact ladderStep_zero_stable a24 s (xor sw (Nat.testBit k n)) h

theorem ladderLoopOpt_zero_after_one {K : Type*} [CommRing K] (a24 : K) (k : Nat) :
    IsZeroUState (ladderLoopOpt a24 0 k 255 (ladderInit (0 : K)) false).1 := by
  have hstep : ladderStep a24 (0 : K)
      (ladderCswap (ladderInit (0 : K)) (xor false (Nat.testBit k 254))) =
      ladderZeroState (K := K) := by
    simpa using ladderStep_zero_init a24 (xor false (Nat.testBit k 254))
  have h := ladderLoopOpt_zero_invariant a24 k 254 (ladderZeroState (K := K))
    (Nat.testBit k 254) (Or.inl rfl)
  rw [show (255 : Nat) = 254 + 1 from rfl, ladderLoopOpt_succ, hstep]
  simpa using h

theorem ladderCswap_zero_x1_z2 {K : Type*} [Zero K] [One K] (s : LadderState K)
    (b : Bool) (h : IsZeroUState s) : (ladderCswap s b).z2 = 0 := by
  rcases h with rfl | rfl <;> cases b <;>
    simp [ladderCswap, ladderZeroState, ladderAbsorbingState]

/-- At `u = 0` the ladder's final `z2` is zero for every 255-bit scalar. -/
theorem ladderCore_zero_x1_z2 {K : Type*} [CommRing K] (a24 : K) (k : Nat) :
    (ladderCore a24 (0 : K) k).z2 = 0 := by
  unfold ladderCore
  exact ladderCswap_zero_x1_z2 _ _ (ladderLoopOpt_zero_after_one a24 k)

/-- The zero scalar preserves `x2 / z2 = 0 / 1` in the accumulator loop. -/
theorem ladderStep_unit {K : Type*} [CommRing K] (a24 x1 : K) (s : LadderState K)
    (hx : s.x2 = 1) (hz : s.z2 = 0) :
    (ladderStep a24 x1 s).x2 = 1 ∧ (ladderStep a24 x1 s).z2 = 0 := by
  simp [ladderStep, hx, hz]

theorem ladderLoopOpt_zero_scalar_unit {K : Type*} [CommRing K] (a24 x1 : K) (n : Nat)
    (s : LadderState K) (sw : Bool) (hs : s.x2 = 1 ∧ s.z2 = 0) (hsw : sw = false) :
    let r := ladderLoopOpt a24 x1 0 n s sw
    r.1.x2 = 1 ∧ r.1.z2 = 0 ∧ r.2 = false := by
  induction n generalizing s sw with
  | zero =>
      simpa [ladderLoopOpt] using
        (show s.x2 = 1 ∧ s.z2 = 0 ∧ sw = false from ⟨hs.1, hs.2, hsw⟩)
  | succ n ih =>
      simp only [ladderLoopOpt]
      have hbit : Nat.testBit 0 n = false := by simp
      have hc : ladderCswap s (xor sw (Nat.testBit 0 n)) = s := by
        simp [ladderCswap, hbit, hsw]
      have hstep := ladderStep_unit a24 x1 s hs.1 hs.2
      rw [hc]
      exact ih (ladderStep a24 x1 s) (Nat.testBit 0 n) hstep hbit

theorem ladderCore_zero_scalar_state {K : Type*} [CommRing K] (a24 x1 : K) :
    (ladderCore a24 x1 0).x2 = 1 ∧ (ladderCore a24 x1 0).z2 = 0 := by
  have h := ladderLoopOpt_zero_scalar_unit a24 x1 255 (ladderInit x1) false
    (by simp [ladderInit]) rfl
  unfold ladderCore
  simp [h.2.2, ladderCswap, h.1, h.2.1]

/-- X25519 core without the all-zero-output check, as a field element. -/
def x25519Core (k : Nat) (u : Curve25519Field) : Curve25519Field :=
  let s := ladderCore (K := Curve25519Field) curve25519A24 u k
  s.x2 * s.z2⁻¹

theorem x25519Core_zero_u (k : Nat) : x25519Core k 0 = 0 := by
  dsimp only [x25519Core]
  have hz : (ladderCore (K := Curve25519Field) curve25519A24 (0 : Curve25519Field) k).z2 = 0 :=
    ladderCore_zero_x1_z2 _ _
  rw [hz, ZMod.inv_zero, mul_zero]

theorem x25519Core_zero_scalar (u : Curve25519Field) : x25519Core 0 u = 0 := by
  dsimp only [x25519Core]
  have h := ladderCore_zero_scalar_state (K := Curve25519Field) curve25519A24 u
  rw [h.2, ZMod.inv_zero, mul_zero]

/-! ### Conditional 255-bit ladder correctness

This section records the conditional 255-bit loop invariant for the logical
ladder: for a scalar with bit 254 set and a point `P` whose x-coordinate is the
ladder input, if every intermediate prefix satisfies `StepGood`, the logical
ladder computes `(kP,(k+1)P)`.  The first step from the point at infinity is
handled by `ladderStepBit_true_init_rep`; the exceptional prefixes excluded by
`StepGood` (zero points, 2-torsion, equal x-coordinates / `Q = -R`, and
vanishing-denominator branches) are still open.  The final theorem connects the
loop invariant to `x25519Core`.
-/

/-- The projective x-coordinate of a pair `(x, z)`: `none` when `z = 0`
(the point at infinity in the Kummer-line representation), otherwise
`some (x / z)`. -/
def projX {K : Type*} [Field K] [DecidableEq K] (x z : K) : Option K :=
  if z = 0 then none else some (x / z)

/-- `projX x z = some u` iff `z ≠ 0` and `x / z = u`. -/
theorem projX_eq_some {K : Type*} [Field K] [DecidableEq K] {x z u : K} :
    projX x z = some u ↔ z ≠ 0 ∧ x / z = u := by
  unfold projX
  by_cases hz : z = 0
  · simp [hz]
  · simp [hz]

/-- A ladder state represents the ordered pair of Montgomery points `Q, R`
when its two projective x-coordinates equal `x(Q)` and `x(R)`. -/
def LadderState.rep {K : Type*} [Field K] [DecidableEq K] {A : K} (s : LadderState K)
    (Q R : MontgomeryCurve.Point A) : Prop :=
  projX s.x2 s.z2 = MontgomeryCurve.Point.xCoord? Q ∧
  projX s.x3 s.z3 = MontgomeryCurve.Point.xCoord? R

/-- The stronger representation relation used by the edge-case step lemmas:
`repNZ s Q R` means `s` represents `Q, R` and, when a represented point is the
point at infinity, its projective representative has nonzero x-coordinate.
This is needed so that the ladder step can continue after an infinity or
`Q + R = O` branch. -/
def LadderState.repNZ {K : Type*} [Field K] [DecidableEq K] {A : K} (s : LadderState K)
    (Q R : MontgomeryCurve.Point A) : Prop :=
  LadderState.rep s Q R ∧ (Q = 0 → s.x2 ≠ 0) ∧ (R = 0 → s.x3 ≠ 0)

/-- Projective step semantics with arbitrary nonzero projective
representatives: for finite `Q`, `R` with distinct x-coordinates and
non-2-torsion `Q`, the step outputs projective x-coordinates of `2Q` and
`Q + R`. -/
theorem ladderStep_projX
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 xQ yQ xR yR zQ zR : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2)
    (hQ : (MontgomeryCurve.weierstrass A).toAffine.Nonsingular xQ yQ)
    (hR : (MontgomeryCurve.weierstrass A).toAffine.Nonsingular xR yR)
    (hyQ : yQ ≠ (MontgomeryCurve.weierstrass A).toAffine.negY xQ yQ)
    (hx : xQ ≠ xR)
    (hDsub : MontgomeryCurve.Point.xCoord?
        (WeierstrassCurve.Affine.Point.some xQ yQ hQ -
          WeierstrassCurve.Affine.Point.some xR yR hR) = some x1)
    (h1 : x1 ≠ 0) (hzQ : zQ ≠ 0) (hzR : zR ≠ 0) :
    let s := ladderStep a24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩
    projX s.x2 s.z2 = MontgomeryCurve.Point.xCoord?
      (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
        WeierstrassCurve.Affine.Point.some xQ yQ hQ) ∧
    projX s.x3 s.z3 = MontgomeryCurve.Point.xCoord?
      (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
        WeierstrassCurve.Affine.Point.some xR yR hR) := by
  dsimp only
  let s := ladderStep a24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩
  have hsem := ladderStep_projective_group_semantics h2 hA hQ hR hyQ hx hDsub h1 hzQ hzR
  have hscale := ladderStep_scale a24 x1 ⟨xQ, 1, xR, 1⟩ zQ zR
  dsimp only at hscale
  simp only [mul_one] at hscale
  have haff := ladderStep_affine A a24 x1 xQ xR hA
  dsimp only at haff
  rcases haff with ⟨hx2aff, hz2aff, hx3aff, hz3aff⟩
  have hyQ' : yQ ≠ -yQ := by
    simpa [MontgomeryCurve.weierstrass, WeierstrassCurve.Affine.negY] using hyQ
  have hyQ0 : yQ ≠ 0 := by
    intro h; apply hyQ'; rw [h]; ring
  have hEqQ : yQ ^ 2 = xQ * (xQ ^ 2 + A * xQ + 1) := by
    have h := (MontgomeryCurve.equation_iff A xQ yQ).mp hQ.left
    linear_combination h
  have hxQ : xQ ≠ 0 := by
    intro h
    apply pow_ne_zero 2 hyQ0
    rw [hEqQ, h]
    ring
  have hxQ2 : xQ ^ 2 + A * xQ + 1 ≠ 0 := by
    intro h
    apply pow_ne_zero 2 hyQ0
    rw [hEqQ, h]
    ring
  have h4 : (4 : K) ≠ 0 := by
    have : (4 : K) = 2 * 2 := by norm_num
    rw [this]
    exact mul_ne_zero h2 h2
  have hxQxR : xR - xQ ≠ 0 := sub_ne_zero.mpr (Ne.symm hx)
  have hz2aff' : s.z2 = zQ ^ 4 * (4 * xQ * (xQ ^ 2 + A * xQ + 1)) := by
    rw [show s = _ from hscale, hz2aff]
  have hz3aff' : s.z3 = zQ ^ 2 * zR ^ 2 * (4 * x1 * (xR - xQ) ^ 2) := by
    rw [show s = _ from hscale, hz3aff]
  have hz2s : s.z2 ≠ 0 := by
    rw [hz2aff']
    exact mul_ne_zero (pow_ne_zero 4 hzQ)
      (mul_ne_zero (mul_ne_zero h4 hxQ) hxQ2)
  have hz3s : s.z3 ≠ 0 := by
    rw [hz3aff']
    exact mul_ne_zero (mul_ne_zero (pow_ne_zero 2 hzQ) (pow_ne_zero 2 hzR))
      (mul_ne_zero (mul_ne_zero h4 h1) (pow_ne_zero 2 hxQxR))
  have hproj2 : projX s.x2 s.z2 = some (s.x2 / s.z2) := by
    simp [projX, hz2s]
  have hproj3 : projX s.x3 s.z3 = some (s.x3 / s.z3) := by
    simp [projX, hz3s]
  constructor
  · rw [hproj2, hsem.1]
  · rw [hproj3, hsem.2]

/-- `ladderStep` preserves the `LadderState.rep` relation, taking
`(Q, R)` to `(2Q, Q + R)` under the nondegeneracy hypotheses. -/
theorem ladderStep_rep
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {Q R : MontgomeryCurve.Point A} {s : LadderState K}
    (hQne : Q ≠ 0) (hRne : R ≠ 0) (hQ2 : Q + Q ≠ 0)
    (hxQR : MontgomeryCurve.Point.xCoord? Q ≠ MontgomeryCurve.Point.xCoord? R)
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1)
    (hstate : LadderState.rep s Q R) :
    LadderState.rep (ladderStep a24 x1 s) (Q + Q) (Q + R) := by
  cases Q with
  | zero => exact (hQne rfl).elim
  | some xQ yQ hQ =>
    cases R with
    | zero => exact (hRne rfl).elim
    | some xR yR hR =>
      have hprojQ : projX s.x2 s.z2 = some xQ := by
        simpa [LadderState.rep] using hstate.1
      have hprojR : projX s.x3 s.z3 = some xR := by
        simpa [LadderState.rep] using hstate.2
      obtain ⟨hzQ, hdivQ⟩ := projX_eq_some.mp hprojQ
      obtain ⟨hzR, hdivR⟩ := projX_eq_some.mp hprojR
      have hxQeq : s.x2 = xQ * s.z2 := (div_eq_iff hzQ).mp hdivQ
      have hxReq : s.x3 = xR * s.z3 := (div_eq_iff hzR).mp hdivR
      have hs_eq : s = ⟨s.z2 * xQ, s.z2, s.z3 * xR, s.z3⟩ := by
        ext <;> simp [hxQeq, hxReq, mul_comm]
      have hyQ : yQ ≠ (MontgomeryCurve.weierstrass A).toAffine.negY xQ yQ := by
        intro hy
        apply hQ2
        exact WeierstrassCurve.Affine.Point.add_self_of_Y_eq hy
      have hxQR' : xQ ≠ xR := by
        intro h
        apply hxQR
        simp [h]
      have hstep := ladderStep_projX h2 hA hQ hR hyQ hxQR' hD hx1 hzQ hzR
      rw [hs_eq]
      dsimp only [LadderState.rep]
      exact hstep

theorem xCoord_neg {K : Type*} [Field K] [DecidableEq K] {A : K} (P : MontgomeryCurve.Point A) :
    MontgomeryCurve.Point.xCoord? (-P) = MontgomeryCurve.Point.xCoord? P := by
  cases P with
  | zero => rfl
  | some x y h =>
    simp [WeierstrassCurve.Affine.Point.neg_some]

theorem xCoord_sub_swap {K : Type*} [Field K] [DecidableEq K] {A : K}
    (Q R : MontgomeryCurve.Point A) :
    MontgomeryCurve.Point.xCoord? (R - Q) = MontgomeryCurve.Point.xCoord? (Q - R) := by
  rw [show R - Q = -(Q - R) by abel, xCoord_neg]

/-! ### Edge-case step semantics

These lemmas extend the projective step semantics beyond `StepGood`: the
first and second points at infinity and the equal-x-coordinate (`Q = -R`)
branch are handled.  They are used by the extended loop invariant
`ladderLoop_correctNZ` below.
-/

/-- Step semantics when the first point is the point at infinity: with
`(Q, R) = (O, R)` and `x1 = x(R)`, the step represents `(O, R)`. -/
theorem ladderStep_repNZ_left_zero
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 xR yR zR u0 : K}
    (h2 : (2 : K) ≠ 0)
    (hR : (MontgomeryCurve.weierstrass A).toAffine.Nonsingular xR yR)
    (hD : MontgomeryCurve.Point.xCoord?
        ((0 : MontgomeryCurve.Point A) -
          WeierstrassCurve.Affine.Point.some xR yR hR) = some x1)
    (hx1 : x1 ≠ 0) (hu0 : u0 ≠ 0) (hzR : zR ≠ 0) :
    LadderState.repNZ (ladderStep a24 x1 ⟨u0, 0, zR * xR, zR⟩)
      (0 : MontgomeryCurve.Point A) (WeierstrassCurve.Affine.Point.some xR yR hR) := by
  have hx1R : x1 = xR := by
    have hneg : (0 : MontgomeryCurve.Point A) -
        WeierstrassCurve.Affine.Point.some xR yR hR =
        -(WeierstrassCurve.Affine.Point.some xR yR hR) := by abel
    rw [hneg, xCoord_neg] at hD
    simpa using hD.symm
  have h4 : (4 : K) ≠ 0 := by
    have : (4 : K) = 2 * 2 := by norm_num
    rw [this]
    exact mul_ne_zero h2 h2
  have hstep : ladderStep a24 x1 ⟨u0, 0, zR * xR, zR⟩ =
      ⟨u0 ^ 4, 0, 4 * u0 ^ 2 * zR ^ 2 * xR ^ 2,
        4 * x1 * u0 ^ 2 * zR ^ 2⟩ := by
    simp only [ladderStep]
    ext <;> ring
  have hz3 : 4 * x1 * u0 ^ 2 * zR ^ 2 ≠ 0 := by
    exact mul_ne_zero (mul_ne_zero (mul_ne_zero h4 hx1) (pow_ne_zero 2 hu0))
      (pow_ne_zero 2 hzR)
  have hux2 : u0 ^ 4 ≠ 0 := pow_ne_zero 4 hu0
  have hproj2 : projX (u0 ^ 4) 0 = MontgomeryCurve.Point.xCoord? (0 : MontgomeryCurve.Point A) := by
    simp [projX, MontgomeryCurve.Point.xCoord?]
  have hproj3 : projX (4 * u0 ^ 2 * zR ^ 2 * xR ^ 2)
      (4 * x1 * u0 ^ 2 * zR ^ 2) = some xR := by
    rw [projX_eq_some]
    constructor
    · exact hz3
    · rw [hx1R]
      field_simp [h2, hx1, hu0, hzR]
  refine ⟨?_, ?_, ?_⟩
  · rw [hstep]
    constructor
    · simpa using hproj2
    · simpa [MontgomeryCurve.Point.xCoord?_some] using hproj3
  · rw [hstep]
    simp [hux2]
  · intro hR0
    simp at hR0

/-- Step semantics when the second point is the point at infinity: with
`(Q, R) = (Q, O)` and `x1 = x(Q)`, the step represents `(2Q, Q)`. -/
theorem ladderStep_repNZ_right_zero
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 xQ yQ zQ u0 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2)
    (hQ : (MontgomeryCurve.weierstrass A).toAffine.Nonsingular xQ yQ)
    (hyQ : yQ ≠ (MontgomeryCurve.weierstrass A).toAffine.negY xQ yQ)
    (hD : MontgomeryCurve.Point.xCoord?
        (WeierstrassCurve.Affine.Point.some xQ yQ hQ -
          (0 : MontgomeryCurve.Point A)) = some x1)
    (_hx1 : x1 ≠ 0) (hzQ : zQ ≠ 0) (hu0 : u0 ≠ 0) :
    LadderState.repNZ (ladderStep a24 x1 ⟨zQ * xQ, zQ, u0, 0⟩)
      (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
        WeierstrassCurve.Affine.Point.some xQ yQ hQ)
      (WeierstrassCurve.Affine.Point.some xQ yQ hQ) := by
  have hx1Q : x1 = xQ := by
    have hsub : WeierstrassCurve.Affine.Point.some xQ yQ hQ -
        (0 : MontgomeryCurve.Point A) = WeierstrassCurve.Affine.Point.some xQ yQ hQ := by abel
    rw [hsub] at hD
    simpa using hD.symm
  have h4 : (4 : K) ≠ 0 := by
    have : (4 : K) = 2 * 2 := by norm_num
    rw [this]
    exact mul_ne_zero h2 h2
  have hxQ0 : xQ ≠ 0 := by
    have hy0 : yQ ≠ 0 := by
      intro h0
      apply hyQ
      simp [MontgomeryCurve.weierstrass, WeierstrassCurve.Affine.negY, h0]
    have hEq : yQ ^ 2 = xQ ^ 3 + A * xQ ^ 2 + xQ :=
      (MontgomeryCurve.equation_iff A xQ yQ).mp hQ.left
    have hEq' : yQ ^ 2 = xQ * (xQ ^ 2 + A * xQ + 1) := by linear_combination hEq
    intro h0
    apply pow_ne_zero 2 hy0
    rw [hEq', h0]
    ring
  have hxQ2 : xQ ^ 2 + A * xQ + 1 ≠ 0 := by
    have hy0 : yQ ≠ 0 := by
      intro h0
      apply hyQ
      simp [MontgomeryCurve.weierstrass, WeierstrassCurve.Affine.negY, h0]
    have hEq : yQ ^ 2 = xQ ^ 3 + A * xQ ^ 2 + xQ :=
      (MontgomeryCurve.equation_iff A xQ yQ).mp hQ.left
    have hEq' : yQ ^ 2 = xQ * (xQ ^ 2 + A * xQ + 1) := by linear_combination hEq
    intro h0
    apply pow_ne_zero 2 hy0
    rw [hEq', h0]
    ring
  have hstep : ladderStep a24 x1 ⟨zQ * xQ, zQ, u0, 0⟩ =
      ⟨zQ ^ 4 * (xQ ^ 2 - 1) ^ 2,
       zQ ^ 4 * (4 * xQ * (xQ ^ 2 + A * xQ + 1)),
       zQ ^ 2 * u0 ^ 2 * (4 * xQ ^ 2),
       zQ ^ 2 * u0 ^ 2 * (4 * x1)⟩ := by
    simp only [ladderStep]
    ext <;> ring_nf
    linear_combination (4 * xQ ^ 2 * zQ ^ 4) * hA
  have hz2 : zQ ^ 4 * (4 * xQ * (xQ ^ 2 + A * xQ + 1)) ≠ 0 := by
    exact mul_ne_zero (pow_ne_zero 4 hzQ)
      (mul_ne_zero (mul_ne_zero h4 hxQ0) hxQ2)
  have hz3 : zQ ^ 2 * u0 ^ 2 * (4 * x1) ≠ 0 := by
    rw [hx1Q]
    exact mul_ne_zero (mul_ne_zero (pow_ne_zero 2 hzQ) (pow_ne_zero 2 hu0))
      (mul_ne_zero h4 hxQ0)
  have hproj2 : projX (zQ ^ 4 * (xQ ^ 2 - 1) ^ 2)
      (zQ ^ 4 * (4 * xQ * (xQ ^ 2 + A * xQ + 1))) =
      MontgomeryCurve.Point.xCoord?
        (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
          WeierstrassCurve.Affine.Point.some xQ yQ hQ) := by
    rw [MontgomeryCurve.double_xCoord hQ hyQ, projX_eq_some]
    constructor
    · exact hz2
    · field_simp [hzQ]
  have hQ2 : (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
      WeierstrassCurve.Affine.Point.some xQ yQ hQ) ≠ 0 := by
    intro h0
    have hd := MontgomeryCurve.double_xCoord hQ hyQ
    rw [h0, MontgomeryCurve.Point.xCoord?_zero] at hd
    simp at hd
  have hproj3 : projX (zQ ^ 2 * u0 ^ 2 * (4 * xQ ^ 2))
      (zQ ^ 2 * u0 ^ 2 * (4 * x1)) = some xQ := by
    rw [projX_eq_some]
    constructor
    · exact hz3
    · rw [hx1Q]
      field_simp [hzQ, hu0, hxQ0]
  refine ⟨?_, ?_, ?_⟩
  · rw [hstep]
    constructor
    · simpa using hproj2
    · simpa [MontgomeryCurve.Point.xCoord?_some] using hproj3
  · intro hQ0
    exact (hQ2 hQ0).elim
  · intro hQ0
    exact (WeierstrassCurve.Affine.Point.some_ne_zero hQ hQ0).elim

/-- The equal-x-coordinate (`Q = -R`) branch: with projective
representatives of `Q` and `-Q`, the step represents `(2Q, O)`.  The
condition `xQ² ≠ 1` ensures the point-at-infinity output has a nonzero
projective x-coordinate (`x3 ≠ 0`). -/
theorem ladderStep_projX_of_x_eq
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 xQ yQ zQ zR : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2)
    (hQ : (MontgomeryCurve.weierstrass A).toAffine.Nonsingular xQ yQ)
    (hyQ : yQ ≠ (MontgomeryCurve.weierstrass A).toAffine.negY xQ yQ)
    (hxQ21 : xQ ^ 2 ≠ 1) (hzQ : zQ ≠ 0) (hzR : zR ≠ 0) :
    let s := ladderStep a24 x1 ⟨zQ * xQ, zQ, zR * xQ, zR⟩
    projX s.x2 s.z2 = MontgomeryCurve.Point.xCoord?
      (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
        WeierstrassCurve.Affine.Point.some xQ yQ hQ) ∧
    projX s.x3 s.z3 = none ∧ s.x3 ≠ 0 := by
  dsimp only
  let s := ladderStep a24 x1 ⟨zQ * xQ, zQ, zR * xQ, zR⟩
  change projX s.x2 s.z2 = MontgomeryCurve.Point.xCoord?
      (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
        WeierstrassCurve.Affine.Point.some xQ yQ hQ) ∧
    projX s.x3 s.z3 = none ∧ s.x3 ≠ 0
  have h4 : (4 : K) ≠ 0 := by
    have : (4 : K) = 2 * 2 := by norm_num
    rw [this]
    exact mul_ne_zero h2 h2
  have hy0 : yQ ≠ 0 := by
    intro h0
    apply hyQ
    simp [MontgomeryCurve.weierstrass, WeierstrassCurve.Affine.negY, h0]
  have hEq : yQ ^ 2 = xQ ^ 3 + A * xQ ^ 2 + xQ :=
    (MontgomeryCurve.equation_iff A xQ yQ).mp hQ.left
  have hEq' : yQ ^ 2 = xQ * (xQ ^ 2 + A * xQ + 1) := by linear_combination hEq
  have hxQ0 : xQ ≠ 0 := by
    intro h0
    apply pow_ne_zero 2 hy0
    rw [hEq', h0]
    ring
  have hxQ2 : xQ ^ 2 + A * xQ + 1 ≠ 0 := by
    intro h0
    apply pow_ne_zero 2 hy0
    rw [hEq', h0]
    ring
  have hxQ21' : (xQ ^ 2 - 1) ^ 2 ≠ 0 := by
    apply pow_ne_zero 2
    intro h0
    apply hxQ21
    linear_combination h0
  have hQ2 : (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
      WeierstrassCurve.Affine.Point.some xQ yQ hQ) ≠ 0 := by
    intro h0
    have hd := MontgomeryCurve.double_xCoord hQ hyQ
    rw [h0, MontgomeryCurve.Point.xCoord?_zero] at hd
    simp at hd
  have hstep : s =
      ⟨zQ ^ 4 * (xQ ^ 2 - 1) ^ 2,
       zQ ^ 4 * (4 * xQ * (xQ ^ 2 + A * xQ + 1)),
       4 * zQ ^ 2 * zR ^ 2 * (xQ ^ 2 - 1) ^ 2, 0⟩ := by
    dsimp only [s]
    simp only [ladderStep]
    ext <;> ring_nf
    linear_combination (4 * xQ ^ 2 * zQ ^ 4) * hA
  have hz2 : zQ ^ 4 * (4 * xQ * (xQ ^ 2 + A * xQ + 1)) ≠ 0 := by
    exact mul_ne_zero (pow_ne_zero 4 hzQ)
      (mul_ne_zero (mul_ne_zero h4 hxQ0) hxQ2)
  have hx3 : 4 * zQ ^ 2 * zR ^ 2 * (xQ ^ 2 - 1) ^ 2 ≠ 0 := by
    exact mul_ne_zero (mul_ne_zero (mul_ne_zero h4 (pow_ne_zero 2 hzQ))
      (pow_ne_zero 2 hzR)) hxQ21'
  have hproj2 : projX (zQ ^ 4 * (xQ ^ 2 - 1) ^ 2)
      (zQ ^ 4 * (4 * xQ * (xQ ^ 2 + A * xQ + 1))) =
      MontgomeryCurve.Point.xCoord?
        (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
          WeierstrassCurve.Affine.Point.some xQ yQ hQ) := by
    rw [MontgomeryCurve.double_xCoord hQ hyQ, projX_eq_some]
    constructor
    · exact hz2
    · field_simp [hzQ]
  have hproj3 : projX (4 * zQ ^ 2 * zR ^ 2 * (xQ ^ 2 - 1) ^ 2) 0 = none := by
    simp [projX]
  refine ⟨?_, ?_, ?_⟩
  · rw [hstep]
    simpa using hproj2
  · rw [hstep]
    simpa using hproj3
  · rw [hstep]
    exact hx3

/-- Step semantics for the `Q + R = O` branch, phrased in terms of
`LadderState.repNZ`: the step represents `(2Q, O)`.  The predicate
`∀ x, xCoord? Q = some x → x² ≠ 1` keeps the infinity representative
nondegenerate. -/
theorem ladderStep_repNZ_of_add_eq_zero
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2)
    {Q R : MontgomeryCurve.Point A} {s : LadderState K}
    (hQne : Q ≠ 0) (hQ2 : Q + Q ≠ 0) (hR : Q + R = 0)
    (hxQ21 : ∀ x, MontgomeryCurve.Point.xCoord? Q = some x → x ^ 2 ≠ 1)
    (hstate : LadderState.repNZ s Q R) :
    LadderState.repNZ (ladderStep a24 x1 s) (Q + Q) (Q + R) := by
  have hRneg : R = -Q := eq_neg_of_add_eq_zero_right hR
  cases Q with
  | zero => exact (hQne rfl).elim
  | some xQ yQ hQ =>
    cases R with
    | zero =>
      have hQ0 : (WeierstrassCurve.Affine.Point.some xQ yQ hQ : MontgomeryCurve.Point A) = 0 := by
        calc
          (WeierstrassCurve.Affine.Point.some xQ yQ hQ : MontgomeryCurve.Point A)
              = -(0 : MontgomeryCurve.Point A) := eq_neg_of_add_eq_zero_left hR
          _ = 0 := neg_zero
      exact (hQne hQ0).elim
    | some xR yR hR' =>
      have hxR : xR = xQ := by
        have hx := congrArg MontgomeryCurve.Point.xCoord? hRneg
        rw [xCoord_neg] at hx
        simpa using hx
      have hprojQ : projX s.x2 s.z2 = some xQ := by
        simpa [LadderState.repNZ] using hstate.1.1
      have hprojR : projX s.x3 s.z3 = some xR := by
        simpa [LadderState.repNZ] using hstate.1.2
      obtain ⟨hzQ, hdivQ⟩ := projX_eq_some.mp hprojQ
      obtain ⟨hzR, hdivR⟩ := projX_eq_some.mp hprojR
      have hxQeq : s.x2 = xQ * s.z2 := (div_eq_iff hzQ).mp hdivQ
      have hxReq : s.x3 = xR * s.z3 := (div_eq_iff hzR).mp hdivR
      have hs_eq : s = ⟨s.z2 * xQ, s.z2, s.z3 * xQ, s.z3⟩ := by
        ext <;> simp [hxQeq, hxReq, hxR, mul_comm]
      have hxQ21' : xQ ^ 2 ≠ 1 := hxQ21 xQ (by simp)
      have hcore := ladderStep_projX_of_x_eq (A := A) (a24 := a24) (x1 := x1)
        h2 hA hQ ((by
          intro hy
          apply hQ2
          exact WeierstrassCurve.Affine.Point.add_self_of_Y_eq hy)) hxQ21' hzQ hzR
      dsimp only at hcore
      have hcore' : projX (ladderStep a24 x1 s).x2 (ladderStep a24 x1 s).z2 =
          MontgomeryCurve.Point.xCoord?
            (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
              WeierstrassCurve.Affine.Point.some xQ yQ hQ) ∧
          projX (ladderStep a24 x1 s).x3 (ladderStep a24 x1 s).z3 = none ∧
          (ladderStep a24 x1 s).x3 ≠ 0 := by
        rw [hs_eq]
        exact hcore
      have hR0 : (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
          WeierstrassCurve.Affine.Point.some xR yR hR') = 0 := by
        simpa using hR
      refine ⟨?_, ?_, ?_⟩
      · constructor
        · exact hcore'.1
        · simpa [hR0, MontgomeryCurve.Point.xCoord?_zero] using hcore'.2.1
      · intro hQ0
        -- target Q + Q is zero
        have hsum : (WeierstrassCurve.Affine.Point.some xQ yQ hQ +
            WeierstrassCurve.Affine.Point.some xQ yQ hQ) ≠ 0 := by
          intro h0
          apply hQ2
          simpa using h0
        exact (hsum hQ0).elim
      · intro hO
        -- target Q + R is zero
        simpa [hR0] using hcore'.2.2

theorem LadderState.rep_cswap_true {K : Type*} [Field K] [DecidableEq K] {A : K}
    {s : LadderState K} {Q R : MontgomeryCurve.Point A}
    (h : LadderState.rep s Q R) :
    LadderState.rep (ladderCswap s true) R Q := by
  simp only [LadderState.rep, ladderCswap, projX] at *
  exact ⟨h.2, h.1⟩

theorem LadderState.rep_cswap_false {K : Type*} [Field K] [DecidableEq K] {A : K}
    {s : LadderState K} {Q R : MontgomeryCurve.Point A}
    (h : LadderState.rep s Q R) :
    LadderState.rep (ladderCswap s false) Q R := by
  simpa [ladderCswap] using h

theorem ladderStepBit_false_rep
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {Q R : MontgomeryCurve.Point A} {s : LadderState K}
    (hQne : Q ≠ 0) (hRne : R ≠ 0) (hQ2 : Q + Q ≠ 0)
    (hxQR : MontgomeryCurve.Point.xCoord? Q ≠ MontgomeryCurve.Point.xCoord? R)
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1)
    (hstate : LadderState.rep s Q R) :
    LadderState.rep (ladderStepBit a24 x1 false s) (Q + Q) (Q + R) := by
  simpa [ladderStepBit, ladderCswap] using
    ladderStep_rep h2 hA hx1 hQne hRne hQ2 hxQR hD hstate

theorem ladderStepBit_true_rep
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {Q R : MontgomeryCurve.Point A} {s : LadderState K}
    (hQne : Q ≠ 0) (hRne : R ≠ 0) (hR2 : R + R ≠ 0)
    (hxQR : MontgomeryCurve.Point.xCoord? Q ≠ MontgomeryCurve.Point.xCoord? R)
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1)
    (hstate : LadderState.rep s Q R) :
    LadderState.rep (ladderStepBit a24 x1 true s) (R + Q) (R + R) := by
  have hswap : LadderState.rep (ladderCswap s true) R Q := LadderState.rep_cswap_true hstate
  have hD' : MontgomeryCurve.Point.xCoord? (R - Q) = some x1 := by
    rw [xCoord_sub_swap, hD]
  have hstep := ladderStep_rep (Q := R) (R := Q) h2 hA hx1 hRne hQne hR2 (by simpa [ne_comm] using hxQR) hD' hswap
  have hcswap : LadderState.rep (ladderCswap (ladderStep a24 x1 (ladderCswap s true)) true) (R + Q) (R + R) :=
    LadderState.rep_cswap_true hstep
  simpa [ladderStepBit] using hcswap

theorem ladderStepBit_true_init {K : Type*} [CommRing K] {A a24 x1 : K}
    (hA : 4 * a24 = A - 2) :
    ladderStepBit a24 x1 true (ladderInit x1) =
      ⟨4 * x1 ^ 2, 4 * x1, (x1 ^ 2 - 1) ^ 2, 4 * x1 * (x1 ^ 2 + A * x1 + 1)⟩ := by
  simp only [ladderStepBit, ladderCswap, ladderInit, ladderStep, ↓reduceIte]
  ext
  · ring
  · ring
  · ring
  · linear_combination 4 * x1 ^ 2 * hA

/-- The first ladder step with bit `1`, starting from `(O, P)`, gives
projective x-coordinates of `(P, 2P)` for a finite non-2-torsion `P`. -/
theorem ladderStepBit_true_init_rep
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2)
    {P : MontgomeryCurve.Point A} (hP : MontgomeryCurve.Point.xCoord? P = some x1)
    (hx1 : x1 ≠ 0) (hP2 : P + P ≠ 0) :
    LadderState.rep (ladderStepBit a24 x1 true (ladderInit x1)) P (P + P) := by
  cases P with
  | zero => simp [MontgomeryCurve.Point.xCoord?] at hP
  | some x y h =>
    simp only [MontgomeryCurve.Point.xCoord?_some, Option.some.injEq] at hP
    subst hP
    have hstate := ladderStepBit_true_init (A := A) (a24 := a24) (x1 := x) hA
    have h4 : (4 : K) ≠ 0 := by
      have : (4 : K) = 2 * 2 := by norm_num
      rw [this]
      exact mul_ne_zero h2 h2
    have hx2 : 4 * x ≠ 0 := mul_ne_zero h4 hx1
    have hy : y ≠ (MontgomeryCurve.weierstrass A).toAffine.negY x y := by
      intro hy
      apply hP2
      exact WeierstrassCurve.Affine.Point.add_self_of_Y_eq hy
    have hy0 : y ≠ 0 := by
      intro h0
      apply hy
      simp [MontgomeryCurve.weierstrass, WeierstrassCurve.Affine.negY, h0]
    have hEq : y ^ 2 = x ^ 3 + A * x ^ 2 + x :=
      (MontgomeryCurve.equation_iff A x y).mp h.left
    have hEq' : y ^ 2 = x * (x ^ 2 + A * x + 1) := by linear_combination hEq
    have hx2A : x ^ 2 + A * x + 1 ≠ 0 := by
      intro h0
      apply pow_ne_zero 2 hy0
      rw [hEq', h0]
      ring
    have hz3 : 4 * x * (x ^ 2 + A * x + 1) ≠ 0 := mul_ne_zero hx2 hx2A
    have hproj2 : projX (4 * x ^ 2) (4 * x) = some x := by
      rw [projX_eq_some]
      constructor
      · exact hx2
      · field_simp [h2, hx1]
    have hproj3 : projX ((x ^ 2 - 1) ^ 2) (4 * x * (x ^ 2 + A * x + 1)) =
        some ((x ^ 2 - 1) ^ 2 / (4 * x * (x ^ 2 + A * x + 1))) := by
      rw [projX_eq_some]
      exact ⟨hz3, rfl⟩
    have hdouble := MontgomeryCurve.double_xCoord h hy
    dsimp only [LadderState.rep]
    rw [hstate]
    constructor
    · rw [hproj2]
      simp only [MontgomeryCurve.Point.xCoord?_some]
    · rw [hproj3, hdouble]

theorem nsmul_add_self {G : Type*} [AddCommGroup G] (m : Nat) (P : G) :
    (m • P) + (m • P) = (2 * m) • P := by
  rw [← add_nsmul]
  congr 1
  omega

theorem nsmul_add_succ {G : Type*} [AddCommGroup G] (m : Nat) (P : G) :
    (m • P) + ((m + 1) • P) = (2 * m + 1) • P := by
  rw [← add_nsmul]
  congr 1
  omega

theorem nsmul_succ_add {G : Type*} [AddCommGroup G] (m : Nat) (P : G) :
    ((m + 1) • P) + (m • P) = (2 * m + 1) • P := by
  rw [add_comm, nsmul_add_succ]

theorem nsmul_succ_add_succ {G : Type*} [AddCommGroup G] (m : Nat) (P : G) :
    ((m + 1) • P) + ((m + 1) • P) = (2 * m + 2) • P := by
  rw [← add_nsmul]
  congr 1
  omega

theorem nsmul_sub_succ {G : Type*} [AddCommGroup G] (m : Nat) (P : G) :
    (m • P) - ((m + 1) • P) = -P := by
  rw [add_nsmul, one_nsmul]
  abel

theorem nsmul_succ_sub {G : Type*} [AddCommGroup G] (m : Nat) (P : G) :
    ((m + 1) • P) - (m • P) = P := by
  rw [add_nsmul, one_nsmul]
  abel

theorem prefix_eq (k n : Nat) :
    k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) + (if k.testBit n then 1 else 0) := by
  have hmod : k / 2 ^ n % 2 = if k.testBit n then 1 else 0 := by
    have h := Nat.testBit_eq_decide_div_mod_eq (i := n) (x := k)
    by_cases hb : k.testBit n
    · have hdec : decide (k / 2 ^ n % 2 = 1) = true := by simpa [hb] using h.symm
      have hprop : k / 2 ^ n % 2 = 1 := of_decide_eq_true hdec
      simpa [hb] using hprop
    · have hdec : decide (k / 2 ^ n % 2 = 1) = false := by simpa [hb] using h.symm
      have hprop : ¬ (k / 2 ^ n % 2 = 1) := of_decide_eq_false hdec
      have hlt : k / 2 ^ n % 2 < 2 := Nat.mod_lt _ (by norm_num)
      have hne : k / 2 ^ n % 2 ≠ 1 := hprop
      simp [hb]
      omega
  have hdiv : (k / 2 ^ n) / 2 = k / 2 ^ (n + 1) := by
    rw [Nat.div_div_eq_div_mul, pow_succ]
  have h := Nat.div_add_mod (k / 2 ^ n) 2
  rw [hdiv] at h
  rw [← h, hmod]

theorem div_two_pow_254_eq_one {k : Nat} (hk : k < 2 ^ 255) (hb : k.testBit 254 = true) :
    k / 2 ^ 254 = 1 := by
  have hmod : k / 2 ^ 254 % 2 = 1 := by
    have h := Nat.testBit_eq_decide_div_mod_eq (i := 254) (x := k)
    have hdec : decide (k / 2 ^ 254 % 2 = 1) = true := by simpa [hb] using h.symm
    exact of_decide_eq_true hdec
  have hlt : k / 2 ^ 254 < 2 := by
    apply Nat.div_lt_of_lt_mul
    rw [← pow_succ]
    exact hk
  omega

/-- Nondegeneracy condition for the generic projective ladder step: both
current points are finite and nonzero, neither is 2-torsion, and their
x-coordinates are distinct.  Thus the zero-point and 2-torsion branches and
the equal-x-coordinate branch (including the ladder's `Q = -R` case) are
excluded.  The extended predicate `StepGoodNZ` below adds the zero-point and
equal-x branches (the equal-x branch still has an explicit `x(Q)² ≠ 1`
condition). -/
def StepGood {K : Type*} [Field K] [DecidableEq K] {A : K}
    (Q R : MontgomeryCurve.Point A) : Prop :=
  Q ≠ 0 ∧ R ≠ 0 ∧ Q + Q ≠ 0 ∧ R + R ≠ 0 ∧
    MontgomeryCurve.Point.xCoord? Q ≠ MontgomeryCurve.Point.xCoord? R

/-- Conditional loop invariant for the logical ladder: if the current state
represents `((k / 2^n)P, ((k / 2^n)+1)P)` and every processed prefix is
`StepGood`, then after the remaining `n` bits the state represents
`(kP, (k+1)P)`. -/
theorem ladderLoop_rep_aux
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {P : MontgomeryCurve.Point A} (hP : MontgomeryCurve.Point.xCoord? P = some x1)
    (k : Nat) :
    ∀ (n : Nat), n ≤ 254 → ∀ (s : LadderState K),
      (∀ j, j < n → StepGood ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P)) →
      LadderState.rep s ((k / 2 ^ n) • P) (((k / 2 ^ n) + 1) • P) →
      LadderState.rep (ladderLoop a24 x1 k n s) (k • P) ((k + 1) • P) := by
  intro n
  induction n with
  | zero =>
    intro hn s hgood hs
    simpa [ladderLoop] using hs
  | succ n ih =>
    intro hn s hgood hs
    rw [ladderLoop]
    have hg : StepGood ((k / 2 ^ (n + 1)) • P) (((k / 2 ^ (n + 1)) + 1) • P) :=
      hgood n (Nat.lt_succ_self n)
    have hgoodn : ∀ j, j < n → StepGood ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P) :=
      fun j hj => hgood j (Nat.lt_succ_of_lt hj)
    have hD : MontgomeryCurve.Point.xCoord? (((k / 2 ^ (n + 1)) • P) -
        (((k / 2 ^ (n + 1)) + 1) • P)) = some x1 := by
      rw [nsmul_sub_succ, xCoord_neg, hP]
    by_cases hb : k.testBit n
    · have hstep := ladderStepBit_true_rep (Q := (k / 2 ^ (n + 1)) • P)
          (R := ((k / 2 ^ (n + 1)) + 1) • P) h2 hA hx1
          hg.1 hg.2.1 hg.2.2.2.1 hg.2.2.2.2 hD hs
      rw [nsmul_succ_add, nsmul_succ_add_succ] at hstep
      have hkdiv : k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) + 1 := by
        simpa [hb] using prefix_eq k n
      have hkdiv1 : (k / 2 ^ n) + 1 = 2 * (k / 2 ^ (n + 1)) + 2 := by omega
      rw [← hkdiv, ← hkdiv1] at hstep
      rw [hb]
      exact ih (by omega) (ladderStepBit a24 x1 true s) hgoodn hstep
    · have hstep := ladderStepBit_false_rep (Q := (k / 2 ^ (n + 1)) • P)
          (R := ((k / 2 ^ (n + 1)) + 1) • P) h2 hA hx1
          hg.1 hg.2.1 hg.2.2.1 hg.2.2.2.2 hD hs
      rw [nsmul_add_self, nsmul_add_succ] at hstep
      have hkdiv : k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) := by
        simpa [hb] using prefix_eq k n
      have hkdiv1 : (k / 2 ^ n) + 1 = 2 * (k / 2 ^ (n + 1)) + 1 := by omega
      rw [← hkdiv] at hstep
      have hbF : k.testBit n = false := (Bool.eq_false_iff).mpr hb
      rw [hbF]
      exact ih (by omega) (ladderStepBit a24 x1 false s) hgoodn hstep

/-- Conditional 255-step ladder correctness for top-bit-1 scalars: if bit 254
of `k` is set (`k < 2^255`) and every intermediate prefix satisfies
`StepGood`, then the logical 255-step ladder starting from `(O, P)` represents
`(kP, (k+1)P)`.  The initial `(O, P)` step is handled by
`ladderStepBit_true_init_rep`. -/
theorem ladderLoop_correct
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {P : MontgomeryCurve.Point A} (hP : MontgomeryCurve.Point.xCoord? P = some x1)
    (k : Nat) (hk : k < 2 ^ 255) (hb : k.testBit 254 = true)
    (hgood : ∀ j, 1 ≤ j → j ≤ 254 →
      StepGood ((k / 2 ^ j) • P) (((k / 2 ^ j) + 1) • P)) :
    LadderState.rep (ladderLoop a24 x1 k 255 (ladderInit x1)) (k • P) ((k + 1) • P) := by
  have hkdiv : k / 2 ^ 254 = 1 := div_two_pow_254_eq_one hk hb
  have hg254 : StepGood ((k / 2 ^ 254) • P) (((k / 2 ^ 254) + 1) • P) :=
    hgood 254 (by omega) (by omega)
  rw [hkdiv] at hg254
  have hP2 : P + P ≠ 0 := by
    simpa using hg254.2.2.1
  have hs1 : LadderState.rep (ladderStepBit a24 x1 true (ladderInit x1))
      ((k / 2 ^ 254) • P) (((k / 2 ^ 254) + 1) • P) := by
    have h := ladderStepBit_true_init_rep h2 hA hP hx1 hP2
    rw [hkdiv]
    simpa [two_nsmul] using h
  have hgood' : ∀ j, j < 254 →
      StepGood ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P) :=
    fun j hj => hgood (j + 1) (by omega) (by omega)
  rw [ladderLoop, hb]
  exact ladderLoop_rep_aux h2 hA hx1 hP k 254 (by omega)
    (ladderStepBit a24 x1 true (ladderInit x1)) hgood' hs1

/-- A Montgomery affine point has no x-coordinate exactly when it is the
point at infinity. -/
theorem xCoord?_eq_none {K : Type*} [CommRing K] {A : K} {P : MontgomeryCurve.Point A} :
    MontgomeryCurve.Point.xCoord? P = none ↔ P = 0 := by
  cases P with
  | zero =>
    simp [MontgomeryCurve.Point.xCoord?]
    rfl
  | some x y h => simp [MontgomeryCurve.Point.xCoord?]

/-- Under the same `StepGood` hypothesis and a point `P` with x-coordinate
`u ≠ 0`, the public `x25519Core` of the clamped scalar is either `0` when
`[k]P = O`, or the affine x-coordinate of `[k]P`. -/
theorem x25519Core_eq_xCoord_of_good
    (n : Nat) (u : Curve25519Field) (hu : u ≠ 0)
    {P : MontgomeryCurve.Point curve25519A}
    (hP : MontgomeryCurve.Point.xCoord? P = some u)
    (hgood : ∀ j, 1 ≤ j → j ≤ 254 →
      StepGood ((clampScalar n / 2 ^ j) • P) (((clampScalar n / 2 ^ j) + 1) • P)) :
    (clampScalar n • P = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
    ∃ x, MontgomeryCurve.Point.xCoord? (clampScalar n • P) = some x ∧
      x25519Core (clampScalar n) u = x := by
  have hloop := ladderLoop_correct
    (K := Curve25519Field) (A := curve25519A) (a24 := curve25519A24) (x1 := u)
    curve25519Field_two_ne_zero curve25519A24_mul_four hu hP
    (clampScalar n) (clampScalar_lt n) (clampScalar_testBit_254 n) hgood
  have hcore : x25519Core (clampScalar n) u =
      (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).x2 *
        (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).z2⁻¹ := by
    simp only [x25519Core, ladderCore_eq_ladderLoop]
  cases hx : MontgomeryCurve.Point.xCoord? (clampScalar n • P) with
  | none =>
    have hP0 : clampScalar n • P = 0 := (xCoord?_eq_none).mp hx
    have hz : (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).z2 = 0 := by
      have h := hloop.1
      rw [hx] at h
      by_contra hz
      simp [projX, hz] at h
    left
    refine ⟨hP0, ?_⟩
    rw [hcore, hz, inv_zero, mul_zero]
  | some x =>
    have hproj := hloop.1
    rw [hx] at hproj
    obtain ⟨hz, hdiv⟩ := projX_eq_some.mp hproj
    right
    refine ⟨x, rfl, ?_⟩
    rw [hcore]
    rw [← hdiv]
    field_simp


/-! ### Extended 255-bit ladder correctness

`StepGoodNZ` extends `StepGood` with the branches handled by the edge-case
step lemmas above: the first or second point at infinity, and the equal-x
`Q = -R` branch.  The equal-x branch still requires `x(Q)² ≠ 1` so that the
infinity representative has nonzero x-coordinate.  Nonzero 2-torsion points
are still excluded from `StepGoodNZ`; for an odd-order point those clauses
are automatic (`StepGoodNZ_of_odd_order`).  The theorem
`ladderLoop_correctNZ` is the extended 255-step loop invariant, and
`x25519Core_eq_xCoord_of_goodNZ` connects it to the concrete `x25519Core`.
The quadratic twist is modelled; its point-at-infinity and equal-x edge cases
and 255-step loop under `curve25519TwistStepGoodNZ` are proved, and the final
section removes the nonzero 2-torsion and equal-x prefix conditions.
-/

/-- Extended nondegeneracy condition for the ladder loop: permits `Q = 0` or
`R = 0` (with the other point nonzero and non-2-torsion), and the equal-x
`Q + R = 0` branch with the explicit condition `x(Q)² ≠ 1`.  Nonzero
2-torsion points, and equal-x prefixes where `Q + R ≠ 0`, are excluded. -/
def StepGoodNZ {K : Type*} [Field K] [DecidableEq K] {A : K}
    (Q R : MontgomeryCurve.Point A) : Prop :=
  (Q = 0 ∧ R ≠ 0 ∧ R + R ≠ 0) ∨
  (R = 0 ∧ Q ≠ 0 ∧ Q + Q ≠ 0) ∨
  (Q ≠ 0 ∧ R ≠ 0 ∧ Q ≠ R ∧ Q + Q ≠ 0 ∧ R + R ≠ 0 ∧
    ((MontgomeryCurve.Point.xCoord? Q ≠ MontgomeryCurve.Point.xCoord? R ∧ Q + R ≠ 0) ∨
      (Q + R = 0 ∧ ∀ x, MontgomeryCurve.Point.xCoord? Q = some x → x ^ 2 ≠ 1)))

theorem xCoord_eq_of_add_eq_zero {K : Type*} [Field K] [DecidableEq K] {A : K}
    {Q R : MontgomeryCurve.Point A} (h : Q + R = 0) :
    MontgomeryCurve.Point.xCoord? R = MontgomeryCurve.Point.xCoord? Q := by
  have hR : R = -Q := eq_neg_of_add_eq_zero_right h
  rw [hR, xCoord_neg]

/-- Two distinct Montgomery points have the same x-coordinate exactly when
they are negatives of each other. -/
theorem add_eq_zero_of_xCoord_eq_of_ne {K : Type*} [Field K] [DecidableEq K] {A : K}
    {Q R : MontgomeryCurve.Point A}
    (hx : MontgomeryCurve.Point.xCoord? Q = MontgomeryCurve.Point.xCoord? R)
    (hne : Q ≠ R) : Q + R = 0 := by
  cases Q with
  | zero =>
    have hR : MontgomeryCurve.Point.xCoord? R = none := by
      simpa [MontgomeryCurve.Point.xCoord?] using hx.symm
    have hR0 : R = 0 := (xCoord?_eq_none).mp hR
    subst hR0
    exact (hne rfl).elim
  | some x1 y1 h1 =>
    cases R with
    | zero =>
      have hQ : MontgomeryCurve.Point.xCoord? (WeierstrassCurve.Affine.Point.some x1 y1 h1) = none := by
        simp [MontgomeryCurve.Point.xCoord?] at hx
      simp [MontgomeryCurve.Point.xCoord?] at hQ
    | some x2 y2 h2 =>
      have hx12 : x1 = x2 := by
        simpa [MontgomeryCurve.Point.xCoord?] using hx
      have hcases := (WeierstrassCurve.Affine.Point.X_eq_iff
        (W := (MontgomeryCurve.weierstrass A).toAffine)
        (x₁ := x1) (y₁ := y1) (x₂ := x2) (y₂ := y2)
        (h₁ := h1) (h₂ := h2)).mp hx12
      rcases hcases with heq | hneg
      · exact (hne heq).elim
      · rw [hneg]
        exact neg_add_cancel _

private theorem add_self_ne_zero_of_mem_zmultiples_of_odd
    {K : Type*} [Field K] [DecidableEq K] {A : K}
    {P Q : MontgomeryCurve.Point A}
    (hodd : Odd (addOrderOf P))
    (hQ : Q ∈ AddSubgroup.zmultiples P) (hQ0 : Q ≠ 0) :
    Q + Q ≠ 0 := by
  intro hQQ
  have h2Q : 2 • Q = 0 := by
    simpa [two_nsmul] using hQQ
  have h2dvd : addOrderOf Q ∣ 2 := (addOrderOf_dvd_iff_nsmul_eq_zero).mpr h2Q
  rcases (Nat.dvd_prime (by norm_num : Nat.Prime 2)).mp h2dvd with h1 | h2
  · exact hQ0 (AddMonoid.addOrderOf_eq_one_iff.mp h1)
  · have hdvd : addOrderOf Q ∣ addOrderOf P := addOrderOf_dvd_of_mem_zmultiples hQ
    have h2div : 2 ∣ addOrderOf P := by
      rw [← h2]
      exact hdvd
    have hmod0 : addOrderOf P % 2 = 0 := Nat.mod_eq_zero_of_dvd h2div
    have hmod1 : addOrderOf P % 2 = 1 := Nat.odd_iff.mp hodd
    omega

/-- For points in the odd-order cyclic subgroup generated by `P`, the nonzero
2-torsion clauses of `StepGoodNZ` are automatic.  The only remaining condition
is the equal-x branch `Q + R = 0` with `x(Q)² ≠ 1`. -/
theorem StepGoodNZ_of_odd_order
    {K : Type*} [Field K] [DecidableEq K] {A : K}
    {P Q R : MontgomeryCurve.Point A}
    (hodd : Odd (addOrderOf P))
    (hQ : Q ∈ AddSubgroup.zmultiples P)
    (hR : R ∈ AddSubgroup.zmultiples P)
    (hQneR : Q ≠ R)
    (hx1 : Q + R = 0 → ∀ x, MontgomeryCurve.Point.xCoord? Q = some x → x ^ 2 ≠ 1) :
    StepGoodNZ Q R := by
  by_cases hQ0 : Q = 0
  · subst hQ0
    have hR0 : R ≠ 0 := by
      intro h
      apply hQneR
      simp [h]
    have hR2 : R + R ≠ 0 :=
      add_self_ne_zero_of_mem_zmultiples_of_odd hodd hR hR0
    exact Or.inl ⟨rfl, hR0, hR2⟩
  · by_cases hR0 : R = 0
    · subst hR0
      have hQ2 : Q + Q ≠ 0 :=
        add_self_ne_zero_of_mem_zmultiples_of_odd hodd hQ hQ0
      exact Or.inr (Or.inl ⟨rfl, hQ0, hQ2⟩)
    · have hQ2 : Q + Q ≠ 0 :=
        add_self_ne_zero_of_mem_zmultiples_of_odd hodd hQ hQ0
      have hR2 : R + R ≠ 0 :=
        add_self_ne_zero_of_mem_zmultiples_of_odd hodd hR hR0
      refine Or.inr (Or.inr ⟨hQ0, hR0, hQneR, hQ2, hR2, ?_⟩)
      by_cases hsum : Q + R = 0
      · exact Or.inr ⟨hsum, hx1 hsum⟩
      · refine Or.inl ⟨?_, hsum⟩
        intro hxeq
        exact hsum (add_eq_zero_of_xCoord_eq_of_ne hxeq hQneR)

theorem StepGoodNZ_symm {K : Type*} [Field K] [DecidableEq K] {A : K}
    {Q R : MontgomeryCurve.Point A} (h : StepGoodNZ Q R) : StepGoodNZ R Q := by
  rcases h with h | h | h
  · exact Or.inr (Or.inl ⟨h.1, h.2.1, h.2.2⟩)
  · exact Or.inl ⟨h.1, h.2.1, h.2.2⟩
  · rcases h with ⟨hQne, hRne, hQRne, hQ2, hR2, hx⟩
    refine Or.inr (Or.inr ⟨hRne, hQne, hQRne.symm, hR2, hQ2, ?_⟩)
    rcases hx with hx | hx
    · exact Or.inl ⟨Ne.symm hx.1, by simpa [add_comm] using hx.2⟩
    · refine Or.inr ⟨by simpa [add_comm] using hx.1, ?_⟩
      have hxcoord : MontgomeryCurve.Point.xCoord? R = MontgomeryCurve.Point.xCoord? Q :=
        xCoord_eq_of_add_eq_zero hx.1
      intro x hxR
      exact hx.2 x (by rwa [hxcoord] at hxR)

theorem LadderState.rep_toRepNZ {K : Type*} [Field K] [DecidableEq K] {A : K}
    {s : LadderState K} {Q R : MontgomeryCurve.Point A}
    (hQ : Q ≠ 0) (hR : R ≠ 0) (h : LadderState.rep s Q R) :
    LadderState.repNZ s Q R := by
  refine ⟨h, ?_, ?_⟩
  · intro hQ0; exact (hQ hQ0).elim
  · intro hR0; exact (hR hR0).elim

theorem LadderState.repNZ_cswap_true {K : Type*} [Field K] [DecidableEq K] {A : K}
    {s : LadderState K} {Q R : MontgomeryCurve.Point A}
    (h : LadderState.repNZ s Q R) :
    LadderState.repNZ (ladderCswap s true) R Q := by
  rcases h with ⟨hrep, hQ, hR⟩
  refine ⟨LadderState.rep_cswap_true hrep, ?_, ?_⟩
  · intro hR0
    exact hR hR0
  · intro hQ0
    exact hQ hQ0

theorem LadderState.repNZ_cswap_false {K : Type*} [Field K] [DecidableEq K] {A : K}
    {s : LadderState K} {Q R : MontgomeryCurve.Point A}
    (h : LadderState.repNZ s Q R) :
    LadderState.repNZ (ladderCswap s false) Q R := by
  simpa [ladderCswap] using h

theorem projX_eq_none {K : Type*} [Field K] [DecidableEq K] {x z : K} :
    projX x z = none ↔ z = 0 := by
  unfold projX
  by_cases hz : z = 0
  · simp [hz]
  · simp [hz]

theorem y_ne_negY_of_add_self_ne_zero {K : Type*} [Field K] [DecidableEq K] {A : K} {x y : K}
    (h : (MontgomeryCurve.weierstrass A).toAffine.Nonsingular x y)
    (hQ2 : WeierstrassCurve.Affine.Point.some x y h +
      WeierstrassCurve.Affine.Point.some x y h ≠ 0) :
    y ≠ (MontgomeryCurve.weierstrass A).toAffine.negY x y := by
  intro hy
  apply hQ2
  exact WeierstrassCurve.Affine.Point.add_self_of_Y_eq hy

/-- Step semantics under `StepGoodNZ`: the projective ladder step represents
`(2Q, Q+R)`.  This covers the two point-at-infinity branches and the equal-x
`Q = -R` branch in addition to the generic case. -/
theorem ladderStep_repNZ
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {Q R : MontgomeryCurve.Point A} {s : LadderState K}
    (hgood : StepGoodNZ Q R)
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1)
    (hstate : LadderState.repNZ s Q R) :
    LadderState.repNZ (ladderStep a24 x1 s) (Q + Q) (Q + R) := by
  rcases hgood with h | h | h
  · rcases h with ⟨hQ0, hRne, hR2⟩
    cases R with
    | zero => exact (hRne rfl).elim
    | some xR yR hR =>
      have hprojQ : projX s.x2 s.z2 = none := by
        simpa [hQ0, MontgomeryCurve.Point.xCoord?_zero] using hstate.1.1
      have hz2 : s.z2 = 0 := projX_eq_none.mp hprojQ
      have hu0 : s.x2 ≠ 0 := hstate.2.1 hQ0
      have hprojR : projX s.x3 s.z3 = some xR := by
        simpa [LadderState.repNZ] using hstate.1.2
      obtain ⟨hzR, hdivR⟩ := projX_eq_some.mp hprojR
      have hxReq : s.x3 = xR * s.z3 := (div_eq_iff hzR).mp hdivR
      have hs_eq : s = ⟨s.x2, 0, s.z3 * xR, s.z3⟩ := by
        ext <;> simp [hz2, hxReq, mul_comm]
      have hD' : MontgomeryCurve.Point.xCoord?
          ((0 : MontgomeryCurve.Point A) -
            WeierstrassCurve.Affine.Point.some xR yR hR) = some x1 := by
        simpa [hQ0] using hD
      have hstep := ladderStep_repNZ_left_zero (A := A) (a24 := a24)
        h2 hR hD' hx1 hu0 hzR
      rw [← hs_eq] at hstep
      simpa only [hQ0, zero_add] using hstep
  · rcases h with ⟨hR0, hQne, hQ2⟩
    cases Q with
    | zero => exact (hQne rfl).elim
    | some xQ yQ hQ =>
      have hprojR : projX s.x3 s.z3 = none := by
        simpa [hR0, MontgomeryCurve.Point.xCoord?_zero] using hstate.1.2
      have hz3 : s.z3 = 0 := projX_eq_none.mp hprojR
      have hu0 : s.x3 ≠ 0 := hstate.2.2 hR0
      have hprojQ : projX s.x2 s.z2 = some xQ := by
        simpa [LadderState.repNZ] using hstate.1.1
      obtain ⟨hzQ, hdivQ⟩ := projX_eq_some.mp hprojQ
      have hxQeq : s.x2 = xQ * s.z2 := (div_eq_iff hzQ).mp hdivQ
      have hs_eq : s = ⟨s.z2 * xQ, s.z2, s.x3, 0⟩ := by
        ext <;> simp [hz3, hxQeq, mul_comm]
      have hyQ : yQ ≠ (MontgomeryCurve.weierstrass A).toAffine.negY xQ yQ :=
        y_ne_negY_of_add_self_ne_zero hQ hQ2
      have hD' : MontgomeryCurve.Point.xCoord?
          (WeierstrassCurve.Affine.Point.some xQ yQ hQ -
            (0 : MontgomeryCurve.Point A)) = some x1 := by
        simpa [hR0] using hD
      have hstep := ladderStep_repNZ_right_zero (A := A) (a24 := a24)
        h2 hA hQ hyQ hD' hx1 hzQ hu0
      rw [← hs_eq] at hstep
      have hQR : (WeierstrassCurve.Affine.Point.some xQ yQ hQ) + R =
          WeierstrassCurve.Affine.Point.some xQ yQ hQ := by
        rw [hR0]
        exact add_zero _
      simpa only [hQR] using hstep
  · rcases h with ⟨hQne, hRne, hQRne, hQ2, hR2, hx⟩
    rcases hx with hx | hx
    · rcases hx with ⟨hxne, hQRne0⟩
      have hrep := ladderStep_rep (Q := Q) (R := R) h2 hA hx1
        hQne hRne hQ2 hxne hD hstate.1
      exact LadderState.rep_toRepNZ hQ2 hQRne0 hrep
    · rcases hx with ⟨hQR0, hxQ21⟩
      exact ladderStep_repNZ_of_add_eq_zero h2 hA hQne hQ2 hQR0 hxQ21 hstate

theorem ladderStepBit_false_repNZ
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {Q R : MontgomeryCurve.Point A} {s : LadderState K}
    (hgood : StepGoodNZ Q R)
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1)
    (hstate : LadderState.repNZ s Q R) :
    LadderState.repNZ (ladderStepBit a24 x1 false s) (Q + Q) (Q + R) := by
  simpa [ladderStepBit, ladderCswap] using ladderStep_repNZ h2 hA hx1 hgood hD hstate

theorem ladderStepBit_true_repNZ
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {Q R : MontgomeryCurve.Point A} {s : LadderState K}
    (hgood : StepGoodNZ Q R)
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1)
    (hstate : LadderState.repNZ s Q R) :
    LadderState.repNZ (ladderStepBit a24 x1 true s) (R + Q) (R + R) := by
  have hswap : LadderState.repNZ (ladderCswap s true) R Q :=
    LadderState.repNZ_cswap_true hstate
  have hgood' : StepGoodNZ R Q := StepGoodNZ_symm hgood
  have hD' : MontgomeryCurve.Point.xCoord? (R - Q) = some x1 := by
    rw [xCoord_sub_swap, hD]
  have hstep := ladderStep_repNZ (Q := R) (R := Q) h2 hA hx1 hgood' hD' hswap
  have hcswap : LadderState.repNZ
      (ladderCswap (ladderStep a24 x1 (ladderCswap s true)) true) (R + Q) (R + R) :=
    LadderState.repNZ_cswap_true hstep
  simpa [ladderStepBit] using hcswap

theorem StepGoodNZ.left_add_self_ne_zero {K : Type*} [Field K] [DecidableEq K] {A : K}
    {Q R : MontgomeryCurve.Point A} (hQ : Q ≠ 0) (h : StepGoodNZ Q R) : Q + Q ≠ 0 := by
  rcases h with h | h | h
  · exact (hQ h.1).elim
  · exact h.2.2
  · exact h.2.2.2.1

/-- Conditional extended loop invariant: if the current state represents
`((k / 2^n)P, ((k / 2^n)+1)P)` and every processed prefix satisfies
`StepGoodNZ`, then after the remaining `n` bits the state represents
`(kP, (k+1)P)`. -/
theorem ladderLoop_repNZ_aux
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {P : MontgomeryCurve.Point A} (hP : MontgomeryCurve.Point.xCoord? P = some x1)
    (k : Nat) :
    ∀ (n : Nat), n ≤ 254 → ∀ (s : LadderState K),
      (∀ j, j < n → StepGoodNZ ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P)) →
      LadderState.repNZ s ((k / 2 ^ n) • P) (((k / 2 ^ n) + 1) • P) →
      LadderState.repNZ (ladderLoop a24 x1 k n s) (k • P) ((k + 1) • P) := by
  intro n
  induction n with
  | zero =>
    intro hn s hgood hs
    simpa [ladderLoop] using hs
  | succ n ih =>
    intro hn s hgood hs
    rw [ladderLoop]
    have hg : StepGoodNZ ((k / 2 ^ (n + 1)) • P) (((k / 2 ^ (n + 1)) + 1) • P) :=
      hgood n (Nat.lt_succ_self n)
    have hgoodn : ∀ j, j < n →
        StepGoodNZ ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P) :=
      fun j hj => hgood j (Nat.lt_succ_of_lt hj)
    have hD : MontgomeryCurve.Point.xCoord? (((k / 2 ^ (n + 1)) • P) -
        (((k / 2 ^ (n + 1)) + 1) • P)) = some x1 := by
      rw [nsmul_sub_succ, xCoord_neg, hP]
    by_cases hb : k.testBit n
    · have hstep := ladderStepBit_true_repNZ (Q := (k / 2 ^ (n + 1)) • P)
          (R := ((k / 2 ^ (n + 1)) + 1) • P) h2 hA hx1 hg hD hs
      rw [nsmul_succ_add, nsmul_succ_add_succ] at hstep
      have hkdiv : k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) + 1 := by
        simpa [hb] using prefix_eq k n
      have hkdiv1 : (k / 2 ^ n) + 1 = 2 * (k / 2 ^ (n + 1)) + 2 := by omega
      rw [← hkdiv, ← hkdiv1] at hstep
      rw [hb]
      exact ih (by omega) (ladderStepBit a24 x1 true s) hgoodn hstep
    · have hstep := ladderStepBit_false_repNZ (Q := (k / 2 ^ (n + 1)) • P)
          (R := ((k / 2 ^ (n + 1)) + 1) • P) h2 hA hx1 hg hD hs
      rw [nsmul_add_self, nsmul_add_succ] at hstep
      have hkdiv : k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) := by
        simpa [hb] using prefix_eq k n
      have hkdiv1 : (k / 2 ^ n) + 1 = 2 * (k / 2 ^ (n + 1)) + 1 := by omega
      rw [← hkdiv] at hstep
      have hbF : k.testBit n = false := (Bool.eq_false_iff).mpr hb
      rw [hbF]
      exact ih (by omega) (ladderStepBit a24 x1 false s) hgoodn hstep

/-- Conditional 255-step ladder correctness under `StepGoodNZ` for top-bit-1
scalars.  The initial `(O, P)` step is handled by
`ladderStepBit_true_init_rep`; the extended predicate covers the
point-at-infinity and equal-x branches, while nonzero 2-torsion points and
the `x(Q)² ≠ 1` equal-x condition remain explicit.  See
`ladderLoop_correctNZ_of_odd_order` for an odd-order variant where the
nonzero 2-torsion clauses are automatic. -/
theorem ladderLoop_correctNZ
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {P : MontgomeryCurve.Point A} (hP : MontgomeryCurve.Point.xCoord? P = some x1)
    (k : Nat) (hk : k < 2 ^ 255) (hb : k.testBit 254 = true)
    (hgood : ∀ j, 1 ≤ j → j ≤ 254 →
      StepGoodNZ ((k / 2 ^ j) • P) (((k / 2 ^ j) + 1) • P)) :
    LadderState.repNZ (ladderLoop a24 x1 k 255 (ladderInit x1)) (k • P) ((k + 1) • P) := by
  have hkdiv : k / 2 ^ 254 = 1 := div_two_pow_254_eq_one hk hb
  have hPne : P ≠ 0 := by
    intro h0
    rw [h0, MontgomeryCurve.Point.xCoord?_zero] at hP
    simp at hP
  have hg254 : StepGoodNZ ((k / 2 ^ 254) • P) (((k / 2 ^ 254) + 1) • P) :=
    hgood 254 (by omega) (by omega)
  rw [hkdiv] at hg254
  have hQne : (1 : Nat) • P ≠ 0 := by simpa using hPne
  have hP2 : P + P ≠ 0 := by
    have h := StepGoodNZ.left_add_self_ne_zero hQne hg254
    simpa using h
  have hrep : LadderState.rep (ladderStepBit a24 x1 true (ladderInit x1)) P (P + P) :=
    ladderStepBit_true_init_rep h2 hA hP hx1 hP2
  have hs1 : LadderState.repNZ (ladderStepBit a24 x1 true (ladderInit x1))
      ((k / 2 ^ 254) • P) (((k / 2 ^ 254) + 1) • P) := by
    rw [hkdiv]
    simpa [two_nsmul] using (LadderState.rep_toRepNZ hPne hP2 hrep)
  have hgood' : ∀ j, j < 254 →
      StepGoodNZ ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P) :=
    fun j hj => hgood (j + 1) (by omega) (by omega)
  rw [ladderLoop, hb]
  exact ladderLoop_repNZ_aux h2 hA hx1 hP k 254 (by omega)
    (ladderStepBit a24 x1 true (ladderInit x1)) hgood' hs1

/-- Variant of `ladderLoop_correctNZ` for an odd-order point.  The nonzero
2-torsion clauses are removed from the per-prefix hypothesis; only the
equal-x branch `x(Q)² ≠ 1` remains. -/
theorem ladderLoop_correctNZ_of_odd_order
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {P : MontgomeryCurve.Point A} (hP : MontgomeryCurve.Point.xCoord? P = some x1)
    (hodd : Odd (addOrderOf P))
    (k : Nat) (hk : k < 2 ^ 255) (hb : k.testBit 254 = true)
    (hgood : ∀ j, 1 ≤ j → j ≤ 254 →
      ((k / 2 ^ j) • P + (((k / 2 ^ j) + 1) • P) = 0 →
        ∀ x, MontgomeryCurve.Point.xCoord? ((k / 2 ^ j) • P) = some x → x ^ 2 ≠ 1)) :
    LadderState.repNZ (ladderLoop a24 x1 k 255 (ladderInit x1)) (k • P) ((k + 1) • P) := by
  have hPne : P ≠ 0 := by
    intro h0
    rw [h0, MontgomeryCurve.Point.xCoord?_zero] at hP
    simp at hP
  apply ladderLoop_correctNZ h2 hA hx1 hP k hk hb
  intro j hj1 hj2
  have hRQ : (((k / 2 ^ j) + 1) • P) - ((k / 2 ^ j) • P) = P := by
    rw [succ_nsmul, add_sub_cancel_left]
  have hQneR : (k / 2 ^ j) • P ≠ ((k / 2 ^ j) + 1) • P := by
    intro hQR
    have hP0 : P = 0 := by
      rw [← hRQ, hQR, sub_self]
    exact hPne hP0
  exact StepGoodNZ_of_odd_order hodd
    (AddSubgroup.mem_zmultiples_iff.mpr ⟨k / 2 ^ j, rfl⟩)
    (AddSubgroup.mem_zmultiples_iff.mpr ⟨(k / 2 ^ j) + 1, rfl⟩)
    hQneR (hgood j hj1 hj2)

/-- Concrete `x25519Core` connection under the extended `StepGoodNZ`
hypothesis: for `u = x(P) ≠ 0` and `k = clampScalar n`, the result is either
`0` when `[k]P = O`, or the affine x-coordinate of `[k]P`. -/
theorem x25519Core_eq_xCoord_of_goodNZ
    (n : Nat) (u : Curve25519Field) (hu : u ≠ 0)
    {P : MontgomeryCurve.Point curve25519A}
    (hP : MontgomeryCurve.Point.xCoord? P = some u)
    (hgood : ∀ j, 1 ≤ j → j ≤ 254 →
      StepGoodNZ ((clampScalar n / 2 ^ j) • P) (((clampScalar n / 2 ^ j) + 1) • P)) :
    (clampScalar n • P = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
    ∃ x, MontgomeryCurve.Point.xCoord? (clampScalar n • P) = some x ∧
      x25519Core (clampScalar n) u = x := by
  have hloop := ladderLoop_correctNZ
    (K := Curve25519Field) (A := curve25519A) (a24 := curve25519A24) (x1 := u)
    curve25519Field_two_ne_zero curve25519A24_mul_four hu hP
    (clampScalar n) (clampScalar_lt n) (clampScalar_testBit_254 n) hgood
  have hcore : x25519Core (clampScalar n) u =
      (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).x2 *
        (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).z2⁻¹ := by
    simp only [x25519Core, ladderCore_eq_ladderLoop]
  cases hx : MontgomeryCurve.Point.xCoord? (clampScalar n • P) with
  | none =>
    have hP0 : clampScalar n • P = 0 := (xCoord?_eq_none).mp hx
    have hz : (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).z2 = 0 := by
      have h := hloop.1.1
      rw [hx] at h
      by_contra hz
      simp [projX, hz] at h
    left
    refine ⟨hP0, ?_⟩
    rw [hcore, hz, inv_zero, mul_zero]
  | some x =>
    have hproj := hloop.1.1
    rw [hx] at hproj
    obtain ⟨hz, hdiv⟩ := projX_eq_some.mp hproj
    right
    refine ⟨x, rfl, ?_⟩
    rw [hcore]
    rw [← hdiv]
    field_simp

/-- Variant of `x25519Core_eq_xCoord_of_goodNZ` for an odd-order point.  The
nonzero 2-torsion clauses are automatic; only the equal-x `x(Q)² ≠ 1`
clauses remain. -/
theorem x25519Core_eq_xCoord_of_odd_order
    (n : Nat) (u : Curve25519Field) (hu : u ≠ 0)
    {P : MontgomeryCurve.Point curve25519A}
    (hP : MontgomeryCurve.Point.xCoord? P = some u)
    (hodd : Odd (addOrderOf P))
    (hgood : ∀ j, 1 ≤ j → j ≤ 254 →
      ((clampScalar n / 2 ^ j) • P + (((clampScalar n / 2 ^ j) + 1) • P) = 0 →
        ∀ x, MontgomeryCurve.Point.xCoord? ((clampScalar n / 2 ^ j) • P) = some x → x ^ 2 ≠ 1)) :
    (clampScalar n • P = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
    ∃ x, MontgomeryCurve.Point.xCoord? (clampScalar n • P) = some x ∧
      x25519Core (clampScalar n) u = x := by
  have hPne : P ≠ 0 := by
    intro h0
    rw [h0, MontgomeryCurve.Point.xCoord?_zero] at hP
    simp at hP
  apply x25519Core_eq_xCoord_of_goodNZ n u hu hP
  intro j hj1 hj2
  have hRQ : (((clampScalar n / 2 ^ j) + 1) • P) - ((clampScalar n / 2 ^ j) • P) = P := by
    rw [succ_nsmul, add_sub_cancel_left]
  have hQneR : (clampScalar n / 2 ^ j) • P ≠ ((clampScalar n / 2 ^ j) + 1) • P := by
    intro hQR
    have hP0 : P = 0 := by
      rw [← hRQ, hQR, sub_self]
    exact hPne hP0
  exact StepGoodNZ_of_odd_order hodd
    (AddSubgroup.mem_zmultiples_iff.mpr ⟨clampScalar n / 2 ^ j, rfl⟩)
    (AddSubgroup.mem_zmultiples_iff.mpr ⟨(clampScalar n / 2 ^ j) + 1, rfl⟩)
    hQneR (hgood j hj1 hj2)

/-- The public X25519 exchange model.  It clamps the private key bytes, decodes
the peer u-coordinate, runs the ladder and rejects an all-zero shared secret
(returning `none`, the model of the C++ `value_exception`). -/
def x25519 (privateKey peerPublic : Bytes32) : Option Bytes32 :=
  let k := clampScalar privateKey.toNat
  let u := decodeU peerPublic
  let out := fieldToBytes (x25519Core k u)
  if out.toNat = 0 then none else some out

/-- X25519 public-key derivation (the base point u-coordinate is `9`). -/
def x25519Public (privateKey : Bytes32) : Option Bytes32 :=
  x25519 privateKey x25519BasePointBytes

/-- An all-zero peer public key produces an all-zero shared secret and is
rejected by the public X25519 operation. -/
theorem x25519_peerPublic_zero (privateKey : Bytes32) :
    x25519 privateKey zeroBytes32 = none := by
  dsimp only [x25519]
  have hu : decodeU zeroBytes32 = (0 : Curve25519Field) := decodeU_zeroBytes32
  have hcore : x25519Core (clampScalar privateKey.toNat) (decodeU zeroBytes32) = 0 := by
    rw [hu, x25519Core_zero_u]
  rw [hcore]
  have hval : (fieldToBytes (0 : Curve25519Field)).toNat = 0 := by
    rw [fieldToBytes_toNat]
    rfl
  simp [hval]

/-! ## Standard Curve25519 base-point order and ladder prefixes

The standard Montgomery base point (the image of the Ed25519 base point, with
x-coordinate `9`) has exact order `L` (`ed25519BaseMontgomeryPoint_exact_order`).
The x-coordinate induction `xCoord_nsmul_base` relates all multiples of this
point to the corresponding Ed25519 multiples, and
`xCoord_sq_ne_one_of_mem_zmultiples_base` rules out the equal-x obstruction for
every nonzero point in the generated subgroup.  Consequently every prefix pair
of the standard base point satisfies `StepGoodNZ` unconditionally
(`x25519Base_prefix_StepGoodNZ`), and `x25519Core_eq_xCoord_base` gives the
standard-base-point X25519 core semantics without the equal-x hypothesis.

The full pair-coordinate Ed25519–Montgomery group isomorphism and the twist
ladder step semantics remain outside this section.
-/


private lemma nsmul_succ_eq_add {G : Type*} [AddMonoid G] (n : Nat) (x : G) :
    (n + 1) • x = n • x + x := by
  conv_lhs => rw [add_nsmul, one_nsmul]

private lemma montgomery_add_xCoord_of_xCoord_sub
    {K : Type*} [Field K] [DecidableEq K] {A : K}
    {P Q : MontgomeryCurve.Point A} {x1 x2 xd : K}
    (hP : MontgomeryCurve.Point.xCoord? P = some x1)
    (hQ : MontgomeryCurve.Point.xCoord? Q = some x2)
    (hx : x1 ≠ x2)
    (hsub : MontgomeryCurve.Point.xCoord? (P - Q) = some xd)
    (hxd : xd ≠ 0) :
    MontgomeryCurve.Point.xCoord? (P + Q) =
      some ((x1 * x2 - 1) ^ 2 / (xd * (x1 - x2) ^ 2)) := by
  cases P with
  | zero => simp [MontgomeryCurve.Point.xCoord?] at hP
  | some x1' y1 h1 =>
    cases Q with
    | zero => simp [MontgomeryCurve.Point.xCoord?] at hQ
    | some x2' y2 h2 =>
      simp only [MontgomeryCurve.Point.xCoord?_some, Option.some.injEq] at hP hQ
      subst x1'
      subst x2'
      have hhd : (((y1 + y2) / (x1 - x2)) ^ 2 - A - x1 - x2) = xd := by
        have h := hsub
        rw [MontgomeryCurve.xCoord_sub_of_X_ne h1 h2 hx] at h
        exact Option.some.inj h
      have hhd_ne : (((y1 + y2) / (x1 - x2)) ^ 2 - A - x1 - x2) ≠ 0 := by
        rw [hhd]; exact hxd
      rw [MontgomeryCurve.add_xCoord_of_sub_xCoord h1 h2 hx hhd_ne, hhd]



def ed25519SubgroupToMontgomery (P : Ed25519CurvePoint)
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint) (hP0 : P ≠ 0) :
    MontgomeryCurve.Point curve25519A :=
  ed25519ToMontgomeryPoint P (ed25519_y_ne_one_of_ne_zero hP0)
    (ed25519_x_ne_zero_of_mem_odd hPmem hP0)

theorem ed25519SubgroupToMontgomery_xCoord (P : Ed25519CurvePoint)
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint) (hP0 : P ≠ 0) :
    MontgomeryCurve.Point.xCoord? (ed25519SubgroupToMontgomery P hPmem hP0) =
      some (ed25519U P.1) := by
  unfold ed25519SubgroupToMontgomery
  exact ed25519ToMontgomeryPoint_xCoord P _ _

private lemma ed25519ToMontgomery_u_eq (P : Ed25519CurvePoint) :
    (ed25519ToMontgomery P.1).u = ed25519U P.1 := by
  unfold ed25519ToMontgomery EdwardsMontgomery.edwardsOneToMontgomery ed25519U
  rfl

theorem ed25519SubgroupToMontgomery_xCoord_add
    (P Q : Ed25519CurvePoint)
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint)
    (hQmem : Q ∈ AddSubgroup.zmultiples ed25519CurveBasePoint)
    (hP0 : P ≠ 0) (hQ0 : Q ≠ 0) (hPsum : P + Q ≠ 0)
    (hx : ed25519U P.1 ≠ ed25519U Q.1) :
    MontgomeryCurve.Point.xCoord?
        (ed25519SubgroupToMontgomery P hPmem hP0 +
          ed25519SubgroupToMontgomery Q hQmem hQ0)
      = some (ed25519U (P + Q).1) := by
  unfold ed25519SubgroupToMontgomery
  have hyP : P.1.y ≠ 1 := ed25519_y_ne_one_of_ne_zero hP0
  have hxP : P.1.x ≠ 0 := ed25519_x_ne_zero_of_mem_odd hPmem hP0
  have hyQ : Q.1.y ≠ 1 := ed25519_y_ne_one_of_ne_zero hQ0
  have hxQ : Q.1.x ≠ 0 := ed25519_x_ne_zero_of_mem_odd hQmem hQ0
  have hv1 : (ed25519ToMontgomery P.1).v ≠ 0 :=
    ed25519ToMontgomery_v_ne_zero hxP (ed25519U_ne_zero_of_mem_odd hPmem hP0)
  have hv2 : (ed25519ToMontgomery Q.1).v ≠ 0 :=
    ed25519ToMontgomery_v_ne_zero hxQ (ed25519U_ne_zero_of_mem_odd hQmem hQ0)
  have hxu : (ed25519ToMontgomery P.1).u ≠ (ed25519ToMontgomery Q.1).u := by
    simpa [ed25519ToMontgomery_u_eq] using hx
  have hD := ed25519ToMontgomery_hD P Q hyP hxP hyQ hxQ hv1 hv2 hPsum
  exact ed25519ToMontgomeryPoint_xCoord_add P Q hyP hxP hyQ hxQ hPsum hxu hv1 hv2 hD

private lemma ed25519CurveBasePoint_mem_self :
    ed25519CurveBasePoint ∈ AddSubgroup.zmultiples ed25519CurveBasePoint :=
  AddSubgroup.mem_zmultiples_iff.mpr ⟨1, by simp⟩

def ed25519BaseMontgomeryPoint : MontgomeryCurve.Point curve25519A :=
  ed25519SubgroupToMontgomery ed25519CurveBasePoint
    ed25519CurveBasePoint_mem_self ed25519CurveBasePoint_ne_zero

theorem ed25519BaseMontgomeryPoint_xCoord :
    MontgomeryCurve.Point.xCoord? ed25519BaseMontgomeryPoint = some 9 := by
  unfold ed25519BaseMontgomeryPoint
  rw [ed25519SubgroupToMontgomery_xCoord]
  have hbase := congrArg (fun Q : MontgomeryPoint Curve25519Field => Q.u)
    ed25519BasePoint_toMontgomery
  have hu : ed25519U ed25519BasePoint = 9 := by
    simpa [ed25519ToMontgomery, EdwardsMontgomery.edwardsOneToMontgomery, ed25519U,
      curve25519MontgomeryBasePoint, curve25519BaseU] using hbase
  simpa [ed25519CurveBasePoint, curve25519BaseU] using hu



theorem ed25519BaseMontgomeryPoint_double_xCoord :
    MontgomeryCurve.Point.xCoord?
      (ed25519BaseMontgomeryPoint + ed25519BaseMontgomeryPoint)
      = some (ed25519U (2 • ed25519CurveBasePoint).1) := by
  simpa [ed25519BaseMontgomeryPoint, ed25519SubgroupToMontgomery, ed25519CurveBasePoint_mem_self]
    using ed25519ToMontgomeryPoint_double_base



private lemma ed25519CurveBasePoint_nsmul_ne_zero {m : Nat}
    (hm1 : 1 ≤ m) (hmL : m < ed25519Order) :
    m • ed25519CurveBasePoint ≠ 0 := by
  intro h
  have hdvd : addOrderOf ed25519CurveBasePoint ∣ m :=
    (addOrderOf_dvd_iff_nsmul_eq_zero).mpr h
  rw [ed25519CurveBasePoint_addOrderOf] at hdvd
  exact Nat.not_dvd_of_pos_of_lt (by omega) hmL hdvd

private lemma ed25519CurveBasePoint_mem_zmultiples_iff (n : Nat) :
    n • ed25519CurveBasePoint ∈ AddSubgroup.zmultiples ed25519CurveBasePoint :=
  AddSubgroup.mem_zmultiples_iff.mpr ⟨n, rfl⟩

private lemma ed25519U_nsmul_ne_base {m : Nat}
    (hm2 : 2 ≤ m) (hmL : m ≤ ed25519Order - 2) :
    ed25519U (m • ed25519CurveBasePoint).1 ≠
      ed25519U ed25519CurveBasePoint.1 := by
  intro hu
  have hm1 : 1 ≤ m := by omega
  have hmLt : m < ed25519Order := by omega
  have hP0 : m • ed25519CurveBasePoint ≠ 0 :=
    ed25519CurveBasePoint_nsmul_ne_zero hm1 hmLt
  have hcases := ed25519_u_eq_imp_eq_or_neg
    (ed25519CurveBasePoint_mem_zmultiples_iff m)
    ed25519CurveBasePoint_mem_self hP0 ed25519CurveBasePoint_ne_zero hu
  rcases hcases with hEq | hNeg
  · have hm_eq : (m - 1) + 1 = m := by omega
    have h' : (m - 1) • ed25519CurveBasePoint + ed25519CurveBasePoint =
        ed25519CurveBasePoint := by
      calc
        (m - 1) • ed25519CurveBasePoint + ed25519CurveBasePoint =
            ((m - 1) + 1) • ed25519CurveBasePoint := by
          rw [add_nsmul, one_nsmul]
        _ = m • ed25519CurveBasePoint := by rw [hm_eq]
        _ = ed25519CurveBasePoint := hEq
    have hzero : (m - 1) • ed25519CurveBasePoint = 0 := by
      apply add_right_cancel (b := ed25519CurveBasePoint)
      simpa using h'
    have hdvd : ed25519Order ∣ m - 1 := by
      have h := addOrderOf_dvd_of_nsmul_eq_zero hzero
      simpa [ed25519CurveBasePoint_addOrderOf] using h
    exact Nat.not_dvd_of_pos_of_lt (by omega) (by omega) hdvd
  · have h' : m • ed25519CurveBasePoint + ed25519CurveBasePoint = 0 := by
      rw [hNeg, neg_add_cancel]
    have hzero : (m + 1) • ed25519CurveBasePoint = 0 := by
      simpa [add_nsmul, one_nsmul] using h'
    have hdvd : ed25519Order ∣ m + 1 := by
      have h := addOrderOf_dvd_of_nsmul_eq_zero hzero
      simpa [ed25519CurveBasePoint_addOrderOf] using h
    exact Nat.not_dvd_of_pos_of_lt (by omega) (by omega) hdvd



private lemma ed25519U_neg_curve (P : Ed25519CurvePoint) :
    ed25519U (-P).1 = ed25519U P.1 := by
  unfold ed25519U
  rw [Ed25519CurvePoint.neg_val]
  simp [ed25519Neg, EdPoint.neg]

private lemma ed25519CurveBasePoint_neg_mem :
    -ed25519CurveBasePoint ∈ AddSubgroup.zmultiples ed25519CurveBasePoint :=
  AddSubgroup.neg_mem (AddSubgroup.zmultiples ed25519CurveBasePoint)
    ed25519CurveBasePoint_mem_self

private lemma ed25519CurveBasePoint_neg_ne_zero :
    -ed25519CurveBasePoint ≠ 0 := by
  exact neg_ne_zero.mpr ed25519CurveBasePoint_ne_zero

theorem ed25519SubgroupToMontgomery_neg (P : Ed25519CurvePoint)
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint) (hP0 : P ≠ 0) :
    ed25519SubgroupToMontgomery (-P)
        (AddSubgroup.neg_mem (AddSubgroup.zmultiples ed25519CurveBasePoint) hPmem)
        (by simpa using neg_ne_zero.mpr hP0) =
      - ed25519SubgroupToMontgomery P hPmem hP0 := by
  unfold ed25519SubgroupToMontgomery
  exact ed25519ToMontgomeryPoint_neg P
    (ed25519_y_ne_one_of_ne_zero hP0)
    (ed25519_x_ne_zero_of_mem_odd hPmem hP0)
    (ed25519_y_ne_one_of_ne_zero (by simpa using neg_ne_zero.mpr hP0))
    (ed25519_x_ne_zero_of_mem_odd
      (AddSubgroup.neg_mem (AddSubgroup.zmultiples ed25519CurveBasePoint) hPmem)
      (by simpa using neg_ne_zero.mpr hP0))

theorem ed25519SubgroupToMontgomery_xCoord_sub
    (P Q : Ed25519CurvePoint)
    (hPmem : P ∈ AddSubgroup.zmultiples ed25519CurveBasePoint)
    (hQmem : Q ∈ AddSubgroup.zmultiples ed25519CurveBasePoint)
    (hP0 : P ≠ 0) (hQ0 : Q ≠ 0) (hPsub : P - Q ≠ 0)
    (hx : ed25519U P.1 ≠ ed25519U Q.1) :
    MontgomeryCurve.Point.xCoord?
        (ed25519SubgroupToMontgomery P hPmem hP0 -
          ed25519SubgroupToMontgomery Q hQmem hQ0)
      = some (ed25519U (P - Q).1) := by
  have hNmem : -Q ∈ AddSubgroup.zmultiples ed25519CurveBasePoint :=
    AddSubgroup.neg_mem (AddSubgroup.zmultiples ed25519CurveBasePoint) hQmem
  have hN0 : -Q ≠ 0 := by simpa using neg_ne_zero.mpr hQ0
  have hsum : P + (-Q) ≠ 0 := by
    simpa [sub_eq_add_neg] using hPsub
  have hxN : ed25519U P.1 ≠ ed25519U (-Q).1 := by
    rw [ed25519U_neg_curve]
    exact hx
  have hadd := ed25519SubgroupToMontgomery_xCoord_add P (-Q)
    hPmem hNmem hP0 hN0 hsum hxN
  have hneg := ed25519SubgroupToMontgomery_neg Q hQmem hQ0
  rw [hneg] at hadd
  simpa [sub_eq_add_neg] using hadd



private lemma ed25519U_nsmul_ne_zero {m : Nat}
    (hm1 : 1 ≤ m) (hmL : m < ed25519Order) :
    ed25519U (m • ed25519CurveBasePoint).1 ≠ 0 :=
  ed25519U_ne_zero_of_mem_odd (ed25519CurveBasePoint_mem_zmultiples_iff m)
    (ed25519CurveBasePoint_nsmul_ne_zero hm1 hmL)

set_option maxHeartbeats 0 in
theorem xCoord_nsmul_base (m : Nat)
    (hm1 : 1 ≤ m) (hmL : m < ed25519Order) :
    MontgomeryCurve.Point.xCoord? (m • ed25519BaseMontgomeryPoint) =
      some (ed25519U (m • ed25519CurveBasePoint).1) := by
  have hM_x : MontgomeryCurve.Point.xCoord? ed25519BaseMontgomeryPoint =
      some (ed25519U ed25519CurveBasePoint.1) := by
    unfold ed25519BaseMontgomeryPoint
    exact ed25519SubgroupToMontgomery_xCoord ed25519CurveBasePoint
      ed25519CurveBasePoint_mem_self ed25519CurveBasePoint_ne_zero
  have hmain : ∀ m, 1 ≤ m → m < ed25519Order →
      MontgomeryCurve.Point.xCoord? (m • ed25519BaseMontgomeryPoint) =
        some (ed25519U (m • ed25519CurveBasePoint).1) := by
    intro m
    induction m using Nat.strong_induction_on with
    | ind m ih =>
      intro hm1 hmL
      match m with
      | 0 => omega
      | 1 =>
        simpa [one_nsmul] using hM_x
      | 2 =>
        simpa [two_nsmul] using ed25519BaseMontgomeryPoint_double_xCoord
      | k + 3 =>
        let A : Ed25519CurvePoint := (k + 2) • ed25519CurveBasePoint
        have hAmem : A ∈ AddSubgroup.zmultiples ed25519CurveBasePoint := by
          dsimp only [A]
          exact ed25519CurveBasePoint_mem_zmultiples_iff (k + 2)
        have hA0 : A ≠ 0 := by
          dsimp only [A]
          exact ed25519CurveBasePoint_nsmul_ne_zero (by omega) (by omega)
        have hP_ind := ih (k + 2) (by omega) (by omega) (by omega)
        have hD_ind := ih (k + 1) (by omega) (by omega) (by omega)
        have hx : ed25519U ((k + 2) • ed25519CurveBasePoint).1 ≠
            ed25519U ed25519CurveBasePoint.1 :=
          ed25519U_nsmul_ne_base (m := k + 2) (by omega) (by omega)
        have hxd : ed25519U ((k + 1) • ed25519CurveBasePoint).1 ≠ 0 :=
          ed25519U_nsmul_ne_zero (m := k + 1) (by omega) (by omega)
        have hsub_actual : ((k + 2) • ed25519BaseMontgomeryPoint) -
            ed25519BaseMontgomeryPoint =
            (k + 1) • ed25519BaseMontgomeryPoint := by
          have h1 : (k + 2) • ed25519BaseMontgomeryPoint =
              (k + 1) • ed25519BaseMontgomeryPoint + ed25519BaseMontgomeryPoint := by
            have h := nsmul_succ_eq_add (k + 1) ed25519BaseMontgomeryPoint
            rw [show (k + 1) + 1 = k + 2 by omega] at h
            exact h
          rw [h1]
          abel
        have hsub_x : MontgomeryCurve.Point.xCoord?
            (((k + 2) • ed25519BaseMontgomeryPoint) - ed25519BaseMontgomeryPoint) =
            some (ed25519U ((k + 1) • ed25519CurveBasePoint).1) := by
          rw [hsub_actual]
          exact hD_ind
        have hActual := montgomery_add_xCoord_of_xCoord_sub
          (P := (k + 2) • ed25519BaseMontgomeryPoint)
          (Q := ed25519BaseMontgomeryPoint)
          (x1 := ed25519U ((k + 2) • ed25519CurveBasePoint).1)
          (x2 := ed25519U ed25519CurveBasePoint.1)
          (xd := ed25519U ((k + 1) • ed25519CurveBasePoint).1)
          hP_ind hM_x hx hsub_x hxd
        let Pimg := ed25519SubgroupToMontgomery A hAmem hA0
        let Qimg := ed25519SubgroupToMontgomery ed25519CurveBasePoint
          ed25519CurveBasePoint_mem_self ed25519CurveBasePoint_ne_zero
        have hPimg_x : MontgomeryCurve.Point.xCoord? Pimg =
            some (ed25519U ((k + 2) • ed25519CurveBasePoint).1) := by
          dsimp only [Pimg, A]
          exact ed25519SubgroupToMontgomery_xCoord _ _ _
        have hQimg_x : MontgomeryCurve.Point.xCoord? Qimg =
            some (ed25519U ed25519CurveBasePoint.1) := by
          dsimp only [Qimg]
          exact ed25519SubgroupToMontgomery_xCoord _ _ _
        have hA_add_B : A + ed25519CurveBasePoint =
            (k + 3) • ed25519CurveBasePoint := by
          dsimp only [A]
          have h := nsmul_succ_eq_add (k + 2) ed25519CurveBasePoint
          rw [show (k + 2) + 1 = k + 3 by omega] at h
          exact h.symm
        have hA_sub_B : A - ed25519CurveBasePoint =
            (k + 1) • ed25519CurveBasePoint := by
          dsimp only [A]
          have h := nsmul_succ_eq_add (k + 1) ed25519CurveBasePoint
          rw [show (k + 1) + 1 = k + 2 by omega] at h
          rw [h]
          abel
        have hAsubB_ne0 : A - ed25519CurveBasePoint ≠ 0 := by
          rw [hA_sub_B]
          exact ed25519CurveBasePoint_nsmul_ne_zero (by omega) (by omega)
        have hAaddB_ne0 : A + ed25519CurveBasePoint ≠ 0 := by
          rw [hA_add_B]
          exact ed25519CurveBasePoint_nsmul_ne_zero (by omega) (by omega)
        have hImgSub := ed25519SubgroupToMontgomery_xCoord_sub A
          ed25519CurveBasePoint hAmem ed25519CurveBasePoint_mem_self
          hA0 ed25519CurveBasePoint_ne_zero hAsubB_ne0 hx
        have hImgSub_x : MontgomeryCurve.Point.xCoord?
            (Pimg - Qimg) = some (ed25519U ((k + 1) • ed25519CurveBasePoint).1) := by
          simpa [Pimg, Qimg, hA_sub_B] using hImgSub
        have hImage := montgomery_add_xCoord_of_xCoord_sub
          (P := Pimg) (Q := Qimg)
          (x1 := ed25519U ((k + 2) • ed25519CurveBasePoint).1)
          (x2 := ed25519U ed25519CurveBasePoint.1)
          (xd := ed25519U ((k + 1) • ed25519CurveBasePoint).1)
          hPimg_x hQimg_x hx hImgSub_x hxd
        have hImgAdd := ed25519SubgroupToMontgomery_xCoord_add A
          ed25519CurveBasePoint hAmem ed25519CurveBasePoint_mem_self
          hA0 ed25519CurveBasePoint_ne_zero hAaddB_ne0 hx
        have hImgAdd' : MontgomeryCurve.Point.xCoord? (Pimg + Qimg) =
            some (ed25519U ((k + 3) • ed25519CurveBasePoint).1) := by
          simpa [Pimg, Qimg, hA_add_B] using hImgAdd
        let rhs := (ed25519U ((k + 2) • ed25519CurveBasePoint).1 *
            ed25519U ed25519CurveBasePoint.1 - 1) ^ 2 /
          (ed25519U ((k + 1) • ed25519CurveBasePoint).1 *
            (ed25519U ((k + 2) • ed25519CurveBasePoint).1 -
              ed25519U ed25519CurveBasePoint.1) ^ 2)
        have hImage_rhs : MontgomeryCurve.Point.xCoord? (Pimg + Qimg) =
            some rhs := by simpa [rhs] using hImage
        have hActual_rhs : MontgomeryCurve.Point.xCoord?
            (((k + 2) • ed25519BaseMontgomeryPoint) +
              ed25519BaseMontgomeryPoint) = some rhs := by
          simpa [rhs] using hActual
        have hrhs_eq : rhs = ed25519U ((k + 3) • ed25519CurveBasePoint).1 := by
          have hsome : some rhs = some (ed25519U ((k + 3) • ed25519CurveBasePoint).1) :=
            hImage_rhs.symm.trans hImgAdd'
          exact Option.some.inj hsome
        have hActual' : MontgomeryCurve.Point.xCoord?
            (((k + 2) • ed25519BaseMontgomeryPoint) +
              ed25519BaseMontgomeryPoint) =
            some (ed25519U ((k + 3) • ed25519CurveBasePoint).1) := by
          simpa [hrhs_eq] using hActual_rhs
        have hsum_M : (k + 3) • ed25519BaseMontgomeryPoint =
            (k + 2) • ed25519BaseMontgomeryPoint + ed25519BaseMontgomeryPoint := by
          have h := nsmul_succ_eq_add (k + 2) ed25519BaseMontgomeryPoint
          rw [show (k + 2) + 1 = k + 3 by omega] at h
          exact h
        rw [hsum_M]
        exact hActual'
  exact hmain m hm1 hmL



set_option maxHeartbeats 0 in
theorem ed25519BaseMontgomeryPoint_exact_order :
    addOrderOf ed25519BaseMontgomeryPoint = ed25519Order := by
  have hM_x : MontgomeryCurve.Point.xCoord? ed25519BaseMontgomeryPoint =
      some (ed25519U ed25519CurveBasePoint.1) := by
    unfold ed25519BaseMontgomeryPoint
    exact ed25519SubgroupToMontgomery_xCoord ed25519CurveBasePoint
      ed25519CurveBasePoint_mem_self ed25519CurveBasePoint_ne_zero
  have hM0 : ed25519BaseMontgomeryPoint ≠ 0 := by
    intro h
    rw [h, MontgomeryCurve.Point.xCoord?_zero] at hM_x
    simp at hM_x
  have hL3 : 3 ≤ ed25519Order := by norm_num [ed25519Order]
  have hBpred : (ed25519Order - 1) • ed25519CurveBasePoint =
      -ed25519CurveBasePoint := by
    have h := nsmul_succ_eq_add (ed25519Order - 1) ed25519CurveBasePoint
    rw [show (ed25519Order - 1) + 1 = ed25519Order by omega] at h
    rw [ed25519CurveBasePoint_nsmul_order] at h
    exact eq_neg_of_add_eq_zero_left h.symm
  have hP := xCoord_nsmul_base (ed25519Order - 1) (by omega) (by omega)
  have hxeq : MontgomeryCurve.Point.xCoord?
      ((ed25519Order - 1) • ed25519BaseMontgomeryPoint) =
      MontgomeryCurve.Point.xCoord? ed25519BaseMontgomeryPoint := by
    calc
      MontgomeryCurve.Point.xCoord?
          ((ed25519Order - 1) • ed25519BaseMontgomeryPoint) =
          some (ed25519U ((ed25519Order - 1) • ed25519CurveBasePoint).1) := hP
      _ = some (ed25519U (-ed25519CurveBasePoint).1) := by rw [hBpred]
      _ = some (ed25519U ed25519CurveBasePoint.1) := by
        rw [ed25519U_neg_curve]
      _ = MontgomeryCurve.Point.xCoord? ed25519BaseMontgomeryPoint := hM_x.symm
  have hLM : ed25519Order • ed25519BaseMontgomeryPoint = 0 := by
    by_cases hNe : (ed25519Order - 1) • ed25519BaseMontgomeryPoint =
        ed25519BaseMontgomeryPoint
    · exfalso
      have hzero : (ed25519Order - 2) • ed25519BaseMontgomeryPoint = 0 := by
        have h := nsmul_succ_eq_add (ed25519Order - 2) ed25519BaseMontgomeryPoint
        rw [show (ed25519Order - 2) + 1 = ed25519Order - 1 by omega] at h
        rw [h] at hNe
        have h' : (ed25519Order - 2) • ed25519BaseMontgomeryPoint +
            ed25519BaseMontgomeryPoint =
            (0 : MontgomeryCurve.Point curve25519A) + ed25519BaseMontgomeryPoint := by
          simpa using hNe
        exact add_right_cancel h'
      have hP2 := xCoord_nsmul_base (ed25519Order - 2) (by omega) (by omega)
      rw [hzero, MontgomeryCurve.Point.xCoord?_zero] at hP2
      simp at hP2
    · have hsum : (ed25519Order - 1) • ed25519BaseMontgomeryPoint +
          ed25519BaseMontgomeryPoint = 0 :=
        add_eq_zero_of_xCoord_eq_of_ne hxeq hNe
      have h := nsmul_succ_eq_add (ed25519Order - 1) ed25519BaseMontgomeryPoint
      rw [show (ed25519Order - 1) + 1 = ed25519Order by omega] at h
      rw [h, hsum]
  have hdvd : addOrderOf ed25519BaseMontgomeryPoint ∣ ed25519Order :=
    (addOrderOf_dvd_iff_nsmul_eq_zero).mpr hLM
  have horder_ne1 : addOrderOf ed25519BaseMontgomeryPoint ≠ 1 := by
    intro h
    exact hM0 (AddMonoid.addOrderOf_eq_one_iff.mp h)
  rcases (Nat.dvd_prime ed25519Order_prime).mp hdvd with h | h
  · exact absurd h horder_ne1
  · exact h

theorem ed25519BaseMontgomeryPoint_odd :
    Odd (addOrderOf ed25519BaseMontgomeryPoint) := by
  rw [ed25519BaseMontgomeryPoint_exact_order]
  exact ed25519Order_odd



private lemma exists_nat_lt_order_of_mem_zmultiples
    {G : Type*} [AddGroup G] {P Q : G}
    (hQ : Q ∈ AddSubgroup.zmultiples P) (hord : addOrderOf P = ed25519Order)
    (hL0 : 0 < ed25519Order) :
    ∃ k : Nat, k < ed25519Order ∧ k • P = Q := by
  rcases AddSubgroup.mem_zmultiples_iff.mp hQ with ⟨z, rfl⟩
  let r : ℤ := z % (ed25519Order : ℤ)
  have hLne : (ed25519Order : ℤ) ≠ 0 := by exact_mod_cast (ne_of_gt hL0)
  have hr_nonneg : 0 ≤ r := by
    dsimp only [r]
    exact Int.emod_nonneg z hLne
  have hr_lt : r < (ed25519Order : ℤ) := by
    dsimp only [r]
    exact Int.emod_lt_of_pos z (by exact_mod_cast hL0)
  let k : Nat := r.toNat
  have hk_cast : (k : ℤ) = r := by
    dsimp only [k]
    exact Int.toNat_of_nonneg hr_nonneg
  have hk_lt : k < ed25519Order := by
    dsimp only [k]
    exact (Int.toNat_lt hr_nonneg).mpr hr_lt
  refine ⟨k, hk_lt, ?_⟩
  have hmod := mod_addOrderOf_zsmul P z
  have hmod' : r • P = z • P := by
    dsimp only [r]
    simpa [hord] using hmod
  calc
    k • P = (k : ℤ) • P := (natCast_zsmul P k).symm
    _ = r • P := by rw [hk_cast]
    _ = z • P := hmod'



theorem xCoord_sq_ne_one_of_mem_zmultiples_base
    {Q : MontgomeryCurve.Point curve25519A}
    (hQmem : Q ∈ AddSubgroup.zmultiples ed25519BaseMontgomeryPoint)
    (hQ0 : Q ≠ 0) :
    ∀ x, MontgomeryCurve.Point.xCoord? Q = some x → x ^ 2 ≠ 1 := by
  intro x hx
  rcases exists_nat_lt_order_of_mem_zmultiples hQmem
      ed25519BaseMontgomeryPoint_exact_order ed25519Order_pos with
    ⟨k, hkL, hkQ⟩
  have hk0 : k ≠ 0 := by
    intro hk0
    apply hQ0
    rw [← hkQ, hk0, zero_nsmul]
  have hk1 : 1 ≤ k := by omega
  have hkx := xCoord_nsmul_base k hk1 hkL
  have hxeq : x = ed25519U (k • ed25519CurveBasePoint).1 := by
    rw [← hkQ] at hx
    have h := hx.symm.trans hkx
    exact Option.some.inj h
  have hkB0 : k • ed25519CurveBasePoint ≠ 0 :=
    ed25519CurveBasePoint_nsmul_ne_zero hk1 hkL
  have hkBmem : k • ed25519CurveBasePoint ∈
      AddSubgroup.zmultiples ed25519CurveBasePoint :=
    ed25519CurveBasePoint_mem_zmultiples_iff k
  have hu1 : ed25519U (k • ed25519CurveBasePoint).1 ≠ 1 :=
    ed25519U_ne_one_of_mem_odd hkBmem hkB0
  have huneg : ed25519U (k • ed25519CurveBasePoint).1 ≠ -1 :=
    ed25519U_ne_neg_one_of_mem_odd hkB0
  intro hx2
  rw [hxeq] at hx2
  rcases (sq_eq_one_iff.mp hx2) with h | h
  · exact hu1 h
  · exact huneg h



theorem ed25519BaseMontgomeryPoint_ne_zero : ed25519BaseMontgomeryPoint ≠ 0 := by
  have hx := ed25519BaseMontgomeryPoint_xCoord
  intro h
  rw [h, MontgomeryCurve.Point.xCoord?_zero] at hx
  simp at hx

theorem ed25519BaseMontgomeryPoint_xCoord_baseU :
    MontgomeryCurve.Point.xCoord? ed25519BaseMontgomeryPoint = some curve25519BaseU := by
  simpa [curve25519BaseU] using ed25519BaseMontgomeryPoint_xCoord

theorem StepGoodNZ_of_mem_zmultiples_base
    {Q R : MontgomeryCurve.Point curve25519A}
    (hQ : Q ∈ AddSubgroup.zmultiples ed25519BaseMontgomeryPoint)
    (hR : R ∈ AddSubgroup.zmultiples ed25519BaseMontgomeryPoint)
    (hQneR : Q ≠ R) :
    StepGoodNZ Q R := by
  apply StepGoodNZ_of_odd_order ed25519BaseMontgomeryPoint_odd hQ hR hQneR
  intro hsum x hx
  have hQ0 : Q ≠ 0 := by
    intro hQ0
    apply hQneR
    rw [hQ0, zero_add] at hsum
    exact hQ0.trans hsum.symm
  exact xCoord_sq_ne_one_of_mem_zmultiples_base hQ hQ0 x hx

theorem x25519Base_prefix_StepGoodNZ (m j : Nat) :
    StepGoodNZ ((m / 2 ^ j) • ed25519BaseMontgomeryPoint)
      (((m / 2 ^ j) + 1) • ed25519BaseMontgomeryPoint) := by
  apply StepGoodNZ_of_mem_zmultiples_base
  · exact AddSubgroup.mem_zmultiples_iff.mpr ⟨m / 2 ^ j, rfl⟩
  · exact AddSubgroup.mem_zmultiples_iff.mpr ⟨m / 2 ^ j + 1, rfl⟩
  · intro hQR
    have hRQ : ((m / 2 ^ j + 1) • ed25519BaseMontgomeryPoint) -
        ((m / 2 ^ j) • ed25519BaseMontgomeryPoint) =
        ed25519BaseMontgomeryPoint := by
      rw [succ_nsmul, add_sub_cancel_left]
    have hM0 : ed25519BaseMontgomeryPoint = 0 := by
      rw [← hRQ, hQR, sub_self]
    exact ed25519BaseMontgomeryPoint_ne_zero hM0

theorem x25519Core_eq_xCoord_base (n : Nat) :
    (clampScalar n • ed25519BaseMontgomeryPoint = 0 ∧
        x25519Core (clampScalar n) curve25519BaseU = 0) ∨
      ∃ x, MontgomeryCurve.Point.xCoord?
          (clampScalar n • ed25519BaseMontgomeryPoint) = some x ∧
        x25519Core (clampScalar n) curve25519BaseU = x := by
  have hu : curve25519BaseU ≠ 0 := by decide
  exact x25519Core_eq_xCoord_of_goodNZ n curve25519BaseU hu
    ed25519BaseMontgomeryPoint_xCoord_baseU
    (fun j _ _ => x25519Base_prefix_StepGoodNZ (clampScalar n) j)

/-- The concrete 255-bit ladder loop for the standard X25519 base point,
with no equal-x or odd-order side conditions: every prefix is `StepGoodNZ`
by `x25519Base_prefix_StepGoodNZ`. -/
theorem ladderLoop_correctNZ_base (k : Nat) (hk : k < 2 ^ 255)
    (hb : k.testBit 254 = true) :
    LadderState.repNZ
      (ladderLoop curve25519A24 curve25519BaseU k 255 (ladderInit curve25519BaseU))
      (k • ed25519BaseMontgomeryPoint) ((k + 1) • ed25519BaseMontgomeryPoint) := by
  have hu : curve25519BaseU ≠ 0 := by decide
  exact ladderLoop_correctNZ (A := curve25519A) (a24 := curve25519A24)
    (x1 := curve25519BaseU) (P := ed25519BaseMontgomeryPoint)
    curve25519Field_two_ne_zero curve25519A24_mul_four hu
    ed25519BaseMontgomeryPoint_xCoord_baseU k hk hb
    (fun j _ _ => x25519Base_prefix_StepGoodNZ k j)


/-! ## General odd-order points and twist ladder step semantics

This section extends the odd-order reduction to arbitrary odd-order points and
records the first part of the twist ladder semantics.

For an arbitrary odd-order point, every nonzero multiple of an odd-order point
avoids `x² = 1` (`xCoord_sq_ne_one_of_mem_zmultiples_of_odd`).  This removes the
equal-x hypothesis from the general odd-order step, loop and core theorems
(`StepGoodNZ_of_odd_order_strong`, `ladderLoop_correctNZ_of_odd_order_strong`,
`x25519Core_eq_xCoord_of_odd_order_strong`).  Odd-order 2-torsion is still
automatically excluded; the even-order 2-torsion branches remain outside this
section.

For the quadratic twist, the `u`-coordinate is `X / d`
(`curve25519TwistU?_some`), and both the doubling (`curve25519Twist_double_uCoord`)
and differential-addition (`curve25519Twist_add_uCoord_of_sub_uCoord`) formulas
are those of the standard Montgomery Kummer line.  The non-degenerate projective
step semantics for twist points is `curve25519Twist_ladderStep_projX`.  The
point-at-infinity and equal-x edge cases, the twist `StepGoodNZ` analogue, and
the twist 255-step loop invariant are proved in the next section; the final
sections remove the nonzero 2-torsion and equal-x prefix conditions.
-/


lemma montgomery_add_self_eq_zero_of_xCoord_eq_zero
    {K : Type*} [Field K] [DecidableEq K] {A : K}
    {P : MontgomeryCurve.Point A}
    (hP : MontgomeryCurve.Point.xCoord? P = some 0) : P + P = 0 := by
  cases P with
  | zero => simp [MontgomeryCurve.Point.xCoord?] at hP
  | some x y h =>
    simp only [MontgomeryCurve.Point.xCoord?_some, Option.some.injEq] at hP
    have hEq : y ^ 2 = x ^ 3 + A * x ^ 2 + x :=
      (MontgomeryCurve.equation_iff A x y).mp h.left
    have hy2 : y ^ 2 = 0 := by simpa [hP] using hEq
    have hy0 : y = 0 := sq_eq_zero_iff.mp hy2
    have hyneg : y = (MontgomeryCurve.weierstrass A).toAffine.negY x y := by
      simp [MontgomeryCurve.weierstrass, WeierstrassCurve.Affine.negY, hP, hy0]
    exact WeierstrassCurve.Affine.Point.add_self_of_Y_eq hyneg



private lemma montgomery_four_nsmul_eq_zero_of_xCoord_eq_some_of_sq_eq_one
    {K : Type*} [Field K] [DecidableEq K] {A : K}
    {P : MontgomeryCurve.Point A} {x : K}
    (hP : MontgomeryCurve.Point.xCoord? P = some x) (hx : x ^ 2 = 1) :
    4 • P = 0 := by
  cases P with
  | zero => simp [MontgomeryCurve.Point.xCoord?] at hP
  | some x0 y h =>
    simp only [MontgomeryCurve.Point.xCoord?_some, Option.some.injEq] at hP
    subst x0
    by_cases h2t : (WeierstrassCurve.Affine.Point.some x y h +
        WeierstrassCurve.Affine.Point.some x y h : MontgomeryCurve.Point A) = 0
    · have h2 : (2 : ℕ) • (WeierstrassCurve.Affine.Point.some x y h :
          MontgomeryCurve.Point A) = 0 := by
        simpa [two_nsmul] using h2t
      rw [show (4 : ℕ) = 2 + 2 by norm_num, add_nsmul, h2, zero_add]
    · have hy : y ≠ (MontgomeryCurve.weierstrass A).toAffine.negY x y := by
        intro hy
        exact h2t (WeierstrassCurve.Affine.Point.add_self_of_Y_eq hy)
      have hdouble := MontgomeryCurve.double_xCoord (A := A) h hy
      have hstep : MontgomeryCurve.Point.xCoord?
          (WeierstrassCurve.Affine.Point.some x y h +
            WeierstrassCurve.Affine.Point.some x y h) = some 0 := by
        rw [hdouble]
        simp [hx]
      have h24 : (WeierstrassCurve.Affine.Point.some x y h +
            WeierstrassCurve.Affine.Point.some x y h) +
          (WeierstrassCurve.Affine.Point.some x y h +
            WeierstrassCurve.Affine.Point.some x y h) = 0 :=
        montgomery_add_self_eq_zero_of_xCoord_eq_zero hstep
      have h4eq : (4 : ℕ) • (WeierstrassCurve.Affine.Point.some x y h :
          MontgomeryCurve.Point A) =
          (WeierstrassCurve.Affine.Point.some x y h +
            WeierstrassCurve.Affine.Point.some x y h) +
          (WeierstrassCurve.Affine.Point.some x y h +
            WeierstrassCurve.Affine.Point.some x y h) := by
        rw [show (4 : ℕ) = 2 + 2 by norm_num, add_nsmul]
        simp only [two_nsmul]
      rw [h4eq]
      exact h24



theorem xCoord_sq_ne_one_of_mem_zmultiples_of_odd
    {K : Type*} [Field K] [DecidableEq K] {A : K}
    {P Q : MontgomeryCurve.Point A}
    (hodd : Odd (addOrderOf P))
    (hQ : Q ∈ AddSubgroup.zmultiples P) (hQ0 : Q ≠ 0) :
    ∀ x, MontgomeryCurve.Point.xCoord? Q = some x → x ^ 2 ≠ 1 := by
  intro x hx hx2
  have h4 := montgomery_four_nsmul_eq_zero_of_xCoord_eq_some_of_sq_eq_one hx hx2
  exact hQ0 (eq_zero_of_four_nsmul_eq_zero_of_mem_zmultiples_of_odd hodd hQ h4)

theorem StepGoodNZ_of_odd_order_strong {K : Type*} [Field K] [DecidableEq K] {A : K}
    {P Q R : MontgomeryCurve.Point A}
    (hodd : Odd (addOrderOf P))
    (hQ : Q ∈ AddSubgroup.zmultiples P)
    (hR : R ∈ AddSubgroup.zmultiples P)
    (hQneR : Q ≠ R) :
    StepGoodNZ Q R := by
  apply StepGoodNZ_of_odd_order hodd hQ hR hQneR
  intro _ x hx
  have hQ0 : Q ≠ 0 := by
    intro hQ0
    rw [hQ0, MontgomeryCurve.Point.xCoord?_zero] at hx
    simp at hx
  exact xCoord_sq_ne_one_of_mem_zmultiples_of_odd hodd hQ hQ0 x hx

theorem ladderLoop_correctNZ_of_odd_order_strong
    {K : Type*} [Field K] [DecidableEq K] {A a24 x1 : K}
    (h2 : (2 : K) ≠ 0) (hA : 4 * a24 = A - 2) (hx1 : x1 ≠ 0)
    {P : MontgomeryCurve.Point A} (hP : MontgomeryCurve.Point.xCoord? P = some x1)
    (hodd : Odd (addOrderOf P))
    (k : Nat) (hk : k < 2 ^ 255) (hb : k.testBit 254 = true) :
    LadderState.repNZ (ladderLoop a24 x1 k 255 (ladderInit x1))
      (k • P) ((k + 1) • P) := by
  apply ladderLoop_correctNZ_of_odd_order h2 hA hx1 hP hodd k hk hb
  intro j _ _ _ x hx
  have hQmem : ((k / 2 ^ j) • P) ∈ AddSubgroup.zmultiples P :=
    AddSubgroup.mem_zmultiples_iff.mpr ⟨k / 2 ^ j, rfl⟩
  have hQ0 : (k / 2 ^ j) • P ≠ 0 := by
    intro hQ0
    rw [hQ0, MontgomeryCurve.Point.xCoord?_zero] at hx
    simp at hx
  exact xCoord_sq_ne_one_of_mem_zmultiples_of_odd hodd hQmem hQ0 x hx

theorem x25519Core_eq_xCoord_of_odd_order_strong
    (n : Nat) (u : Curve25519Field) (hu : u ≠ 0)
    {P : MontgomeryCurve.Point curve25519A}
    (hP : MontgomeryCurve.Point.xCoord? P = some u)
    (hodd : Odd (addOrderOf P)) :
    (clampScalar n • P = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
      ∃ x, MontgomeryCurve.Point.xCoord?
          (clampScalar n • P) = some x ∧ x25519Core (clampScalar n) u = x := by
  apply x25519Core_eq_xCoord_of_odd_order n u hu hP hodd
  intro j _ _ _ x hx
  have hQmem : ((clampScalar n / 2 ^ j) • P) ∈ AddSubgroup.zmultiples P :=
    AddSubgroup.mem_zmultiples_iff.mpr ⟨clampScalar n / 2 ^ j, rfl⟩
  have hQ0 : (clampScalar n / 2 ^ j) • P ≠ 0 := by
    intro hQ0
    rw [hQ0, MontgomeryCurve.Point.xCoord?_zero] at hx
    simp at hx
  exact xCoord_sq_ne_one_of_mem_zmultiples_of_odd hodd hQmem hQ0 x hx



private lemma doubling_identity_B {K : Type*} [Field K] {A B x y : K}
    (h2 : (2 : K) ≠ 0)
    (h : y ^ 2 = x ^ 3 + A * x ^ 2 + B * x) (hy : y ≠ 0) :
    (3 * x ^ 2 + 2 * A * x + B) ^ 2 / (4 * y ^ 2) - A - 2 * x =
      (x ^ 2 - B) ^ 2 / (4 * x * (x ^ 2 + A * x + B)) := by
  have hEq : y ^ 2 = x * (x ^ 2 + A * x + B) := by linear_combination h
  have h4 : (4 : K) ≠ 0 := by
    have : (4 : K) = 2 * 2 := by norm_num
    rw [this]
    exact mul_ne_zero h2 h2
  have hEq4 : 4 * y ^ 2 = 4 * x * (x ^ 2 + A * x + B) := by
    rw [hEq]
    ring
  rw [← hEq4]
  field_simp [hy, h4]
  ring_nf
  rw [hEq]
  ring

private lemma differential_identity_B {K : Type*} [Field K] {A B x1 y1 x2 y2 : K}
    (h1 : y1 ^ 2 = x1 ^ 3 + A * x1 ^ 2 + B * x1)
    (h2 : y2 ^ 2 = x2 ^ 3 + A * x2 ^ 2 + B * x2)
    (hx : x1 ≠ x2) :
    (((y1 - y2) / (x1 - x2)) ^ 2 - A - x1 - x2) *
    (((y1 + y2) / (x1 - x2)) ^ 2 - A - x1 - x2) =
      (x1 * x2 - B) ^ 2 / (x1 - x2) ^ 2 := by
  have hne : x1 - x2 ≠ 0 := sub_ne_zero.mpr hx
  field_simp [hne]
  ring_nf
  grind



private lemma curve25519TwistWeierstrass_equation_iff' (X Y : Curve25519Field) :
    curve25519TwistWeierstrass.toAffine.Equation X Y ↔
      Y ^ 2 = X ^ 3 + (curve25519A * curve25519TwistD) * X ^ 2 +
        curve25519TwistD ^ 2 * X := by
  rw [WeierstrassCurve.Affine.equation_iff]
  simp [curve25519TwistWeierstrass]

@[simp] theorem curve25519TwistU?_zero :
    curve25519TwistU? (0 : Curve25519TwistPoint) = none := rfl

@[simp] theorem curve25519TwistU?_some {X Y : Curve25519Field}
    {h : curve25519TwistWeierstrass.toAffine.Nonsingular X Y} :
    curve25519TwistU? (WeierstrassCurve.Affine.Point.some X Y h) =
      some (X / curve25519TwistD) := rfl

private def curve25519TwistXCoord? : Curve25519TwistPoint → Option Curve25519Field
  | .zero => none
  | .some X _ _ => some X

@[simp] private lemma curve25519TwistXCoord?_zero :
    curve25519TwistXCoord? (0 : Curve25519TwistPoint) = none := rfl

@[simp] private lemma curve25519TwistXCoord?_some {X Y : Curve25519Field}
    {h : curve25519TwistWeierstrass.toAffine.Nonsingular X Y} :
    curve25519TwistXCoord? (WeierstrassCurve.Affine.Point.some X Y h) = some X := rfl

private lemma curve25519TwistU?_eq_XCoord (T : Curve25519TwistPoint) :
    curve25519TwistU? T = (curve25519TwistXCoord? T).map
      (fun X => X / curve25519TwistD) := by
  cases T with
  | zero => rfl
  | some X Y h => rfl

private lemma curve25519TwistD_ne_zero' : curve25519TwistD ≠ 0 := by
  intro hd
  apply ed25519D_not_isSquare
  rw [curve25519TwistD] at hd
  rw [hd]
  exact ⟨0, by simp⟩

private lemma curve25519Twist_double_X
    {X Y : Curve25519Field}
    (h : curve25519TwistWeierstrass.toAffine.Nonsingular X Y)
    (hy : Y ≠ curve25519TwistWeierstrass.toAffine.negY X Y) :
    curve25519TwistXCoord?
        (WeierstrassCurve.Affine.Point.some X Y h +
          WeierstrassCurve.Affine.Point.some X Y h) =
      some ((X ^ 2 - curve25519TwistD ^ 2) ^ 2 /
        (4 * X * (X ^ 2 + (curve25519A * curve25519TwistD) * X +
          curve25519TwistD ^ 2))) := by
  rw [WeierstrassCurve.Affine.Point.add_self_of_Y_ne hy]
  simp only [curve25519TwistXCoord?_some]
  congr 1
  rw [WeierstrassCurve.Affine.addX, WeierstrassCurve.Affine.slope_of_Y_ne rfl hy]
  simp only [curve25519TwistWeierstrass, WeierstrassCurve.Affine.negY, zero_mul,
    sub_zero]
  have hy' : Y ≠ -Y := by
    simpa [curve25519TwistWeierstrass, WeierstrassCurve.Affine.negY] using hy
  have h2 : (2 : Curve25519Field) ≠ 0 := by
    have h2y : (2 : Curve25519Field) * Y ≠ 0 := by
      have hs := sub_ne_zero.mpr hy'
      convert hs using 1
      ring
    intro h2
    apply h2y
    rw [h2]
    ring
  have hy0 : Y ≠ 0 := by
    intro h0
    apply hy'
    rw [h0]
    ring
  have h4 : (4 : Curve25519Field) ≠ 0 := by
    have : (4 : Curve25519Field) = 2 * 2 := by norm_num
    rw [this]
    exact mul_ne_zero h2 h2
  have hEq : Y ^ 2 = X ^ 3 + (curve25519A * curve25519TwistD) * X ^ 2 +
      curve25519TwistD ^ 2 * X :=
    (curve25519TwistWeierstrass_equation_iff' X Y).mp h.left
  have hL : ((3 * X ^ 2 + 2 * (curve25519A * curve25519TwistD) * X +
        curve25519TwistD ^ 2) / (Y - -Y)) ^ 2 + 0 -
        (curve25519A * curve25519TwistD) - X - X =
      (3 * X ^ 2 + 2 * (curve25519A * curve25519TwistD) * X +
        curve25519TwistD ^ 2) ^ 2 / (4 * Y ^ 2) -
        (curve25519A * curve25519TwistD) - 2 * X := by
    rw [show Y - -Y = 2 * Y by ring]
    field_simp [h2, hy0, h4]
    ring
  rw [hL]
  exact doubling_identity_B (A := curve25519A * curve25519TwistD)
    (B := curve25519TwistD ^ 2) h2 hEq hy0



theorem curve25519Twist_double_uCoord_of_some
    {X Y : Curve25519Field}
    (h : curve25519TwistWeierstrass.toAffine.Nonsingular X Y)
    (hy : Y ≠ curve25519TwistWeierstrass.toAffine.negY X Y) :
    curve25519TwistU?
        (WeierstrassCurve.Affine.Point.some X Y h +
          WeierstrassCurve.Affine.Point.some X Y h) =
      some (((X / curve25519TwistD) ^ 2 - 1) ^ 2 /
        (4 * (X / curve25519TwistD) *
          ((X / curve25519TwistD) ^ 2 +
            curve25519A * (X / curve25519TwistD) + 1))) := by
  have hX := curve25519Twist_double_X h hy
  have hU := curve25519TwistU?_eq_XCoord
    (WeierstrassCurve.Affine.Point.some X Y h +
      WeierstrassCurve.Affine.Point.some X Y h)
  rw [hU, hX]
  simp only [Option.map_some]
  congr 1
  field_simp [curve25519TwistD_ne_zero']



private lemma eq_div_of_mul_eq' {K : Type*} [Field K] {X D N sq : K}
    (hsq : sq ≠ 0) (hD : D ≠ 0) (hprod : X * D = N / sq) :
    X = N / (D * sq) := by
  rw [eq_div_iff (mul_ne_zero hD hsq)]
  have hprod' := hprod
  field_simp [hsq] at hprod'
  linear_combination hprod'

private lemma curve25519Twist_X_add_of_X_ne
    {X1 Y1 X2 Y2 : Curve25519Field}
    (h1 : curve25519TwistWeierstrass.toAffine.Nonsingular X1 Y1)
    (h2 : curve25519TwistWeierstrass.toAffine.Nonsingular X2 Y2)
    (hx : X1 ≠ X2) :
    curve25519TwistXCoord?
        (WeierstrassCurve.Affine.Point.some X1 Y1 h1 +
          WeierstrassCurve.Affine.Point.some X2 Y2 h2) =
      some (((Y1 - Y2) / (X1 - X2)) ^ 2 -
        (curve25519A * curve25519TwistD) - X1 - X2) := by
  rw [WeierstrassCurve.Affine.Point.add_of_X_ne hx]
  simp only [curve25519TwistXCoord?_some]
  simp only [WeierstrassCurve.Affine.addX, WeierstrassCurve.Affine.slope_of_X_ne hx,
    curve25519TwistWeierstrass]
  ring

private lemma curve25519Twist_X_sub_of_X_ne
    {X1 Y1 X2 Y2 : Curve25519Field}
    (h1 : curve25519TwistWeierstrass.toAffine.Nonsingular X1 Y1)
    (h2 : curve25519TwistWeierstrass.toAffine.Nonsingular X2 Y2)
    (hx : X1 ≠ X2) :
    curve25519TwistXCoord?
        (WeierstrassCurve.Affine.Point.some X1 Y1 h1 -
          WeierstrassCurve.Affine.Point.some X2 Y2 h2) =
      some (((Y1 + Y2) / (X1 - X2)) ^ 2 -
        (curve25519A * curve25519TwistD) - X1 - X2) := by
  rw [sub_eq_add_neg, WeierstrassCurve.Affine.Point.neg_some]
  rw [curve25519Twist_X_add_of_X_ne h1
    ((WeierstrassCurve.Affine.nonsingular_neg
      (W' := curve25519TwistWeierstrass.toAffine) X2 Y2).mpr h2) hx]
  simp only [WeierstrassCurve.Affine.negY, curve25519TwistWeierstrass, zero_mul,
    sub_zero]
  ring

private lemma curve25519Twist_add_X_of_sub_X
    {X1 Y1 X2 Y2 : Curve25519Field}
    (h1 : curve25519TwistWeierstrass.toAffine.Nonsingular X1 Y1)
    (h2 : curve25519TwistWeierstrass.toAffine.Nonsingular X2 Y2)
    (hx : X1 ≠ X2)
    (hd : ((Y1 + Y2) / (X1 - X2)) ^ 2 -
      (curve25519A * curve25519TwistD) - X1 - X2 ≠ 0) :
    curve25519TwistXCoord?
        (WeierstrassCurve.Affine.Point.some X1 Y1 h1 +
          WeierstrassCurve.Affine.Point.some X2 Y2 h2) =
      some ((X1 * X2 - curve25519TwistD ^ 2) ^ 2 /
        ((((Y1 + Y2) / (X1 - X2)) ^ 2 -
          (curve25519A * curve25519TwistD) - X1 - X2) * (X1 - X2) ^ 2)) := by
  rw [curve25519Twist_X_add_of_X_ne h1 h2 hx]
  congr 1
  have hEq1 : Y1 ^ 2 = X1 ^ 3 + (curve25519A * curve25519TwistD) * X1 ^ 2 +
      curve25519TwistD ^ 2 * X1 :=
    (curve25519TwistWeierstrass_equation_iff' X1 Y1).mp h1.left
  have hEq2 : Y2 ^ 2 = X2 ^ 3 + (curve25519A * curve25519TwistD) * X2 ^ 2 +
      curve25519TwistD ^ 2 * X2 :=
    (curve25519TwistWeierstrass_equation_iff' X2 Y2).mp h2.left
  have hne : X1 - X2 ≠ 0 := sub_ne_zero.mpr hx
  exact eq_div_of_mul_eq' (pow_ne_zero 2 hne) hd
    (differential_identity_B hEq1 hEq2 hx)



theorem curve25519Twist_add_uCoord_of_sub_uCoord
    {P Q : Curve25519TwistPoint} {uP uQ uD : Curve25519Field}
    (hP : curve25519TwistU? P = some uP)
    (hQ : curve25519TwistU? Q = some uQ)
    (hu : uP ≠ uQ)
    (hD : curve25519TwistU? (P - Q) = some uD) (huD : uD ≠ 0) :
    curve25519TwistU? (P + Q) =
      some ((uP * uQ - 1) ^ 2 / (uD * (uP - uQ) ^ 2)) := by
  cases P with
  | zero => simp [curve25519TwistU?] at hP
  | some X1 Y1 h1 =>
    cases Q with
    | zero => simp [curve25519TwistU?] at hQ
    | some X2 Y2 h2 =>
      simp only [curve25519TwistU?, Option.some.injEq] at hP hQ
      have hX1 : X1 = uP * curve25519TwistD :=
        (div_eq_iff curve25519TwistD_ne_zero').mp hP
      have hX2 : X2 = uQ * curve25519TwistD :=
        (div_eq_iff curve25519TwistD_ne_zero').mp hQ
      have hx : X1 ≠ X2 := by
        intro hX
        apply hu
        have h : uP * curve25519TwistD = uQ * curve25519TwistD := by
          rw [← hX1, ← hX2, hX]
        exact mul_right_cancel₀ curve25519TwistD_ne_zero' h
      let hd : Curve25519Field := ((Y1 + Y2) / (X1 - X2)) ^ 2 -
        (curve25519A * curve25519TwistD) - X1 - X2
      have hsubX := curve25519Twist_X_sub_of_X_ne h1 h2 hx
      have hsubU : curve25519TwistU?
          (WeierstrassCurve.Affine.Point.some X1 Y1 h1 -
            WeierstrassCurve.Affine.Point.some X2 Y2 h2) =
          some (hd / curve25519TwistD) := by
        rw [curve25519TwistU?_eq_XCoord, hsubX]
        simp only [Option.map_some]
        rfl
      have hhd : hd = uD * curve25519TwistD := by
        have hEq : uD = hd / curve25519TwistD :=
          Option.some.inj (hD.symm.trans hsubU)
        exact (div_eq_iff curve25519TwistD_ne_zero').mp hEq.symm
      have hhd_expr : (((Y1 + Y2) / (X1 - X2)) ^ 2 -
          (curve25519A * curve25519TwistD) - X1 - X2) =
          uD * curve25519TwistD := by
        simpa [hd] using hhd
      have hd_ne : hd ≠ 0 := by
        rw [hhd]
        exact mul_ne_zero huD curve25519TwistD_ne_zero'
      have hsumX := curve25519Twist_add_X_of_sub_X h1 h2 hx hd_ne
      rw [curve25519TwistU?_eq_XCoord, hsumX]
      simp only [Option.map_some]
      congr 1
      rw [hhd_expr, hX1, hX2]
      field_simp [curve25519TwistD_ne_zero', huD, sub_ne_zero.mpr hu]



theorem curve25519Twist_double_uCoord
    {Q : Curve25519TwistPoint} {xQ : Curve25519Field}
    (hQ : curve25519TwistU? Q = some xQ) (hQ2 : Q + Q ≠ 0) :
    curve25519TwistU? (Q + Q) =
      some ((xQ ^ 2 - 1) ^ 2 /
        (4 * xQ * (xQ ^ 2 + curve25519A * xQ + 1))) := by
  cases Q with
  | zero => simp [curve25519TwistU?] at hQ
  | some X Y h =>
    simp only [curve25519TwistU?, Option.some.injEq] at hQ
    have hy : Y ≠ curve25519TwistWeierstrass.toAffine.negY X Y := by
      intro hy
      apply hQ2
      exact WeierstrassCurve.Affine.Point.add_self_of_Y_eq hy
    have hdouble := curve25519Twist_double_uCoord_of_some h hy
    simp [hQ] at hdouble ⊢
    exact hdouble



theorem curve25519Twist_u_ne_zero_and_quad_ne_zero
    {Q : Curve25519TwistPoint} {xQ : Curve25519Field}
    (hQ : curve25519TwistU? Q = some xQ) (hQ2 : Q + Q ≠ 0) :
    xQ ≠ 0 ∧ xQ ^ 2 + curve25519A * xQ + 1 ≠ 0 := by
  cases Q with
  | zero => simp [curve25519TwistU?] at hQ
  | some X Y h =>
    simp only [curve25519TwistU?, Option.some.injEq] at hQ
    have hX : X = xQ * curve25519TwistD :=
      (div_eq_iff curve25519TwistD_ne_zero').mp hQ
    have hy0 : Y ≠ 0 := by
      intro h0
      apply hQ2
      apply WeierstrassCurve.Affine.Point.add_self_of_Y_eq
      simp [curve25519TwistWeierstrass, WeierstrassCurve.Affine.negY, h0]
    have hEq : Y ^ 2 = X ^ 3 + (curve25519A * curve25519TwistD) * X ^ 2 +
        curve25519TwistD ^ 2 * X :=
      (curve25519TwistWeierstrass_equation_iff' X Y).mp h.left
    have hEq' : Y ^ 2 = curve25519TwistD ^ 3 *
        (xQ * (xQ ^ 2 + curve25519A * xQ + 1)) := by
      rw [hX] at hEq
      linear_combination hEq
    have hY2 : Y ^ 2 ≠ 0 := pow_ne_zero 2 hy0
    have hd3 : curve25519TwistD ^ 3 ≠ 0 := pow_ne_zero 3 curve25519TwistD_ne_zero'
    have hprod : xQ * (xQ ^ 2 + curve25519A * xQ + 1) ≠ 0 := by
      intro h0
      apply hY2
      rw [hEq', h0, mul_zero]
    constructor
    · intro h0
      apply hprod
      rw [h0]
      ring
    · intro h0
      apply hprod
      rw [h0]
      ring



set_option maxHeartbeats 0 in
theorem curve25519Twist_ladderStep_projX
    {Q R : Curve25519TwistPoint} {xQ xR x1 zQ zR : Curve25519Field}
    (hQ : curve25519TwistU? Q = some xQ)
    (hR : curve25519TwistU? R = some xR)
    (hQ2 : Q + Q ≠ 0)
    (hxQR : xQ ≠ xR)
    (hD : curve25519TwistU? (Q - R) = some x1)
    (hx1 : x1 ≠ 0)
    (hzQ : zQ ≠ 0) (hzR : zR ≠ 0) :
    let s := ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩
    projX s.x2 s.z2 = curve25519TwistU? (Q + Q) ∧
    projX s.x3 s.z3 = curve25519TwistU? (Q + R) := by
  dsimp only
  let s_aff := ladderStep curve25519A24 x1 ⟨xQ, 1, xR, 1⟩
  have hdouble := curve25519Twist_double_uCoord hQ hQ2
  have hadd := curve25519Twist_add_uCoord_of_sub_uCoord hQ hR hxQR hD hx1
  have hΔ : xR - xQ ≠ 0 := sub_ne_zero.mpr (Ne.symm hxQR)
  have hratios := ladderStep_affine_ratios curve25519A curve25519A24 x1 xQ xR
    curve25519Field_two_ne_zero curve25519A24_mul_four hx1 hΔ
  have haffine := ladderStep_affine curve25519A curve25519A24 x1 xQ xR
    curve25519A24_mul_four
  dsimp only at haffine
  rcases haffine with ⟨_, hz2aff, _, hz3aff⟩
  have hxQ0 : xQ ≠ 0 := (curve25519Twist_u_ne_zero_and_quad_ne_zero hQ hQ2).1
  have hxQ2 : xQ ^ 2 + curve25519A * xQ + 1 ≠ 0 :=
    (curve25519Twist_u_ne_zero_and_quad_ne_zero hQ hQ2).2
  have h4 : (4 : Curve25519Field) ≠ 0 := by
    have h2 := curve25519Field_two_ne_zero
    have h4eq : (4 : Curve25519Field) = 2 * 2 := by norm_num
    rw [h4eq]
    exact mul_ne_zero h2 h2
  have hz2aff_ne : s_aff.z2 ≠ 0 := by
    dsimp only [s_aff]
    rw [hz2aff]
    exact mul_ne_zero (mul_ne_zero h4 hxQ0) hxQ2
  have hz3aff_ne : s_aff.z3 ≠ 0 := by
    dsimp only [s_aff]
    rw [hz3aff]
    exact mul_ne_zero (mul_ne_zero h4 hx1) (pow_ne_zero 2 hΔ)
  have hscale := ladderStep_scale curve25519A24 x1 ⟨xQ, 1, xR, 1⟩ zQ zR
  dsimp only at hscale
  simp only [mul_one] at hscale
  have hzQ4 : zQ ^ 4 ≠ 0 := pow_ne_zero 4 hzQ
  have hzQ2R2 : zQ ^ 2 * zR ^ 2 ≠ 0 :=
    mul_ne_zero (pow_ne_zero 2 hzQ) (pow_ne_zero 2 hzR)
  have hnewz2 : (ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩).z2 ≠ 0 := by
    rw [hscale]
    exact mul_ne_zero hzQ4 hz2aff_ne
  have hnewz3 : (ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩).z3 ≠ 0 := by
    rw [hscale]
    exact mul_ne_zero hzQ2R2 hz3aff_ne
  have hratio2 : (ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩).x2 /
      (ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩).z2 =
      s_aff.x2 / s_aff.z2 := by
    rw [hscale]
    simp only [mul_div_mul_left _ _ hzQ4]
    rfl
  have hratio3 : (ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩).x3 /
      (ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, zR * xR, zR⟩).z3 =
      s_aff.x3 / s_aff.z3 := by
    rw [hscale]
    simp only [mul_div_mul_left _ _ hzQ2R2]
    rfl
  constructor
  · rw [projX_eq_some.mpr ⟨hnewz2, hratio2⟩]
    rw [hratios.1]
    exact hdouble.symm
  · rw [projX_eq_some.mpr ⟨hnewz3, hratio3⟩]
    rw [hratios.2]
    rw [show (xR - xQ) ^ 2 = (xQ - xR) ^ 2 by ring]
    exact hadd.symm


/-! ## Twist StepGoodNZ, loop invariant, and curve/twist coverage

This section lifts the extended ladder development to the quadratic twist.
It defines the twist representation predicates `curve25519TwistRep` and
`curve25519TwistRepNZ` and the twist analogue `curve25519TwistStepGoodNZ` of
`StepGoodNZ`, proves the point-at-infinity and equal-x edge cases, the main
non-degenerate step, all bit steps, the 255-step loop invariant and the twist
`x25519Core` semantics.

For nonzero `u`, `x25519Core_eq_xCoord_of_curve_or_twistPoint` uses
`curve25519_curve_or_twistPoint` to merge the curve and twist cases; its
hypotheses are the prefix conditions for the selected point.  The next section
removes these conditions and proves the arbitrary-`u` theorem unconditionally.
-/


lemma curve25519TwistU?_neg (Q : Curve25519TwistPoint) :
    curve25519TwistU? (-Q) = curve25519TwistU? Q := by
  cases Q with
  | zero =>
    change curve25519TwistU? (-(0 : Curve25519TwistPoint)) =
      curve25519TwistU? (0 : Curve25519TwistPoint)
    simp [curve25519TwistU?_zero]
  | some X Y h => simp [curve25519TwistU?, WeierstrassCurve.Affine.Point.neg_some]

lemma curve25519TwistU?_eq_none_iff (Q : Curve25519TwistPoint) :
    curve25519TwistU? Q = none ↔ Q = 0 := by
  cases Q with
  | zero =>
    change curve25519TwistU? (0 : Curve25519TwistPoint) = none ↔
      (0 : Curve25519TwistPoint) = 0
    simp
  | some X Y h => simp [curve25519TwistU?]

lemma curve25519TwistU?_eq_of_add_eq_zero {Q R : Curve25519TwistPoint}
    (h : Q + R = 0) : curve25519TwistU? R = curve25519TwistU? Q := by
  have hR : R = -Q := eq_neg_of_add_eq_zero_right h
  rw [hR, curve25519TwistU?_neg]

def curve25519TwistRep (s : LadderState Curve25519Field) (Q R : Curve25519TwistPoint) : Prop :=
  projX s.x2 s.z2 = curve25519TwistU? Q ∧
  projX s.x3 s.z3 = curve25519TwistU? R

def curve25519TwistRepNZ (s : LadderState Curve25519Field) (Q R : Curve25519TwistPoint) : Prop :=
  curve25519TwistRep s Q R ∧ (Q = 0 → s.x2 ≠ 0) ∧ (R = 0 → s.x3 ≠ 0)

def curve25519TwistStepGoodNZ (Q R : Curve25519TwistPoint) : Prop :=
  (Q = 0 ∧ R ≠ 0 ∧ R + R ≠ 0) ∨
  (R = 0 ∧ Q ≠ 0 ∧ Q + Q ≠ 0) ∨
  (Q ≠ 0 ∧ R ≠ 0 ∧ Q ≠ R ∧ Q + Q ≠ 0 ∧ R + R ≠ 0 ∧
    ((curve25519TwistU? Q ≠ curve25519TwistU? R ∧ Q + R ≠ 0) ∨
      (Q + R = 0 ∧ ∀ x, curve25519TwistU? Q = some x → x ^ 2 ≠ 1)))

private lemma curve25519TwistRep_cswap_true {s : LadderState Curve25519Field}
    {Q R : Curve25519TwistPoint} (h : curve25519TwistRep s Q R) :
    curve25519TwistRep (ladderCswap s true) R Q := by
  simp only [curve25519TwistRep, ladderCswap] at *
  exact ⟨h.2, h.1⟩

private lemma curve25519TwistRep_cswap_false {s : LadderState Curve25519Field}
    {Q R : Curve25519TwistPoint} (h : curve25519TwistRep s Q R) :
    curve25519TwistRep (ladderCswap s false) Q R := by
  simpa [curve25519TwistRep, ladderCswap] using h

lemma curve25519TwistRepNZ_cswap_true {s : LadderState Curve25519Field}
    {Q R : Curve25519TwistPoint} (h : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderCswap s true) R Q := by
  rcases h with ⟨hrep, hQ, hR⟩
  refine ⟨curve25519TwistRep_cswap_true hrep, ?_, ?_⟩
  · intro hR0
    exact hR hR0
  · intro hQ0
    exact hQ hQ0

private lemma curve25519TwistRepNZ_cswap_false {s : LadderState Curve25519Field}
    {Q R : Curve25519TwistPoint} (h : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderCswap s false) Q R := by
  simpa [curve25519TwistRepNZ, ladderCswap] using h

lemma curve25519TwistRep_toRepNZ {s : LadderState Curve25519Field}
    {Q R : Curve25519TwistPoint} (hQ : Q ≠ 0) (hR : R ≠ 0)
    (h : curve25519TwistRep s Q R) : curve25519TwistRepNZ s Q R := by
  refine ⟨h, ?_, ?_⟩
  · intro hQ0; exact (hQ hQ0).elim
  · intro hR0; exact (hR hR0).elim

private lemma curve25519TwistStepGoodNZ_symm {Q R : Curve25519TwistPoint}
    (h : curve25519TwistStepGoodNZ Q R) : curve25519TwistStepGoodNZ R Q := by
  rcases h with h | h | h
  · exact Or.inr (Or.inl ⟨h.1, h.2.1, h.2.2⟩)
  · exact Or.inl ⟨h.1, h.2.1, h.2.2⟩
  · rcases h with ⟨hQne, hRne, hQRne, hQ2, hR2, hx⟩
    refine Or.inr (Or.inr ⟨hRne, hQne, hQRne.symm, hR2, hQ2, ?_⟩)
    rcases hx with hx | hx
    · exact Or.inl ⟨Ne.symm hx.1, by simpa [add_comm] using hx.2⟩
    · refine Or.inr ⟨by simpa [add_comm] using hx.1, ?_⟩
      have hxU : curve25519TwistU? R = curve25519TwistU? Q :=
        curve25519TwistU?_eq_of_add_eq_zero hx.1
      intro x hxR
      exact hx.2 x (by rwa [hxU] at hxR)

private lemma curve25519TwistStepGoodNZ_left_add_self_ne_zero {Q R : Curve25519TwistPoint}
    (hQ : Q ≠ 0) (h : curve25519TwistStepGoodNZ Q R) : Q + Q ≠ 0 := by
  rcases h with h | h | h
  · exact (hQ h.1).elim
  · exact h.2.2
  · exact h.2.2.2.1



theorem curve25519Twist_ladderStep_repNZ_left_zero
    {Q R : Curve25519TwistPoint} {x1 xR zR u0 : Curve25519Field}
    (hQ : Q = 0)
    (hR : curve25519TwistU? R = some xR)
    (hD : curve25519TwistU? (Q - R) = some x1)
    (hx1 : x1 ≠ 0) (hu0 : u0 ≠ 0) (hzR : zR ≠ 0) :
    curve25519TwistRepNZ
      (ladderStep curve25519A24 x1 ⟨u0, 0, zR * xR, zR⟩)
      (0 : Curve25519TwistPoint) R := by
  have hx1R : x1 = xR := by
    have hneg : (0 : Curve25519TwistPoint) - R = -R := by abel
    rw [hQ, hneg, curve25519TwistU?_neg, hR] at hD
    exact Option.some.inj hD.symm
  have h2 : (2 : Curve25519Field) ≠ 0 := curve25519Field_two_ne_zero
  have h4 : (4 : Curve25519Field) ≠ 0 := by
    have h4eq : (4 : Curve25519Field) = 2 * 2 := by norm_num
    rw [h4eq]
    exact mul_ne_zero h2 h2
  have hstep : ladderStep curve25519A24 x1 ⟨u0, 0, zR * xR, zR⟩ =
      ⟨u0 ^ 4, 0, 4 * u0 ^ 2 * zR ^ 2 * xR ^ 2,
        4 * x1 * u0 ^ 2 * zR ^ 2⟩ := by
    simp only [ladderStep]
    ext <;> ring
  have hz3 : 4 * x1 * u0 ^ 2 * zR ^ 2 ≠ 0 :=
    mul_ne_zero (mul_ne_zero (mul_ne_zero h4 hx1) (pow_ne_zero 2 hu0))
      (pow_ne_zero 2 hzR)
  have hux2 : u0 ^ 4 ≠ 0 := pow_ne_zero 4 hu0
  have hproj2 : projX (u0 ^ 4) 0 = curve25519TwistU? (0 : Curve25519TwistPoint) := by
    simp [projX, curve25519TwistU?_zero]
  have hproj3 : projX (4 * u0 ^ 2 * zR ^ 2 * xR ^ 2)
      (4 * x1 * u0 ^ 2 * zR ^ 2) = some xR := by
    rw [projX_eq_some]
    constructor
    · exact hz3
    · rw [hx1R]
      field_simp [h2, hx1, hu0, hzR]
  have hR0 : R ≠ 0 := by
    intro hR0
    rw [hR0, curve25519TwistU?_zero] at hR
    simp at hR
  refine ⟨?_, ?_, ?_⟩
  · rw [hstep]
    constructor
    · simpa using hproj2
    · simpa [hR] using hproj3
  · rw [hstep]
    simp [hux2]
  · intro _
    exact (hR0 ‹_›).elim



theorem curve25519Twist_ladderStep_repNZ_right_zero
    {Q R : Curve25519TwistPoint} {x1 xQ zQ u0 : Curve25519Field}
    (hQ : curve25519TwistU? Q = some xQ)
    (hQ2 : Q + Q ≠ 0)
    (hR : R = 0)
    (hD : curve25519TwistU? (Q - R) = some x1)
    (_hx1 : x1 ≠ 0) (hzQ : zQ ≠ 0) (hu0 : u0 ≠ 0) :
    curve25519TwistRepNZ
      (ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, u0, 0⟩)
      (Q + Q) Q := by
  have hD' : curve25519TwistU? Q = some x1 := by simpa [hR] using hD
  have hx1Q : x1 = xQ := (Option.some.inj (hQ.symm.trans hD')).symm
  have h2 : (2 : Curve25519Field) ≠ 0 := curve25519Field_two_ne_zero
  have h4 : (4 : Curve25519Field) ≠ 0 := by
    have h4eq : (4 : Curve25519Field) = 2 * 2 := by norm_num
    rw [h4eq]
    exact mul_ne_zero h2 h2
  have hxQ0 : xQ ≠ 0 :=
    (curve25519Twist_u_ne_zero_and_quad_ne_zero hQ hQ2).1
  have hxQ2 : xQ ^ 2 + curve25519A * xQ + 1 ≠ 0 :=
    (curve25519Twist_u_ne_zero_and_quad_ne_zero hQ hQ2).2
  have hstep : ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, u0, 0⟩ =
      ⟨zQ ^ 4 * (xQ ^ 2 - 1) ^ 2,
       zQ ^ 4 * (4 * xQ * (xQ ^ 2 + curve25519A * xQ + 1)),
       zQ ^ 2 * u0 ^ 2 * (4 * xQ ^ 2),
       zQ ^ 2 * u0 ^ 2 * (4 * x1)⟩ := by
    simp only [ladderStep]
    ext <;> ring_nf
    linear_combination (4 * xQ ^ 2 * zQ ^ 4) * curve25519A24_mul_four
  have hz2 : zQ ^ 4 * (4 * xQ * (xQ ^ 2 + curve25519A * xQ + 1)) ≠ 0 :=
    mul_ne_zero (pow_ne_zero 4 hzQ)
      (mul_ne_zero (mul_ne_zero h4 hxQ0) hxQ2)
  have hz3 : zQ ^ 2 * u0 ^ 2 * (4 * x1) ≠ 0 := by
    rw [hx1Q]
    exact mul_ne_zero (mul_ne_zero (pow_ne_zero 2 hzQ) (pow_ne_zero 2 hu0))
      (mul_ne_zero h4 hxQ0)
  have hproj2 : projX (zQ ^ 4 * (xQ ^ 2 - 1) ^ 2)
      (zQ ^ 4 * (4 * xQ * (xQ ^ 2 + curve25519A * xQ + 1))) =
      curve25519TwistU? (Q + Q) := by
    rw [curve25519Twist_double_uCoord hQ hQ2, projX_eq_some]
    constructor
    · exact hz2
    · field_simp [hzQ]
  have hproj3 : projX (zQ ^ 2 * u0 ^ 2 * (4 * xQ ^ 2))
      (zQ ^ 2 * u0 ^ 2 * (4 * x1)) = some xQ := by
    rw [projX_eq_some]
    constructor
    · exact hz3
    · rw [hx1Q]
      field_simp [hzQ, hu0, hxQ0, h4]
  have hQne : Q ≠ 0 := by
    intro hQ0
    rw [hQ0, curve25519TwistU?_zero] at hQ
    simp at hQ
  refine ⟨?_, ?_, ?_⟩
  · rw [hstep]
    constructor
    · simpa using hproj2
    · simpa [hQ] using hproj3
  · intro hQ0
    exact (hQ2 hQ0).elim
  · intro hQ0
    exact (hQne hQ0).elim



theorem curve25519Twist_ladderStep_projX_of_x_eq
    {Q : Curve25519TwistPoint} {x1 xQ zQ zR : Curve25519Field}
    (hQ : curve25519TwistU? Q = some xQ)
    (hQ2 : Q + Q ≠ 0)
    (hxQ21 : xQ ^ 2 ≠ 1)
    (hzQ : zQ ≠ 0) (hzR : zR ≠ 0) :
    let s := ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, zR * xQ, zR⟩
    projX s.x2 s.z2 = curve25519TwistU? (Q + Q) ∧
    projX s.x3 s.z3 = none ∧ s.x3 ≠ 0 := by
  dsimp only
  let s := ladderStep curve25519A24 x1 ⟨zQ * xQ, zQ, zR * xQ, zR⟩
  change projX s.x2 s.z2 = curve25519TwistU? (Q + Q) ∧
    projX s.x3 s.z3 = none ∧ s.x3 ≠ 0
  have h2 : (2 : Curve25519Field) ≠ 0 := curve25519Field_two_ne_zero
  have h4 : (4 : Curve25519Field) ≠ 0 := by
    have h4eq : (4 : Curve25519Field) = 2 * 2 := by norm_num
    rw [h4eq]
    exact mul_ne_zero h2 h2
  have hxQ0 : xQ ≠ 0 :=
    (curve25519Twist_u_ne_zero_and_quad_ne_zero hQ hQ2).1
  have hxQ2 : xQ ^ 2 + curve25519A * xQ + 1 ≠ 0 :=
    (curve25519Twist_u_ne_zero_and_quad_ne_zero hQ hQ2).2
  have hxQ21' : (xQ ^ 2 - 1) ^ 2 ≠ 0 := by
    apply pow_ne_zero 2
    intro h0
    apply hxQ21
    linear_combination h0
  have hstep : s =
      ⟨zQ ^ 4 * (xQ ^ 2 - 1) ^ 2,
       zQ ^ 4 * (4 * xQ * (xQ ^ 2 + curve25519A * xQ + 1)),
       4 * zQ ^ 2 * zR ^ 2 * (xQ ^ 2 - 1) ^ 2, 0⟩ := by
    dsimp only [s]
    simp only [ladderStep]
    ext <;> ring_nf
    linear_combination (4 * xQ ^ 2 * zQ ^ 4) * curve25519A24_mul_four
  have hz2 : zQ ^ 4 * (4 * xQ * (xQ ^ 2 + curve25519A * xQ + 1)) ≠ 0 :=
    mul_ne_zero (pow_ne_zero 4 hzQ)
      (mul_ne_zero (mul_ne_zero h4 hxQ0) hxQ2)
  have hx3 : 4 * zQ ^ 2 * zR ^ 2 * (xQ ^ 2 - 1) ^ 2 ≠ 0 :=
    mul_ne_zero (mul_ne_zero (mul_ne_zero h4 (pow_ne_zero 2 hzQ))
      (pow_ne_zero 2 hzR)) hxQ21'
  have hproj2 : projX (zQ ^ 4 * (xQ ^ 2 - 1) ^ 2)
      (zQ ^ 4 * (4 * xQ * (xQ ^ 2 + curve25519A * xQ + 1))) =
      curve25519TwistU? (Q + Q) := by
    rw [curve25519Twist_double_uCoord hQ hQ2, projX_eq_some]
    constructor
    · exact hz2
    · field_simp [hzQ]
  have hproj3 : projX (4 * zQ ^ 2 * zR ^ 2 * (xQ ^ 2 - 1) ^ 2) 0 = none := by
    simp [projX]
  refine ⟨?_, ?_, ?_⟩
  · rw [hstep]
    simpa using hproj2
  · rw [hstep]
    simpa using hproj3
  · rw [hstep]
    exact hx3



theorem curve25519Twist_ladderStep_repNZ_of_add_eq_zero
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hQne : Q ≠ 0) (hQ2 : Q + Q ≠ 0) (hR : Q + R = 0)
    (hxQ21 : ∀ x, curve25519TwistU? Q = some x → x ^ 2 ≠ 1)
    (hstate : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderStep curve25519A24 x1 s) (Q + Q) (Q + R) := by
  have hRneg : R = -Q := eq_neg_of_add_eq_zero_right hR
  have hQnone : curve25519TwistU? Q ≠ none := by
    intro h
    exact hQne ((curve25519TwistU?_eq_none_iff Q).mp h)
  rcases (Option.ne_none_iff_exists.mp hQnone) with ⟨xQ, hxQ⟩
  have hQstate : curve25519TwistU? Q = some xQ := hxQ.symm
  have hRstate : curve25519TwistU? R = some xQ := by
    rw [hRneg, curve25519TwistU?_neg]
    exact hQstate
  have hprojQ : projX s.x2 s.z2 = some xQ := by
    simpa [curve25519TwistRepNZ, curve25519TwistRep, hQstate] using hstate.1.1
  have hprojR : projX s.x3 s.z3 = some xQ := by
    simpa [curve25519TwistRepNZ, curve25519TwistRep, hRstate] using hstate.1.2
  obtain ⟨hzQ, hdivQ⟩ := projX_eq_some.mp hprojQ
  obtain ⟨hzR, hdivR⟩ := projX_eq_some.mp hprojR
  have hxQeq : s.x2 = xQ * s.z2 := (div_eq_iff hzQ).mp hdivQ
  have hxReq : s.x3 = xQ * s.z3 := (div_eq_iff hzR).mp hdivR
  have hs_eq : s = ⟨s.z2 * xQ, s.z2, s.z3 * xQ, s.z3⟩ := by
    ext <;> simp [hxQeq, hxReq, mul_comm]
  have hxQ21' : xQ ^ 2 ≠ 1 := hxQ21 xQ hQstate
  have hcore := curve25519Twist_ladderStep_projX_of_x_eq
    (Q := Q) (x1 := x1) (xQ := xQ) (zQ := s.z2) (zR := s.z3)
    hQstate hQ2 hxQ21' hzQ hzR
  dsimp only at hcore
  have hcore' : projX (ladderStep curve25519A24 x1 s).x2
        (ladderStep curve25519A24 x1 s).z2 = curve25519TwistU? (Q + Q) ∧
      projX (ladderStep curve25519A24 x1 s).x3
        (ladderStep curve25519A24 x1 s).z3 = none ∧
      (ladderStep curve25519A24 x1 s).x3 ≠ 0 := by
    rw [hs_eq]
    exact hcore
  refine ⟨?_, ?_, ?_⟩
  · refine ⟨?_, ?_⟩
    · exact hcore'.1
    · simpa [hR, curve25519TwistU?_zero] using hcore'.2.1
  · intro hQQ0
    exact (hQ2 hQQ0).elim
  · intro _
    exact hcore'.2.2



theorem curve25519Twist_ladderStep_rep
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {xQ xR x1 : Curve25519Field}
    (hQ : curve25519TwistU? Q = some xQ)
    (hR : curve25519TwistU? R = some xR)
    (hQ2 : Q + Q ≠ 0)
    (hxQR : xQ ≠ xR)
    (hD : curve25519TwistU? (Q - R) = some x1)
    (hx1 : x1 ≠ 0)
    (hstate : curve25519TwistRep s Q R) :
    curve25519TwistRep (ladderStep curve25519A24 x1 s) (Q + Q) (Q + R) := by
  have hprojQ : projX s.x2 s.z2 = some xQ := by
    simpa [curve25519TwistRep, hQ] using hstate.1
  have hprojR : projX s.x3 s.z3 = some xR := by
    simpa [curve25519TwistRep, hR] using hstate.2
  obtain ⟨hzQ, hdivQ⟩ := projX_eq_some.mp hprojQ
  obtain ⟨hzR, hdivR⟩ := projX_eq_some.mp hprojR
  have hxQeq : s.x2 = xQ * s.z2 := (div_eq_iff hzQ).mp hdivQ
  have hxReq : s.x3 = xR * s.z3 := (div_eq_iff hzR).mp hdivR
  have hs_eq : s = ⟨s.z2 * xQ, s.z2, s.z3 * xR, s.z3⟩ := by
    ext <;> simp [hxQeq, hxReq, mul_comm]
  have hcore := curve25519Twist_ladderStep_projX
    (Q := Q) (R := R) (xQ := xQ) (xR := xR) (x1 := x1)
    (zQ := s.z2) (zR := s.z3) hQ hR hQ2 hxQR hD hx1 hzQ hzR
  dsimp only at hcore
  unfold curve25519TwistRep
  rw [hs_eq]
  exact hcore



private theorem curve25519Twist_ladderStep_repNZ_of_Q_zero
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hQ0 : Q = 0) (hRne : R ≠ 0)
    (hD : curve25519TwistU? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hstate : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderStep curve25519A24 x1 s) (Q + Q) (Q + R) := by
  have hRnone : curve25519TwistU? R ≠ none := by
    intro h
    exact hRne ((curve25519TwistU?_eq_none_iff R).mp h)
  rcases (Option.ne_none_iff_exists.mp hRnone) with ⟨xR, hxR⟩
  have hRstate : curve25519TwistU? R = some xR := hxR.symm
  have hprojQ : projX s.x2 s.z2 = none := by
    simpa [curve25519TwistRepNZ, curve25519TwistRep, hQ0, curve25519TwistU?_zero]
      using hstate.1.1
  have hz2 : s.z2 = 0 := projX_eq_none.mp hprojQ
  have hu0 : s.x2 ≠ 0 := hstate.2.1 hQ0
  have hprojR : projX s.x3 s.z3 = some xR := by
    simpa [curve25519TwistRepNZ, curve25519TwistRep, hRstate] using hstate.1.2
  obtain ⟨hzR, hdivR⟩ := projX_eq_some.mp hprojR
  have hxReq : s.x3 = xR * s.z3 := (div_eq_iff hzR).mp hdivR
  have hs_eq : s = ⟨s.x2, 0, s.z3 * xR, s.z3⟩ := by
    ext <;> simp [hz2, hxReq, mul_comm]
  have hstep := curve25519Twist_ladderStep_repNZ_left_zero
    (Q := Q) (R := R) (x1 := x1) (xR := xR) (zR := s.z3) (u0 := s.x2)
    hQ0 hRstate hD hx1 hu0 hzR
  rw [hs_eq]
  rw [hQ0]
  simpa [zero_add] using hstep



private theorem curve25519Twist_ladderStep_repNZ_of_R_zero
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hR0 : R = 0) (hQne : Q ≠ 0) (hQ2 : Q + Q ≠ 0)
    (hD : curve25519TwistU? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hstate : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderStep curve25519A24 x1 s) (Q + Q) (Q + R) := by
  have hQnone : curve25519TwistU? Q ≠ none := by
    intro h
    exact hQne ((curve25519TwistU?_eq_none_iff Q).mp h)
  rcases (Option.ne_none_iff_exists.mp hQnone) with ⟨xQ, hxQ⟩
  have hQstate : curve25519TwistU? Q = some xQ := hxQ.symm
  have hprojQ : projX s.x2 s.z2 = some xQ := by
    simpa [curve25519TwistRepNZ, curve25519TwistRep, hQstate] using hstate.1.1
  have hprojR : projX s.x3 s.z3 = none := by
    simpa [curve25519TwistRepNZ, curve25519TwistRep, hR0, curve25519TwistU?_zero]
      using hstate.1.2
  have hz3 : s.z3 = 0 := projX_eq_none.mp hprojR
  have hu0 : s.x3 ≠ 0 := hstate.2.2 hR0
  obtain ⟨hzQ, hdivQ⟩ := projX_eq_some.mp hprojQ
  have hxQeq : s.x2 = xQ * s.z2 := (div_eq_iff hzQ).mp hdivQ
  have hs_eq : s = ⟨s.z2 * xQ, s.z2, s.x3, 0⟩ := by
    ext <;> simp [hz3, hxQeq, mul_comm]
  have hstep := curve25519Twist_ladderStep_repNZ_right_zero
    (Q := Q) (R := R) (x1 := x1) (xQ := xQ) (zQ := s.z2) (u0 := s.x3)
    hQstate hQ2 hR0 hD hx1 hzQ hu0
  rw [hs_eq]
  rw [hR0]
  simpa [add_zero] using hstep



theorem curve25519Twist_ladderStep_repNZ
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hD : curve25519TwistU? (Q - R) = some x1)
    (hx1 : x1 ≠ 0)
    (hgood : curve25519TwistStepGoodNZ Q R)
    (hstate : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderStep curve25519A24 x1 s) (Q + Q) (Q + R) := by
  rcases hgood with h | h | h
  · rcases h with ⟨hQ0, hRne, _hR2⟩
    exact curve25519Twist_ladderStep_repNZ_of_Q_zero hQ0 hRne hD hx1 hstate
  · rcases h with ⟨hR0, hQne, hQ2⟩
    exact curve25519Twist_ladderStep_repNZ_of_R_zero hR0 hQne hQ2 hD hx1 hstate
  · rcases h with ⟨hQne, hRne, _hQRne, hQ2, _hR2, hx⟩
    rcases hx with hx | hx
    · rcases hx with ⟨hxne, hQRne0⟩
      have hQnone : curve25519TwistU? Q ≠ none := by
        intro h
        exact hQne ((curve25519TwistU?_eq_none_iff Q).mp h)
      have hRnone : curve25519TwistU? R ≠ none := by
        intro h
        exact hRne ((curve25519TwistU?_eq_none_iff R).mp h)
      rcases (Option.ne_none_iff_exists.mp hQnone) with ⟨xQ, hxQ⟩
      rcases (Option.ne_none_iff_exists.mp hRnone) with ⟨xR, hxR⟩
      have hQstate : curve25519TwistU? Q = some xQ := hxQ.symm
      have hRstate : curve25519TwistU? R = some xR := hxR.symm
      have hxQR : xQ ≠ xR := by
        intro hxeq
        apply hxne
        rw [hQstate, hRstate, hxeq]
      have hrep := curve25519Twist_ladderStep_rep
        (Q := Q) (R := R) (s := s) (xQ := xQ) (xR := xR) (x1 := x1)
        hQstate hRstate hQ2 hxQR hD hx1 hstate.1
      exact curve25519TwistRep_toRepNZ hQ2 hQRne0 hrep
    · rcases hx with ⟨hQR0, hxQ21⟩
      exact curve25519Twist_ladderStep_repNZ_of_add_eq_zero
        (Q := Q) (R := R) (s := s) (x1 := x1)
        hQne hQ2 hQR0 hxQ21 hstate



lemma curve25519TwistU?_sub_swap (Q R : Curve25519TwistPoint) :
    curve25519TwistU? (R - Q) = curve25519TwistU? (Q - R) := by
  rw [show R - Q = -(Q - R) by abel, curve25519TwistU?_neg]

theorem curve25519Twist_ladderStepBit_false_repNZ
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hD : curve25519TwistU? (Q - R) = some x1)
    (hx1 : x1 ≠ 0)
    (hgood : curve25519TwistStepGoodNZ Q R)
    (hstate : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderStepBit curve25519A24 x1 false s) (Q + Q) (Q + R) := by
  simpa [ladderStepBit, ladderCswap] using
    curve25519Twist_ladderStep_repNZ (Q := Q) (R := R) (s := s) (x1 := x1)
      hD hx1 hgood hstate

theorem curve25519Twist_ladderStepBit_true_repNZ
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hD : curve25519TwistU? (Q - R) = some x1)
    (hx1 : x1 ≠ 0)
    (hgood : curve25519TwistStepGoodNZ Q R)
    (hstate : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderStepBit curve25519A24 x1 true s) (R + Q) (R + R) := by
  have hswap : curve25519TwistRepNZ (ladderCswap s true) R Q :=
    curve25519TwistRepNZ_cswap_true hstate
  have hgood' : curve25519TwistStepGoodNZ R Q :=
    curve25519TwistStepGoodNZ_symm hgood
  have hD' : curve25519TwistU? (R - Q) = some x1 := by
    rw [curve25519TwistU?_sub_swap, hD]
  have hstep := curve25519Twist_ladderStep_repNZ (Q := R) (R := Q)
    (s := ladderCswap s true) (x1 := x1) hD' hx1 hgood' hswap
  have hcswap : curve25519TwistRepNZ
      (ladderCswap (ladderStep curve25519A24 x1 (ladderCswap s true)) true)
      (R + Q) (R + R) :=
    curve25519TwistRepNZ_cswap_true hstep
  simpa [ladderStepBit] using hcswap



theorem curve25519Twist_ladderStepBit_true_init_rep
    {P : Curve25519TwistPoint} {x1 : Curve25519Field}
    (hP : curve25519TwistU? P = some x1) (hx1 : x1 ≠ 0) (hP2 : P + P ≠ 0) :
    curve25519TwistRep
      (ladderStepBit curve25519A24 x1 true (ladderInit x1)) P (P + P) := by
  have h2 : (2 : Curve25519Field) ≠ 0 := curve25519Field_two_ne_zero
  have h4 : (4 : Curve25519Field) ≠ 0 := by
    have h4eq : (4 : Curve25519Field) = 2 * 2 := by norm_num
    rw [h4eq]
    exact mul_ne_zero h2 h2
  have hxQ2 : x1 ^ 2 + curve25519A * x1 + 1 ≠ 0 :=
    (curve25519Twist_u_ne_zero_and_quad_ne_zero hP hP2).2
  have hstep := ladderStepBit_true_init (A := curve25519A) (a24 := curve25519A24)
    (x1 := x1) curve25519A24_mul_four
  unfold curve25519TwistRep
  rw [hstep]
  constructor
  · rw [hP, projX_eq_some]
    constructor
    · exact mul_ne_zero h4 hx1
    · field_simp [h2, hx1, h4]
  · rw [curve25519Twist_double_uCoord hP hP2, projX_eq_some]
    constructor
    · exact mul_ne_zero (mul_ne_zero h4 hx1) hxQ2
    · field_simp [hx1, h4, hxQ2]



theorem curve25519Twist_ladderLoop_repNZ_aux
    {P : Curve25519TwistPoint} {x1 : Curve25519Field}
    (hP : curve25519TwistU? P = some x1) (hx1 : x1 ≠ 0) (k : Nat) :
    ∀ (n : Nat), n ≤ 254 → ∀ (s : LadderState Curve25519Field),
      (∀ j, j < n → curve25519TwistStepGoodNZ
        ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P)) →
      curve25519TwistRepNZ s ((k / 2 ^ n) • P) (((k / 2 ^ n) + 1) • P) →
      curve25519TwistRepNZ (ladderLoop curve25519A24 x1 k n s)
        (k • P) ((k + 1) • P) := by
  intro n
  induction n with
  | zero =>
    intro _ s _ hs
    simpa [ladderLoop] using hs
  | succ n ih =>
    intro hn s hgood hs
    rw [ladderLoop]
    have hg : curve25519TwistStepGoodNZ ((k / 2 ^ (n + 1)) • P)
        (((k / 2 ^ (n + 1)) + 1) • P) :=
      hgood n (Nat.lt_succ_self n)
    have hgoodn : ∀ j, j < n → curve25519TwistStepGoodNZ
        ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P) :=
      fun j hj => hgood j (Nat.lt_succ_of_lt hj)
    have hD : curve25519TwistU? (((k / 2 ^ (n + 1)) • P) -
        (((k / 2 ^ (n + 1)) + 1) • P)) = some x1 := by
      rw [nsmul_sub_succ, curve25519TwistU?_neg, hP]
    by_cases hb : k.testBit n
    · have hstep := curve25519Twist_ladderStepBit_true_repNZ
          (Q := (k / 2 ^ (n + 1)) • P)
          (R := ((k / 2 ^ (n + 1)) + 1) • P) (s := s) (x1 := x1)
          hD hx1 hg hs
      rw [nsmul_succ_add, nsmul_succ_add_succ] at hstep
      have hkdiv : k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) + 1 := by
        simpa [hb] using prefix_eq k n
      have hkdiv1 : (k / 2 ^ n) + 1 = 2 * (k / 2 ^ (n + 1)) + 2 := by omega
      rw [← hkdiv, ← hkdiv1] at hstep
      rw [hb]
      exact ih (by omega) (ladderStepBit curve25519A24 x1 true s) hgoodn hstep
    · have hstep := curve25519Twist_ladderStepBit_false_repNZ
          (Q := (k / 2 ^ (n + 1)) • P)
          (R := ((k / 2 ^ (n + 1)) + 1) • P) (s := s) (x1 := x1)
          hD hx1 hg hs
      rw [nsmul_add_self, nsmul_add_succ] at hstep
      have hkdiv : k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) := by
        simpa [hb] using prefix_eq k n
      have hkdiv1 : (k / 2 ^ n) + 1 = 2 * (k / 2 ^ (n + 1)) + 1 := by omega
      rw [← hkdiv] at hstep
      have hbF : k.testBit n = false := (Bool.eq_false_iff).mpr hb
      rw [hbF]
      exact ih (by omega) (ladderStepBit curve25519A24 x1 false s) hgoodn hstep

theorem curve25519Twist_ladderLoop_correctNZ
    {P : Curve25519TwistPoint} {x1 : Curve25519Field}
    (hP : curve25519TwistU? P = some x1) (hx1 : x1 ≠ 0)
    (k : Nat) (hk : k < 2 ^ 255) (hb : k.testBit 254 = true)
    (hgood : ∀ j, 1 ≤ j → j ≤ 254 → curve25519TwistStepGoodNZ
      ((k / 2 ^ j) • P) (((k / 2 ^ j) + 1) • P)) :
    curve25519TwistRepNZ (ladderLoop curve25519A24 x1 k 255 (ladderInit x1))
      (k • P) ((k + 1) • P) := by
  have hkdiv : k / 2 ^ 254 = 1 := div_two_pow_254_eq_one hk hb
  have hPne : P ≠ 0 := by
    intro h0
    rw [h0, curve25519TwistU?_zero] at hP
    simp at hP
  have hg254 : curve25519TwistStepGoodNZ
      ((k / 2 ^ 254) • P) (((k / 2 ^ 254) + 1) • P) :=
    hgood 254 (by omega) (by omega)
  rw [hkdiv] at hg254
  have hQne : (1 : Nat) • P ≠ 0 := by simpa using hPne
  have hP2 : P + P ≠ 0 := by
    have h := curve25519TwistStepGoodNZ_left_add_self_ne_zero hQne hg254
    simpa using h
  have hrep := curve25519Twist_ladderStepBit_true_init_rep hP hx1 hP2
  have hs1 : curve25519TwistRepNZ
      (ladderStepBit curve25519A24 x1 true (ladderInit x1))
      ((k / 2 ^ 254) • P) (((k / 2 ^ 254) + 1) • P) := by
    rw [hkdiv]
    simpa [two_nsmul] using (curve25519TwistRep_toRepNZ hPne hP2 hrep)
  have hgood' : ∀ j, j < 254 → curve25519TwistStepGoodNZ
      ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P) :=
    fun j hj => hgood (j + 1) (by omega) (by omega)
  rw [ladderLoop, hb]
  exact curve25519Twist_ladderLoop_repNZ_aux hP hx1 k 254 (by omega)
    (ladderStepBit curve25519A24 x1 true (ladderInit x1)) hgood' hs1



theorem curve25519Twist_x25519Core_eq_xCoord
    (n : Nat) (u : Curve25519Field) (hu : u ≠ 0)
    {P : Curve25519TwistPoint}
    (hP : curve25519TwistU? P = some u)
    (hgood : ∀ j, 1 ≤ j → j ≤ 254 → curve25519TwistStepGoodNZ
      ((clampScalar n / 2 ^ j) • P) (((clampScalar n / 2 ^ j) + 1) • P)) :
    (clampScalar n • P = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
    ∃ x, curve25519TwistU? (clampScalar n • P) = some x ∧
      x25519Core (clampScalar n) u = x := by
  have hloop := curve25519Twist_ladderLoop_correctNZ hP hu (clampScalar n)
    (clampScalar_lt n) (clampScalar_testBit_254 n) hgood
  have hcore : x25519Core (clampScalar n) u =
      (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).x2 *
        (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).z2⁻¹ := by
    simp only [x25519Core, ladderCore_eq_ladderLoop]
  cases hU : curve25519TwistU? (clampScalar n • P) with
  | none =>
    have hP0 : clampScalar n • P = 0 := (curve25519TwistU?_eq_none_iff _).mp hU
    have hz : (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).z2 = 0 := by
      have h := hloop.1.1
      rw [hU] at h
      by_contra hz
      simp [projX, hz] at h
    left
    refine ⟨hP0, ?_⟩
    rw [hcore, hz, inv_zero, mul_zero]
  | some x =>
    have hproj := hloop.1.1
    rw [hU] at hproj
    obtain ⟨hz, hdiv⟩ := projX_eq_some.mp hproj
    right
    refine ⟨x, rfl, ?_⟩
    rw [hcore, ← hdiv]
    field_simp [hz]



theorem x25519Core_eq_xCoord_of_curve_or_twistPoint
    (n : Nat) (u : Curve25519Field) (hu : u ≠ 0)
    (hcurve : ∀ P : MontgomeryCurve.Point curve25519A,
      MontgomeryCurve.Point.xCoord? P = some u →
        ∀ j, 1 ≤ j → j ≤ 254 →
          StepGoodNZ ((clampScalar n / 2 ^ j) • P)
            (((clampScalar n / 2 ^ j) + 1) • P))
    (htwist : ∀ Q : Curve25519TwistPoint,
      curve25519TwistU? Q = some u →
        ∀ j, 1 ≤ j → j ≤ 254 →
          curve25519TwistStepGoodNZ ((clampScalar n / 2 ^ j) • Q)
            (((clampScalar n / 2 ^ j) + 1) • Q)) :
    (∃ P : MontgomeryCurve.Point curve25519A,
        MontgomeryCurve.Point.xCoord? P = some u ∧
        ((clampScalar n • P = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
         ∃ x, MontgomeryCurve.Point.xCoord? (clampScalar n • P) = some x ∧
           x25519Core (clampScalar n) u = x)) ∨
      (∃ Q : Curve25519TwistPoint,
        curve25519TwistU? Q = some u ∧
        ((clampScalar n • Q = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
         ∃ x, curve25519TwistU? (clampScalar n • Q) = some x ∧
           x25519Core (clampScalar n) u = x)) := by
  rcases curve25519_curve_or_twistPoint u with ⟨P, hP⟩ | ⟨Q, hQ⟩
  · left
    refine ⟨P, hP, ?_⟩
    exact x25519Core_eq_xCoord_of_goodNZ n u hu hP (hcurve P hP)
  · right
    refine ⟨Q, hQ, ?_⟩
    exact curve25519Twist_x25519Core_eq_xCoord n u hu hQ (htwist Q hQ)


/-! ## X25519 clamping, 2-power torsion, and arbitrary-`u` core semantics

This section completes the arbitrary-`u` core semantics of X25519.  The
discriminant `A^2 - 4` is proved nonsquare, so the curve and its twist each
have a unique nonzero rational 2-torsion point, with x-coordinate (twist
`u`-coordinate) `0`.  The twist same-coordinate/negation lemma and the twist
odd-order `u^2 != 1` theorem are added.

For a prefix pair `(q P, (q + 1) P)`, the equal-x branch `q P + (q + 1) P = 0`
forces `P` to have odd order; hence the equal-x `x^2 != 1` condition is
automatic.  The curve and twist steps for the nonzero 2-torsion point
`Q + Q = 0` are proved.  The predicates `StepGoodAll` and
`curve25519TwistStepGoodAll` cover every prefix pair of a point that is not
2-torsion, and the loops `ladderLoop_correctNZ_all` and
`curve25519Twist_ladderLoop_correctNZ_all` yield the curve and twist core
semantics `x25519Core_eq_xCoord_all` and
`curve25519Twist_x25519Core_eq_xCoord_all` without prefix hypotheses.  Finally
`x25519Core_eq_xCoord_any_u` uses `curve25519_curve_or_twistPoint` to cover
every input `u` (with `u = 0` handled by `x25519Core_zero_u`) unconditionally.
-/

private lemma nsmul_prefix_double {G : Type*} [AddCommGroup G] {P : G} (q : Nat) :
    q • P + q • P = (2 * q) • P := by
  rw [← add_nsmul]
  congr 1
  omega

private lemma nsmul_prefix_add_succ {G : Type*} [AddCommGroup G] {P : G} (q : Nat) :
    q • P + (q + 1) • P = (2 * q + 1) • P := by
  rw [← add_nsmul]
  congr 1
  omega

private def sqIter6 (p : Nat) : Nat → Nat → Nat
  | 0, x => x
  | n + 1, x => sqIter6 p n (x * x % p)

private theorem sqIter6_spec (p : Nat) [Fact p.Prime] (x : ZMod p) (n : Nat) :
    x ^ (2 ^ n) = (sqIter6 p n x.val : ZMod p) := by
  induction n generalizing x with
  | zero => simp [sqIter6]
  | succ n ih =>
      rw [show (2 : Nat) ^ (n + 1) = 2 * 2 ^ n by ring]
      rw [pow_mul]
      rw [ih (x ^ 2)]
      rw [show sqIter6 p (n + 1) x.val = sqIter6 p n (x.val * x.val % p) from rfl]
      congr 1
      rw [sq, ZMod.val_mul]

private theorem curve25519A_sq_sub_four_ne_zero' : curve25519A ^ 2 - 4 ≠ 0 := by
  have h := curve25519Montgomery_delta_ne_zero
  rw [MontgomeryCurve.delta] at h
  intro hA
  apply h
  rw [hA]
  ring

private theorem curve25519A_sq_sub_four_pow_two_pow :
    (curve25519A ^ 2 - 4) ^ (2 ^ 254) =
      -(curve25519A ^ 2 - 4) ^ 10 := by
  rw [sqIter6_spec]
  have hcert : sqIter6 curve25519P 254 (ZMod.val (curve25519A ^ 2 - 4)) =
      21451312547337331617606680433089106317175336675832060937592277107067748044671 := by decide
  rw [hcert]
  decide

private theorem curve25519A_sq_sub_four_pow_half :
    (curve25519A ^ 2 - 4) ^ ((curve25519P - 1) / 2) = -1 := by
  have he : (curve25519P - 1) / 2 = 2 ^ 254 - 10 := by norm_num [curve25519P]
  rw [he]
  have hx0 : curve25519A ^ 2 - 4 ≠ 0 := curve25519A_sq_sub_four_ne_zero'
  rw [pow_sub₀ (curve25519A ^ 2 - 4) hx0 (by norm_num : 10 ≤ 2 ^ 254)]
  rw [curve25519A_sq_sub_four_pow_two_pow]
  have h10 : (curve25519A ^ 2 - 4) ^ 10 ≠ 0 := pow_ne_zero 10 hx0
  field_simp [h10]

theorem curve25519A_sq_sub_four_not_isSquare :
    ¬ IsSquare (curve25519A ^ 2 - 4) := by
  rintro ⟨a, ha⟩
  have hx0 : curve25519A ^ 2 - 4 ≠ 0 := curve25519A_sq_sub_four_ne_zero'
  have ha0 : a ≠ 0 := by
    intro h
    apply hx0
    rw [ha, h]
    ring
  have hsq : a ^ 2 = curve25519A ^ 2 - 4 := by rw [sq, ← ha]
  have h1 : (a ^ 2) ^ ((curve25519P - 1) / 2) = -1 := by
    rw [hsq]
    exact curve25519A_sq_sub_four_pow_half
  have h2 : (a ^ 2) ^ ((curve25519P - 1) / 2) = a ^ (curve25519P - 1) := by
    rw [← pow_mul]
    rw [show 2 * ((curve25519P - 1) / 2) = curve25519P - 1 by norm_num [curve25519P]]
  have h3 : a ^ (curve25519P - 1) = 1 := ZMod.pow_card_sub_one_eq_one ha0
  have h4 : (-1 : Curve25519Field) = 1 := by rw [← h1, h2, h3]
  have hzero : (2 : Curve25519Field) = 0 := by
    calc
      (2 : Curve25519Field) = 1 - (-1) := by ring
      _ = 1 - 1 := by rw [h4]
      _ = 0 := by ring
  exact curve25519Field_two_ne_zero hzero

theorem montgomery_two_torsion_xCoord_eq_zero
    {Q : MontgomeryCurve.Point curve25519A}
    (hQ2 : Q + Q = 0) (hQne : Q ≠ 0) :
    MontgomeryCurve.Point.xCoord? Q = some 0 := by
  cases Q with
  | zero => exact (hQne rfl).elim
  | some X Y h =>
    have hroot := WeierstrassCurve.Affine.Point.isRoot_twoTorsionPolynomial_of_add_self
      (W := MontgomeryCurve.weierstrass curve25519A) h hQ2
    rw [Polynomial.IsRoot.def, WeierstrassCurve.eval_toPoly_twoTorsionPolynomial] at hroot
    simp [MontgomeryCurve.weierstrass, WeierstrassCurve.b₂, WeierstrassCurve.b₄,
      WeierstrassCurve.b₆] at hroot
    have h4 : (4 : Curve25519Field) ≠ 0 := by
      have h2 : (2 : Curve25519Field) ≠ 0 := curve25519Field_two_ne_zero
      have : (4 : Curve25519Field) = 2 * 2 := by norm_num
      rw [this]
      exact mul_ne_zero h2 h2
    have hfac : 4 * (X * (X ^ 2 + curve25519A * X + 1)) = 0 := by
      linear_combination hroot
    have hX : X * (X ^ 2 + curve25519A * X + 1) = 0 :=
      (mul_eq_zero.mp hfac).resolve_left h4
    rcases (mul_eq_zero.mp hX) with hX0 | hquad
    · simp [MontgomeryCurve.Point.xCoord?_some, hX0]
    · have hsq : IsSquare (curve25519A ^ 2 - 4) := by
        refine ⟨2 * X + curve25519A, ?_⟩
        linear_combination -4 * hquad
      exact (curve25519A_sq_sub_four_not_isSquare hsq).elim

theorem curve25519Twist_two_torsion_uCoord_eq_zero
    {Q : Curve25519TwistPoint}
    (hQ2 : Q + Q = 0) (hQne : Q ≠ 0) :
    curve25519TwistU? Q = some 0 := by
  cases Q with
  | zero => exact (hQne rfl).elim
  | some X Y h =>
    have hroot := WeierstrassCurve.Affine.Point.isRoot_twoTorsionPolynomial_of_add_self
      (W := curve25519TwistWeierstrass) h hQ2
    rw [Polynomial.IsRoot.def, WeierstrassCurve.eval_toPoly_twoTorsionPolynomial] at hroot
    simp [curve25519TwistWeierstrass, WeierstrassCurve.b₂, WeierstrassCurve.b₄,
      WeierstrassCurve.b₆] at hroot
    have h4 : (4 : Curve25519Field) ≠ 0 := by
      have h2 : (2 : Curve25519Field) ≠ 0 := curve25519Field_two_ne_zero
      have : (4 : Curve25519Field) = 2 * 2 := by norm_num
      rw [this]
      exact mul_ne_zero h2 h2
    have hfac : 4 * (X * (X ^ 2 + (curve25519A * curve25519TwistD) * X +
        curve25519TwistD ^ 2)) = 0 := by
      linear_combination hroot
    have hX : X * (X ^ 2 + (curve25519A * curve25519TwistD) * X +
        curve25519TwistD ^ 2) = 0 :=
      (mul_eq_zero.mp hfac).resolve_left h4
    rcases (mul_eq_zero.mp hX) with hX0 | hquad
    · subst hX0
      simp [curve25519TwistU?_some]
    · have hu : (X / curve25519TwistD) ^ 2 +
          curve25519A * (X / curve25519TwistD) + 1 = 0 := by
        field_simp [curve25519TwistD_ne_zero']
        linear_combination hquad
      have hsq : IsSquare (curve25519A ^ 2 - 4) := by
        refine ⟨2 * (X / curve25519TwistD) + curve25519A, ?_⟩
        linear_combination -4 * hu
      exact (curve25519A_sq_sub_four_not_isSquare hsq).elim



private lemma curve25519TwistU?_neg2 (Q : Curve25519TwistPoint) :
    curve25519TwistU? (-Q) = curve25519TwistU? Q := by
  cases Q with
  | zero =>
    change curve25519TwistU? (-(0 : Curve25519TwistPoint)) =
      curve25519TwistU? (0 : Curve25519TwistPoint)
    simp [curve25519TwistU?_zero]
  | some X Y h => simp [curve25519TwistU?, WeierstrassCurve.Affine.Point.neg_some]

theorem curve25519Twist_add_eq_zero_of_uCoord_eq_of_ne
    {Q R : Curve25519TwistPoint}
    (hU : curve25519TwistU? Q = curve25519TwistU? R) (hQR : Q ≠ R) :
    Q + R = 0 := by
  cases Q with
  | zero =>
    cases R with
    | zero => exact (hQR rfl).elim
    | some X2 Y2 hN2 =>
      simp [curve25519TwistU?] at hU
  | some X1 Y1 hN1 =>
    cases R with
    | zero =>
      simp [curve25519TwistU?] at hU
    | some X2 Y2 hN2 =>
      have hU' : X1 / curve25519TwistD = X2 / curve25519TwistD := by
        simpa [curve25519TwistU?] using hU
      have hX : X1 = X2 := by
        field_simp [curve25519TwistD_ne_zero'] at hU'
        exact hU'
      have hEq1 : Y1 ^ 2 = X1 ^ 3 + (curve25519A * curve25519TwistD) * X1 ^ 2 +
          curve25519TwistD ^ 2 * X1 := by
        have h := hN1.left
        rw [WeierstrassCurve.Affine.equation_iff] at h
        simpa [curve25519TwistWeierstrass] using h
      have hEq2 : Y2 ^ 2 = X2 ^ 3 + (curve25519A * curve25519TwistD) * X2 ^ 2 +
          curve25519TwistD ^ 2 * X2 := by
        have h := hN2.left
        rw [WeierstrassCurve.Affine.equation_iff] at h
        simpa [curve25519TwistWeierstrass] using h
      by_cases hY : Y1 = Y2
      · have hpoints : (WeierstrassCurve.Affine.Point.some X1 Y1 hN1 :
            Curve25519TwistPoint) = WeierstrassCurve.Affine.Point.some X2 Y2 hN2 := by
          subst X2
          subst Y2
          rfl
        exact (hQR hpoints).elim
      · have hsq : Y1 ^ 2 = Y2 ^ 2 := by rw [hEq1, hEq2, hX]
        have hsum : (Y1 - Y2) * (Y1 + Y2) = 0 := by linear_combination hsq
        have hdiff : Y1 - Y2 ≠ 0 := sub_ne_zero.mpr hY
        have hsum0 : Y1 + Y2 = 0 := (mul_eq_zero.mp hsum).resolve_left hdiff
        have hY2 : Y2 = -Y1 := by linear_combination hsum0
        have hRneg : (WeierstrassCurve.Affine.Point.some X2 Y2 hN2 :
            Curve25519TwistPoint) =
            -(WeierstrassCurve.Affine.Point.some X1 Y1 hN1) := by
          subst X2
          subst Y2
          rw [WeierstrassCurve.Affine.Point.neg_some]
          simp [curve25519TwistWeierstrass, WeierstrassCurve.Affine.negY]
        rw [hRneg, add_neg_cancel]



lemma curve25519Twist_add_self_eq_zero_of_uCoord_eq_zero
    {P : Curve25519TwistPoint}
    (hP : curve25519TwistU? P = some 0) : P + P = 0 := by
  cases P with
  | zero => simp [curve25519TwistU?] at hP
  | some X Y h =>
    simp only [curve25519TwistU?_some] at hP
    have hXd : X / curve25519TwistD = 0 := Option.some.inj hP
    have hX : X = 0 := by
      field_simp [curve25519TwistD_ne_zero'] at hXd
      exact hXd
    have hEq : Y ^ 2 = X ^ 3 + (curve25519A * curve25519TwistD) * X ^ 2 +
        curve25519TwistD ^ 2 * X := by
      have h := h.left
      rw [WeierstrassCurve.Affine.equation_iff] at h
      simpa [curve25519TwistWeierstrass] using h
    have hy2 : Y ^ 2 = 0 := by simpa [hX] using hEq
    have hy0 : Y = 0 := sq_eq_zero_iff.mp hy2
    have hyneg : Y = (curve25519TwistWeierstrass).toAffine.negY X Y := by
      simp [curve25519TwistWeierstrass, WeierstrassCurve.Affine.negY, hX, hy0]
    exact WeierstrassCurve.Affine.Point.add_self_of_Y_eq hyneg

private lemma curve25519Twist_four_nsmul_eq_zero_of_uCoord_eq_some_of_sq_eq_one
    {P : Curve25519TwistPoint} {x : Curve25519Field}
    (hP : curve25519TwistU? P = some x) (hx : x ^ 2 = 1) :
    4 • P = 0 := by
  by_cases h2t : P + P = 0
  · have h2 : (2 : Nat) • P = 0 := by simpa [two_nsmul] using h2t
    rw [show (4 : Nat) = 2 + 2 by norm_num, add_nsmul, h2, zero_add]
  · have hdouble := curve25519Twist_double_uCoord hP h2t
    have hstep : curve25519TwistU? (P + P) = some 0 := by
      rw [hdouble]
      simp [hx]
    have h24 := curve25519Twist_add_self_eq_zero_of_uCoord_eq_zero hstep
    rw [show (4 : Nat) = 2 + 2 by norm_num, add_nsmul]
    simpa [two_nsmul] using h24

theorem curve25519TwistU_sq_ne_one_of_mem_zmultiples_of_odd
    {P Q : Curve25519TwistPoint}
    (hodd : Odd (addOrderOf P))
    (hQ : Q ∈ AddSubgroup.zmultiples P) (hQ0 : Q ≠ 0) :
    ∀ x, curve25519TwistU? Q = some x → x ^ 2 ≠ 1 := by
  intro x hx hx2
  have h4 := curve25519Twist_four_nsmul_eq_zero_of_uCoord_eq_some_of_sq_eq_one hx hx2
  exact hQ0 (eq_zero_of_four_nsmul_eq_zero_of_mem_zmultiples_of_odd hodd hQ h4)



theorem curve25519TwistStepGoodNZ_of_prefix
    {P : Curve25519TwistPoint} {q : Nat}
    (hP : P ≠ 0)
    (hQ2 : q • P = 0 ∨ q • P + q • P ≠ 0)
    (hR2 : (q + 1) • P = 0 ∨ (q + 1) • P + (q + 1) • P ≠ 0) :
    curve25519TwistStepGoodNZ (q • P) ((q + 1) • P) := by
  have hR_eq : (q + 1) • P = q • P + P := by
    rw [add_nsmul, one_nsmul]
  have hQRne : (q • P : Curve25519TwistPoint) ≠ (q + 1) • P := by
    intro h
    have hP0 : P = 0 := by
      have h1 : q • P + P = q • P := by
        rw [← hR_eq, h]
      have h2 : q • P + P = q • P + 0 := by simpa using h1
      exact add_left_cancel h2
    exact hP hP0
  by_cases hQ0 : q • P = 0
  · have hRne : (q + 1) • P ≠ 0 := by
      intro hR0
      have hP0 : P = 0 := by
        have : (q + 1) • P = q • P + P := hR_eq
        rw [hR0, hQ0, zero_add] at this
        exact this.symm
      exact hP hP0
    have hR2ne : (q + 1) • P + (q + 1) • P ≠ 0 := by
      rcases hR2 with h | h
      · exact (hRne h).elim
      · exact h
    exact Or.inl ⟨hQ0, hRne, hR2ne⟩
  · by_cases hR0 : (q + 1) • P = 0
    · have hQne : q • P ≠ 0 := hQ0
      have hQ2ne : q • P + q • P ≠ 0 := by
        rcases hQ2 with h | h
        · exact (hQ0 h).elim
        · exact h
      exact Or.inr (Or.inl ⟨hR0, hQne, hQ2ne⟩)
    · have hQne : q • P ≠ 0 := hQ0
      have hRne : (q + 1) • P ≠ 0 := hR0
      have hQ2ne : q • P + q • P ≠ 0 := by
        rcases hQ2 with h | h
        · exact (hQ0 h).elim
        · exact h
      have hR2ne : (q + 1) • P + (q + 1) • P ≠ 0 := by
        rcases hR2 with h | h
        · exact (hR0 h).elim
        · exact h
      have hQRne' : (q • P : Curve25519TwistPoint) ≠ (q + 1) • P := hQRne
      by_cases hsum : (q • P : Curve25519TwistPoint) + (q + 1) • P = 0
      · have h2q1 : (2 * q + 1) • P = 0 := by
          have hsum' : q • P + (q + 1) • P = (q + (q + 1)) • P := by
            rw [← add_nsmul]
          have h2q1' : q + (q + 1) = 2 * q + 1 := by omega
          rw [h2q1'] at hsum'
          rw [hsum'] at hsum
          exact hsum
        have hdvd : addOrderOf P ∣ 2 * q + 1 :=
          (addOrderOf_dvd_iff_nsmul_eq_zero).mpr h2q1
        have hodd : Odd (addOrderOf P) :=
          Odd.of_dvd_nat ⟨q, by omega⟩ hdvd
        have hQmem : q • P ∈ AddSubgroup.zmultiples P := by
          exact AddSubgroup.mem_zmultiples_iff.mpr ⟨(q : ℤ), by simp⟩
        have hxQ21 : ∀ x, curve25519TwistU? (q • P) = some x → x ^ 2 ≠ 1 :=
          curve25519TwistU_sq_ne_one_of_mem_zmultiples_of_odd hodd hQmem hQne
        exact Or.inr (Or.inr ⟨hQne, hRne, hQRne', hQ2ne, hR2ne,
          Or.inr ⟨hsum, hxQ21⟩⟩)
      · have hxne : curve25519TwistU? (q • P) ≠
            curve25519TwistU? ((q + 1) • P) := by
          intro hU
          exact hsum (curve25519Twist_add_eq_zero_of_uCoord_eq_of_ne hU hQRne')
        exact Or.inr (Or.inr ⟨hQne, hRne, hQRne', hQ2ne, hR2ne,
          Or.inl ⟨hxne, hsum⟩⟩)



theorem StepGoodNZ_of_prefix
    {K : Type*} [Field K] [DecidableEq K] {A : K}
    {P : MontgomeryCurve.Point A} {q : Nat}
    (hP : P ≠ 0)
    (hQ2 : q • P = 0 ∨ q • P + q • P ≠ 0)
    (hR2 : (q + 1) • P = 0 ∨ (q + 1) • P + (q + 1) • P ≠ 0) :
    StepGoodNZ (q • P) ((q + 1) • P) := by
  have hR_eq : (q + 1) • P = q • P + P := by
    rw [add_nsmul, one_nsmul]
  have hQRne : (q • P : MontgomeryCurve.Point A) ≠ (q + 1) • P := by
    intro h
    have hP0 : P = 0 := by
      have h1 : q • P + P = q • P := by
        rw [← hR_eq, h]
      have h2 : q • P + P = q • P + 0 := by simpa using h1
      exact add_left_cancel h2
    exact hP hP0
  by_cases hQ0 : q • P = 0
  · have hRne : (q + 1) • P ≠ 0 := by
      intro hR0
      have hP0 : P = 0 := by
        have : (q + 1) • P = q • P + P := hR_eq
        rw [hR0, hQ0, zero_add] at this
        exact this.symm
      exact hP hP0
    have hR2ne : (q + 1) • P + (q + 1) • P ≠ 0 := by
      rcases hR2 with h | h
      · exact (hRne h).elim
      · exact h
    exact Or.inl ⟨hQ0, hRne, hR2ne⟩
  · by_cases hR0 : (q + 1) • P = 0
    · have hQne : q • P ≠ 0 := hQ0
      have hQ2ne : q • P + q • P ≠ 0 := by
        rcases hQ2 with h | h
        · exact (hQ0 h).elim
        · exact h
      exact Or.inr (Or.inl ⟨hR0, hQne, hQ2ne⟩)
    · have hQne : q • P ≠ 0 := hQ0
      have hRne : (q + 1) • P ≠ 0 := hR0
      have hQ2ne : q • P + q • P ≠ 0 := by
        rcases hQ2 with h | h
        · exact (hQ0 h).elim
        · exact h
      have hR2ne : (q + 1) • P + (q + 1) • P ≠ 0 := by
        rcases hR2 with h | h
        · exact (hR0 h).elim
        · exact h
      have hQRne' : (q • P : MontgomeryCurve.Point A) ≠ (q + 1) • P := hQRne
      by_cases hsum : (q • P : MontgomeryCurve.Point A) + (q + 1) • P = 0
      · have h2q1 : (2 * q + 1) • P = 0 := by
          have hsum' : q • P + (q + 1) • P = (q + (q + 1)) • P := by
            rw [← add_nsmul]
          have h2q1' : q + (q + 1) = 2 * q + 1 := by omega
          rw [h2q1'] at hsum'
          rw [hsum'] at hsum
          exact hsum
        have hdvd : addOrderOf P ∣ 2 * q + 1 :=
          (addOrderOf_dvd_iff_nsmul_eq_zero).mpr h2q1
        have hodd : Odd (addOrderOf P) :=
          Odd.of_dvd_nat ⟨q, by omega⟩ hdvd
        have hQmem : q • P ∈ AddSubgroup.zmultiples P := by
          exact AddSubgroup.mem_zmultiples_iff.mpr ⟨(q : ℤ), by simp⟩
        have hxQ21 : ∀ x, MontgomeryCurve.Point.xCoord? (q • P) = some x → x ^ 2 ≠ 1 :=
          xCoord_sq_ne_one_of_mem_zmultiples_of_odd hodd hQmem hQne
        exact Or.inr (Or.inr ⟨hQne, hRne, hQRne', hQ2ne, hR2ne,
          Or.inr ⟨hsum, hxQ21⟩⟩)
      · have hxne : MontgomeryCurve.Point.xCoord? (q • P) ≠
            MontgomeryCurve.Point.xCoord? ((q + 1) • P) := by
          intro hU
          exact hsum (add_eq_zero_of_xCoord_eq_of_ne hU hQRne')
        exact Or.inr (Or.inr ⟨hQne, hRne, hQRne', hQ2ne, hR2ne,
          Or.inl ⟨hxne, hsum⟩⟩)



theorem curve25519Twist_ladderStep_projX_of_Q_two_torsion
    {Q R : Curve25519TwistPoint} {x1 xR zQ zR : Curve25519Field}
    (hQ0 : curve25519TwistU? Q = some 0)
    (hQ2 : Q + Q = 0)
    (hR : curve25519TwistU? R = some xR) (hxR : xR ≠ 0)
    (hD : curve25519TwistU? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hzQ : zQ ≠ 0) (hzR : zR ≠ 0) :
    let s := ladderStep curve25519A24 x1 ⟨zQ * 0, zQ, zR * xR, zR⟩
    projX s.x2 s.z2 = curve25519TwistU? (Q + Q) ∧
    projX s.x3 s.z3 = curve25519TwistU? (Q + R) ∧ s.x2 ≠ 0 := by
  dsimp only
  let s := ladderStep curve25519A24 x1 ⟨zQ * 0, zQ, zR * xR, zR⟩
  change projX s.x2 s.z2 = curve25519TwistU? (Q + Q) ∧
    projX s.x3 s.z3 = curve25519TwistU? (Q + R) ∧ s.x2 ≠ 0
  have h2 : (2 : Curve25519Field) ≠ 0 := curve25519Field_two_ne_zero
  have h4 : (4 : Curve25519Field) ≠ 0 := by
    have h4eq : (4 : Curve25519Field) = 2 * 2 := by norm_num
    rw [h4eq]
    exact mul_ne_zero h2 h2
  have haff := ladderStep_affine (A := curve25519A) (a24 := curve25519A24)
    (x1 := x1) (x2 := 0) (x3 := xR) curve25519A24_mul_four
  dsimp only at haff
  rcases haff with ⟨hx2aff, hz2aff, hx3aff, hz3aff⟩
  have hscale := ladderStep_scale (a24 := curve25519A24) (x1 := x1)
    ⟨0, 1, xR, 1⟩ (l := zQ) (μ := zR)
  dsimp only at hscale
  have hstep : s = ⟨zQ ^ 4, 0, 4 * zQ ^ 2 * zR ^ 2,
      4 * x1 * zQ ^ 2 * zR ^ 2 * xR ^ 2⟩ := by
    dsimp only [s]
    have hstate : (⟨zQ * 0, zQ, zR * xR, zR⟩ : LadderState Curve25519Field) =
        ⟨zQ * 0, zQ * 1, zR * xR, zR * 1⟩ := by simp
    rw [hstate, hscale, hx2aff, hz2aff, hx3aff, hz3aff]
    simp only [mul_zero]
    ring_nf
  have hadd := curve25519Twist_add_uCoord_of_sub_uCoord (P := Q) (Q := R)
    (uP := 0) (uQ := xR) (uD := x1) hQ0 hR (Ne.symm hxR) hD hx1
  have hproj2 : projX (zQ ^ 4) 0 = curve25519TwistU? (Q + Q) := by
    rw [hQ2, curve25519TwistU?_zero]
    simp [projX]
  have hz3 : 4 * x1 * zQ ^ 2 * zR ^ 2 * xR ^ 2 ≠ 0 := by
    exact mul_ne_zero (mul_ne_zero (mul_ne_zero (mul_ne_zero h4 hx1)
      (pow_ne_zero 2 hzQ)) (pow_ne_zero 2 hzR)) (pow_ne_zero 2 hxR)
  have hproj3 : projX (4 * zQ ^ 2 * zR ^ 2)
      (4 * x1 * zQ ^ 2 * zR ^ 2 * xR ^ 2) = curve25519TwistU? (Q + R) := by
    rw [hadd, projX_eq_some]
    constructor
    · exact hz3
    · field_simp [hzQ, hzR, hx1, hxR, h4]
      ring
  refine ⟨?_, ?_, ?_⟩
  · rw [hstep]
    exact hproj2
  · rw [hstep]
    exact hproj3
  · rw [hstep]
    exact pow_ne_zero 4 hzQ



theorem curve25519Twist_ladderStep_repNZ_of_Q_two_torsion
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {x1 xR : Curve25519Field}
    (hQ2 : Q + Q = 0) (hQne : Q ≠ 0)
    (hR : curve25519TwistU? R = some xR) (hxR : xR ≠ 0)
    (hQR : Q ≠ R)
    (hD : curve25519TwistU? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hstate : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderStep curve25519A24 x1 s) (Q + Q) (Q + R) := by
  have hQ0 : curve25519TwistU? Q = some 0 :=
    curve25519Twist_two_torsion_uCoord_eq_zero hQ2 hQne
  have hQRsum : Q + R ≠ 0 := by
    intro hsum
    have hRneg : R = -Q := eq_neg_of_add_eq_zero_right hsum
    have hR_eq_Q : R = Q := by
      rw [hRneg, (eq_neg_of_add_eq_zero_left hQ2).symm]
    exact hQR hR_eq_Q.symm
  have hprojQ : projX s.x2 s.z2 = some 0 := by
    simpa [curve25519TwistRepNZ, curve25519TwistRep, hQ0] using hstate.1.1
  have hprojR : projX s.x3 s.z3 = some xR := by
    simpa [curve25519TwistRepNZ, curve25519TwistRep, hR] using hstate.1.2
  obtain ⟨hzQ, hdivQ⟩ := projX_eq_some.mp hprojQ
  obtain ⟨hzR, hdivR⟩ := projX_eq_some.mp hprojR
  have hxQeq : s.x2 = (0 : Curve25519Field) * s.z2 := (div_eq_iff hzQ).mp hdivQ
  have hxReq : s.x3 = xR * s.z3 := (div_eq_iff hzR).mp hdivR
  have hs_eq : s = ⟨s.z2 * 0, s.z2, s.z3 * xR, s.z3⟩ := by
    ext <;> simp [hxQeq, hxReq, mul_comm]
  have hcore := curve25519Twist_ladderStep_projX_of_Q_two_torsion
    (Q := Q) (R := R) (x1 := x1) (xR := xR) (zQ := s.z2) (zR := s.z3)
    hQ0 hQ2 hR hxR hD hx1 hzQ hzR
  dsimp only at hcore
  have hcore' : projX (ladderStep curve25519A24 x1 s).x2
        (ladderStep curve25519A24 x1 s).z2 = curve25519TwistU? (Q + Q) ∧
      projX (ladderStep curve25519A24 x1 s).x3
        (ladderStep curve25519A24 x1 s).z3 = curve25519TwistU? (Q + R) ∧
      (ladderStep curve25519A24 x1 s).x2 ≠ 0 := by
    rw [hs_eq]
    exact hcore
  refine ⟨⟨hcore'.1, hcore'.2.1⟩, ?_, ?_⟩
  · intro _
    exact hcore'.2.2
  · intro hsum
    exact (hQRsum hsum).elim

theorem ladderStep_projX_of_Q_two_torsion
    {Q R : MontgomeryCurve.Point curve25519A} {x1 xR zQ zR : Curve25519Field}
    (hQ0 : MontgomeryCurve.Point.xCoord? Q = some 0)
    (hQ2 : Q + Q = 0)
    (hR : MontgomeryCurve.Point.xCoord? R = some xR) (hxR : xR ≠ 0)
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hzQ : zQ ≠ 0) (hzR : zR ≠ 0) :
    let s := ladderStep curve25519A24 x1 ⟨zQ * 0, zQ, zR * xR, zR⟩
    projX s.x2 s.z2 = MontgomeryCurve.Point.xCoord? (Q + Q) ∧
    projX s.x3 s.z3 = MontgomeryCurve.Point.xCoord? (Q + R) ∧ s.x2 ≠ 0 := by
  dsimp only
  let s := ladderStep curve25519A24 x1 ⟨zQ * 0, zQ, zR * xR, zR⟩
  change projX s.x2 s.z2 = MontgomeryCurve.Point.xCoord? (Q + Q) ∧
    projX s.x3 s.z3 = MontgomeryCurve.Point.xCoord? (Q + R) ∧ s.x2 ≠ 0
  have h2 : (2 : Curve25519Field) ≠ 0 := curve25519Field_two_ne_zero
  have h4 : (4 : Curve25519Field) ≠ 0 := by
    have h4eq : (4 : Curve25519Field) = 2 * 2 := by norm_num
    rw [h4eq]
    exact mul_ne_zero h2 h2
  have haff := ladderStep_affine (A := curve25519A) (a24 := curve25519A24)
    (x1 := x1) (x2 := 0) (x3 := xR) curve25519A24_mul_four
  dsimp only at haff
  rcases haff with ⟨hx2aff, hz2aff, hx3aff, hz3aff⟩
  have hscale := ladderStep_scale (a24 := curve25519A24) (x1 := x1)
    ⟨0, 1, xR, 1⟩ (l := zQ) (μ := zR)
  dsimp only at hscale
  have hstep : s = ⟨zQ ^ 4, 0, 4 * zQ ^ 2 * zR ^ 2,
      4 * x1 * zQ ^ 2 * zR ^ 2 * xR ^ 2⟩ := by
    dsimp only [s]
    have hstate : (⟨zQ * 0, zQ, zR * xR, zR⟩ : LadderState Curve25519Field) =
        ⟨zQ * 0, zQ * 1, zR * xR, zR * 1⟩ := by simp
    rw [hstate, hscale, hx2aff, hz2aff, hx3aff, hz3aff]
    simp only [mul_zero]
    ring_nf
  have hadd := montgomery_add_xCoord_of_xCoord_sub (P := Q) (Q := R)
    (x1 := 0) (x2 := xR) (xd := x1) hQ0 hR (Ne.symm hxR) hD hx1
  have hproj2 : projX (zQ ^ 4) 0 = MontgomeryCurve.Point.xCoord? (Q + Q) := by
    rw [hQ2]
    simp [projX]
  have hz3 : 4 * x1 * zQ ^ 2 * zR ^ 2 * xR ^ 2 ≠ 0 :=
    mul_ne_zero (mul_ne_zero (mul_ne_zero (mul_ne_zero h4 hx1)
      (pow_ne_zero 2 hzQ)) (pow_ne_zero 2 hzR)) (pow_ne_zero 2 hxR)
  have hproj3 : projX (4 * zQ ^ 2 * zR ^ 2)
      (4 * x1 * zQ ^ 2 * zR ^ 2 * xR ^ 2) =
      MontgomeryCurve.Point.xCoord? (Q + R) := by
    rw [hadd, projX_eq_some]
    constructor
    · exact hz3
    · field_simp [hzQ, hzR, hx1, hxR, h4]
      ring
  refine ⟨?_, ?_, ?_⟩
  · rw [hstep]
    exact hproj2
  · rw [hstep]
    exact hproj3
  · rw [hstep]
    exact pow_ne_zero 4 hzQ

theorem ladderStep_repNZ_of_Q_two_torsion
    {Q R : MontgomeryCurve.Point curve25519A} {s : LadderState Curve25519Field}
    {x1 xR : Curve25519Field}
    (hQ2 : Q + Q = 0) (hQne : Q ≠ 0)
    (hR : MontgomeryCurve.Point.xCoord? R = some xR) (hxR : xR ≠ 0)
    (hQR : Q ≠ R)
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hstate : LadderState.repNZ s Q R) :
    LadderState.repNZ (ladderStep curve25519A24 x1 s) (Q + Q) (Q + R) := by
  have hQ0 : MontgomeryCurve.Point.xCoord? Q = some 0 :=
    montgomery_two_torsion_xCoord_eq_zero hQ2 hQne
  have hQRsum : Q + R ≠ 0 := by
    intro hsum
    have hRneg : R = -Q := eq_neg_of_add_eq_zero_right hsum
    have hR_eq_Q : R = Q := by
      rw [hRneg, (eq_neg_of_add_eq_zero_left hQ2).symm]
    exact hQR hR_eq_Q.symm
  have hprojQ : projX s.x2 s.z2 = some 0 := by
    simpa [LadderState.repNZ, LadderState.rep, hQ0] using hstate.1.1
  have hprojR : projX s.x3 s.z3 = some xR := by
    simpa [LadderState.repNZ, LadderState.rep, hR] using hstate.1.2
  obtain ⟨hzQ, hdivQ⟩ := projX_eq_some.mp hprojQ
  obtain ⟨hzR, hdivR⟩ := projX_eq_some.mp hprojR
  have hxQeq : s.x2 = (0 : Curve25519Field) * s.z2 := (div_eq_iff hzQ).mp hdivQ
  have hxReq : s.x3 = xR * s.z3 := (div_eq_iff hzR).mp hdivR
  have hs_eq : s = ⟨s.z2 * 0, s.z2, s.z3 * xR, s.z3⟩ := by
    ext <;> simp [hxQeq, hxReq, mul_comm]
  have hcore := ladderStep_projX_of_Q_two_torsion
    (Q := Q) (R := R) (x1 := x1) (xR := xR) (zQ := s.z2) (zR := s.z3)
    hQ0 hQ2 hR hxR hD hx1 hzQ hzR
  dsimp only at hcore
  have hcore' : projX (ladderStep curve25519A24 x1 s).x2
        (ladderStep curve25519A24 x1 s).z2 = MontgomeryCurve.Point.xCoord? (Q + Q) ∧
      projX (ladderStep curve25519A24 x1 s).x3
        (ladderStep curve25519A24 x1 s).z3 = MontgomeryCurve.Point.xCoord? (Q + R) ∧
      (ladderStep curve25519A24 x1 s).x2 ≠ 0 := by
    rw [hs_eq]
    exact hcore
  refine ⟨⟨hcore'.1, hcore'.2.1⟩, ?_, ?_⟩
  · intro _
    exact hcore'.2.2
  · intro hsum
    exact (hQRsum hsum).elim

/-- Prefix-complete step condition.  It extends `StepGoodNZ` by allowing the
first point to be a nonzero 2-torsion point (and allowing the second point to
be 2-torsion in the main branch).  Every prefix pair `(q P, (q + 1) P)` of a
point `P` with `P ≠ 0` and `P + P ≠ 0` satisfies this condition
(`StepGoodAll_of_prefix`), which is enough for the unconditional ladder
correctness proofs. -/
def StepGoodAll {K : Type*} [Field K] [DecidableEq K] {A : K}
    (Q R : MontgomeryCurve.Point A) : Prop :=
  (Q = 0 ∧ R ≠ 0 ∧ R + R ≠ 0) ∨
  (R = 0 ∧ Q ≠ 0 ∧ Q + Q ≠ 0) ∨
  (Q ≠ 0 ∧ R ≠ 0 ∧ Q ≠ R ∧
    ((Q + Q = 0 ∧ R + R ≠ 0) ∨
      (Q + Q ≠ 0 ∧
        ((MontgomeryCurve.Point.xCoord? Q ≠ MontgomeryCurve.Point.xCoord? R ∧ Q + R ≠ 0) ∨
          (Q + R = 0 ∧ ∀ x, MontgomeryCurve.Point.xCoord? Q = some x → x ^ 2 ≠ 1)))))

theorem StepGoodAll_symm {K : Type*} [Field K] [DecidableEq K] {A : K}
    {Q R : MontgomeryCurve.Point A} (h : StepGoodAll Q R) : StepGoodAll R Q := by
  rcases h with h | h | h
  · exact Or.inr (Or.inl h)
  · exact Or.inl h
  · rcases h with ⟨hQne, hRne, hQRne, hx⟩
    by_cases hQ2 : Q + Q = 0
    · have hR2ne : R + R ≠ 0 := by
        rcases hx with hx | hx
        · exact hx.2
        · exact (hx.1 hQ2).elim
      refine Or.inr (Or.inr ⟨hRne, hQne, hQRne.symm, Or.inr ⟨hR2ne, ?_⟩⟩)
      refine Or.inl ⟨?_, ?_⟩
      · intro hxeq
        have hsumRQ : R + Q = 0 :=
          add_eq_zero_of_xCoord_eq_of_ne (Q := R) (R := Q) hxeq hQRne.symm
        have hRneg : R = -Q := eq_neg_of_add_eq_zero_right (by simpa [add_comm] using hsumRQ)
        have hR_eq_Q : R = Q := by
          rw [hRneg, (eq_neg_of_add_eq_zero_left hQ2).symm]
        exact hQRne hR_eq_Q.symm
      · intro hsumRQ
        have hRneg : R = -Q := eq_neg_of_add_eq_zero_right (by simpa [add_comm] using hsumRQ)
        have hR_eq_Q : R = Q := by
          rw [hRneg, (eq_neg_of_add_eq_zero_left hQ2).symm]
        exact hQRne hR_eq_Q.symm
    · have hxmain : (MontgomeryCurve.Point.xCoord? Q ≠ MontgomeryCurve.Point.xCoord? R ∧ Q + R ≠ 0) ∨
          (Q + R = 0 ∧ ∀ x, MontgomeryCurve.Point.xCoord? Q = some x → x ^ 2 ≠ 1) := by
        rcases hx with hx | hx
        · exact (hQ2 hx.1).elim
        · exact hx.2
      by_cases hR2 : R + R = 0
      · refine Or.inr (Or.inr ⟨hRne, hQne, hQRne.symm, Or.inl ⟨hR2, hQ2⟩⟩)
      · refine Or.inr (Or.inr ⟨hRne, hQne, hQRne.symm, Or.inr ⟨hR2, ?_⟩⟩)
        rcases hxmain with hx | hx
        · exact Or.inl ⟨Ne.symm hx.1, by simpa [add_comm] using hx.2⟩
        · refine Or.inr ⟨by simpa [add_comm] using hx.1, ?_⟩
          have hxcoord : MontgomeryCurve.Point.xCoord? R = MontgomeryCurve.Point.xCoord? Q :=
            xCoord_eq_of_add_eq_zero hx.1
          intro x hxR
          exact hx.2 x (by rwa [hxcoord] at hxR)

theorem ladderStep_repNZ_all
    {Q R : MontgomeryCurve.Point curve25519A} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hgood : StepGoodAll Q R)
    (hstate : LadderState.repNZ s Q R) :
    LadderState.repNZ (ladderStep curve25519A24 x1 s) (Q + Q) (Q + R) := by
  have h2 : (2 : Curve25519Field) ≠ 0 := curve25519Field_two_ne_zero
  rcases hgood with h | h | h
  · exact ladderStep_repNZ h2 curve25519A24_mul_four hx1 (Or.inl h) hD hstate
  · exact ladderStep_repNZ h2 curve25519A24_mul_four hx1 (Or.inr (Or.inl h)) hD hstate
  · rcases h with ⟨hQne, hRne, hQRne, hx⟩
    by_cases hQ2 : Q + Q = 0
    · have hR2ne : R + R ≠ 0 := by
        rcases hx with hx | hx
        · exact hx.2
        · exact (hx.1 hQ2).elim
      have hRnone : MontgomeryCurve.Point.xCoord? R ≠ none := by
        intro hnone
        apply hRne
        cases R with
        | zero => rfl
        | some => simp [MontgomeryCurve.Point.xCoord?] at hnone
      rcases (Option.ne_none_iff_exists.mp hRnone) with ⟨xR, hxR⟩
      have hRsome : MontgomeryCurve.Point.xCoord? R = some xR := hxR.symm
      have hxR0 : xR ≠ 0 := by
        intro hx0
        have hR0x : MontgomeryCurve.Point.xCoord? R = some 0 := by
          rw [hRsome, hx0]
        exact hR2ne (montgomery_add_self_eq_zero_of_xCoord_eq_zero hR0x)
      exact ladderStep_repNZ_of_Q_two_torsion hQ2 hQne hRsome hxR0 hQRne hD hx1 hstate
    · have hmain : (MontgomeryCurve.Point.xCoord? Q ≠ MontgomeryCurve.Point.xCoord? R ∧ Q + R ≠ 0) ∨
          (Q + R = 0 ∧ ∀ x, MontgomeryCurve.Point.xCoord? Q = some x → x ^ 2 ≠ 1) := by
        rcases hx with hx | hx
        · exact (hQ2 hx.1).elim
        · exact hx.2
      by_cases hR2 : R + R = 0
      · have hsum : Q + R ≠ 0 := by
          intro hsum
          have hRneg : R = -Q := eq_neg_of_add_eq_zero_right hsum
          have hR2eq : R + R = -(Q + Q) := by rw [hRneg]; abel
          have hQ2zero : Q + Q = 0 := by
            rw [hR2eq] at hR2
            exact neg_eq_zero.mp hR2
          exact hQ2 hQ2zero
        have hxQR : MontgomeryCurve.Point.xCoord? Q ≠ MontgomeryCurve.Point.xCoord? R := by
          intro hxeq
          exact hsum (add_eq_zero_of_xCoord_eq_of_ne hxeq hQRne)
        have hrep := ladderStep_rep h2 curve25519A24_mul_four hx1 hQne hRne hQ2 hxQR hD hstate.1
        exact LadderState.rep_toRepNZ hQ2 hsum hrep
      · exact ladderStep_repNZ h2 curve25519A24_mul_four hx1
          (Or.inr (Or.inr ⟨hQne, hRne, hQRne, hQ2, hR2, hmain⟩)) hD hstate



theorem ladderStepBit_false_all
    {Q R : MontgomeryCurve.Point curve25519A} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hgood : StepGoodAll Q R)
    (hstate : LadderState.repNZ s Q R) :
    LadderState.repNZ (ladderStepBit curve25519A24 x1 false s) (Q + Q) (Q + R) := by
  simpa [ladderStepBit, ladderCswap] using ladderStep_repNZ_all hD hx1 hgood hstate

theorem ladderStepBit_true_all
    {Q R : MontgomeryCurve.Point curve25519A} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hD : MontgomeryCurve.Point.xCoord? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hgood : StepGoodAll Q R)
    (hstate : LadderState.repNZ s Q R) :
    LadderState.repNZ (ladderStepBit curve25519A24 x1 true s) (R + Q) (R + R) := by
  have hswap : LadderState.repNZ (ladderCswap s true) R Q :=
    LadderState.repNZ_cswap_true hstate
  have hgood' : StepGoodAll R Q := StepGoodAll_symm hgood
  have hD' : MontgomeryCurve.Point.xCoord? (R - Q) = some x1 := by
    rw [xCoord_sub_swap, hD]
  have hstep := ladderStep_repNZ_all (Q := R) (R := Q) (s := ladderCswap s true)
    (x1 := x1) hD' hx1 hgood' hswap
  have hcswap := LadderState.repNZ_cswap_true hstep
  simpa [ladderStepBit] using hcswap

theorem StepGoodAll_of_prefix
    {P : MontgomeryCurve.Point curve25519A} {q : Nat}
    (hP : P ≠ 0) (hP2 : P + P ≠ 0) :
    StepGoodAll (q • P) ((q + 1) • P) := by
  have hR_eq : (q + 1) • P = q • P + P := by
    rw [add_nsmul, one_nsmul]
  have hQRne : (q • P : MontgomeryCurve.Point curve25519A) ≠ (q + 1) • P := by
    intro h
    have hP0 : P = 0 := by
      have h1 : q • P + P = q • P := by
        rw [← hR_eq, h]
      have h2 : q • P + P = q • P + 0 := by simpa using h1
      exact add_left_cancel h2
    exact hP hP0
  by_cases hQ0 : q • P = 0
  · have hRne : (q + 1) • P ≠ 0 := by
      intro hR0
      have hP0 : P = 0 := by
        have : (q + 1) • P = q • P + P := hR_eq
        rw [hR0, hQ0, zero_add] at this
        exact this.symm
      exact hP hP0
    have hR2ne : (q + 1) • P + (q + 1) • P ≠ 0 := by
      have hR_eq_P : (q + 1) • P = P := by rw [hR_eq, hQ0, zero_add]
      rw [hR_eq_P]
      exact hP2
    exact Or.inl ⟨hQ0, hRne, hR2ne⟩
  · by_cases hR0 : (q + 1) • P = 0
    · have hQne : q • P ≠ 0 := hQ0
      have hQ2ne : q • P + q • P ≠ 0 := by
        have hQ_eq : q • P = -P := by
          have h1 : q • P + P = 0 := by rw [← hR_eq, hR0]
          exact eq_neg_of_add_eq_zero_left h1
        rw [hQ_eq]
        have : (-P) + (-P) = -(P + P) := by abel
        rw [this]
        exact neg_ne_zero.mpr hP2
      exact Or.inr (Or.inl ⟨hR0, hQne, hQ2ne⟩)
    · have hQne : q • P ≠ 0 := hQ0
      have hRne : (q + 1) • P ≠ 0 := hR0
      have hQRne' : (q • P : MontgomeryCurve.Point curve25519A) ≠ (q + 1) • P := hQRne
      by_cases hQ2 : q • P + q • P = 0
      · have hR2ne : (q + 1) • P + (q + 1) • P ≠ 0 := by
          intro hR2zero
          have hQ0x : MontgomeryCurve.Point.xCoord? (q • P) = some 0 :=
            montgomery_two_torsion_xCoord_eq_zero hQ2 hQne
          have hR0x : MontgomeryCurve.Point.xCoord? ((q + 1) • P) = some 0 :=
            montgomery_two_torsion_xCoord_eq_zero hR2zero hRne
          have hsum : (q • P) + ((q + 1) • P) = 0 :=
            add_eq_zero_of_xCoord_eq_of_ne (by rw [hQ0x, hR0x]) hQRne'
          have hR_eq_Q : (q + 1) • P = q • P := by
            rw [eq_neg_of_add_eq_zero_right hsum, (eq_neg_of_add_eq_zero_left hQ2).symm]
          exact hQRne' hR_eq_Q.symm
        exact Or.inr (Or.inr ⟨hQne, hRne, hQRne', Or.inl ⟨hQ2, hR2ne⟩⟩)
      · by_cases hsum : (q • P) + ((q + 1) • P) = 0
        · have h2q1 : (2 * q + 1) • P = 0 := by
            have hsum' : q • P + (q + 1) • P = (q + (q + 1)) • P := by
              rw [← add_nsmul]
            have h2q1' : q + (q + 1) = 2 * q + 1 := by omega
            rw [h2q1'] at hsum'
            rw [hsum'] at hsum
            exact hsum
          have hdvd : addOrderOf P ∣ 2 * q + 1 :=
            (addOrderOf_dvd_iff_nsmul_eq_zero).mpr h2q1
          have hodd : Odd (addOrderOf P) :=
            Odd.of_dvd_nat ⟨q, by omega⟩ hdvd
          have hQmem : q • P ∈ AddSubgroup.zmultiples P :=
            AddSubgroup.mem_zmultiples_iff.mpr ⟨(q : ℤ), by simp⟩
          have hxQ21 : ∀ x, MontgomeryCurve.Point.xCoord? (q • P) = some x → x ^ 2 ≠ 1 :=
            xCoord_sq_ne_one_of_mem_zmultiples_of_odd hodd hQmem hQne
          exact Or.inr (Or.inr ⟨hQne, hRne, hQRne',
            Or.inr ⟨hQ2, Or.inr ⟨hsum, hxQ21⟩⟩⟩)
        · have hxne : MontgomeryCurve.Point.xCoord? (q • P) ≠
              MontgomeryCurve.Point.xCoord? ((q + 1) • P) := by
            intro hU
            exact hsum (add_eq_zero_of_xCoord_eq_of_ne hU hQRne')
          exact Or.inr (Or.inr ⟨hQne, hRne, hQRne',
            Or.inr ⟨hQ2, Or.inl ⟨hxne, hsum⟩⟩⟩)



theorem ladderLoop_repNZ_all_aux
    {P : MontgomeryCurve.Point curve25519A} {x1 : Curve25519Field}
    (hP : MontgomeryCurve.Point.xCoord? P = some x1) (hx1 : x1 ≠ 0) (k : Nat) :
    ∀ (n : Nat), n ≤ 254 → ∀ (s : LadderState Curve25519Field),
      (∀ j, j < n → StepGoodAll
        ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P)) →
      LadderState.repNZ s ((k / 2 ^ n) • P) (((k / 2 ^ n) + 1) • P) →
      LadderState.repNZ (ladderLoop curve25519A24 x1 k n s) (k • P) ((k + 1) • P) := by
  intro n
  induction n with
  | zero =>
    intro _ s _ hs
    simpa [ladderLoop] using hs
  | succ n ih =>
    intro hn s hgood hs
    rw [ladderLoop]
    have hg : StepGoodAll ((k / 2 ^ (n + 1)) • P)
        (((k / 2 ^ (n + 1)) + 1) • P) :=
      hgood n (Nat.lt_succ_self n)
    have hgoodn : ∀ j, j < n → StepGoodAll
        ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P) :=
      fun j hj => hgood j (Nat.lt_succ_of_lt hj)
    have hD : MontgomeryCurve.Point.xCoord?
        (((k / 2 ^ (n + 1)) • P) - (((k / 2 ^ (n + 1)) + 1) • P)) = some x1 := by
      rw [nsmul_sub_succ, xCoord_neg, hP]
    by_cases hb : k.testBit n
    · have hstep := ladderStepBit_true_all (Q := (k / 2 ^ (n + 1)) • P)
          (R := ((k / 2 ^ (n + 1)) + 1) • P) (s := s) (x1 := x1)
          hD hx1 hg hs
      rw [nsmul_succ_add, nsmul_succ_add_succ] at hstep
      have hkdiv : k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) + 1 := by
        simpa [hb] using prefix_eq k n
      have hkdiv1 : (k / 2 ^ n) + 1 = 2 * (k / 2 ^ (n + 1)) + 2 := by omega
      rw [← hkdiv, ← hkdiv1] at hstep
      rw [hb]
      exact ih (by omega) (ladderStepBit curve25519A24 x1 true s) hgoodn hstep
    · have hstep := ladderStepBit_false_all (Q := (k / 2 ^ (n + 1)) • P)
          (R := ((k / 2 ^ (n + 1)) + 1) • P) (s := s) (x1 := x1)
          hD hx1 hg hs
      rw [nsmul_add_self, nsmul_add_succ] at hstep
      have hkdiv : k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) := by
        simpa [hb] using prefix_eq k n
      have hkdiv1 : (k / 2 ^ n) + 1 = 2 * (k / 2 ^ (n + 1)) + 1 := by omega
      rw [← hkdiv] at hstep
      have hbF : k.testBit n = false := (Bool.eq_false_iff).mpr hb
      rw [hbF]
      exact ih (by omega) (ladderStepBit curve25519A24 x1 false s) hgoodn hstep

theorem ladderLoop_correctNZ_all
    {P : MontgomeryCurve.Point curve25519A} {x1 : Curve25519Field}
    (hP : MontgomeryCurve.Point.xCoord? P = some x1) (hx1 : x1 ≠ 0)
    (hP2 : P + P ≠ 0)
    (k : Nat) (hk : k < 2 ^ 255) (hb : k.testBit 254 = true) :
    LadderState.repNZ (ladderLoop curve25519A24 x1 k 255 (ladderInit x1))
      (k • P) ((k + 1) • P) := by
  have hkdiv : k / 2 ^ 254 = 1 := div_two_pow_254_eq_one hk hb
  have hPne : P ≠ 0 := by
    intro h0
    rw [h0, MontgomeryCurve.Point.xCoord?_zero] at hP
    simp at hP
  have hrep := ladderStepBit_true_init_rep
    (K := Curve25519Field) (A := curve25519A) (a24 := curve25519A24)
    curve25519Field_two_ne_zero curve25519A24_mul_four hP hx1 hP2
  have hs1 : LadderState.repNZ
      (ladderStepBit curve25519A24 x1 true (ladderInit x1))
      ((k / 2 ^ 254) • P) (((k / 2 ^ 254) + 1) • P) := by
    rw [hkdiv]
    simpa [two_nsmul] using (LadderState.rep_toRepNZ hPne hP2 hrep)
  have hgood' : ∀ j, j < 254 → StepGoodAll
      ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P) :=
    fun _ _ => StepGoodAll_of_prefix (P := P) hPne hP2
  rw [ladderLoop, hb]
  exact ladderLoop_repNZ_all_aux hP hx1 k 254 (by omega)
    (ladderStepBit curve25519A24 x1 true (ladderInit x1)) hgood' hs1

theorem x25519Core_eq_xCoord_all
    (n : Nat) (u : Curve25519Field) (hu : u ≠ 0)
    {P : MontgomeryCurve.Point curve25519A}
    (hP : MontgomeryCurve.Point.xCoord? P = some u) (hP2 : P + P ≠ 0) :
    (clampScalar n • P = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
    ∃ x, MontgomeryCurve.Point.xCoord? (clampScalar n • P) = some x ∧
      x25519Core (clampScalar n) u = x := by
  have hloop := ladderLoop_correctNZ_all hP hu hP2
    (clampScalar n) (clampScalar_lt n) (clampScalar_testBit_254 n)
  have hcore : x25519Core (clampScalar n) u =
      (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).x2 *
        (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).z2⁻¹ := by
    simp only [x25519Core, ladderCore_eq_ladderLoop]
  cases hx : MontgomeryCurve.Point.xCoord? (clampScalar n • P) with
  | none =>
    have hP0 : clampScalar n • P = 0 := (xCoord?_eq_none).mp hx
    have hz : (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).z2 = 0 := by
      have h := hloop.1.1
      rw [hx] at h
      by_contra hz
      simp [projX, hz] at h
    left
    refine ⟨hP0, ?_⟩
    rw [hcore, hz, inv_zero, mul_zero]
  | some x =>
    have hproj := hloop.1.1
    rw [hx] at hproj
    obtain ⟨hz, hdiv⟩ := projX_eq_some.mp hproj
    right
    refine ⟨x, rfl, ?_⟩
    rw [hcore]
    rw [← hdiv]
    field_simp



/-- The twist analogue of `StepGoodAll`.  Every prefix pair `(q P, (q + 1) P)`
of a nonzero non-2-torsion twist point satisfies it
(`curve25519TwistStepGoodAll_of_prefix`). -/
def curve25519TwistStepGoodAll (Q R : Curve25519TwistPoint) : Prop :=
  (Q = 0 ∧ R ≠ 0 ∧ R + R ≠ 0) ∨
  (R = 0 ∧ Q ≠ 0 ∧ Q + Q ≠ 0) ∨
  (Q ≠ 0 ∧ R ≠ 0 ∧ Q ≠ R ∧
    ((Q + Q = 0 ∧ R + R ≠ 0) ∨
      (Q + Q ≠ 0 ∧
        ((curve25519TwistU? Q ≠ curve25519TwistU? R ∧ Q + R ≠ 0) ∨
          (Q + R = 0 ∧ ∀ x, curve25519TwistU? Q = some x → x ^ 2 ≠ 1)))))

theorem curve25519TwistStepGoodAll_symm {Q R : Curve25519TwistPoint}
    (h : curve25519TwistStepGoodAll Q R) : curve25519TwistStepGoodAll R Q := by
  rcases h with h | h | h
  · exact Or.inr (Or.inl h)
  · exact Or.inl h
  · rcases h with ⟨hQne, hRne, hQRne, hx⟩
    by_cases hQ2 : Q + Q = 0
    · have hR2ne : R + R ≠ 0 := by
        rcases hx with hx | hx
        · exact hx.2
        · exact (hx.1 hQ2).elim
      refine Or.inr (Or.inr ⟨hRne, hQne, hQRne.symm, Or.inr ⟨hR2ne, ?_⟩⟩)
      refine Or.inl ⟨?_, ?_⟩
      · intro hxeq
        have hsumRQ : R + Q = 0 :=
          curve25519Twist_add_eq_zero_of_uCoord_eq_of_ne
            (Q := R) (R := Q) hxeq hQRne.symm
        have hRneg : R = -Q := eq_neg_of_add_eq_zero_right (by simpa [add_comm] using hsumRQ)
        have hR_eq_Q : R = Q := by
          rw [hRneg, (eq_neg_of_add_eq_zero_left hQ2).symm]
        exact hQRne hR_eq_Q.symm
      · intro hsumRQ
        have hRneg : R = -Q := eq_neg_of_add_eq_zero_right (by simpa [add_comm] using hsumRQ)
        have hR_eq_Q : R = Q := by
          rw [hRneg, (eq_neg_of_add_eq_zero_left hQ2).symm]
        exact hQRne hR_eq_Q.symm
    · have hxmain : (curve25519TwistU? Q ≠ curve25519TwistU? R ∧ Q + R ≠ 0) ∨
          (Q + R = 0 ∧ ∀ x, curve25519TwistU? Q = some x → x ^ 2 ≠ 1) := by
        rcases hx with hx | hx
        · exact (hQ2 hx.1).elim
        · exact hx.2
      by_cases hR2 : R + R = 0
      · refine Or.inr (Or.inr ⟨hRne, hQne, hQRne.symm, Or.inl ⟨hR2, hQ2⟩⟩)
      · refine Or.inr (Or.inr ⟨hRne, hQne, hQRne.symm, Or.inr ⟨hR2, ?_⟩⟩)
        rcases hxmain with hx | hx
        · exact Or.inl ⟨Ne.symm hx.1, by simpa [add_comm] using hx.2⟩
        · refine Or.inr ⟨by simpa [add_comm] using hx.1, ?_⟩
          have hxcoord : curve25519TwistU? R = curve25519TwistU? Q :=
            curve25519TwistU?_eq_of_add_eq_zero hx.1
          intro x hxR
          exact hx.2 x (by rwa [hxcoord] at hxR)

theorem curve25519Twist_ladderStep_repNZ_all
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hD : curve25519TwistU? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hgood : curve25519TwistStepGoodAll Q R)
    (hstate : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderStep curve25519A24 x1 s) (Q + Q) (Q + R) := by
  rcases hgood with h | h | h
  · exact curve25519Twist_ladderStep_repNZ hD hx1 (Or.inl h) hstate
  · exact curve25519Twist_ladderStep_repNZ hD hx1 (Or.inr (Or.inl h)) hstate
  · rcases h with ⟨hQne, hRne, hQRne, hx⟩
    have hQnone : curve25519TwistU? Q ≠ none := by
      intro hnone
      exact hQne ((curve25519TwistU?_eq_none_iff Q).mp hnone)
    rcases (Option.ne_none_iff_exists.mp hQnone) with ⟨xQ, hxQ⟩
    have hQsome : curve25519TwistU? Q = some xQ := hxQ.symm
    have hRnone : curve25519TwistU? R ≠ none := by
      intro hnone
      exact hRne ((curve25519TwistU?_eq_none_iff R).mp hnone)
    rcases (Option.ne_none_iff_exists.mp hRnone) with ⟨xR, hxR⟩
    have hRsome : curve25519TwistU? R = some xR := hxR.symm
    by_cases hQ2 : Q + Q = 0
    · have hR2ne : R + R ≠ 0 := by
        rcases hx with hx | hx
        · exact hx.2
        · exact (hx.1 hQ2).elim
      have hxR0 : xR ≠ 0 := by
        intro hx0
        have hR0 : curve25519TwistU? R = some 0 := by rw [hRsome, hx0]
        exact hR2ne (curve25519Twist_add_self_eq_zero_of_uCoord_eq_zero hR0)
      exact curve25519Twist_ladderStep_repNZ_of_Q_two_torsion
        hQ2 hQne hRsome hxR0 hQRne hD hx1 hstate
    · have hmain : (curve25519TwistU? Q ≠ curve25519TwistU? R ∧ Q + R ≠ 0) ∨
          (Q + R = 0 ∧ ∀ x, curve25519TwistU? Q = some x → x ^ 2 ≠ 1) := by
        rcases hx with hx | hx
        · exact (hQ2 hx.1).elim
        · exact hx.2
      by_cases hR2 : R + R = 0
      · have hsum : Q + R ≠ 0 := by
          intro hsum
          have hRneg : R = -Q := eq_neg_of_add_eq_zero_right hsum
          have hR2eq : R + R = -(Q + Q) := by rw [hRneg]; abel
          have hQ2zero : Q + Q = 0 := by
            rw [hR2eq] at hR2
            exact neg_eq_zero.mp hR2
          exact hQ2 hQ2zero
        have hxQR : xQ ≠ xR := by
          intro hxeq
          have hU : curve25519TwistU? Q = curve25519TwistU? R := by
            rw [hQsome, hRsome, hxeq]
          exact hsum (curve25519Twist_add_eq_zero_of_uCoord_eq_of_ne hU hQRne)
        have hrep := curve25519Twist_ladderStep_rep (Q := Q) (R := R) (s := s)
          (xQ := xQ) (xR := xR) (x1 := x1)
          hQsome hRsome hQ2 hxQR hD hx1 hstate.1
        exact curve25519TwistRep_toRepNZ hQ2 hsum hrep
      · exact curve25519Twist_ladderStep_repNZ hD hx1
          (Or.inr (Or.inr ⟨hQne, hRne, hQRne, hQ2, hR2, hmain⟩)) hstate



theorem curve25519Twist_ladderStepBit_false_all
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hD : curve25519TwistU? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hgood : curve25519TwistStepGoodAll Q R)
    (hstate : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderStepBit curve25519A24 x1 false s) (Q + Q) (Q + R) := by
  simpa [ladderStepBit, ladderCswap] using
    curve25519Twist_ladderStep_repNZ_all hD hx1 hgood hstate

theorem curve25519Twist_ladderStepBit_true_all
    {Q R : Curve25519TwistPoint} {s : LadderState Curve25519Field}
    {x1 : Curve25519Field}
    (hD : curve25519TwistU? (Q - R) = some x1) (hx1 : x1 ≠ 0)
    (hgood : curve25519TwistStepGoodAll Q R)
    (hstate : curve25519TwistRepNZ s Q R) :
    curve25519TwistRepNZ (ladderStepBit curve25519A24 x1 true s) (R + Q) (R + R) := by
  have hswap : curve25519TwistRepNZ (ladderCswap s true) R Q :=
    curve25519TwistRepNZ_cswap_true hstate
  have hgood' : curve25519TwistStepGoodAll R Q :=
    curve25519TwistStepGoodAll_symm hgood
  have hD' : curve25519TwistU? (R - Q) = some x1 := by
    rw [curve25519TwistU?_sub_swap, hD]
  have hstep := curve25519Twist_ladderStep_repNZ_all (Q := R) (R := Q)
    (s := ladderCswap s true) (x1 := x1) hD' hx1 hgood' hswap
  have hcswap := curve25519TwistRepNZ_cswap_true hstep
  simpa [ladderStepBit] using hcswap

theorem curve25519TwistStepGoodAll_of_prefix
    {P : Curve25519TwistPoint} {q : Nat}
    (hP : P ≠ 0) (hP2 : P + P ≠ 0) :
    curve25519TwistStepGoodAll (q • P) ((q + 1) • P) := by
  have hR_eq : (q + 1) • P = q • P + P := by
    rw [add_nsmul, one_nsmul]
  have hQRne : (q • P : Curve25519TwistPoint) ≠ (q + 1) • P := by
    intro h
    have hP0 : P = 0 := by
      have h1 : q • P + P = q • P := by
        rw [← hR_eq, h]
      have h2 : q • P + P = q • P + 0 := by simpa using h1
      exact add_left_cancel h2
    exact hP hP0
  by_cases hQ0 : q • P = 0
  · have hRne : (q + 1) • P ≠ 0 := by
      intro hR0
      have hP0 : P = 0 := by
        have : (q + 1) • P = q • P + P := hR_eq
        rw [hR0, hQ0, zero_add] at this
        exact this.symm
      exact hP hP0
    have hR2ne : (q + 1) • P + (q + 1) • P ≠ 0 := by
      have hR_eq_P : (q + 1) • P = P := by rw [hR_eq, hQ0, zero_add]
      rw [hR_eq_P]
      exact hP2
    exact Or.inl ⟨hQ0, hRne, hR2ne⟩
  · by_cases hR0 : (q + 1) • P = 0
    · have hQne : q • P ≠ 0 := hQ0
      have hQ2ne : q • P + q • P ≠ 0 := by
        have hQ_eq : q • P = -P := by
          have h1 : q • P + P = 0 := by rw [← hR_eq, hR0]
          exact eq_neg_of_add_eq_zero_left h1
        rw [hQ_eq]
        have : (-P) + (-P) = -(P + P) := by abel
        rw [this]
        exact neg_ne_zero.mpr hP2
      exact Or.inr (Or.inl ⟨hR0, hQne, hQ2ne⟩)
    · have hQne : q • P ≠ 0 := hQ0
      have hRne : (q + 1) • P ≠ 0 := hR0
      have hQRne' : (q • P : Curve25519TwistPoint) ≠ (q + 1) • P := hQRne
      by_cases hQ2 : q • P + q • P = 0
      · have hR2ne : (q + 1) • P + (q + 1) • P ≠ 0 := by
          intro hR2zero
          have hQ0x : curve25519TwistU? (q • P) = some 0 :=
            curve25519Twist_two_torsion_uCoord_eq_zero hQ2 hQne
          have hR0x : curve25519TwistU? ((q + 1) • P) = some 0 :=
            curve25519Twist_two_torsion_uCoord_eq_zero hR2zero hRne
          have hsum : (q • P) + ((q + 1) • P) = 0 :=
            curve25519Twist_add_eq_zero_of_uCoord_eq_of_ne (by rw [hQ0x, hR0x]) hQRne'
          have hR_eq_Q : (q + 1) • P = q • P := by
            rw [eq_neg_of_add_eq_zero_right hsum, (eq_neg_of_add_eq_zero_left hQ2).symm]
          exact hQRne' hR_eq_Q.symm
        exact Or.inr (Or.inr ⟨hQne, hRne, hQRne', Or.inl ⟨hQ2, hR2ne⟩⟩)
      · by_cases hsum : (q • P) + ((q + 1) • P) = 0
        · have h2q1 : (2 * q + 1) • P = 0 := by
            have hsum' : q • P + (q + 1) • P = (q + (q + 1)) • P := by
              rw [← add_nsmul]
            have h2q1' : q + (q + 1) = 2 * q + 1 := by omega
            rw [h2q1'] at hsum'
            rw [hsum'] at hsum
            exact hsum
          have hdvd : addOrderOf P ∣ 2 * q + 1 :=
            (addOrderOf_dvd_iff_nsmul_eq_zero).mpr h2q1
          have hodd : Odd (addOrderOf P) :=
            Odd.of_dvd_nat ⟨q, by omega⟩ hdvd
          have hQmem : q • P ∈ AddSubgroup.zmultiples P :=
            AddSubgroup.mem_zmultiples_iff.mpr ⟨(q : ℤ), by simp⟩
          have hxQ21 : ∀ x, curve25519TwistU? (q • P) = some x → x ^ 2 ≠ 1 :=
            curve25519TwistU_sq_ne_one_of_mem_zmultiples_of_odd hodd hQmem hQne
          exact Or.inr (Or.inr ⟨hQne, hRne, hQRne',
            Or.inr ⟨hQ2, Or.inr ⟨hsum, hxQ21⟩⟩⟩)
        · have hxne : curve25519TwistU? (q • P) ≠
              curve25519TwistU? ((q + 1) • P) := by
            intro hU
            exact hsum (curve25519Twist_add_eq_zero_of_uCoord_eq_of_ne hU hQRne')
          exact Or.inr (Or.inr ⟨hQne, hRne, hQRne',
            Or.inr ⟨hQ2, Or.inl ⟨hxne, hsum⟩⟩⟩)



theorem curve25519Twist_ladderLoop_repNZ_all_aux
    {P : Curve25519TwistPoint} {x1 : Curve25519Field}
    (hP : curve25519TwistU? P = some x1) (hx1 : x1 ≠ 0) (k : Nat) :
    ∀ (n : Nat), n ≤ 254 → ∀ (s : LadderState Curve25519Field),
      (∀ j, j < n → curve25519TwistStepGoodAll
        ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P)) →
      curve25519TwistRepNZ s ((k / 2 ^ n) • P) (((k / 2 ^ n) + 1) • P) →
      curve25519TwistRepNZ (ladderLoop curve25519A24 x1 k n s) (k • P) ((k + 1) • P) := by
  intro n
  induction n with
  | zero =>
    intro _ s _ hs
    simpa [ladderLoop] using hs
  | succ n ih =>
    intro hn s hgood hs
    rw [ladderLoop]
    have hg : curve25519TwistStepGoodAll ((k / 2 ^ (n + 1)) • P)
        (((k / 2 ^ (n + 1)) + 1) • P) :=
      hgood n (Nat.lt_succ_self n)
    have hgoodn : ∀ j, j < n → curve25519TwistStepGoodAll
        ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P) :=
      fun j hj => hgood j (Nat.lt_succ_of_lt hj)
    have hD : curve25519TwistU? (((k / 2 ^ (n + 1)) • P) -
        (((k / 2 ^ (n + 1)) + 1) • P)) = some x1 := by
      rw [nsmul_sub_succ, curve25519TwistU?_neg, hP]
    by_cases hb : k.testBit n
    · have hstep := curve25519Twist_ladderStepBit_true_all
          (Q := (k / 2 ^ (n + 1)) • P)
          (R := ((k / 2 ^ (n + 1)) + 1) • P) (s := s) (x1 := x1)
          hD hx1 hg hs
      rw [nsmul_succ_add, nsmul_succ_add_succ] at hstep
      have hkdiv : k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) + 1 := by
        simpa [hb] using prefix_eq k n
      have hkdiv1 : (k / 2 ^ n) + 1 = 2 * (k / 2 ^ (n + 1)) + 2 := by omega
      rw [← hkdiv, ← hkdiv1] at hstep
      rw [hb]
      exact ih (by omega) (ladderStepBit curve25519A24 x1 true s) hgoodn hstep
    · have hstep := curve25519Twist_ladderStepBit_false_all
          (Q := (k / 2 ^ (n + 1)) • P)
          (R := ((k / 2 ^ (n + 1)) + 1) • P) (s := s) (x1 := x1)
          hD hx1 hg hs
      rw [nsmul_add_self, nsmul_add_succ] at hstep
      have hkdiv : k / 2 ^ n = 2 * (k / 2 ^ (n + 1)) := by
        simpa [hb] using prefix_eq k n
      have hkdiv1 : (k / 2 ^ n) + 1 = 2 * (k / 2 ^ (n + 1)) + 1 := by omega
      rw [← hkdiv] at hstep
      have hbF : k.testBit n = false := (Bool.eq_false_iff).mpr hb
      rw [hbF]
      exact ih (by omega) (ladderStepBit curve25519A24 x1 false s) hgoodn hstep

theorem curve25519Twist_ladderLoop_correctNZ_all
    {P : Curve25519TwistPoint} {x1 : Curve25519Field}
    (hP : curve25519TwistU? P = some x1) (hx1 : x1 ≠ 0)
    (hP2 : P + P ≠ 0)
    (k : Nat) (hk : k < 2 ^ 255) (hb : k.testBit 254 = true) :
    curve25519TwistRepNZ (ladderLoop curve25519A24 x1 k 255 (ladderInit x1))
      (k • P) ((k + 1) • P) := by
  have hkdiv : k / 2 ^ 254 = 1 := div_two_pow_254_eq_one hk hb
  have hPne : P ≠ 0 := by
    intro h0
    rw [h0, curve25519TwistU?_zero] at hP
    simp at hP
  have hrep := curve25519Twist_ladderStepBit_true_init_rep hP hx1 hP2
  have hs1 : curve25519TwistRepNZ
      (ladderStepBit curve25519A24 x1 true (ladderInit x1))
      ((k / 2 ^ 254) • P) (((k / 2 ^ 254) + 1) • P) := by
    rw [hkdiv]
    simpa [two_nsmul] using (curve25519TwistRep_toRepNZ hPne hP2 hrep)
  have hgood' : ∀ j, j < 254 → curve25519TwistStepGoodAll
      ((k / 2 ^ (j + 1)) • P) (((k / 2 ^ (j + 1)) + 1) • P) :=
    fun _ _ => curve25519TwistStepGoodAll_of_prefix (P := P) hPne hP2
  rw [ladderLoop, hb]
  exact curve25519Twist_ladderLoop_repNZ_all_aux hP hx1 k 254 (by omega)
    (ladderStepBit curve25519A24 x1 true (ladderInit x1)) hgood' hs1

theorem curve25519Twist_x25519Core_eq_xCoord_all
    (n : Nat) (u : Curve25519Field) (hu : u ≠ 0)
    {P : Curve25519TwistPoint}
    (hP : curve25519TwistU? P = some u) (hP2 : P + P ≠ 0) :
    (clampScalar n • P = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
    ∃ x, curve25519TwistU? (clampScalar n • P) = some x ∧
      x25519Core (clampScalar n) u = x := by
  have hloop := curve25519Twist_ladderLoop_correctNZ_all hP hu hP2
    (clampScalar n) (clampScalar_lt n) (clampScalar_testBit_254 n)
  have hcore : x25519Core (clampScalar n) u =
      (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).x2 *
        (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).z2⁻¹ := by
    simp only [x25519Core, ladderCore_eq_ladderLoop]
  cases hU : curve25519TwistU? (clampScalar n • P) with
  | none =>
    have hP0 : clampScalar n • P = 0 := (curve25519TwistU?_eq_none_iff _).mp hU
    have hz : (ladderLoop curve25519A24 u (clampScalar n) 255 (ladderInit u)).z2 = 0 := by
      have h := hloop.1.1
      rw [hU] at h
      by_contra hz
      simp [projX, hz] at h
    left
    refine ⟨hP0, ?_⟩
    rw [hcore, hz, inv_zero, mul_zero]
  | some x =>
    have hproj := hloop.1.1
    rw [hU] at hproj
    obtain ⟨hz, hdiv⟩ := projX_eq_some.mp hproj
    right
    refine ⟨x, rfl, ?_⟩
    rw [hcore, ← hdiv]
    field_simp [hz]



/-- Unconditional arbitrary-`u` core x-coordinate semantics.  For every field
element `u`, either `u = 0` and the core output is `0`, or there is a curve
point `P` with `x(P) = u` or a twist point `Q` with `U(Q) = u` whose scalar
multiple `clampScalar n • P` (resp. `clampScalar n • Q`) has x-coordinate
equal to `x25519Core (clampScalar n) u`. -/
theorem x25519Core_eq_xCoord_any_u (n : Nat) (u : Curve25519Field) :
    (u = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
    (∃ P : MontgomeryCurve.Point curve25519A,
        MontgomeryCurve.Point.xCoord? P = some u ∧
        ((clampScalar n • P = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
         ∃ x, MontgomeryCurve.Point.xCoord? (clampScalar n • P) = some x ∧
           x25519Core (clampScalar n) u = x)) ∨
    (∃ Q : Curve25519TwistPoint,
        curve25519TwistU? Q = some u ∧
        ((clampScalar n • Q = 0 ∧ x25519Core (clampScalar n) u = 0) ∨
         ∃ x, curve25519TwistU? (clampScalar n • Q) = some x ∧
           x25519Core (clampScalar n) u = x)) := by
  by_cases hu : u = 0
  · exact Or.inl ⟨hu, by rw [hu, x25519Core_zero_u]⟩
  · rcases curve25519_curve_or_twistPoint u with ⟨P, hP⟩ | ⟨Q, hQ⟩
    · refine Or.inr (Or.inl ⟨P, hP, ?_⟩)
      have hPne : P ≠ 0 := by
        intro h0
        rw [h0, MontgomeryCurve.Point.xCoord?_zero] at hP
        simp at hP
      have hP2 : P + P ≠ 0 := by
        intro h2
        have h0 : MontgomeryCurve.Point.xCoord? P = some 0 :=
          montgomery_two_torsion_xCoord_eq_zero h2 hPne
        rw [hP] at h0
        have : u = 0 := Option.some.inj h0
        exact hu this
      exact x25519Core_eq_xCoord_all n u hu hP hP2
    · refine Or.inr (Or.inr ⟨Q, hQ, ?_⟩)
      have hQne : Q ≠ 0 := by
        intro h0
        rw [h0, curve25519TwistU?_zero] at hQ
        simp at hQ
      have hQ2 : Q + Q ≠ 0 := by
        intro h2
        have h0 : curve25519TwistU? Q = some 0 :=
          curve25519Twist_two_torsion_uCoord_eq_zero h2 hQne
        rw [hQ] at h0
        have : u = 0 := Option.some.inj h0
        exact hu this
      exact curve25519Twist_x25519Core_eq_xCoord_all n u hu hQ hQ2

/-! ## Ed25519: hash interface and point layer -/

/-- SHA-512 hash-to-scalar: interpret the 64-byte digest as a little-endian
integer modulo `L`.  The digest content is an explicit `SHA512Interface`
parameter. -/
def ed25519HashToScalar (H : SHA512Interface) (input : ByteString) : Ed25519Scalar :=
  (byteStringValueLE (H.hash input) : Ed25519Scalar)

/-- The plain Ed25519 challenge input `R || A || M`.  (RFC 8032 `dom2` is only
used by Ed25519ctx/Ed25519ph, not by plain Ed25519.) -/
def ed25519ChallengeInput (R A msg : ByteString) : ByteString := R ++ A ++ msg

/-- The plain Ed25519 challenge `k = H(R || A || M) mod L`. -/
def ed25519Challenge (H : SHA512Interface) (R A msg : ByteString) : Ed25519Scalar :=
  ed25519HashToScalar H (ed25519ChallengeInput R A msg)

theorem ed25519HashToScalar_digest_length (H : SHA512Interface) {input : ByteString}
    (h : sha512Domain input) : (H.hash input).length = 64 :=
  H.hash_length input h

theorem ed25519Challenge_val_lt (H : SHA512Interface) (R A msg : ByteString) :
    (ed25519Challenge H R A msg).val < ed25519Order := by
  unfold ed25519Challenge ed25519HashToScalar ed25519ChallengeInput
  rw [ZMod.val_natCast]
  exact Nat.mod_lt _ ed25519Order_pos

/-- The clamped Ed25519 secret scalar derived from a seed: the first 32 bytes
of `SHA-512(seed)`, interpreted little-endian and clamped. -/
def ed25519SeedScalar (H : SHA512Interface) (seed : ByteString) : Nat :=
  clampScalar (byteStringValueLE ((H.hash seed).take 32))

theorem ed25519SeedScalar_lt (H : SHA512Interface) (seed : ByteString) :
    ed25519SeedScalar H seed < 2 ^ 255 :=
  clampScalar_lt _

/-- The nonce prefix: the second 32 bytes of `SHA-512(seed)`. -/
def ed25519NoncePrefix (H : SHA512Interface) (seed : ByteString) : ByteString :=
  (H.hash seed).drop 32

theorem ed25519NoncePrefix_length (H : SHA512Interface) {seed : ByteString}
    (h : sha512Domain seed) : (ed25519NoncePrefix H seed).length = 32 := by
  unfold ed25519NoncePrefix
  rw [List.length_drop, H.hash_length seed h]
  rfl

/-- The Ed25519 nonce scalar `r = H(prefix || M) mod L`. -/
def ed25519NonceScalar (H : SHA512Interface) (seed msg : ByteString) : Nat :=
  byteStringValueLE (H.hash (ed25519NoncePrefix H seed ++ msg)) % ed25519Order

theorem ed25519NonceScalar_lt (H : SHA512Interface) (seed msg : ByteString) :
    ed25519NonceScalar H seed msg < ed25519Order :=
  Nat.mod_lt _ ed25519Order_pos


/-! ## Byte-level X25519 outputs and all-zero rejection

These theorems package the public byte-level X25519 functions `x25519` and
`x25519Public`.  `x25519_eq_none_iff` and `x25519Public_eq_none_iff` describe
the all-zero shared-secret rejection; `x25519_eq_some_iff` and
`x25519Public_eq_some_iff` give the exact canonical encoding returned on
success; `x25519_some_eq_xCoord` and `x25519Public_some_eq_xCoord` transfer
the unconditional core semantics `x25519Core_eq_xCoord_any_u` /
`x25519Core_eq_xCoord_base` to the byte-level output.
-/

private theorem fieldToBytes_toNat_eq_zero_iff (x : Curve25519Field) :
    (fieldToBytes x).toNat = 0 ↔ x = 0 := by
  rw [fieldToBytes_toNat]
  exact ZMod.val_eq_zero x

theorem x25519_eq_none_iff (privateKey peerPublic : Bytes32) :
    x25519 privateKey peerPublic = none ↔
      x25519Core (clampScalar privateKey.toNat) (decodeU peerPublic) = 0 := by
  unfold x25519
  dsimp only
  by_cases h : x25519Core (clampScalar privateKey.toNat) (decodeU peerPublic) = 0
  · have hzeroBytes : (fieldToBytes (0 : Curve25519Field)).toNat = 0 := by
      rw [fieldToBytes_toNat]
      simp
    simp [h, hzeroBytes]
  · have hout : (fieldToBytes (x25519Core (clampScalar privateKey.toNat)
        (decodeU peerPublic))).toNat ≠ 0 := by
      intro hzero
      exact h ((fieldToBytes_toNat_eq_zero_iff _).mp hzero)
    simp [hout, h]

theorem x25519_eq_some_iff (privateKey peerPublic : Bytes32) (out : Bytes32) :
    x25519 privateKey peerPublic = some out ↔
      x25519Core (clampScalar privateKey.toNat) (decodeU peerPublic) ≠ 0 ∧
        out = fieldToBytes (x25519Core (clampScalar privateKey.toNat) (decodeU peerPublic)) := by
  unfold x25519
  dsimp only
  by_cases h : x25519Core (clampScalar privateKey.toNat) (decodeU peerPublic) = 0
  · have hzeroBytes : (fieldToBytes (0 : Curve25519Field)).toNat = 0 := by
      rw [fieldToBytes_toNat]
      simp
    simp [h, hzeroBytes]
  · have hout : (fieldToBytes (x25519Core (clampScalar privateKey.toNat)
        (decodeU peerPublic))).toNat ≠ 0 := by
      intro hzero
      exact h ((fieldToBytes_toNat_eq_zero_iff _).mp hzero)
    simp [hout, h, eq_comm]

theorem x25519_some_nonzero {privateKey peerPublic out : Bytes32}
    (h : x25519 privateKey peerPublic = some out) : out.toNat ≠ 0 := by
  rcases (x25519_eq_some_iff privateKey peerPublic out).mp h with ⟨hne, rfl⟩
  rw [fieldToBytes_toNat]
  exact fun hval => hne ((ZMod.val_eq_zero _).mp hval)

theorem x25519_some_eq_xCoord {privateKey peerPublic : Bytes32} {out : Bytes32}
    (h : x25519 privateKey peerPublic = some out) :
    ∃ v : Curve25519Field, v ≠ 0 ∧ out = fieldToBytes v ∧
      ((∃ P : MontgomeryCurve.Point curve25519A,
          MontgomeryCurve.Point.xCoord? P = some (decodeU peerPublic) ∧
          ∃ x, MontgomeryCurve.Point.xCoord?
              (clampScalar privateKey.toNat • P) = some x ∧ v = x) ∨
       (∃ Q : Curve25519TwistPoint,
          curve25519TwistU? Q = some (decodeU peerPublic) ∧
          ∃ x, curve25519TwistU?
              (clampScalar privateKey.toNat • Q) = some x ∧ v = x)) := by
  have hcore := (x25519_eq_some_iff privateKey peerPublic out).mp h
  have hne : x25519Core (clampScalar privateKey.toNat) (decodeU peerPublic) ≠ 0 :=
    hcore.1
  have hout : out = fieldToBytes (x25519Core (clampScalar privateKey.toNat)
      (decodeU peerPublic)) := hcore.2
  refine ⟨x25519Core (clampScalar privateKey.toNat) (decodeU peerPublic),
    hne, hout, ?_⟩
  rcases x25519Core_eq_xCoord_any_u privateKey.toNat (decodeU peerPublic) with
    hzero | hcurve | htwist
  · exact False.elim (hne hzero.2)
  · rcases hcurve with ⟨P, hP, hsub | hx⟩
    · exact False.elim (hne hsub.2)
    · exact Or.inl ⟨P, hP, hx⟩
  · rcases htwist with ⟨Q, hQ, hsub | hx⟩
    · exact False.elim (hne hsub.2)
    · exact Or.inr ⟨Q, hQ, hx⟩

theorem decodeU_x25519BasePointBytes :
    decodeU x25519BasePointBytes = curve25519BaseU := by
  unfold x25519BasePointBytes curve25519BaseU
  exact decodeU_fieldToBytes 9

theorem x25519Public_eq_none_iff (privateKey : Bytes32) :
    x25519Public privateKey = none ↔
      x25519Core (clampScalar privateKey.toNat) curve25519BaseU = 0 := by
  unfold x25519Public
  rw [x25519_eq_none_iff, decodeU_x25519BasePointBytes]

theorem x25519Public_eq_some_iff (privateKey : Bytes32) (out : Bytes32) :
    x25519Public privateKey = some out ↔
      x25519Core (clampScalar privateKey.toNat) curve25519BaseU ≠ 0 ∧
        out = fieldToBytes (x25519Core (clampScalar privateKey.toNat) curve25519BaseU) := by
  unfold x25519Public
  rw [x25519_eq_some_iff, decodeU_x25519BasePointBytes]

theorem x25519Public_some_nonzero {privateKey out : Bytes32}
    (h : x25519Public privateKey = some out) : out.toNat ≠ 0 :=
  x25519_some_nonzero (by simpa [x25519Public] using h)

theorem x25519Public_some_eq_xCoord {privateKey : Bytes32} {out : Bytes32}
    (h : x25519Public privateKey = some out) :
    ∃ v : Curve25519Field, v ≠ 0 ∧ out = fieldToBytes v ∧
      ∃ x, MontgomeryCurve.Point.xCoord?
        (clampScalar privateKey.toNat • ed25519BaseMontgomeryPoint) = some x ∧ v = x := by
  have hcore := (x25519Public_eq_some_iff privateKey out).mp h
  rcases x25519Core_eq_xCoord_base privateKey.toNat with ⟨_, hzero⟩ | ⟨x, hx, hcore_eq⟩
  · exact False.elim (hcore.1 hzero)
  · refine ⟨x25519Core (clampScalar privateKey.toNat) curve25519BaseU,
      hcore.1, hcore.2, x, hx, ?_⟩
    exact hcore_eq

/-! ### Canonical Ed25519 point encoding and decoding

This section defines the standard 32-byte Ed25519 encoding and a computational
decompression decoder.  `ed25519PointDecode_encode` proves completeness on
canonical encodings and `ed25519PointDecode_sound` proves that any successful
decode returns the canonical encoding; `ed25519PointDecode_eq_none_iff` states
that every other byte string is rejected.  The `PointLayer` interface's
`decodePoint_sound` field is discharged for `ed25519PointLayer`.
-/

/-- The exponent `(p + 3) / 8` used by the Ed25519 square-root candidate. -/
def ed25519SqrtExp : Nat := (curve25519P + 3) / 8

private theorem ed25519SqrtExp_ne_zero : ed25519SqrtExp ≠ 0 := by
  unfold ed25519SqrtExp curve25519P
  norm_num

/-- Computable Ed25519 square-root candidate: `a^((p+3)/8)`, corrected by
`ed25519SqrtNegOne` when its square is `-a` rather than `a`.
`ed25519Sqrt_sq` proves it is a square root whenever `a` is a square. -/
def ed25519Sqrt (a : Curve25519Field) : Curve25519Field :=
  let r := a ^ ed25519SqrtExp
  if r ^ 2 = a then r else r * ed25519SqrtNegOne

/-- For every square `a`, `ed25519Sqrt a` is a square root of `a`. -/
theorem ed25519Sqrt_sq {a : Curve25519Field} (h : IsSquare a) :
    ed25519Sqrt a ^ 2 = a := by
  obtain ⟨b, hb⟩ := h
  have hb2 : a = b ^ 2 := by simpa [pow_two] using hb
  subst hb2
  have hq4 : 4 * ed25519SqrtExp = (curve25519P - 1) / 2 + 2 := by
    unfold ed25519SqrtExp curve25519P
    norm_num
  have h2 : ((curve25519P - 1) / 2) * 2 = curve25519P - 1 := by
    unfold curve25519P
    norm_num
  by_cases hb0 : b = 0
  · subst hb0
    have hz : (0 : Curve25519Field) ^ ed25519SqrtExp = 0 :=
      zero_pow ed25519SqrtExp_ne_zero
    simp [ed25519Sqrt, hz]
  · have hfermat : b ^ (curve25519P - 1) = 1 := ZMod.pow_card_sub_one_eq_one hb0
    have hw2 : (b ^ ((curve25519P - 1) / 2)) ^ 2 = 1 := by
      rw [← pow_mul, h2, hfermat]
    have hw_cases : b ^ ((curve25519P - 1) / 2) = 1 ∨
        b ^ ((curve25519P - 1) / 2) = -1 := sq_eq_one_iff.mp hw2
    have hr2 : ((b ^ 2) ^ ed25519SqrtExp) ^ 2 =
        b ^ ((curve25519P - 1) / 2) * b ^ 2 := by
      have hpow : ((b ^ 2) ^ ed25519SqrtExp) ^ 2 = b ^ (4 * ed25519SqrtExp) := by
        rw [← pow_mul, ← pow_mul]
        congr 1
      rw [hpow, hq4, pow_add]
    unfold ed25519Sqrt
    by_cases hra : ((b ^ 2) ^ ed25519SqrtExp) ^ 2 = b ^ 2
    · rw [ite_eq_left hra]
      exact hra
    · rw [ite_eq_right hra]
      have hneg : ((b ^ 2) ^ ed25519SqrtExp) ^ 2 = -b ^ 2 := by
        rcases hw_cases with hw | hw
        · exact (hra (by rw [hr2, hw]; ring)).elim
        · rw [hr2, hw]
          ring
      rw [mul_pow, hneg, ed25519SqrtNegOne_sq]
      ring

private theorem ed25519Neg_val_parity_ne {x : Curve25519Field} (hx : x ≠ 0) :
    ((-x).val % 2) ≠ (x.val % 2) := by
  have : NeZero curve25519P := ⟨curve25519P_prime.ne_zero⟩
  have : NeZero x := ⟨hx⟩
  have hval : (-x).val = curve25519P - x.val := ZMod.val_neg_of_ne_zero x
  have hpos : 0 < x.val := ZMod.val_pos.mpr hx
  have hlt : x.val < curve25519P := ZMod.val_lt x
  have hpodd : curve25519P % 2 = 1 := by decide
  omega

private theorem ed25519_one_plus_d_mul_sq_ne_zero (y : Curve25519Field) :
    1 + ed25519D * y ^ 2 ≠ 0 := by
  intro h
  by_cases hy : y = 0
  · subst hy
    simp at h
  · apply ed25519D_not_isSquare
    refine ⟨ed25519SqrtNegOne / y, ?_⟩
    have hd : ed25519D = -1 / y ^ 2 := by
      rw [eq_div_iff (pow_ne_zero 2 hy)]
      linear_combination h
    rw [← pow_two, hd, div_pow, ed25519SqrtNegOne_sq]

private theorem ed25519EncodingValue_lt (x y : Curve25519Field) :
    y.val + (x.val % 2) * 2 ^ 255 < 2 ^ 256 := by
  have hy : y.val < 2 ^ 255 := lt_trans (ZMod.val_lt y) curve25519P_lt_two_pow_255
  have hx : x.val % 2 < 2 := Nat.mod_lt _ (by norm_num)
  have hxle : x.val % 2 ≤ 1 := by omega
  have hmul : (x.val % 2) * 2 ^ 255 ≤ 2 ^ 255 := by
    calc
      (x.val % 2) * 2 ^ 255 ≤ 1 * 2 ^ 255 := Nat.mul_le_mul_right (2 ^ 255) hxle
      _ = 2 ^ 255 := by norm_num
  omega

/-- The canonical 32-byte Ed25519 point encoding: the 255-bit little-endian
`y`-coordinate with the parity of `x` in bit 255. -/
def ed25519PointEncode (P : Ed25519CurvePoint) : ByteString :=
  (natToBytes32 (P.1.y.val + (P.1.x.val % 2) * 2 ^ 255)
    (ed25519EncodingValue_lt P.1.x P.1.y)).bytes

/-- The canonical Ed25519 point encoding always has 32 bytes. -/
theorem ed25519PointEncode_length (P : Ed25519CurvePoint) :
    (ed25519PointEncode P).length = 32 := by
  unfold ed25519PointEncode
  exact (natToBytes32 _ _).length_eq

private theorem ed25519PointEncode_value (P : Ed25519CurvePoint) :
    byteStringValueLE (ed25519PointEncode P) =
      P.1.y.val + (P.1.x.val % 2) * 2 ^ 255 := by
  unfold ed25519PointEncode
  simpa [Bytes32.toNat] using
    (natToBytes32_toNat (P.1.y.val + (P.1.x.val % 2) * 2 ^ 255)
      (ed25519EncodingValue_lt P.1.x P.1.y))

private def ed25519DecodeRatio (y : Curve25519Field) : Curve25519Field :=
  (y ^ 2 - 1) / (1 + ed25519D * y ^ 2)

private theorem ed25519DecodeRatio_eq_of_onCurve {x y : Curve25519Field}
    (hcurve : -x ^ 2 + y ^ 2 = 1 + ed25519D * x ^ 2 * y ^ 2) :
    ed25519DecodeRatio y = x ^ 2 := by
  unfold ed25519DecodeRatio
  rw [div_eq_iff (ed25519_one_plus_d_mul_sq_ne_zero y)]
  linear_combination hcurve

private theorem ed25519Neg_val_parity_eq {x : Curve25519Field} (hx : x ≠ 0) :
    ((-x).val % 2) = 1 - x.val % 2 := by
  have h := ed25519Neg_val_parity_ne hx
  have h1 : x.val % 2 < 2 := Nat.mod_lt _ (by norm_num)
  have h2 : (-x).val % 2 < 2 := Nat.mod_lt _ (by norm_num)
  omega

private theorem ed25519ChooseX_eq {x0 x : Curve25519Field} {sign : Nat}
    (hx0 : x0 ^ 2 = x ^ 2) (hsign : sign = x.val % 2) :
    (if x0.val % 2 = sign then x0 else -x0) = x := by
  rcases (sq_eq_sq_iff_eq_or_eq_neg).mp hx0 with h | h
  · subst h
    simp [hsign]
  · subst h
    by_cases hx : x = 0
    · subst hx
      simp [hsign]
    · have hne := ed25519Neg_val_parity_ne hx
      have hcond : ((-x).val % 2 = sign) = False := by
        apply eq_false
        intro hc
        rw [hsign] at hc
        exact hne hc
      simp [hcond]

private theorem ed25519EncodeDiv {y sign : Nat} (hy : y < 2 ^ 255) :
    (y + sign * 2 ^ 255) / 2 ^ 255 = sign := by
  rw [Nat.add_mul_div_right y sign (by norm_num : 0 < 2 ^ 255)]
  rw [Nat.div_eq_of_lt hy]
  simp

private theorem ed25519EncodeMod {y sign : Nat} (hy : y < 2 ^ 255) :
    (y + sign * 2 ^ 255) % 2 ^ 255 = y := by
  rw [Nat.add_mul_mod_self_right]
  exact Nat.mod_eq_of_lt hy

private def ed25519ChooseX (x0 : Curve25519Field) (sign : Nat) : Curve25519Field :=
  if x0.val % 2 = sign then x0 else -x0

private def ed25519PointOfXy (x y : Curve25519Field)
    (hcurve : -x ^ 2 + y ^ 2 = 1 + ed25519D * x ^ 2 * y ^ 2) : Ed25519CurvePoint :=
  ⟨EdPoint.mk x y, by
    unfold ed25519OnCurve
    exact hcurve⟩

private def ed25519PointDecodeCore (n : Nat) : Option Ed25519CurvePoint :=
  let sign := n / 2 ^ 255
  let yNat := n % 2 ^ 255
  if _hy : yNat < curve25519P then
    let y : Curve25519Field := (yNat : Curve25519Field)
    let x2 : Curve25519Field := ed25519DecodeRatio y
    let x0 := ed25519Sqrt x2
    let x := ed25519ChooseX x0 sign
    if _hparity : x.val % 2 = sign then
      if hcurve : -x ^ 2 + y ^ 2 = 1 + ed25519D * x ^ 2 * y ^ 2 then
        some (ed25519PointOfXy x y hcurve)
      else none
    else none
  else none

/-- Computational Ed25519 point decompression: checks the length and
`y < p`, computes `x² = (y² - 1)/(1 + d y²)`, takes a square root with
`ed25519Sqrt`, selects the root by parity, rejects a sign bit that does not
match the chosen root (the `x = 0` non-canonical sign case), and checks the
curve equation. -/
def ed25519PointDecode (bs : ByteString) : Option Ed25519CurvePoint :=
  if _hlen : bs.length = 32 then
    ed25519PointDecodeCore (byteStringValueLE bs)
  else none

/-- Every canonical Ed25519 encoding decodes back to its point. -/
theorem ed25519PointDecode_encode (P : Ed25519CurvePoint) :
    ed25519PointDecode (ed25519PointEncode P) = some P := by
  let x := P.1.x
  let y := P.1.y
  let sign := x.val % 2
  let n := y.val + sign * 2 ^ 255
  have hlen : (ed25519PointEncode P).length = 32 := ed25519PointEncode_length P
  have hval : byteStringValueLE (ed25519PointEncode P) = n := ed25519PointEncode_value P
  have hy : y.val < 2 ^ 255 := lt_trans (ZMod.val_lt y) curve25519P_lt_two_pow_255
  have hdiv : n / 2 ^ 255 = sign := ed25519EncodeDiv hy
  have hmod : n % 2 ^ 255 = y.val := ed25519EncodeMod hy
  have hyP : y.val < curve25519P := ZMod.val_lt y
  have hratio : ed25519DecodeRatio y = x ^ 2 :=
    ed25519DecodeRatio_eq_of_onCurve (x := x) (y := y) P.2
  have hsquare : IsSquare (ed25519DecodeRatio y) := by
    refine ⟨x, ?_⟩
    rw [hratio, pow_two]
  have hx0 : ed25519Sqrt (ed25519DecodeRatio y) ^ 2 = x ^ 2 := by
    rw [ed25519Sqrt_sq hsquare, hratio]
  have hchoose : ed25519ChooseX (ed25519Sqrt (ed25519DecodeRatio y)) sign = x := by
    unfold ed25519ChooseX
    exact ed25519ChooseX_eq hx0 rfl
  have hcurve : -x ^ 2 + y ^ 2 = 1 + ed25519D * x ^ 2 * y ^ 2 := P.2
  have hpoint : ed25519PointOfXy x y hcurve = P := by
    apply Subtype.ext
    rfl
  unfold ed25519PointDecode
  rw [dite_eq_left hlen]
  unfold ed25519PointDecodeCore
  dsimp only
  rw [hval, hmod, hdiv]
  rw [ZMod.natCast_zmod_val]
  rw [dite_eq_left hyP]
  rw [hchoose]
  rw [dite_eq_left (by rfl : x.val % 2 = sign)]
  rw [dite_eq_left hcurve]
  rw [hpoint]

private theorem ed25519PointDecodeCore_sound {n : Nat} {P : Ed25519CurvePoint}
    (h : ed25519PointDecodeCore n = some P) :
    n % 2 ^ 255 < curve25519P ∧
      P.1.y = ((n % 2 ^ 255 : Nat) : Curve25519Field) ∧
      P.1.x.val % 2 = n / 2 ^ 255 := by
  unfold ed25519PointDecodeCore at h
  dsimp only at h
  split_ifs at h with hy hparity hcurve
  · have hP := Option.some.inj h
    rw [← hP]
    refine ⟨hy, ?_, ?_⟩
    · simp [ed25519PointOfXy]
    · simpa [ed25519PointOfXy] using hparity

/-- Every successful Ed25519 decode returns the canonical encoding of the
decoded point. -/
theorem ed25519PointDecode_sound {bs : ByteString} {P : Ed25519CurvePoint}
    (h : ed25519PointDecode bs = some P) : ed25519PointEncode P = bs := by
  unfold ed25519PointDecode at h
  by_cases hlen : bs.length = 32
  · rw [dite_eq_left hlen] at h
    have hcore := ed25519PointDecodeCore_sound h
    have hval : byteStringValueLE (ed25519PointEncode P) = byteStringValueLE bs := by
      rw [ed25519PointEncode_value]
      rw [hcore.2.1, hcore.2.2]
      have hyval : ((byteStringValueLE bs % 2 ^ 255 : Nat) : Curve25519Field).val =
          byteStringValueLE bs % 2 ^ 255 := ZMod.val_natCast_of_lt hcore.1
      rw [hyval]
      exact Nat.mod_add_div' (byteStringValueLE bs) (2 ^ 255)
    exact byteStringValueLE_injective_of_length
      (by rw [ed25519PointEncode_length, hlen]) hval
  · rw [dite_eq_right hlen] at h
    cases h

/-- A byte string is the canonical encoding of some Ed25519 curve point. -/
def ed25519CanonicalPointEncoding (bs : ByteString) : Prop :=
  ∃ P : Ed25519CurvePoint, ed25519PointEncode P = bs

/-- A canonical Ed25519 point encoding has 32 bytes. -/
theorem ed25519CanonicalPointEncoding_length {bs : ByteString}
    (h : ed25519CanonicalPointEncoding bs) : bs.length = 32 := by
  obtain ⟨P, rfl⟩ := h
  exact ed25519PointEncode_length P

/-- The computational decoder returns `some P` exactly for the canonical
encoding of `P`. -/
theorem ed25519PointDecode_eq_some_iff (bs : ByteString) (P : Ed25519CurvePoint) :
    ed25519PointDecode bs = some P ↔ ed25519PointEncode P = bs := by
  constructor
  · exact ed25519PointDecode_sound
  · intro h
    rw [← h]
    exact ed25519PointDecode_encode P

/-- The computational decoder rejects exactly the byte strings that are not
the canonical encoding of any curve point. -/
theorem ed25519PointDecode_eq_none_iff (bs : ByteString) :
    ed25519PointDecode bs = none ↔ ¬ ed25519CanonicalPointEncoding bs := by
  constructor
  · intro hnone hex
    obtain ⟨P, hP⟩ := hex
    have hsome : ed25519PointDecode bs = some P :=
      (ed25519PointDecode_eq_some_iff bs P).mpr hP
    rw [hnone] at hsome
    cases hsome
  · intro h
    cases hdec : ed25519PointDecode bs with
    | none => rfl
    | some P =>
        exact (h ⟨P, (ed25519PointDecode_eq_some_iff bs P).mp hdec⟩).elim

/-- Wrong-length Ed25519 point encodings are rejected. -/
theorem ed25519PointDecode_eq_none_of_length (bs : ByteString)
    (h : bs.length ≠ 32) : ed25519PointDecode bs = none := by
  unfold ed25519PointDecode
  rw [dite_eq_right h]

/-- Interface for the Ed25519 point layer.  The concrete instance
`ed25519PointLayer` below supplies the group `Ed25519CurvePoint`, its
base-point order, and the canonical 32-byte point encoding/decoding in both
directions (`decodePoint_encode` and `decodePoint_sound`). -/
structure PointLayer (G : Type*) [AddCommGroup G] where
  /-- The distinguished Ed25519 base point. -/
  base : G
  /-- The subgroup order annihilates the base point. -/
  order_dvd : ed25519Order • base = 0
  /-- The base point has exact order `L`. -/
  base_exact_order : ∀ k : Nat, 1 ≤ k → k < ed25519Order → k • base ≠ 0
  /-- Canonical 32-byte point encoding. -/
  encodePoint : G → ByteString
  /-- The point encoding always has 32 bytes. -/
  encodePoint_length : ∀ P : G, (encodePoint P).length = 32
  /-- Point decoding; `none` models a failed decoding. -/
  decodePoint : ByteString → Option G
  /-- Decoding a canonical encoding returns the original point. -/
  decodePoint_encode : ∀ P : G, decodePoint (encodePoint P) = some P
  /-- Decoding succeeds only when the byte string is the canonical encoding of
  the returned point. -/
  decodePoint_sound : ∀ (bs : ByteString) (P : G),
    decodePoint bs = some P → encodePoint P = bs


/-- For an Ed25519 `PointLayer`, decoding returns `some P` exactly for the
canonical encoding of `P`. -/
theorem PointLayer.decodePoint_eq_some_iff {G : Type*} [AddCommGroup G]
    (I : PointLayer G) (bs : ByteString) (P : G) :
    I.decodePoint bs = some P ↔ I.encodePoint P = bs := by
  constructor
  · exact I.decodePoint_sound bs P
  · intro h
    rw [← h]
    exact I.decodePoint_encode P


/-- The concrete Ed25519 point layer: the group `Ed25519CurvePoint` with the
standard base point, its proved exact order, and the canonical 32-byte
point encoding/decoding. -/
def ed25519PointLayer : PointLayer Ed25519CurvePoint :=
  { base := ed25519CurveBasePoint
    order_dvd := ed25519CurveBasePoint_nsmul_order
    base_exact_order := ed25519CurveBasePoint_exact_order
    encodePoint := ed25519PointEncode
    encodePoint_length := ed25519PointEncode_length
    decodePoint := ed25519PointDecode
    decodePoint_encode := ed25519PointDecode_encode
    decodePoint_sound := fun _ _ h => ed25519PointDecode_sound h }

/-- The concrete `ed25519PointLayer` decoder is sound. -/
theorem ed25519PointLayer_decodePoint_sound {bs : ByteString} {P : Ed25519CurvePoint}
    (h : ed25519PointLayer.decodePoint bs = some P) : ed25519PointEncode P = bs :=
  ed25519PointLayer.decodePoint_sound bs P h

/-- The concrete `ed25519PointLayer` decoder returns `some P` exactly for the
canonical encoding of `P`. -/
theorem ed25519PointLayer_decodePoint_eq_some_iff (bs : ByteString)
    (P : Ed25519CurvePoint) :
    ed25519PointLayer.decodePoint bs = some P ↔ ed25519PointEncode P = bs := by
  simpa [ed25519PointLayer] using ed25519PointDecode_eq_some_iff bs P

/-- The concrete `ed25519PointLayer` decoder rejects exactly the byte strings
that are not the canonical encoding of any curve point. -/
theorem ed25519PointLayer_decodePoint_eq_none_iff (bs : ByteString) :
    ed25519PointLayer.decodePoint bs = none ↔ ¬ ed25519CanonicalPointEncoding bs := by
  simpa [ed25519PointLayer] using ed25519PointDecode_eq_none_iff bs

/-- Wrong-length byte strings are rejected by `ed25519PointLayer.decodePoint`. -/
theorem ed25519PointLayer_decodePoint_eq_none_of_length (bs : ByteString)
    (h : bs.length ≠ 32) : ed25519PointLayer.decodePoint bs = none := by
  simpa [ed25519PointLayer] using ed25519PointDecode_eq_none_of_length bs h


section Ed25519PointLayer

variable {G : Type*} [AddCommGroup G]

/-- The challenge scalar in its canonical natural-number representative. -/
def PointLayer.challengeNat (I : PointLayer G) (H : SHA512Interface)
    (A R : G) (msg : ByteString) : Nat :=
  (ed25519Challenge H (I.encodePoint R) (I.encodePoint A) msg).val

theorem PointLayer.challengeNat_lt (I : PointLayer G) (H : SHA512Interface)
    (A R : G) (msg : ByteString) :
    I.challengeNat H A R msg < ed25519Order :=
  ed25519Challenge_val_lt H (I.encodePoint R) (I.encodePoint A) msg

/-- Public-key point derivation from a scalar in the abstract point layer. -/
def ed25519PublicKeyFromScalar (I : PointLayer G) (a : Nat) : G := a • I.base

/-- Nonce point `R = r • B`. -/
def ed25519SignNonce (I : PointLayer G) (r : Nat) : G := r • I.base

/-- Point-level Ed25519 verification specification:
`S < L` and `[S]B = R + [k]A` with `k = H(R || A || M) mod L`, where `R` and
`A` are encoded canonically for the challenge hash. -/
def ed25519VerifyPoint (I : PointLayer G) (H : SHA512Interface)
    (A R : G) (s : Nat) (msg : ByteString) : Prop :=
  s < ed25519Order ∧ s • I.base = R + I.challengeNat H A R msg • A

theorem ed25519VerifyPoint_iff (I : PointLayer G) (H : SHA512Interface)
    (A R : G) (s : Nat) (msg : ByteString) :
    ed25519VerifyPoint I H A R s msg ↔
      s < ed25519Order ∧ s • I.base = R + I.challengeNat H A R msg • A := Iff.rfl

theorem ed25519VerifyPoint_scalar_lt (I : PointLayer G) (H : SHA512Interface)
    {A R : G} {s : Nat} {msg : ByteString}
    (h : ed25519VerifyPoint I H A R s msg) : s < ed25519Order := h.1

/-- Reduction of a scalar multiple modulo the base-point order. -/
theorem ed25519_mod_nsmul_base (I : PointLayer G) (n : Nat) :
    (n % ed25519Order) • I.base = n • I.base := by
  have h : n = n % ed25519Order + ed25519Order * (n / ed25519Order) :=
    (Nat.mod_add_div n ed25519Order).symm
  calc
    (n % ed25519Order) • I.base = n • I.base := by
      conv_rhs => rw [h]
      rw [add_nsmul, mul_nsmul, I.order_dvd, smul_zero, add_zero]

/-- The point-layer signer scalar model `s = (r + k a) mod L`. -/
def ed25519SignScalar (I : PointLayer G) (H : SHA512Interface)
    (a r : Nat) (msg : ByteString) : Nat :=
  let A := ed25519PublicKeyFromScalar I a
  let R := ed25519SignNonce I r
  (r + I.challengeNat H A R msg * a) % ed25519Order

theorem ed25519SignScalar_lt (I : PointLayer G) (H : SHA512Interface)
    (a r : Nat) (msg : ByteString) :
    ed25519SignScalar I H a r msg < ed25519Order := by
  unfold ed25519SignScalar
  exact Nat.mod_lt _ ed25519Order_pos

theorem ed25519SignScalar_equation (I : PointLayer G) (H : SHA512Interface)
    (a r : Nat) (msg : ByteString) :
    ed25519SignScalar I H a r msg • I.base =
      ed25519SignNonce I r +
        I.challengeNat H (ed25519PublicKeyFromScalar I a) (ed25519SignNonce I r) msg •
          ed25519PublicKeyFromScalar I a := by
  unfold ed25519SignScalar ed25519PublicKeyFromScalar ed25519SignNonce
  have h := ed25519_mod_nsmul_base I
    (r + I.challengeNat H (a • I.base) (r • I.base) msg * a)
  rw [h, add_nsmul, mul_nsmul']

theorem ed25519SignScalar_verifies (I : PointLayer G) (H : SHA512Interface)
    (a r : Nat) (msg : ByteString) :
    ed25519VerifyPoint I H (ed25519PublicKeyFromScalar I a) (ed25519SignNonce I r)
      (ed25519SignScalar I H a r msg) msg := by
  refine ⟨ed25519SignScalar_lt I H a r msg, ?_⟩
  exact ed25519SignScalar_equation I H a r msg

/-- With a base point of exact order `L`, at most one scalar `S < L`
satisfies the verification equation for fixed `A`, `R`, `M`. -/
theorem ed25519VerifyPoint_scalar_unique (I : PointLayer G) (H : SHA512Interface)
    (A R : G) (msg : ByteString) {s1 s2 : Nat}
    (h1 : ed25519VerifyPoint I H A R s1 msg)
    (h2 : ed25519VerifyPoint I H A R s2 msg) :
    s1 = s2 := by
  unfold ed25519VerifyPoint at h1 h2
  have hEq : s1 • I.base = s2 • I.base := by rw [h1.2, h2.2]
  rcases lt_trichotomy s1 s2 with hlt | heq | hgt
  · exfalso
    have hdiff : (s2 - s1) • I.base = 0 := by
      have hsumNat : s1 + (s2 - s1) = s2 := Nat.add_sub_of_le hlt.le
      have hsum : s1 • I.base + (s2 - s1) • I.base = s1 • I.base + 0 := by
        calc
          s1 • I.base + (s2 - s1) • I.base = (s1 + (s2 - s1)) • I.base :=
            (add_nsmul I.base s1 (s2 - s1)).symm
          _ = s2 • I.base := by rw [hsumNat]
          _ = s1 • I.base := hEq.symm
          _ = s1 • I.base + 0 := (add_zero _).symm
      exact add_left_cancel hsum
    have hpos : 1 ≤ s2 - s1 := Nat.succ_le_of_lt (Nat.sub_pos_of_lt hlt)
    have hltL : s2 - s1 < ed25519Order := by omega
    exact I.base_exact_order (s2 - s1) hpos hltL hdiff
  · exact heq
  · exfalso
    have hdiff : (s1 - s2) • I.base = 0 := by
      have hsumNat : s2 + (s1 - s2) = s1 := Nat.add_sub_of_le hgt.le
      have hsum : s2 • I.base + (s1 - s2) • I.base = s2 • I.base + 0 := by
        calc
          s2 • I.base + (s1 - s2) • I.base = (s2 + (s1 - s2)) • I.base :=
            (add_nsmul I.base s2 (s1 - s2)).symm
          _ = s1 • I.base := by rw [hsumNat]
          _ = s2 • I.base := hEq
          _ = s2 • I.base + 0 := (add_zero _).symm
      exact add_left_cancel hsum
    have hpos : 1 ≤ s1 - s2 := Nat.succ_le_of_lt (Nat.sub_pos_of_lt hgt)
    have hltL : s1 - s2 < ed25519Order := by omega
    exact I.base_exact_order (s1 - s2) hpos hltL hdiff

end Ed25519PointLayer

/-! ## Ed25519 seed-based signer and byte-level verifier -/

section Ed25519SeedLayer

variable {G : Type*} [AddCommGroup G]

/-- The Ed25519 public-key point derived from a seed. -/
def ed25519PublicKeyPoint (I : PointLayer G) (H : SHA512Interface)
    (seed : ByteString) : G :=
  ed25519SeedScalar H seed • I.base

/-- The signer nonce point derived from a seed and message. -/
def ed25519SignNoncePoint (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) : G :=
  ed25519NonceScalar H seed msg • I.base

/-- The signer challenge over the canonical encodings of the nonce point and
the public key. -/
def ed25519SeedChallengeNat (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) : Nat :=
  I.challengeNat H (ed25519PublicKeyPoint I H seed) (ed25519SignNoncePoint I H seed msg) msg

/-- The seed-based signer scalar `(r + k a) mod L`. -/
def ed25519SeedSignScalar (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) : Nat :=
  (ed25519NonceScalar H seed msg +
    ed25519SeedChallengeNat I H seed msg * ed25519SeedScalar H seed) % ed25519Order

theorem ed25519SeedSignScalar_lt (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) : ed25519SeedSignScalar I H seed msg < ed25519Order :=
  Nat.mod_lt _ ed25519Order_pos

theorem ed25519SeedSignScalar_lt_two_pow_256 (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) : ed25519SeedSignScalar I H seed msg < 2 ^ 256 :=
  lt_of_lt_of_le (ed25519SeedSignScalar_lt I H seed msg)
    (Nat.le_of_lt ed25519Order_lt_two_pow_256)

theorem ed25519SeedSignScalar_equation (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) :
    ed25519SeedSignScalar I H seed msg • I.base =
      ed25519SignNoncePoint I H seed msg +
        ed25519SeedChallengeNat I H seed msg • ed25519PublicKeyPoint I H seed := by
  unfold ed25519SeedSignScalar ed25519SignNoncePoint ed25519PublicKeyPoint
  unfold ed25519SeedChallengeNat PointLayer.challengeNat
  have h := ed25519_mod_nsmul_base I
    (ed25519NonceScalar H seed msg +
      (ed25519Challenge H (I.encodePoint (ed25519SignNoncePoint I H seed msg))
        (I.encodePoint (ed25519PublicKeyPoint I H seed)) msg).val *
        ed25519SeedScalar H seed)
  rw [h, add_nsmul, mul_nsmul']

/-- The public-key point is the scalar multiple `a • B` of the seed-derived
clamped scalar. -/
theorem ed25519PublicKeyPoint_equation (I : PointLayer G) (H : SHA512Interface)
    (seed : ByteString) :
    ed25519PublicKeyPoint I H seed = ed25519SeedScalar H seed • I.base := rfl

/-- The byte-level public key. -/
def ed25519PublicKeyBytes (I : PointLayer G) (H : SHA512Interface)
    (seed : ByteString) : ByteString :=
  I.encodePoint (ed25519PublicKeyPoint I H seed)

theorem ed25519PublicKeyBytes_length (I : PointLayer G) (H : SHA512Interface)
    (seed : ByteString) : (ed25519PublicKeyBytes I H seed).length = 32 :=
  I.encodePoint_length _

/-- A 64-byte Ed25519 signature is `R || S`, with `R` the 32-byte point
encoding and `S` the 32-byte little-endian scalar. -/
def ed25519SignatureBytes : Nat := 64

/-- The `R` component of a byte-encoded signature. -/
def ed25519SignatureRBytes (signature : ByteString) : ByteString :=
  signature.take 32

/-- The `S` component of a byte-encoded signature. -/
def ed25519SignatureScalarBytes (signature : ByteString) : ByteString :=
  signature.drop 32

/-- The signature scalar parsed as a little-endian integer.  The signature
length check is performed separately by the verifier. -/
def ed25519SignatureScalar (signature : ByteString) : Nat :=
  byteStringValueLE (ed25519SignatureScalarBytes signature)

/-- The byte-level Ed25519 signer model: derive `a` and `prefix` from the seed,
compute the nonce scalar, the public key, the nonce point and the challenge,
and output `encode(R) || littleEndian32(s)`. -/
def ed25519SignBytes (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) : ByteString :=
  let s := ed25519SeedSignScalar I H seed msg
  I.encodePoint (ed25519SignNoncePoint I H seed msg) ++
    natToBytes s (ed25519SeedSignScalar_lt_two_pow_256 I H seed msg)

/-- The signer signature has exactly 64 bytes. -/
theorem ed25519SignBytes_length (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) :
    (ed25519SignBytes I H seed msg).length = ed25519SignatureBytes := by
  unfold ed25519SignBytes ed25519SignatureBytes
  rw [List.length_append, I.encodePoint_length, natToBytes_length]

/-- The `R` component of a signer signature is the canonical encoding of the
signer nonce point. -/
theorem ed25519SignatureRBytes_signBytes (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) :
    ed25519SignatureRBytes (ed25519SignBytes I H seed msg) =
      I.encodePoint (ed25519SignNoncePoint I H seed msg) := by
  unfold ed25519SignatureRBytes ed25519SignBytes
  have hlen : (I.encodePoint (ed25519SignNoncePoint I H seed msg)).length = 32 :=
    I.encodePoint_length _
  rw [← hlen, List.take_append_length]

/-- The `S` component of a signer signature is the little-endian encoding of
the signer scalar. -/
theorem ed25519SignatureScalar_signBytes (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) :
    ed25519SignatureScalar (ed25519SignBytes I H seed msg) =
      ed25519SeedSignScalar I H seed msg := by
  unfold ed25519SignatureScalar ed25519SignatureScalarBytes ed25519SignBytes
  have hlen : (I.encodePoint (ed25519SignNoncePoint I H seed msg)).length = 32 :=
    I.encodePoint_length _
  rw [← hlen, List.drop_append_length]
  exact byteStringValueLE_natToBytes _ _

/-- Byte-level Ed25519 verification control flow following the C++ API:
signature length 64, scalar `S < L`, public-key decoding, challenge
recomputation, `[S]B - [k]A` and a comparison of its canonical encoding with
`R`.  This is a value-level model; it is not a constant-time comparison
model. -/
def ed25519VerifyBytes (I : PointLayer G) (H : SHA512Interface)
    (publicKey message signature : ByteString) : Bool :=
  if signature.length = ed25519SignatureBytes then
    if ed25519SignatureScalar signature < ed25519Order then
      match I.decodePoint publicKey with
      | none => false
      | some A =>
          let k := (ed25519Challenge H (ed25519SignatureRBytes signature) publicKey message).val
          let computed := ed25519SignatureScalar signature • I.base - k • A
          decide (I.encodePoint computed = ed25519SignatureRBytes signature)
    else false
  else false

/-- Propositional mirror of the byte-level verifier. -/
def ed25519VerifyEncoded (I : PointLayer G) (H : SHA512Interface)
    (publicKey message signature : ByteString) : Prop :=
  signature.length = ed25519SignatureBytes ∧
  ed25519SignatureScalar signature < ed25519Order ∧
  ∃ A : G, I.decodePoint publicKey = some A ∧
    I.encodePoint
      (ed25519SignatureScalar signature • I.base -
        (ed25519Challenge H (ed25519SignatureRBytes signature) publicKey message).val • A) =
      ed25519SignatureRBytes signature

theorem ed25519VerifyBytes_eq_true_iff (I : PointLayer G) (H : SHA512Interface)
    (publicKey message signature : ByteString) :
    ed25519VerifyBytes I H publicKey message signature = true ↔
      ed25519VerifyEncoded I H publicKey message signature := by
  unfold ed25519VerifyBytes ed25519VerifyEncoded
  by_cases hlen : signature.length = ed25519SignatureBytes
  · simp only [ite_eq_left hlen]
    by_cases hlt : ed25519SignatureScalar signature < ed25519Order
    · simp only [ite_eq_left hlt]
      cases hdec : I.decodePoint publicKey with
      | none => simp
      | some A => simp [hlt, hlen]
    · simp [hlt]
  · simp [hlen]

theorem ed25519VerifyBytes_false_of_length (I : PointLayer G) (H : SHA512Interface)
    (publicKey message signature : ByteString)
    (h : signature.length ≠ ed25519SignatureBytes) :
    ed25519VerifyBytes I H publicKey message signature = false := by
  simp [ed25519VerifyBytes, h]

theorem ed25519VerifyBytes_false_of_scalar_ge (I : PointLayer G) (H : SHA512Interface)
    (publicKey message signature : ByteString)
    (hlen : signature.length = ed25519SignatureBytes)
    (hge : ed25519Order ≤ ed25519SignatureScalar signature) :
    ed25519VerifyBytes I H publicKey message signature = false := by
  have hnot : ¬ ed25519SignatureScalar signature < ed25519Order := not_lt.mpr hge
  simp [ed25519VerifyBytes, hlen, hnot]

theorem ed25519VerifyBytes_false_of_decode_none (I : PointLayer G) (H : SHA512Interface)
    (publicKey message signature : ByteString)
    (hlen : signature.length = ed25519SignatureBytes)
    (hnone : I.decodePoint publicKey = none) :
    ed25519VerifyBytes I H publicKey message signature = false := by
  by_cases hlt : ed25519SignatureScalar signature < ed25519Order
  · simp [ed25519VerifyBytes, hlen, hlt, hnone]
  · simp [ed25519VerifyBytes, hlen, hlt]

/-- The signer's point-level signature verifies. -/
theorem ed25519VerifyPoint_signSeed (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) :
    ed25519VerifyPoint I H (ed25519PublicKeyPoint I H seed)
      (ed25519SignNoncePoint I H seed msg) (ed25519SeedSignScalar I H seed msg) msg := by
  refine ⟨ed25519SeedSignScalar_lt I H seed msg, ?_⟩
  exact ed25519SeedSignScalar_equation I H seed msg

/-- The byte-level Ed25519 verifier accepts signatures produced by the
seed-based signer. -/
theorem ed25519VerifyBytes_sign (I : PointLayer G) (H : SHA512Interface)
    (seed msg : ByteString) :
    ed25519VerifyBytes I H (ed25519PublicKeyBytes I H seed) msg
      (ed25519SignBytes I H seed msg) = true := by
  have hlen := ed25519SignBytes_length I H seed msg
  have hR := ed25519SignatureRBytes_signBytes I H seed msg
  have hs := ed25519SignatureScalar_signBytes I H seed msg
  have hslt := ed25519SeedSignScalar_lt I H seed msg
  have hEq := ed25519SeedSignScalar_equation I H seed msg
  unfold ed25519VerifyBytes
  simp only [hlen, ite_true, hs, hslt]
  rw [ed25519PublicKeyBytes, I.decodePoint_encode]
  dsimp only
  -- the challenge in the verifier is the signer challenge
  have hchal :
      (ed25519Challenge H (ed25519SignatureRBytes (ed25519SignBytes I H seed msg))
        (I.encodePoint (ed25519PublicKeyPoint I H seed)) msg).val =
      ed25519SeedChallengeNat I H seed msg := by
    unfold ed25519SeedChallengeNat PointLayer.challengeNat
    rw [hR]
  -- the computed point is the nonce point
  have hcomp :
      ed25519SeedSignScalar I H seed msg • I.base -
        ed25519SeedChallengeNat I H seed msg • ed25519PublicKeyPoint I H seed =
      ed25519SignNoncePoint I H seed msg := by
    rw [hEq]
    exact add_sub_cancel_right _ _
  rw [hchal, hcomp, hR]
  simp

end Ed25519SeedLayer

/-! ## Concrete SHA-512 injection -/

/-- The concrete SHA-512 function packaged as the Ed25519 hash interface. -/
abbrev ed25519Sha512 : SHA512Interface :=
  NexusForce.Crypto.Sha512.sha512Interface

/-- Concrete SHA-512 hash-to-scalar: definitionally the 64-byte SHA-512
output interpreted little-endian modulo `L`. -/
theorem ed25519HashToScalar_sha512 (input : ByteString) :
    ed25519HashToScalar ed25519Sha512 input =
      (byteStringValueLE
        (NexusForce.Crypto.Sha512.sha512 input) : Ed25519Scalar) := rfl

/-- Concrete SHA-512 challenge value. -/
theorem ed25519Challenge_sha512 (R A msg : ByteString) :
    ed25519Challenge ed25519Sha512 R A msg =
      (byteStringValueLE
        (NexusForce.Crypto.Sha512.sha512 (ed25519ChallengeInput R A msg))
        : Ed25519Scalar) := rfl

/-- Point-level Ed25519 signature completeness with the concrete SHA-512
implementation (`NexusForce.Crypto.Sha512.sha512Interface`). -/
theorem ed25519VerifyPoint_signSeed_sha512 {G : Type*} [AddCommGroup G]
    (I : PointLayer G) (seed msg : ByteString) :
    ed25519VerifyPoint I ed25519Sha512 (ed25519PublicKeyPoint I ed25519Sha512 seed)
      (ed25519SignNoncePoint I ed25519Sha512 seed msg)
      (ed25519SeedSignScalar I ed25519Sha512 seed msg) msg :=
  ed25519VerifyPoint_signSeed I ed25519Sha512 seed msg

/-- Byte-level Ed25519 signature completeness with the concrete SHA-512
implementation (`NexusForce.Crypto.Sha512.sha512Interface`). -/
theorem ed25519VerifyBytes_sign_sha512 {G : Type*} [AddCommGroup G]
    (I : PointLayer G) (seed msg : ByteString) :
    ed25519VerifyBytes I ed25519Sha512 (ed25519PublicKeyBytes I ed25519Sha512 seed) msg
      (ed25519SignBytes I ed25519Sha512 seed msg) = true :=
  ed25519VerifyBytes_sign I ed25519Sha512 seed msg

/-- Fully concrete point-level Ed25519 signature completeness: the concrete
curve group and base point, the canonical point encoding/decoding, and the
concrete SHA-512 implementation. -/
theorem ed25519VerifyPoint_signSeed_concrete (seed msg : ByteString) :
    ed25519VerifyPoint ed25519PointLayer ed25519Sha512
      (ed25519PublicKeyPoint ed25519PointLayer ed25519Sha512 seed)
      (ed25519SignNoncePoint ed25519PointLayer ed25519Sha512 seed msg)
      (ed25519SeedSignScalar ed25519PointLayer ed25519Sha512 seed msg) msg :=
  ed25519VerifyPoint_signSeed ed25519PointLayer ed25519Sha512 seed msg

/-- Fully concrete byte-level Ed25519 signature completeness: the concrete
curve group and base point, the canonical point encoding/decoding, and the
concrete SHA-512 implementation. -/
theorem ed25519VerifyBytes_sign_concrete (seed msg : ByteString) :
    ed25519VerifyBytes ed25519PointLayer ed25519Sha512
      (ed25519PublicKeyBytes ed25519PointLayer ed25519Sha512 seed) msg
      (ed25519SignBytes ed25519PointLayer ed25519Sha512 seed msg) = true :=
  ed25519VerifyBytes_sign ed25519PointLayer ed25519Sha512 seed msg

end NexusForce.Crypto.Curve25519
