import Mathlib
import NexusForce.Crypto.HashSpec
import NexusForce.Crypto.Shake256

-- The parameter definitions below contain 448- and 446-bit powers.  Raise the
-- exponent-evaluation threshold so the finite `decide` checks are elaborated
-- without the default exponent-threshold warning path.
set_option exponentiation.threshold 1000

/-!
# Ed448 model layer (RFC 8032 / RFC 7748)

This module is the M2 L1 model layer for the Ed448 signature scheme and the
edwards448 curve declared in `include/NeForce/core/crypto/ed448.hpp`.

## What is modelled

* Ed448 public parameters: `p = 2^448 - 2^224 - 1`, `a = 1`,
  `d = -39081 mod p`, the subgroup order `L`, and the base point coordinates.
* An affine Edwards point specification over `ZMod p` (`Ed448Point`,
  `ed448OnCurve`, `ed448Add`, `ed448Neg`, `ed448Double`, `ed448Smul`).
* The RFC 8032 domain separator `dom4` lives in `HashSpec`; `ed448Challenge`
  hashes `dom4 || R || A || message` with SHAKE256 and interprets the 114-byte
  digest as a little-endian integer modulo `L`.
* A point-layer signature model: the signer scalar, the verification equation,
  the byte-level verifier control flow, and the corresponding specification
  predicates.
* A concrete Ed448 curve group (`Ed448CurvePoint`, `ed448CurveBasePoint`), a
  concrete `PointLayer` instance (`ed448PointLayer`), a 57-byte point encoding
  (`ed448PointEncode`) and a 57-byte scalar encoding (`ed448ScalarEncode`).
* A generic complete Edwards group-law development
  (`EdwardsModel`, for `x² + y² = 1 + d x² y²` over any field with `2 ≠ 0`
  and non-square `d`), instantiated at the Ed448 parameter `d = -39081`.
* The concrete functional SHAKE256 model from `NexusForce.Crypto.Shake256`
  exposed as `ed448Shake256`.  The generic Ed448 theorems still take an
  arbitrary `SHAKE256Interface`; concrete corollaries instantiate it with this
  model.  Ed448 does not use SHA-512, so no SHA-512 interface is imported.
* RFC 8032's deterministic seed/signing flow: the 114-byte SHAKE256 seed
  expansion, scalar clamping (`ed448PruneScalar`), the nonce prefix and nonce
  scalar (`ed448NonceFromSeed`), the encoded seed public key
  (`ed448PublicKeyBytesFromSeed`) and the seed-based signature
  (`ed448SignatureFromSeed`).
* Computational point decompression over the concrete curve: the square-root
  exponent `(p + 1) / 4`, the field ratio `(y^2 - 1)/(d y^2 - 1)`, sign-bit
  selection and the length/range/denominator guards (`ed448Sqrt`,
  `ed448PointDecodeCore`, `ed448PointDecode`).
* The C++ API boundary (`ed448GeneratePrivate`, `ed448PublicFromPrivate`,
  `ed448Sign`, `ed448Verify`), including the all-zero-seed check and the
  fixed 57-byte public-key and 114-byte signature sizes.

## What is proved

* `ed448P = 2^448 - 2^224 - 1` and `ed448Order` are prime, by explicit
  kernel-checked cube-root Pocklington certificates (factor products above the
  cube root, Fermat conditions, exact-order witnesses and base-`F`
  discriminants).  Hence `Ed448Field` and `Ed448Scalar` carry field
  instances.
* `ed448D = -39081` is a non-square in `Ed448Field` (Euler's criterion checked
  by kernel reduction).
* The affine Edwards addition law is complete, closed, commutative and
  associative over `Ed448Field`; `Ed448CurvePoint` is an `AddCommGroup`.  The
  original `ed448Add` agrees with this group addition on curve points
  (`ed448Add_curvePoint`), and closure, non-vanishing denominators and
  associativity are also stated directly for `ed448Add` on on-curve points.
* The concrete base point lies on the curve and has exact order `ed448Order`:
  both `ed448Order • B = 0` and the no-smaller-positive-multiple property are
  proved.  The order computation is carried out in projective coordinates and
  transferred to the affine group through proved projective/affine
  correspondence; the finite coordinate check is a kernel `decide` reduction.
* Identity, commutativity, negation involution, curve preservation under
  negation, and the basic recursion equations for natural-number scalar
  multiplication.
* The 57-byte point encoding used by the model (`ed448PointEncode`, the
  y-coordinate plus the low bit of x in the final byte) is injective, and the
  57-byte scalar encoding round-trips the integer value for scalars below
  `256^57`.  `ed448VerifyBytes_of_encoded_signature` proves completeness for
  the fully byte-encoded signature `encode(R) || encode(S)`.
* Concrete SHAKE256 instantiations: `ed448HashToScalar_shake256`,
  `ed448Challenge_shake256`, the generic-oracle
  `ed448VerifyBytes_of_encoded_signature_shake256`, and the fully concrete
  `ed448Concrete_verifyBytes_of_encoded_signature_shake256` with
  `ed448PointLayer` and `ed448Shake256`.  The generic versions still
  quantify over an arbitrary `SHAKE256Interface`.
* The deterministic seed flow is complete: for a 57-byte seed, the derived
  public key and the signature built from the derived secret scalar and nonce
  verify (`ed448VerifyBytes_of_seed_signature`, and its concrete version
  `ed448VerifyBytes_of_seed_signature_shake256`).  The clamping function is
  proved to clear the low two bits, set bit 447 and remain below `2^448`.
* The concrete decoder's acceptance set is characterized exactly: it returns
  `some P` iff the input is the canonical encoding of `P`, and returns `none`
  iff the input is not the encoding of any point
  (`ed448PointLayer_decodePoint_eq_some_iff`,
  `ed448PointLayer_decodePoint_eq_none_iff`, and the direct
  `ed448PointDecode_eq_some_iff` / `ed448PointDecode_eq_none_iff`).
  `ed448CanonicalPointEncoding` is the corresponding predicate.
* The concrete decoder is computational.  `ed448PointDecode` checks the
  57-byte length, unused sign-bit bits and `y < p`, computes
  `x^2 = (y^2 - 1)/(d y^2 - 1)`, takes the square root by the exponent
  `(p + 1) / 4`, rejects non-squares and the `x = 0, sign = 1` case, and
  selects the root with the requested low bit.  `ed448Sqrt_sq` proves the
  square-root property on squares; the length, y-range, denominator,
  non-square and zero-sign guards have direct rejection theorems.  The
  `PointLayer` interface now also carries `decodePoint_sound`, so an abstract
  layer has both directions of the canonical-encoding specification
  (`PointLayer.decodePoint_eq_some_iff`).
* For the abstract point layer: the verification equation, the fact that the
  signer scalar satisfies it, uniqueness of the verifier scalar when the base
  point has exact order `L`, and the equivalence of the byte-level verifier
  with its specification.  The verifier rejects wrong lengths, out-of-range
  `S` and failed public-key decoding.
* The deterministic API boundary: `ed448SeedInitialized` /
  `ed448SeedCheck` capture the C++ all-zero-seed check; public keys and
  signatures produced from ready seeds have lengths 57 and 114; the public
  key and signature `R` bytes are accepted by the computational decoder; and
  a successful `public_from_private` followed by a successful `sign` is
  accepted by `ed448Verify` (`ed448Verify_publicFromPrivate_sign`).
  `ed448GeneratePrivate` models the 57-byte draw from an explicit entropy
  byte string.

## What is not proved

* `PointLayer` remains an interface.  The concrete instance
  `ed448PointLayer` uses the computational decoder and supplies both
  completeness and soundness, but generic signature theorems still take
  `PointLayer` and `SHAKE256Interface` as explicit parameters.  The decoder
  works with `ZMod` field arithmetic (including field division/inverse) and
  returns an affine point; it is not a refinement of the C++ projective point
  arithmetic, `field_invert`/`mod_exp_public` implementation, limb
  representation or exception objects.
* The scalar encoding is only specified for scalars below `256^57` (all scalars
  below `L` qualify); the byte-level verifier's treatment of non-canonical
  scalar spellings beyond `S ≥ L` is not separately modelled.
* The deterministic seed/signing flow and the runtime all-zero-seed check are
  modelled.  Random seed generation is modelled only as taking 57 bytes from
  an explicit entropy byte string; the distribution, unpredictability and the
  probability of an all-zero draw are not modelled.  The C++ `value_exception`
  is represented by `Option.none`, not by a faithful exception type or
  message, and fixed-size array types are represented by length checks on
  byte strings.
* The generic Ed448 results still keep `SHAKE256Interface` replaceable.  The
  concrete corollaries use the functional model in
  `NexusForce.Crypto.Shake256`; this module does not prove FIPS 202
  equivalence, test-vector agreement or any digest security property.
* No C++ refinement, no constant-time claim and no cryptographic security
  (unforgeability etc.) is proved.  This is an L1 model only.

The proofs use `decide` for finite arithmetic facts (base point curve
equation, primality certificates, the non-square witness for `d`, projective
scalar-multiplication coordinates, and the small prime-factor certificates).
Those are kernel-checked computations, not compiled evaluation.  The
byte-level verifier additionally uses the decidable equality of byte strings to
model the final encoding comparison.  No `native_decide`, `sorry`, `admit` or
unapproved axiom is used in this module.
-/

noncomputable section

namespace NexusForce.Crypto.Ed448

open NexusForce.Crypto.HashSpec

/-! ## Sizes and public curve parameters -/

/-- Size of the Ed448 point encoding (57 bytes). -/
def ed448PointBytes : Nat := 57

/-- Size of the Ed448 private seed and public key (57 bytes). -/
def ed448PublicKeyBytes : Nat := 57

/-- Size of the Ed448 signature `R || S` (114 bytes). -/
def ed448SignatureBytes : Nat := 114

/-- Size of the Ed448 scalar byte encoding (57 bytes). -/
def ed448ScalarBytes : Nat := 57

/-- Size of the SHAKE256 digest used by Ed448 (114 bytes). -/
def ed448DigestBytes : Nat := 114

theorem ed448PointBytes_eq : ed448PointBytes = 57 := rfl

theorem ed448PublicKeyBytes_eq : ed448PublicKeyBytes = 57 := rfl

theorem ed448SignatureBytes_eq : ed448SignatureBytes = 114 := rfl

theorem ed448ScalarBytes_eq : ed448ScalarBytes = 57 := rfl

theorem ed448DigestBytes_eq : ed448DigestBytes = 114 := rfl

/-- Ed448 field prime `p = 2^448 - 2^224 - 1`. -/
def ed448P : Nat := 2 ^ 448 - 2 ^ 224 - 1

/-- Ed448 Edwards parameter `a = 1`. -/
def ed448A : Nat := 1

/-- Ed448 Edwards parameter `d = -39081 mod p`. -/
def ed448D : Nat := ed448P - 39081

/-- Ed448 subgroup order
`L = 2^446 - 13818066809895115352007386748515426880336692474882178609894547503885`. -/
def ed448Order : Nat :=
  181709681073901722637330951972001133588410340171829515070372549795146003961539585716195755291692375963310293709091662304773755859649779

/-- Standard little-endian base point x coordinate as an integer. -/
def ed448BaseXNat : Nat :=
  0x4f1970c66bed0ded221d15a622bf36da9e146570470f1767ea6de324a3d3a46412ae1af72ab66511433b80e18b00938e2626a82bc70cc05e

/-- Standard little-endian base point y coordinate as an integer. -/
def ed448BaseYNat : Nat :=
  0x693f46716eb6bc248876203756c9c7624bea73736ca3984087789c1e05a0c2d73ad3ff1ce67c39c4fdbd132c4ed7c8ad9808795bf230fa14

theorem ed448A_eq : ed448A = 1 := rfl

theorem ed448D_eq : ed448D = ed448P - 39081 := rfl

theorem ed448Order_eq :
    ed448Order =
      2 ^ 446 - 13818066809895115352007386748515426880336692474882178609894547503885 := by
  decide

theorem ed448Order_pos : 0 < ed448Order := by
  decide

theorem ed448BaseXNat_lt : ed448BaseXNat < ed448P := by
  decide

theorem ed448BaseYNat_lt : ed448BaseYNat < ed448P := by
  decide

/-! ## Field and affine Edwards point specification -/

/-- The Ed448 prime field.  `ed448P` is defined as a natural number; primality
of `ed448P` is not proved in this module. -/
abbrev Ed448Field := ZMod ed448P

/-- An affine point on the Ed448 Edwards curve (not yet restricted to the
curve by the type). -/
structure Ed448Point where
  /-- Affine x coordinate. -/
  x : Ed448Field
  /-- Affine y coordinate. -/
  y : Ed448Field
  deriving DecidableEq

/-- Standard base point x coordinate in `ZMod p`. -/
def ed448BaseX : Ed448Field := (ed448BaseXNat : Ed448Field)

/-- Standard base point y coordinate in `ZMod p`. -/
def ed448BaseY : Ed448Field := (ed448BaseYNat : Ed448Field)

/-- The identity of the Edwards curve. -/
def ed448Identity : Ed448Point := ⟨0, 1⟩

/-- The standard Ed448 base point. -/
def ed448BasePoint : Ed448Point := ⟨ed448BaseX, ed448BaseY⟩

/-- The affine Ed448 curve equation `x^2 + y^2 = 1 + d x^2 y^2`. -/
def ed448OnCurve (P : Ed448Point) : Prop :=
  P.x ^ 2 + P.y ^ 2 = 1 + (ed448D : Ed448Field) * P.x ^ 2 * P.y ^ 2

/-- Affine point negation: `(x, y) ↦ (-x, y)`. -/
def ed448Neg (P : Ed448Point) : Ed448Point := ⟨-P.x, P.y⟩

/-- Affine Ed448 addition in the Edwards form
`(x1 y2 + y1 x2)/(1 + d x1 x2 y1 y2)` and
`(y1 y2 - x1 x2)/(1 - d x1 x2 y1 y2)`.  The denominators are not checked in
this definition; see `ed448Add_neg_of_mul_inv_eq_one` for the inverse law and
the module documentation for the missing general closure/completeness proof. -/
def ed448Add (P Q : Ed448Point) : Ed448Point :=
  ⟨(P.x * Q.y + P.y * Q.x) * (1 + (ed448D : Ed448Field) * P.x * Q.x * P.y * Q.y)⁻¹,
   (P.y * Q.y - P.x * Q.x) * (1 - (ed448D : Ed448Field) * P.x * Q.x * P.y * Q.y)⁻¹⟩

/-- Point doubling specified as `P + P`. -/
def ed448Double (P : Ed448Point) : Ed448Point := ed448Add P P

/-- Natural-number scalar multiplication by repeated affine addition, starting
at the identity.  Associativity/distributivity are not proved because the
group law for the concrete affine curve is not proved here. -/
def ed448Smul (n : Nat) (P : Ed448Point) : Ed448Point :=
  Nat.rec ed448Identity (fun _ acc => ed448Add acc P) n

theorem ed448BasePoint_onCurve : ed448OnCurve ed448BasePoint := by
  unfold ed448OnCurve ed448BasePoint ed448BaseX ed448BaseY
    ed448BaseXNat ed448BaseYNat ed448D ed448P
  decide

theorem ed448OnCurve_identity : ed448OnCurve ed448Identity := by
  norm_num [ed448OnCurve, ed448Identity]

theorem ed448Neg_neg (P : Ed448Point) : ed448Neg (ed448Neg P) = P := by
  cases P
  simp [ed448Neg]

theorem ed448Neg_identity : ed448Neg ed448Identity = ed448Identity := by
  simp [ed448Neg, ed448Identity]

theorem ed448OnCurve_neg {P : Ed448Point} (hP : ed448OnCurve P) :
    ed448OnCurve (ed448Neg P) := by
  simpa [ed448OnCurve, ed448Neg] using hP

theorem ed448Add_comm (P Q : Ed448Point) : ed448Add P Q = ed448Add Q P := by
  cases P with
  | mk Px Py =>
      cases Q with
      | mk Qx Qy =>
          simp only [ed448Add, Ed448Point.mk.injEq]
          constructor <;> ring_nf

theorem ed448Add_identity_right (P : Ed448Point) :
    ed448Add P ed448Identity = P := by
  cases P with
  | mk Px Py =>
      simp [ed448Add, ed448Identity]

theorem ed448Add_identity_left (P : Ed448Point) :
    ed448Add ed448Identity P = P := by
  rw [ed448Add_comm, ed448Add_identity_right]

@[simp] theorem ed448Smul_zero (P : Ed448Point) :
    ed448Smul 0 P = ed448Identity := rfl

@[simp] theorem ed448Smul_succ (n : Nat) (P : Ed448Point) :
    ed448Smul (n + 1) P = ed448Add (ed448Smul n P) P := rfl

theorem ed448Smul_one (P : Ed448Point) : ed448Smul 1 P = P := by
  simp [ed448Smul, ed448Add_identity_left]

theorem ed448Smul_two (P : Ed448Point) : ed448Smul 2 P = ed448Add P P := by
  change ed448Add (ed448Add ed448Identity P) P = ed448Add P P
  rw [ed448Add_identity_left]

theorem ed448Smul_identity (n : Nat) : ed448Smul n ed448Identity = ed448Identity := by
  induction n with
  | zero => rfl
  | succ n ih =>
      simp [ed448Smul_succ, ih, ed448Add_identity_left]

theorem ed448Smul_two_eq_double (P : Ed448Point) :
    ed448Smul 2 P = ed448Double P := by
  rw [ed448Smul_two]
  rfl

/-- The integer denominator `1 + d x_base^2 y_base^2` of the base-point
addition law. -/
def ed448BaseDenomNat : Nat :=
  1 + ed448D * ed448BaseXNat ^ 2 * ed448BaseYNat ^ 2

theorem ed448BaseDenomNat_coprime : Nat.Coprime ed448BaseDenomNat ed448P := by
  unfold ed448BaseDenomNat ed448BaseXNat ed448BaseYNat ed448D ed448P
  decide

theorem ed448BasePoint_denom_mul_inv_eq_one :
    ((1 : Ed448Field) + (ed448D : Ed448Field) * ed448BaseX ^ 2 * ed448BaseY ^ 2) *
      ((1 : Ed448Field) + (ed448D : Ed448Field) * ed448BaseX ^ 2 * ed448BaseY ^ 2)⁻¹ =
      1 := by
  have hden :
      (1 + (ed448D : Ed448Field) * ed448BaseX ^ 2 * ed448BaseY ^ 2) =
        ((ed448BaseDenomNat : Nat) : Ed448Field) := by
    unfold ed448BaseDenomNat ed448BaseX ed448BaseY ed448BaseXNat ed448BaseYNat
    push_cast
    ring
  rw [hden]
  exact ZMod.coe_mul_inv_eq_one ed448BaseDenomNat ed448BaseDenomNat_coprime

/-- Inverse law for the affine Edwards addition: if `P` is on the curve and
`1 + d x^2 y^2` is invertible with the inverse supplied by `ZMod`'s `Inv`, then
`P + (-P)` is the identity.  On an actual prime field the nonzero-denominator
condition follows from the curve equation and non-squareness of `d`; that
argument is not proved here. -/
theorem ed448Add_neg_of_mul_inv_eq_one {P : Ed448Point} (hP : ed448OnCurve P)
    (hden :
      ((1 : Ed448Field) + (ed448D : Ed448Field) * P.x ^ 2 * P.y ^ 2) *
        ((1 : Ed448Field) + (ed448D : Ed448Field) * P.x ^ 2 * P.y ^ 2)⁻¹ = 1) :
    ed448Add P (ed448Neg P) = ed448Identity := by
  cases P with
  | mk Px Py =>
      simp only [ed448Add, ed448Neg, ed448Identity, Ed448Point.mk.injEq]
      constructor
      · ring
      · have hP' := hP
        simp only [ed448OnCurve] at hP'
        have hnum :
            Py * Py - Px * (-Px) =
              1 + (ed448D : Ed448Field) * Px ^ 2 * Py ^ 2 := by
          linear_combination hP'
        have hdenEq :
            1 - (ed448D : Ed448Field) * Px * (-Px) * Py * Py =
              1 + (ed448D : Ed448Field) * Px ^ 2 * Py ^ 2 := by
          ring
        rw [hnum, hdenEq]
        exact hden

theorem ed448BasePoint_add_neg :
    ed448Add ed448BasePoint (ed448Neg ed448BasePoint) = ed448Identity := by
  apply ed448Add_neg_of_mul_inv_eq_one ed448BasePoint_onCurve
  simpa [ed448BasePoint] using ed448BasePoint_denom_mul_inv_eq_one

/-! ## Scalar, challenge hash and the abstract point layer -/

/-- The Ed448 scalar ring modulo the subgroup order.  Primality of
`ed448Order` is not proved here; `ZMod ed448Order` is only used as a ring. -/
abbrev Ed448Scalar := ZMod ed448Order

/-- SHAKE256-based hash-to-scalar: hash the input with SHAKE256 to 114 bytes,
interpret those bytes as a little-endian unsigned integer and reduce modulo
`L`. -/
def ed448HashToScalar (H : SHAKE256Interface) (input : ByteString) : Ed448Scalar :=
  (byteStringValueLE (H.hash input ed448DigestBytes) : Ed448Scalar)

/-- RFC 8032 Ed448 challenge `k = SHAKE256(dom4 || R || A || M, 114) mod L`.
The SHAKE256 implementation is an explicit interface parameter. -/
def ed448Challenge (H : SHAKE256Interface) (R A msg : ByteString) : Ed448Scalar :=
  ed448HashToScalar H (ed448ChallengeInput R A msg)

theorem ed448HashToScalar_digest_length (H : SHAKE256Interface) (input : ByteString) :
    (H.hash input ed448DigestBytes).length = ed448DigestBytes :=
  H.hash_length input ed448DigestBytes

theorem ed448Challenge_digest_length (H : SHAKE256Interface)
    (R A msg : ByteString) :
    (H.hash (ed448ChallengeInput R A msg) ed448DigestBytes).length = ed448DigestBytes :=
  H.hash_length (ed448ChallengeInput R A msg) ed448DigestBytes

theorem ed448Challenge_val_lt (H : SHAKE256Interface) (R A msg : ByteString) :
    (ed448Challenge H R A msg).val < ed448Order := by
  unfold ed448Challenge ed448HashToScalar
  rw [ZMod.val_natCast]
  exact Nat.mod_lt _ ed448Order_pos

/-- R component (`signature[0..57)`) of a byte-encoded signature. -/
def ed448SignatureRBytes (signature : ByteString) : ByteString := signature.take ed448PointBytes

/-- S component (`signature[57..114)`) of a byte-encoded signature. -/
def ed448SignatureScalarBytes (signature : ByteString) : ByteString :=
  signature.drop ed448PointBytes

/-- A signature scalar parsed as a little-endian integer `S`.  The signature
length check is performed separately by the verifier. -/
def ed448SignatureScalar (signature : ByteString) : Nat :=
  byteStringValueLE (ed448SignatureScalarBytes signature)

theorem ed448SignatureRBytes_length_of_length {signature : ByteString}
    (h : signature.length = ed448SignatureBytes) :
    (ed448SignatureRBytes signature).length = ed448PointBytes := by
  simp [ed448SignatureRBytes, ed448PointBytes, ed448SignatureBytes] at h ⊢
  omega

theorem ed448SignatureScalarBytes_length_of_length {signature : ByteString}
    (h : signature.length = ed448SignatureBytes) :
    (ed448SignatureScalarBytes signature).length = ed448ScalarBytes := by
  simp [ed448SignatureScalarBytes, ed448ScalarBytes, ed448PointBytes, ed448SignatureBytes] at h ⊢
  omega

/-- Interface for the point layer used by the signature model.

`G` is an additive commutative group.  The group law, the order facts for the
base point, a canonical 57-byte point encoding and a decoder satisfying both
directions of the canonical-encoding specification are the interface
assumptions.  For Ed448 they are discharged by `ed448PointLayer` (using
`Ed448CurvePoint`, `ed448CurveBasePoint`, `ed448PointEncode` and the
computational `ed448PointDecode`).  `decodePoint_encode` states completeness
on canonical encodings; `decodePoint_sound` states that any successful decode
was of a canonical encoding. -/
structure PointLayer (G : Type*) [AddCommGroup G] where
  /-- The distinguished Ed448 base point. -/
  base : G
  /-- The subgroup order annihilates the base point. -/
  order_dvd : ed448Order • base = 0
  /-- The base point has exact order `L` (no smaller positive multiple). -/
  base_exact_order : ∀ k : Nat, 1 ≤ k → k < ed448Order → k • base ≠ 0
  /-- Canonical 57-byte point encoding. -/
  encodePoint : G → ByteString
  /-- The point encoding always has 57 bytes. -/
  encodePoint_length : ∀ P : G, (encodePoint P).length = ed448PointBytes
  /-- Point decoding; `none` models a failed decoding. -/
  decodePoint : ByteString → Option G
  /-- Decoding a canonical encoding returns the original point. -/
  decodePoint_encode : ∀ P : G, decodePoint (encodePoint P) = some P
  /-- Decoding succeeds only when the byte string is the canonical encoding
  of the returned point. -/
  decodePoint_sound : ∀ (bs : ByteString) (P : G),
    decodePoint bs = some P → encodePoint P = bs

/-- For a `PointLayer`, decoding returns `some P` exactly for the canonical
encoding of `P`. -/
theorem PointLayer.decodePoint_eq_some_iff {G : Type*} [AddCommGroup G]
    (I : PointLayer G) (bs : ByteString) (P : G) :
    I.decodePoint bs = some P ↔ I.encodePoint P = bs := by
  constructor
  · exact I.decodePoint_sound bs P
  · intro h
    rw [← h]
    exact I.decodePoint_encode P

section SignatureModel

variable {G : Type*} [AddCommGroup G]

/-- The challenge scalar in its canonical natural-number representative. -/
def PointLayer.challengeNat (I : PointLayer G) (H : SHAKE256Interface)
    (A R : G) (msg : ByteString) : Nat :=
  (ed448Challenge H (I.encodePoint R) (I.encodePoint A) msg).val

theorem pointLayer_challengeNat_lt (I : PointLayer G) (H : SHAKE256Interface)
    (A R : G) (msg : ByteString) :
    I.challengeNat H A R msg < ed448Order :=
  ed448Challenge_val_lt H (I.encodePoint R) (I.encodePoint A) msg

/-- Public-key derivation from a scalar in the abstract point layer. -/
def ed448PublicKeyFromScalar (I : PointLayer G) (a : Nat) : G := a • I.base

/-- Nonce point `R = r • B` used by the signer model. -/
def ed448SignNonce (I : PointLayer G) (r : Nat) : G := r • I.base

/-- Point-level Ed448 verification specification:
`S < L` and `[S]B = R + [k]A` with `k = SHAKE256(dom4 || R || A || M, 114)
mod L`.  Here `R` and `A` are points; their canonical encodings are used for
the challenge hash. -/
def ed448VerifyPoint (I : PointLayer G) (H : SHAKE256Interface)
    (A R : G) (s : Nat) (msg : ByteString) : Prop :=
  s < ed448Order ∧ s • I.base = R + I.challengeNat H A R msg • A

/-- The signer scalar model: `s = (r + k a) mod L`, where `A = [a]B`,
`R = [r]B`, and `k` is the challenge over the canonical encodings of `R` and
`A` and the message.  This is the scalar step only; the deterministic seed
expansion, clamping and nonce derivation are provided separately by
`ed448SecretScalarFromSeed`, `ed448NonceFromSeed` and
`ed448SignatureFromSeed`. -/
def ed448SignScalar (I : PointLayer G) (H : SHAKE256Interface)
    (a r : Nat) (msg : ByteString) : Nat :=
  let A := ed448PublicKeyFromScalar I a
  let R := ed448SignNonce I r
  (r + I.challengeNat H A R msg * a) % ed448Order

theorem ed448VerifyPoint_iff (I : PointLayer G) (H : SHAKE256Interface)
    (A R : G) (s : Nat) (msg : ByteString) :
    ed448VerifyPoint I H A R s msg ↔
      s < ed448Order ∧ s • I.base = R + I.challengeNat H A R msg • A := Iff.rfl

theorem ed448VerifyPoint_scalar_lt (I : PointLayer G) (H : SHAKE256Interface)
    {A R : G} {s : Nat} {msg : ByteString}
    (h : ed448VerifyPoint I H A R s msg) : s < ed448Order := h.1

/-- Reduction of a scalar multiple modulo the base-point order. -/
theorem ed448_mod_nsmul_base (I : PointLayer G) (n : Nat) :
    (n % ed448Order) • I.base = n • I.base := by
  have h : n = n % ed448Order + ed448Order * (n / ed448Order) :=
    (Nat.mod_add_div n ed448Order).symm
  calc
    (n % ed448Order) • I.base = n • I.base := by
      conv_rhs => rw [h]
      rw [add_nsmul, mul_nsmul, I.order_dvd, smul_zero, add_zero]
    _ = n • I.base := rfl

theorem ed448SignScalar_lt (I : PointLayer G) (H : SHAKE256Interface)
    (a r : Nat) (msg : ByteString) :
    ed448SignScalar I H a r msg < ed448Order := by
  unfold ed448SignScalar
  exact Nat.mod_lt _ ed448Order_pos

theorem ed448SignScalar_equation (I : PointLayer G) (H : SHAKE256Interface)
    (a r : Nat) (msg : ByteString) :
    ed448SignScalar I H a r msg • I.base =
      ed448SignNonce I r +
        I.challengeNat H (ed448PublicKeyFromScalar I a) (ed448SignNonce I r) msg •
          ed448PublicKeyFromScalar I a := by
  unfold ed448SignScalar ed448PublicKeyFromScalar ed448SignNonce
  have h := ed448_mod_nsmul_base I
    (r + I.challengeNat H (a • I.base) (r • I.base) msg * a)
  rw [h, add_nsmul, mul_nsmul']

theorem ed448SignScalar_verifies (I : PointLayer G) (H : SHAKE256Interface)
    (a r : Nat) (msg : ByteString) :
    ed448VerifyPoint I H (ed448PublicKeyFromScalar I a) (ed448SignNonce I r)
      (ed448SignScalar I H a r msg) msg := by
  refine ⟨ed448SignScalar_lt I H a r msg, ?_⟩
  exact ed448SignScalar_equation I H a r msg

/-- For a fixed public key, signature point `R` and message, at most one scalar
`S < L` satisfies the verification equation when `B` has exact order `L`. -/
theorem ed448VerifyPoint_scalar_unique (I : PointLayer G) (H : SHAKE256Interface)
    (A R : G) (msg : ByteString) {s1 s2 : Nat}
    (h1 : ed448VerifyPoint I H A R s1 msg)
    (h2 : ed448VerifyPoint I H A R s2 msg) :
    s1 = s2 := by
  unfold ed448VerifyPoint at h1 h2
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
    have hltL : s2 - s1 < ed448Order := by omega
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
    have hltL : s1 - s2 < ed448Order := by omega
    exact I.base_exact_order (s1 - s2) hpos hltL hdiff

/-! ## Byte-level verifier specification -/

/-- Prop-level mirror of the byte-level verifier: signature length 114, scalar
`S < L`, and a decoded public key `A` for which the recomputed point
`[S]B - [k]A` encodes to the signature's `R` bytes. -/
def ed448VerifyEncoded (I : PointLayer G) (H : SHAKE256Interface)
    (publicKey message signature : ByteString) : Prop :=
  signature.length = ed448SignatureBytes ∧
  ed448SignatureScalar signature < ed448Order ∧
  ∃ A : G, I.decodePoint publicKey = some A ∧
    I.encodePoint
      (ed448SignatureScalar signature • I.base -
        (ed448Challenge H (ed448SignatureRBytes signature) publicKey message).val • A) =
      ed448SignatureRBytes signature

/-- Byte-level Ed448 verification control flow following the C++ API: reject
wrong signature length, reject `S >= L`, reject failed public-key decoding,
recompute `[S]B + [k](-A)`, and compare its canonical encoding with the
signature's `R` bytes.  This is a value-level model; it is not a constant-time
comparison model. -/
def ed448VerifyBytes (I : PointLayer G) (H : SHAKE256Interface)
    (publicKey message signature : ByteString) : Bool :=
  if signature.length = ed448SignatureBytes then
    if ed448SignatureScalar signature < ed448Order then
      match I.decodePoint publicKey with
      | none => false
      | some A =>
          let k := ed448Challenge H (ed448SignatureRBytes signature) publicKey message
          let computed := ed448SignatureScalar signature • I.base - k.val • A
          decide (I.encodePoint computed = ed448SignatureRBytes signature)
    else false
  else false

theorem ed448VerifyBytes_eq_true_iff (I : PointLayer G) (H : SHAKE256Interface)
    (publicKey message signature : ByteString) :
    ed448VerifyBytes I H publicKey message signature = true ↔
      ed448VerifyEncoded I H publicKey message signature := by
  unfold ed448VerifyBytes ed448VerifyEncoded
  by_cases hlen : signature.length = ed448SignatureBytes
  · simp only [ite_eq_left hlen]
    by_cases hlt : ed448SignatureScalar signature < ed448Order
    · simp only [ite_eq_left hlt]
      cases hdec : I.decodePoint publicKey with
      | none => simp
      | some A =>
          simp [decide_eq_true_eq, hlen, hlt]
    · simp [hlt]
  · simp [hlen]

theorem ed448VerifyBytes_false_of_length (I : PointLayer G) (H : SHAKE256Interface)
    (publicKey message signature : ByteString)
    (h : signature.length ≠ ed448SignatureBytes) :
    ed448VerifyBytes I H publicKey message signature = false := by
  simp [ed448VerifyBytes, h]

theorem ed448VerifyBytes_false_of_scalar_ge (I : PointLayer G) (H : SHAKE256Interface)
    (publicKey message signature : ByteString)
    (hlen : signature.length = ed448SignatureBytes)
    (hge : ed448Order ≤ ed448SignatureScalar signature) :
    ed448VerifyBytes I H publicKey message signature = false := by
  have hnot : ¬ ed448SignatureScalar signature < ed448Order := not_lt.mpr hge
  simp [ed448VerifyBytes, hlen, hnot]

theorem ed448VerifyBytes_false_of_decode_none (I : PointLayer G) (H : SHAKE256Interface)
    (publicKey message signature : ByteString)
    (hlen : signature.length = ed448SignatureBytes)
    (hnone : I.decodePoint publicKey = none) :
    ed448VerifyBytes I H publicKey message signature = false := by
  by_cases hlt : ed448SignatureScalar signature < ed448Order
  · simp [ed448VerifyBytes, hlen, hlt, hnone]
  · simp [ed448VerifyBytes, hlen, hlt]

/-- The verifier succeeds exactly when there are decoded/encoded points `A`,
`R` satisfying `len(signature) = 114`, `S < L`, `R_bytes = encode(R)` and
`[S]B = R + [k]A`. -/
theorem ed448VerifyBytes_eq_true_iff_equation (I : PointLayer G)
    (H : SHAKE256Interface) (publicKey message signature : ByteString) :
    ed448VerifyBytes I H publicKey message signature = true ↔
      signature.length = ed448SignatureBytes ∧
      ed448SignatureScalar signature < ed448Order ∧
      ∃ A R : G, I.decodePoint publicKey = some A ∧
        ed448SignatureRBytes signature = I.encodePoint R ∧
        ed448SignatureScalar signature • I.base =
          R + (ed448Challenge H (ed448SignatureRBytes signature) publicKey message).val • A := by
  rw [ed448VerifyBytes_eq_true_iff]
  unfold ed448VerifyEncoded
  constructor
  · rintro ⟨hlen, hlt, A, hdec, hEq⟩
    refine ⟨hlen, hlt, A,
      ed448SignatureScalar signature • I.base -
        (ed448Challenge H (ed448SignatureRBytes signature) publicKey message).val • A,
      hdec, hEq.symm, ?_⟩
    abel
  · rintro ⟨hlen, hlt, A, R, hdec, hR, hEq⟩
    refine ⟨hlen, hlt, A, hdec, ?_⟩
    calc
      I.encodePoint
          (ed448SignatureScalar signature • I.base -
            (ed448Challenge H (ed448SignatureRBytes signature) publicKey message).val • A) =
          I.encodePoint R := by
            congr 1
            rw [hEq]
            abel
      _ = ed448SignatureRBytes signature := hR.symm

/-- Completeness of the byte-level verifier for any signature byte string whose
`R` bytes are the canonical encoding of `[r]B` and whose parsed scalar is the
signer scalar `(r + k a) mod L`.  This theorem isolates the signature
scalar/encoding interface; the caller supplies the parsed scalar, and scalar
byte serialization is provided separately by `ed448ScalarEncode`. -/
theorem ed448VerifyBytes_of_signature (I : PointLayer G) (H : SHAKE256Interface)
    (a r : Nat) (msg signature : ByteString)
    (hlen : signature.length = ed448SignatureBytes)
    (hR : ed448SignatureRBytes signature = I.encodePoint (ed448SignNonce I r))
    (hs : ed448SignatureScalar signature = ed448SignScalar I H a r msg) :
    ed448VerifyBytes I H (I.encodePoint (ed448PublicKeyFromScalar I a)) msg signature = true := by
  rw [ed448VerifyBytes_eq_true_iff]
  unfold ed448VerifyEncoded
  refine ⟨hlen, ?_, ?_⟩
  · rw [hs]
    exact ed448SignScalar_lt I H a r msg
  · refine ⟨ed448PublicKeyFromScalar I a, ?_, ?_⟩
    · exact I.decodePoint_encode (ed448PublicKeyFromScalar I a)
    · have hk :
          I.challengeNat H (ed448PublicKeyFromScalar I a) (ed448SignNonce I r) msg =
            (ed448Challenge H (ed448SignatureRBytes signature)
              (I.encodePoint (ed448PublicKeyFromScalar I a)) msg).val := by
        unfold PointLayer.challengeNat
        rw [← hR]
      have hcalc :
          ed448SignatureScalar signature • I.base -
              (ed448Challenge H (ed448SignatureRBytes signature)
                (I.encodePoint (ed448PublicKeyFromScalar I a)) msg).val •
                ed448PublicKeyFromScalar I a =
            ed448SignNonce I r := by
        rw [hs, ed448SignScalar_equation, hk]
        abel
      rw [hcalc, ← hR]

end SignatureModel

set_option maxRecDepth 1000000

/-! ## Kernel-checked prime certificates

`ed448P` and `ed448Order` are proved prime with explicit certificates checked by
the Lean kernel.  The `p - 1` factorisations available for Ed448 only supply
products above the cube root, so the certificate uses the cube-root form of
Pocklington's criterion (Maurer/Brillhart-Lehmer-Selfridge style): the known
factor product `F` exceeds `p ^ (1/3)`, and a base-`F` digit discriminant check
rules out the two-prime-factor case.  The public theorem
`nat_prime_of_pocklington_cbrt` isolates the number-theoretic argument; the
`decide` calls below check the concrete powers, partitions and non-square
discriminants by kernel evaluation (no `native_decide`). -/

private lemma zmod_pow_ne_one_mod_of_mul_mod_eq_one {p r w e g x : ℕ}
    (hr : r.Prime) (hrp : r ∣ p)
    (hg : g = Nat.powMod w e p)
    (hx : ((g - 1) * x) % p = 1) :
    (w : ZMod r) ^ e ≠ 1 := by
  intro hwe
  have hwe_mod : w ^ e % r = 1 := by
    have hcast : ((w ^ e : ℕ) : ZMod r) = ((1 : ℕ) : ZMod r) := by
      simpa [Nat.cast_pow] using hwe
    have := (ZMod.natCast_eq_natCast_iff' (w ^ e) 1 r).mp hcast
    simpa [Nat.mod_eq_of_lt hr.one_lt] using this
  have hg_mod : g % r = 1 := by
    rw [hg, Nat.powMod_def, Nat.mod_mod_of_dvd _ hrp, hwe_mod]
  have hxr : ((g - 1) * x) % r = 1 := by
    rw [← Nat.mod_mod_of_dvd ((g - 1) * x) hrp, hx]
    exact Nat.mod_eq_of_lt hr.one_lt
  have hg_sub : (g - 1) % r = 0 := by
    apply Nat.sub_mod_eq_zero_of_mod_eq
    rw [hg_mod, Nat.mod_eq_of_lt hr.one_lt]
  rw [Nat.mul_mod, hg_sub, Nat.zero_mul, Nat.zero_mod] at hxr
  omega


private lemma dvd_pred_of_pocklington {p F w : ℕ}
    (hp : 2 ≤ p) (hF : 0 < F) (hFdvd : F ∣ p - 1)
    (hFsq : Squarefree F)
    (hw : Nat.powMod w (p - 1) p = 1)
    (hq : ∀ q, q.Prime → q ∣ F →
       ∃ x, ((Nat.powMod w ((p - 1) / q) p - 1) * x) % p = 1)
    {r : ℕ} (hr : r.Prime) (hrp : r ∣ p) : F ∣ r - 1 := by
  have hwr : (w : ZMod r) ^ (p - 1) = 1 := by
    have hmodp : w ^ (p - 1) % p = 1 := by
      rw [← Nat.powMod_def]; exact hw
    have hmodr : w ^ (p - 1) % r = 1 := by
      calc w ^ (p - 1) % r = (w ^ (p - 1) % p) % r := by
            rw [Nat.mod_mod_of_dvd _ hrp]
           _ = 1 % r := by rw [hmodp]
           _ = 1 := Nat.mod_eq_of_lt hr.one_lt
    have hcast : ((w ^ (p - 1) : ℕ) : ZMod r) = ((1 : ℕ) : ZMod r) := by
      rw [ZMod.natCast_eq_natCast_iff']
      simpa [Nat.mod_eq_of_lt hr.one_lt] using hmodr
    simpa [Nat.cast_pow] using hcast
  have hnotdvd : ¬ r ∣ w := by
    intro hdiv
    have hw0 : (w : ZMod r) = 0 := (ZMod.natCast_eq_zero_iff w r).mpr hdiv
    have h := hwr
    rw [hw0, zero_pow (by omega : p - 1 ≠ 0)] at h
    have : Fact (1 < r) := ⟨hr.one_lt⟩
    exact zero_ne_one h
  have hcop : Nat.Coprime w r := by
    rw [Nat.coprime_comm]
    exact hr.coprime_iff_not_dvd.mpr hnotdvd
  let u : (ZMod r)ˣ := ZMod.unitOfCoprime w hcop
  have hu : (u : ZMod r) = (w : ZMod r) := by simp [u]
  have hup : u ^ (p - 1) = 1 := by
    apply Units.ext
    simp [hu, hwr]
  have hm_dvd : orderOf u ∣ p - 1 := orderOf_dvd_of_pow_eq_one hup
  have hm_dvd_r : orderOf u ∣ r - 1 := by
    have : Fact r.Prime := ⟨hr⟩
    exact ZMod.orderOf_units_dvd_card_sub_one u
  have hFdvd_m : F ∣ orderOf u := by
    refine (Nat.factorization_prime_le_iff_dvd hF.ne' (orderOf_pos u).ne').mp ?_
    intro q hqprime
    by_cases hqF : q ∣ F
    · rw [Nat.factorization_eq_one_of_squarefree hFsq hqprime hqF]
      apply (hqprime.dvd_iff_one_le_factorization (orderOf_pos u).ne').mp
      by_contra hqnot
      have hcop_mq : Nat.Coprime (orderOf u) q :=
        (hqprime.coprime_iff_not_dvd.mpr hqnot).symm
      have hq_pm1 : q ∣ p - 1 := dvd_trans hqF hFdvd
      have hme : orderOf u ∣ (p - 1) / q := by
        have hpq : q * ((p - 1) / q) = p - 1 := Nat.mul_div_cancel' hq_pm1
        have hmq : orderOf u ∣ q * ((p - 1) / q) := by rwa [hpq]
        exact hcop_mq.dvd_of_dvd_mul_left hmq
      have hue : u ^ ((p - 1) / q) = 1 := (orderOf_dvd_iff_pow_eq_one).mp hme
      have hwe : (w : ZMod r) ^ ((p - 1) / q) = 1 := by
        have := congrArg (fun z : (ZMod r)ˣ => (z : ZMod r)) hue
        simpa [hu] using this
      obtain ⟨x, hx⟩ := hq q hqprime hqF
      exact (zmod_pow_ne_one_mod_of_mul_mod_eq_one hr hrp rfl hx) hwe
    · rw [Nat.factorization_eq_zero_of_not_dvd hqF]
      exact Nat.zero_le _
  exact dvd_trans hFdvd_m hm_dvd_r


private lemma one_le_mul_add_sub_one {u w : ℕ} (hu : 1 ≤ u) (hw : 1 ≤ w) : u + w - 1 ≤ u * w := by
  rcases Nat.eq_or_lt_of_le hu with rfl | hu2
  · simp
  · rcases Nat.eq_or_lt_of_le hw with rfl | hw2
    · simp
    · have h1 : 2 ≤ u := hu2
      have h2 : 2 ≤ w := hw2
      have : u + w ≤ u * w := by nlinarith
      omega

private lemma add_lt_of_mul_lt {F u v : ℕ} (hF : 0 < F) (hu : 1 ≤ u) (hv : 1 ≤ v)
    (hmul : (u * F + 1) * (v * F + 1) < F ^ 3) : u + v < F := by
  have hexp : (u * F + 1) * (v * F + 1) = u * v * F ^ 2 + (u + v) * F + 1 := by ring
  have huv : u * v < F := by
    nlinarith [hmul, hexp, hF]
  by_contra hge
  have hge' : F ≤ u + v := by omega
  have huF : u < F := by
    by_contra h
    have : F ≤ u := by omega
    have : F ≤ u * v := by nlinarith [this, hv, hF]
    omega
  have hvF : v < F := by
    by_contra h
    have : F ≤ v := by omega
    have : F ≤ u * v := by nlinarith [this, hu, hF]
    omega
  have hw : 1 ≤ F - u := by omega
  have hwv : F - u ≤ v := by omega
  have h1 : u * (F - u) ≤ u * v := Nat.mul_le_mul_left u hwv
  have hsum : u + (F - u) = F := by omega
  have hquad : F - 1 ≤ u * (F - u) := by
    have h := one_le_mul_add_sub_one hu hw
    rwa [hsum] at h
  have huvge : F - 1 ≤ u * v := le_trans hquad h1
  have hle : (F - 1) * F ^ 2 + F ^ 2 + 1 ≤ (u * F + 1) * (v * F + 1) := by
    rw [hexp]
    have h1' : (F - 1) * F ^ 2 ≤ u * v * F ^ 2 := Nat.mul_le_mul_right _ huvge
    have h2' : F ^ 2 ≤ (u + v) * F := by
      calc F ^ 2 = F * F := by ring
        _ ≤ (u + v) * F := Nat.mul_le_mul_right _ hge'
    omega
  have heq : (F - 1) * F ^ 2 + F ^ 2 + 1 = F ^ 3 + 1 := by
    have hF1 : F - 1 + 1 = F := Nat.sub_add_cancel hF
    calc (F - 1) * F ^ 2 + F ^ 2 + 1 = ((F - 1) + 1) * F ^ 2 + 1 := by ring
      _ = F * F ^ 2 + 1 := by rw [hF1]
      _ = F ^ 3 + 1 := by ring
  omega

private lemma pow_three_lt_prod {F : ℕ} (hF : 0 < F) :
    ∀ {l : List ℕ}, 3 ≤ l.length → (∀ x ∈ l, F < x) → F ^ 3 < l.prod
  | [], hlen, _ => by simp at hlen
  | a :: [], hlen, _ => by simp at hlen
  | a :: b :: [], hlen, _ => by simp at hlen
  | a :: b :: c :: rest, hlen, h => by
      have ha : F < a := h a (by simp)
      have hb : F < b := h b (by simp)
      have hc : F < c := h c (by simp)
      have hrest : ∀ x ∈ rest, F < x := fun x hx => h x (by simp [hx])
      have hFF : F ^ 2 < a * b := by
        simpa [pow_two] using Nat.mul_lt_mul_of_lt_of_lt ha hb
      have habc : F ^ 3 < a * b * c := by
        calc F ^ 3 = F ^ 2 * F := by ring
          _ < (a * b) * c := Nat.mul_lt_mul_of_lt_of_lt hFF hc
          _ = a * b * c := by ring
      have hrestprod : 1 ≤ rest.prod := by
        have : 0 < rest.prod := List.prod_pos_iff_forall_pos_nat.mpr
          (fun x hx => by have := hrest x hx; omega)
        omega
      have hprod : (a :: b :: c :: rest).prod = a * b * c * rest.prod := by
        simp [List.prod_cons, Nat.mul_assoc]
      rw [hprod]
      have hle : a * b * c ≤ a * b * c * rest.prod := by
        calc a * b * c = a * b * c * 1 := by ring
          _ ≤ a * b * c * rest.prod := Nat.mul_le_mul_left _ hrestprod
      exact lt_of_lt_of_le habc hle

/-- A cube-root Pocklington primality criterion.

`F` is a squarefree divisor of `p - 1` with `p < F ^ 3`, `w` is a Fermat
witness (`w ^ (p - 1) = 1 mod p`), and for every prime `q ∣ F` the supplied
`x` certifies `gcd(w ^ ((p - 1) / q) - 1, p) = 1` by a modular inverse.
`p - 1 = A * F ^ 2 + B * F` with `B < F`; when `A ≠ 0`, the base-`F`
discriminant `B ^ 2 - 4 * A` must not be a square, which rules out the
two-prime-factor case.  The conclusion is `Nat.Prime p`. -/
theorem nat_prime_of_pocklington_cbrt {p F w A B : ℕ}
    (hF : 0 < F) (hp : 2 ≤ p) (hF3 : p < F ^ 3)
    (hFsq : Squarefree F) (hFdvd : F ∣ p - 1)
    (hdecomp : p - 1 = A * F ^ 2 + B * F) (hB : B < F)
    (hw : Nat.powMod w (p - 1) p = 1)
    (hq : ∀ q, q.Prime → q ∣ F →
       ∃ x, ((Nat.powMod w ((p - 1) / q) p - 1) * x) % p = 1)
    (hdisc : A = 0 ∨ ¬ IsSquare (B ^ 2 - 4 * A)) : p.Prime := by
  have hFdvd_pred : ∀ {r : ℕ}, r.Prime → r ∣ p → F ∣ r - 1 :=
    fun hr hrp => dvd_pred_of_pocklington hp hF hFdvd hFsq hw hq hr hrp
  have hprime_ge : ∀ r, r.Prime → r ∣ p → F + 1 ≤ r := by
    intro r hr hrp
    have hFr : F ∣ r - 1 := hFdvd_pred hr hrp
    have hpos : 0 < r - 1 := Nat.sub_pos_of_lt hr.one_lt
    have hle : F ≤ r - 1 := Nat.le_of_dvd hpos hFr
    omega
  by_contra hnp
  have hne0 : p ≠ 0 := by omega
  have hprod : p.primeFactorsList.prod = p := Nat.prod_primeFactorsList hne0
  have hmemprime : ∀ x ∈ p.primeFactorsList, x.Prime :=
    fun x hx => Nat.prime_of_mem_primeFactorsList hx
  have hlen_ge2 : 2 ≤ p.primeFactorsList.length := by
    have hne : p.primeFactorsList ≠ [] := by
      intro hnil
      have := hprod
      rw [hnil] at this
      simp at this
      omega
    have hne1 : p.primeFactorsList.length ≠ 1 := by
      intro hlen1
      rcases List.length_eq_one_iff.mp hlen1 with ⟨x, hx⟩
      have hpx : p = x := by
        have := hprod
        rw [hx] at this
        simpa using this.symm
      have hxprime : x.Prime := hmemprime x (by simp [hx])
      exact hnp (hpx ▸ hxprime)
    have hpos : 1 ≤ p.primeFactorsList.length := by
      by_contra h
      have : p.primeFactorsList.length = 0 := by omega
      exact hne (List.length_eq_zero_iff.mp this)
    omega
  by_cases hlen3 : 3 ≤ p.primeFactorsList.length
  · have hgt : F ^ 3 < p.primeFactorsList.prod :=
      pow_three_lt_prod hF hlen3 (fun x hx => by
        have hxprime := hmemprime x hx
        have hxge := hprime_ge x hxprime (Nat.dvd_of_mem_primeFactorsList hx)
        omega)
    rw [hprod] at hgt
    omega
  · have hlen2 : p.primeFactorsList.length = 2 := by omega
    rcases List.length_eq_two.mp hlen2 with ⟨r, s, hlist⟩
    have hrprime : r.Prime := hmemprime r (by simp [hlist])
    have hsprime : s.Prime := hmemprime s (by simp [hlist])
    have hrs : r ≤ s := by
      have hs := Nat.primeFactorsList_sorted p
      rw [hlist] at hs
      have := List.sortedLE_iff_pairwise.mp hs
      simpa using this
    have hprod2 : r * s = p := by
      have := Nat.prod_primeFactorsList hne0
      rw [hlist] at this
      simpa [List.prod_cons, Nat.mul_assoc] using this
    have hrdvd : r ∣ p := ⟨s, hprod2.symm⟩
    have hsdvd : s ∣ p := ⟨r, by rw [Nat.mul_comm]; exact hprod2.symm⟩
    have hFr : F ∣ r - 1 := hFdvd_pred hrprime hrdvd
    have hFs : F ∣ s - 1 := hFdvd_pred hsprime hsdvd
    let u := (r - 1) / F
    let v := (s - 1) / F
    have hru : r = u * F + 1 := by
      have h1 : u * F = r - 1 := by
        dsimp [u]
        exact Nat.div_mul_cancel hFr
      calc r = (r - 1) + 1 := (Nat.succ_pred_eq_of_pos hrprime.pos).symm
        _ = u * F + 1 := by rw [← h1]
    have hsv : s = v * F + 1 := by
      have h1 : v * F = s - 1 := by
        dsimp [v]
        exact Nat.div_mul_cancel hFs
      calc s = (s - 1) + 1 := (Nat.succ_pred_eq_of_pos hsprime.pos).symm
        _ = v * F + 1 := by rw [← h1]
    have hle_r : F ≤ r - 1 := by
      have hge := hprime_ge r hrprime hrdvd
      omega
    have hle_s : F ≤ s - 1 := by
      have hge := hprime_ge s hsprime hsdvd
      omega
    have hu1 : 1 ≤ u := by
      have : 0 < u := by
        dsimp [u]
        exact Nat.div_pos hle_r hF
      omega
    have hv1 : 1 ≤ v := by
      have : 0 < v := by
        dsimp [v]
        exact Nat.div_pos hle_s hF
      omega
    have huv : u ≤ v := by
      have : u * F ≤ v * F := by omega
      exact Nat.le_of_mul_le_mul_right this hF
    have hp_uv : p = (u * F + 1) * (v * F + 1) := by
      calc p = r * s := hprod2.symm
        _ = (u * F + 1) * (v * F + 1) := by rw [hru, hsv]
    have hprod_lt : (u * F + 1) * (v * F + 1) < F ^ 3 := by rwa [← hp_uv]
    have hsum_lt : u + v < F := add_lt_of_mul_lt hF hu1 hv1 hprod_lt
    have hpm1_uv : p - 1 = u * v * F ^ 2 + (u + v) * F := by
      have hexp : (u * F + 1) * (v * F + 1) = u * v * F ^ 2 + (u + v) * F + 1 := by ring
      rw [hp_uv, hexp]
      omega
    have hdivA : (p - 1) / F = A * F + B := by
      rw [Nat.div_eq_iff_eq_mul_left hF hFdvd]
      rw [hdecomp]
      ring
    have hdivUV : (p - 1) / F = u * v * F + (u + v) := by
      rw [Nat.div_eq_iff_eq_mul_left hF hFdvd]
      rw [hpm1_uv]
      ring
    have hAB_uv : A * F + B = u * v * F + (u + v) := by
      rw [← hdivA, hdivUV]
    have hB_eq : B = u + v := by
      have h1 : (A * F + B) % F = B := by
        rw [Nat.mul_comm A F, Nat.mul_add_mod, Nat.mod_eq_of_lt hB]
      have h2 : (u * v * F + (u + v)) % F = u + v := by
        rw [Nat.mul_comm (u * v) F, Nat.mul_add_mod, Nat.mod_eq_of_lt hsum_lt]
      have h3 := congrArg (fun x => x % F) hAB_uv
      rw [h1, h2] at h3
      exact h3
    have hA_eq : A = u * v := by
      have h := hAB_uv
      rw [hB_eq] at h
      have h' : A * F = u * v * F := Nat.add_right_cancel h
      exact Nat.mul_right_cancel hF h'
    rcases hdisc with hA0 | hnotsq
    · rw [hA_eq] at hA0
      have : 1 ≤ u * v := by
        calc 1 = 1 * 1 := by ring
          _ ≤ u * v := Nat.mul_le_mul hu1 hv1
      omega
    · apply hnotsq
      refine ⟨v - u, ?_⟩
      rw [hB_eq, hA_eq]
      have hEq : (u + v) ^ 2 = 4 * (u * v) + (v - u) ^ 2 := by
        let d := v - u
        have hv : v = u + d := by dsimp [d]; omega
        have h : (u + v) ^ 2 = 4 * (u * v) + d ^ 2 := by
          rw [hv]
          ring
        simpa [d] using h
      calc (u + v) ^ 2 - 4 * (u * v)
          = (4 * (u * v) + (v - u) ^ 2) - 4 * (u * v) := by rw [hEq]
        _ = (v - u) ^ 2 := Nat.add_sub_cancel_left _ _
        _ = (v - u) * (v - u) := by rw [pow_two]


private lemma not_isSquare_of_mod_three {n : ℕ} (h : n % 3 = 2) : ¬ IsSquare n := by
  rintro ⟨t, rfl⟩
  have hmod : (t * t) % 3 = (t % 3 * (t % 3)) % 3 := Nat.mul_mod t t 3
  have ht : t % 3 < 3 := Nat.mod_lt t (by decide)
  interval_cases t % 3 <;> simp [hmod] at h

private lemma squarefree_of_prime {p : ℕ} (hp : p.Prime) : Squarefree p := by
  have hP : _root_.Prime p := Nat.prime_iff.mp hp
  exact hP.squarefree

/-! ### Certificate data for `ed448P` and `ed448Order` -/

/-- A prime factor of `ed448P - 1` used by the Pocklington certificate. -/
def ed448PFactor1 : Nat := 167773885276849215533569

/-- A prime factor of `ed448P - 1` used by the Pocklington certificate. -/
def ed448PFactor2 : Nat := 596242599987116128415063

/-- The product of the known prime factors of `ed448P - 1` (above the cube root). -/
def ed448PFactorProduct : Nat := ed448PFactor1 * ed448PFactor2

/-- A prime factor of `ed448Order - 1` used by the Pocklington certificate. -/
def ed448OrderFactor1 : Nat := 3009341

/-- A prime factor of `ed448Order - 1` used by the Pocklington certificate. -/
def ed448OrderFactor2 : Nat := 342682509629

/-- A prime factor of `ed448Order - 1` used by the Pocklington certificate. -/
def ed448OrderFactor3 : Nat := 6730519843040614479184435237013

/-- The product of the known prime factors of `ed448Order - 1`. -/
def ed448OrderFactorProduct : Nat :=
  ed448OrderFactor1 * ed448OrderFactor2 * ed448OrderFactor3

private def ed448PCertA : Nat := 72634563256079139317520952153395841320934

private def ed448PCertB : Nat := 30430987360695328212305392226885471054180290056

private def ed448PCertWitness1 : Nat :=
  501788639088368826987400606481767918276057647070744111966357515498496197208259609929578546273395592909823544835784940147559659365465460

private def ed448PCertWitness2 : Nat :=
  622143034522204649195295391496844845148580674104142999054667679714261380717200767300452778319734914841204185644938301518028430773008897

private def ed448OrderCertA : Nat := 3771847855791142539782427302383060598

private def ed448OrderCertB : Nat :=
  3277061465355961292132959376888858023216165083068

private def ed448OrderCertWitness1 : Nat :=
  177518440516576872545016378342905462912998749132926626926441306957391590613812982971858468189839227993792226270698126322626669767334987

private def ed448OrderCertWitness2 : Nat :=
  180324727101090095437826385267921855327216943380719233761477685401588887217594839295744329420223948486338481684272305898054998505704820

private def ed448OrderCertWitness3 : Nat :=
  112487032872167451541515502431116410329715326205001091837035090266878762038311775622535623432358316890175388059300490702963852214806988

/-- The first prime factor of `ed448P - 1` used by the Pocklington certificate. -/
theorem ed448PFactor1_prime : Nat.Prime ed448PFactor1 := by
  change Nat.Prime 167773885276849215533569
  primality

/-- The second prime factor of `ed448P - 1` used by the Pocklington certificate. -/
theorem ed448PFactor2_prime : Nat.Prime ed448PFactor2 := by
  change Nat.Prime 596242599987116128415063
  primality

/-- A prime factor of `ed448Order - 1` used by the Pocklington certificate. -/
theorem ed448OrderFactor1_prime : Nat.Prime ed448OrderFactor1 := by
  change Nat.Prime 3009341
  primality

/-- A prime factor of `ed448Order - 1` used by the Pocklington certificate. -/
theorem ed448OrderFactor2_prime : Nat.Prime ed448OrderFactor2 := by
  change Nat.Prime 342682509629
  primality

/-- A prime factor of `ed448Order - 1` used by the Pocklington certificate. -/
theorem ed448OrderFactor3_prime : Nat.Prime ed448OrderFactor3 := by
  change Nat.Prime 6730519843040614479184435237013
  primality

/-- `ed448P = 2^448 - 2^224 - 1` is prime.

The certificate is the cube-root Pocklington certificate: the product of the
two listed prime factors of `ed448P - 1` is above `ed448P ^ (1/3)`, the Fermat
condition and the two exact-order witnesses hold, and the base-`F` discriminant
is `2 mod 3`, hence not a square.  All arithmetic checks are `decide` (kernel
evaluation), not `native_decide`. -/
theorem ed448P_prime : Nat.Prime ed448P := by
  have h1 : Nat.Prime ed448PFactor1 := ed448PFactor1_prime
  have h2 : Nat.Prime ed448PFactor2 := ed448PFactor2_prime
  have hFpos : 0 < ed448PFactorProduct := by
    rw [ed448PFactorProduct]
    exact Nat.mul_pos h1.pos h2.pos
  have hFsq : Squarefree ed448PFactorProduct := by
    have hcop : Nat.Coprime ed448PFactor1 ed448PFactor2 :=
      (Nat.coprime_primes h1 h2).mpr (by norm_num [ed448PFactor1, ed448PFactor2])
    have hsq : Squarefree (ed448PFactor1 * ed448PFactor2) :=
      (Nat.squarefree_mul hcop).mpr ⟨squarefree_of_prime h1, squarefree_of_prime h2⟩
    simpa [ed448PFactorProduct] using hsq
  have hdecomp :
      ed448P - 1 =
        ed448PCertA * ed448PFactorProduct ^ 2 + ed448PCertB * ed448PFactorProduct := by
    decide
  have hFdvd : ed448PFactorProduct ∣ ed448P - 1 := by
    rw [hdecomp]
    exact ⟨ed448PCertA * ed448PFactorProduct + ed448PCertB, by ring⟩
  have hB : ed448PCertB < ed448PFactorProduct := by decide
  have hw : Nat.powMod 2 (ed448P - 1) ed448P = 1 := by decide
  have hq : ∀ q, q.Prime → q ∣ ed448PFactorProduct →
      ∃ x, ((Nat.powMod 2 ((ed448P - 1) / q) ed448P - 1) * x) % ed448P = 1 := by
    intro q hq hdiv
    have hdiv' : q ∣ ed448PFactor1 * ed448PFactor2 := by
      simpa [ed448PFactorProduct] using hdiv
    rcases (Nat.Prime.dvd_mul hq).mp hdiv' with h | h
    · have hqeq : q = ed448PFactor1 := (Nat.prime_dvd_prime_iff_eq hq h1).mp h
      subst hqeq
      exact ⟨ed448PCertWitness1, by decide⟩
    · have hqeq : q = ed448PFactor2 := (Nat.prime_dvd_prime_iff_eq hq h2).mp h
      subst hqeq
      exact ⟨ed448PCertWitness2, by decide⟩
  have hdisc : ed448PCertA = 0 ∨ ¬ IsSquare (ed448PCertB ^ 2 - 4 * ed448PCertA) := by
    right
    apply not_isSquare_of_mod_three
    decide
  exact nat_prime_of_pocklington_cbrt hFpos (by decide) (by decide) hFsq hFdvd hdecomp
    hB hw hq hdisc

/-- `ed448Order` (the Ed448 prime subgroup order) is prime.

The certificate is the cube-root Pocklington certificate with the three listed
prime factors of `ed448Order - 1`, the Fermat condition, the three order
witnesses, and the base-`F` discriminant `2 mod 3`.  All arithmetic checks are
kernel `decide` reductions. -/
theorem ed448Order_prime : Nat.Prime ed448Order := by
  have h1 : Nat.Prime ed448OrderFactor1 := ed448OrderFactor1_prime
  have h2 : Nat.Prime ed448OrderFactor2 := ed448OrderFactor2_prime
  have h3 : Nat.Prime ed448OrderFactor3 := ed448OrderFactor3_prime
  have hFpos : 0 < ed448OrderFactorProduct := by
    rw [ed448OrderFactorProduct]
    exact Nat.mul_pos (Nat.mul_pos h1.pos h2.pos) h3.pos
  have hFsq : Squarefree ed448OrderFactorProduct := by
    have h12 : Nat.Coprime ed448OrderFactor1 ed448OrderFactor2 :=
      (Nat.coprime_primes h1 h2).mpr (by norm_num [ed448OrderFactor1, ed448OrderFactor2])
    have h123 : Nat.Coprime (ed448OrderFactor1 * ed448OrderFactor2) ed448OrderFactor3 := by
      rw [Nat.coprime_mul_iff_left]
      exact ⟨(Nat.coprime_primes h1 h3).mpr (by norm_num [ed448OrderFactor1, ed448OrderFactor3]),
        (Nat.coprime_primes h2 h3).mpr (by norm_num [ed448OrderFactor2, ed448OrderFactor3])⟩
    have hsq : Squarefree ((ed448OrderFactor1 * ed448OrderFactor2) * ed448OrderFactor3) :=
      (Nat.squarefree_mul h123).mpr
        ⟨(Nat.squarefree_mul h12).mpr ⟨squarefree_of_prime h1, squarefree_of_prime h2⟩,
          squarefree_of_prime h3⟩
    simpa [ed448OrderFactorProduct] using hsq
  have hdecomp :
      ed448Order - 1 =
        ed448OrderCertA * ed448OrderFactorProduct ^ 2 +
          ed448OrderCertB * ed448OrderFactorProduct := by
    decide
  have hFdvd : ed448OrderFactorProduct ∣ ed448Order - 1 := by
    rw [hdecomp]
    exact ⟨ed448OrderCertA * ed448OrderFactorProduct + ed448OrderCertB, by ring⟩
  have hB : ed448OrderCertB < ed448OrderFactorProduct := by decide
  have hw : Nat.powMod 2 (ed448Order - 1) ed448Order = 1 := by decide
  have hq : ∀ q, q.Prime → q ∣ ed448OrderFactorProduct →
      ∃ x, ((Nat.powMod 2 ((ed448Order - 1) / q) ed448Order - 1) * x) % ed448Order = 1 := by
    intro q hq hdiv
    have hdiv' : q ∣ (ed448OrderFactor1 * ed448OrderFactor2) * ed448OrderFactor3 := by
      simpa [ed448OrderFactorProduct] using hdiv
    rcases (Nat.Prime.dvd_mul hq).mp hdiv' with h | h
    · rcases (Nat.Prime.dvd_mul hq).mp h with hq1 | hq2
      · have hqeq : q = ed448OrderFactor1 := (Nat.prime_dvd_prime_iff_eq hq h1).mp hq1
        subst hqeq
        exact ⟨ed448OrderCertWitness1, by decide⟩
      · have hqeq : q = ed448OrderFactor2 := (Nat.prime_dvd_prime_iff_eq hq h2).mp hq2
        subst hqeq
        exact ⟨ed448OrderCertWitness2, by decide⟩
    · have hqeq : q = ed448OrderFactor3 := (Nat.prime_dvd_prime_iff_eq hq h3).mp h
      subst hqeq
      exact ⟨ed448OrderCertWitness3, by decide⟩
  have hdisc : ed448OrderCertA = 0 ∨
      ¬ IsSquare (ed448OrderCertB ^ 2 - 4 * ed448OrderCertA) := by
    right
    apply not_isSquare_of_mod_three
    decide
  exact nat_prime_of_pocklington_cbrt hFpos (by decide) (by decide) hFsq hFdvd hdecomp
    hB hw hq hdisc

instance ed448P_fact : Fact (Nat.Prime ed448P) := ⟨ed448P_prime⟩

instance ed448Order_fact : Fact (Nat.Prime ed448Order) := ⟨ed448Order_prime⟩

/-- The Ed448 Edwards parameter `d = -39081` is a non-square in `F_p`.

This quadratic-character condition is what makes the Edwards addition law
complete.  The proof is a kernel evaluation of Euler's criterion
`d ^ ((p - 1) / 2) = -1`: if `d = r ^ 2` for `r ≠ 0`, then
`d ^ ((p - 1) / 2) = r ^ (p - 1) = 1`, contradicting `-1 ≠ 1` in the field. -/
theorem ed448D_not_isSquare : ¬ IsSquare (ed448D : Ed448Field) := by
  have hpow : (ed448D : Ed448Field) ^ ((ed448P - 1) / 2) = -1 := by decide
  have hd0 : (ed448D : Ed448Field) ≠ 0 := by decide
  rintro ⟨r, hr⟩
  have hr0 : r ≠ 0 := by
    rintro rfl
    rw [zero_mul] at hr
    exact hd0 hr
  have hcard : r ^ (ed448P - 1) = 1 := ZMod.pow_card_sub_one_eq_one hr0
  have hpodd : 2 * ((ed448P - 1) / 2) = ed448P - 1 := by decide
  have h1 : (ed448D : Ed448Field) ^ ((ed448P - 1) / 2) = 1 := by
    rw [hr, ← pow_two, ← pow_mul, hpodd, hcard]
  rw [h1] at hpow
  have htwo : (2 : Ed448Field) = 0 := by
    linear_combination hpow
  exact (by decide : (2 : Ed448Field) ≠ 0) htwo


/-! ## Generic complete Edwards group law

The following development proves closure, completeness, commutativity and
associativity of the affine addition law on `x² + y² = 1 + d x² y²` whenever
`2 ≠ 0` and `d` is not a square.  The associative identities are the
Hales–Raya Edwards group-law polynomial certificates, checked with
`linear_combination`.

The proof structure is adapted from the formalization in
`pyca/verified-garbage` (`lean/VerifiedGarbage/Proof/Edwards/Group.lean`,
triple-licensed under Apache-2.0, BSD-3-Clause and BSD-1-Clause), which in turn
records the Bernstein–Lange completeness argument and the Hales–Raya
associativity identities. -/

namespace EdwardsModel


variable {F : Type*} [Field F]

/-- The curve `x² + y² = 1 + d x² y²`. -/
def OnCurve (d x y : F) : Prop := x ^ 2 + y ^ 2 = 1 + d * x ^ 2 * y ^ 2

/-- What makes the addition law complete. -/
structure Params (d : F) : Prop where
  two : (2 : F) ≠ 0
  nonsq : ∀ r : F, r ^ 2 ≠ d

/-- The affine addition law (RFC 8032 §5.2.4, divided out). -/
def addX (d x1 y1 x2 y2 : F) : F := (x1 * y2 + y1 * x2) / (1 + d * x1 * x2 * y1 * y2)

def addY (d x1 y1 x2 y2 : F) : F := (y1 * y2 - x1 * x2) / (1 - d * x1 * x2 * y1 * y2)

section
variable {d x1 y1 x2 y2 : F}

theorem sq_ne_one (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2) :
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

theorem den_add_ne (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2) :
    1 + d * x1 * x2 * y1 * y2 ≠ 0 := by
  intro h
  apply sq_ne_one hP h1 h2
  linear_combination (d * x1 * x2 * y1 * y2 - 1) * h

theorem den_sub_ne (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2) :
    1 - d * x1 * x2 * y1 * y2 ≠ 0 := by
  intro h
  apply sq_ne_one hP h1 h2
  linear_combination (-1 - d * x1 * x2 * y1 * y2) * h

theorem onCurve_add (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2) :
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

theorem frac_num (hx : δx ≠ 0) (hy : δy ≠ 0) (p q : F) :
    X / δx * p + Y / δy * q = (X * δy * p + Y * δx * q) / (δx * δy) := by
  field_simp

theorem frac_den (hx : δx ≠ 0) (hy : δy ≠ 0) (c : F) :
    1 + c * (X / δx) * (Y / δy) = (δx * δy + c * X * Y) / (δx * δy) := by
  field_simp

theorem addX_div_left (hx : δx ≠ 0) (hy : δy ≠ 0) :
    addX d (X / δx) (Y / δy) a b = (X * δy * b + Y * δx * a) / (δx * δy + d * X * Y * a * b) := by
  have hk : δx * δy ≠ 0 := mul_ne_zero hx hy
  unfold addX
  rw [frac_num hx hy, show 1 + d * (X / δx) * a * (Y / δy) * b = 1 + (d * a * b) * (X / δx) * (Y / δy)
    by ring, frac_den hx hy, div_div_div_cancel_right₀ hk]
  ring

theorem addX_div_right (hx : δx ≠ 0) (hy : δy ≠ 0) :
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

theorem add_assoc_x (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2)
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
theorem addY_eq_addX : addY d x1 y1 x2 y2 = addX d x1 y1 y2 (-x2) := by
  unfold addX addY
  rw [show x1 * -x2 + y1 * y2 = y1 * y2 - x1 * x2 by ring,
    show 1 + d * x1 * y2 * y1 * -x2 = 1 - d * x1 * x2 * y1 * y2 by ring]

theorem addY_turn : addY d x1 y1 y2 (-x2) = -addX d x1 y1 x2 y2 := by
  unfold addX addY
  rw [show y1 * -x2 - x1 * y2 = -(x1 * y2 + y1 * x2) by ring,
    show 1 - d * x1 * y2 * y1 * -x2 = 1 + d * x1 * x2 * y1 * y2 by ring, neg_div]

theorem onCurve_turn (h : OnCurve d x1 y1) : OnCurve d y1 (-x1) := by
  unfold OnCurve at *; linear_combination h

/-- Associativity of `addY`, from that of `addX` with the third point turned
(`addY_eq_addX`): turning commutes with adding (`addY_turn`). -/
theorem add_assoc_y (hP : Params d) (h1 : OnCurve d x1 y1) (h2 : OnCurve d x2 y2)
    (h3 : OnCurve d x3 y3) :
    addY d (addX d x1 y1 x2 y2) (addY d x1 y1 x2 y2) x3 y3 =
      addY d x1 y1 (addX d x2 y2 x3 y3) (addY d x2 y2 x3 y3) := by
  rw [addY_eq_addX, add_assoc_x hP h1 h2 (onCurve_turn h3), ← addY_eq_addX, addY_turn,
    addY_eq_addX (x2 := addX d x2 y2 x3 y3)]

end

/-! ## The group of affine points -/

/-- An affine point of the curve. -/
@[ext]
structure EPoint (d : F) where
  x : F
  y : F
  on : OnCurve d x y

variable {d : F}

instance : Zero (EPoint d) := ⟨⟨0, 1, by unfold OnCurve; ring⟩⟩

instance : Neg (EPoint d) :=
  ⟨fun p => ⟨-p.x, p.y, by have := p.on; unfold OnCurve at *; linear_combination this⟩⟩

@[simp] theorem zero_x : (0 : EPoint d).x = 0 := rfl
@[simp] theorem zero_y : (0 : EPoint d).y = 1 := rfl
@[simp] theorem neg_x (p : EPoint d) : (-p).x = -p.x := rfl
@[simp] theorem neg_y (p : EPoint d) : (-p).y = p.y := rfl

variable [hP : Fact (Params d)]

instance : Add (EPoint d) :=
  ⟨fun p q => ⟨addX d p.x p.y q.x q.y, addY d p.x p.y q.x q.y, onCurve_add hP.out p.on q.on⟩⟩

@[simp] theorem add_x (p q : EPoint d) : (p + q).x = addX d p.x p.y q.x q.y := rfl
@[simp] theorem add_y (p q : EPoint d) : (p + q).y = addY d p.x p.y q.x q.y := rfl

theorem add_assoc_complete (p q r : EPoint d) : p + q + r = p + (q + r) :=
  EPoint.ext (add_assoc_x hP.out p.on q.on r.on) (add_assoc_y hP.out p.on q.on r.on)

theorem zero_add_complete (p : EPoint d) : 0 + p = p := by
  ext <;> simp [addX, addY]

theorem add_comm_complete (p q : EPoint d) : p + q = q + p := by
  ext <;> simp only [add_x, add_y, addX, addY] <;> ring_nf

theorem neg_add_cancel_complete (p : EPoint d) : -p + p = 0 := by
  have h := den_sub_ne hP.out (-p).on p.on
  have hc := p.on
  unfold OnCurve at hc
  simp only [neg_x, neg_y] at h
  ext
  · rw [add_x, addX, neg_x, neg_y, zero_x, show -p.x * p.y + p.y * p.x = 0 by ring, zero_div]
  · rw [add_y, addY, neg_x, neg_y, zero_y, div_eq_one_iff_eq h]
    linear_combination hc

instance : AddCommGroup (EPoint d) where
  add_assoc := add_assoc_complete
  zero_add := zero_add_complete
  add_zero p := by rw [add_comm_complete, zero_add_complete]
  add_comm := add_comm_complete
  neg_add_cancel := neg_add_cancel_complete
  nsmul := nsmulRec
  zsmul := zsmulRec


end EdwardsModel

/-- The Ed448 curve parameter satisfies the completeness hypotheses: the field
characteristic is not 2 and `d = -39081` is a non-square. -/
theorem ed448Params : EdwardsModel.Params (ed448D : Ed448Field) :=
  { two := by decide
    nonsq := fun r hr => ed448D_not_isSquare ⟨r, by simpa [pow_two] using hr.symm⟩ }

instance ed448ParamsFact : Fact (EdwardsModel.Params (ed448D : Ed448Field)) := ⟨ed448Params⟩

/-- The concrete affine Ed448 curve group (the complete Edwards group of
`x² + y² = 1 + d x² y²` with `d = -39081`). -/
abbrev Ed448CurvePoint := EdwardsModel.EPoint (ed448D : Ed448Field)

/-- The standard Ed448 base point as an element of `Ed448CurvePoint`. -/
def ed448CurveBasePoint : Ed448CurvePoint :=
  ⟨ed448BaseX, ed448BaseY, by
    simpa [EdwardsModel.OnCurve, ed448OnCurve, ed448BasePoint] using
      ed448BasePoint_onCurve⟩



private structure ProjPoint where
  X : Ed448Field
  Y : Ed448Field
  Z : Ed448Field

private def projAdd (P Q : ProjPoint) : ProjPoint :=
  let C := P.Z * Q.Z
  let D := (ed448D : Ed448Field) * P.X * Q.X * P.Y * Q.Y
  let Z2 := C ^ 2
  ⟨(P.X * Q.Y + P.Y * Q.X) * C * (Z2 - D),
   (P.Y * Q.Y - P.X * Q.X) * C * (Z2 + D),
   Z2 * Z2 - D * D⟩

private lemma projAdd_spec {P Q : ProjPoint} {A B : Ed448CurvePoint}
    (hZP : P.Z ≠ 0) (hZQ : Q.Z ≠ 0)
    (hxA : A.x = P.X / P.Z) (hyA : A.y = P.Y / P.Z)
    (hxB : B.x = Q.X / Q.Z) (hyB : B.y = Q.Y / Q.Z) :
    (projAdd P Q).Z ≠ 0 ∧
      (A + B).x = (projAdd P Q).X / (projAdd P Q).Z ∧
      (A + B).y = (projAdd P Q).Y / (projAdd P Q).Z := by
  have hPXA : P.X = A.x * P.Z := by
    rw [hxA]
    exact (div_mul_cancel₀ P.X hZP).symm
  have hPYA : P.Y = A.y * P.Z := by
    rw [hyA]
    exact (div_mul_cancel₀ P.Y hZP).symm
  have hQXB : Q.X = B.x * Q.Z := by
    rw [hxB]
    exact (div_mul_cancel₀ Q.X hZQ).symm
  have hQYB : Q.Y = B.y * Q.Z := by
    rw [hyB]
    exact (div_mul_cancel₀ Q.Y hZQ).symm
  let C := P.Z * Q.Z
  let D := (ed448D : Ed448Field) * P.X * Q.X * P.Y * Q.Y
  have hC : C ≠ 0 := mul_ne_zero hZP hZQ
  have hden1 : 1 + (ed448D : Ed448Field) * A.x * B.x * A.y * B.y ≠ 0 :=
    EdwardsModel.den_add_ne ed448Params A.on B.on
  have hden2 : 1 - (ed448D : Ed448Field) * A.x * B.x * A.y * B.y ≠ 0 :=
    EdwardsModel.den_sub_ne ed448Params A.on B.on
  have hC2 : C ^ 2 ≠ 0 := pow_ne_zero 2 hC
  have hminus : C ^ 2 - D =
      C ^ 2 * (1 - (ed448D : Ed448Field) * A.x * B.x * A.y * B.y) := by
    dsimp [C, D]
    rw [hPXA, hPYA, hQXB, hQYB]
    ring
  have hplus : C ^ 2 + D =
      C ^ 2 * (1 + (ed448D : Ed448Field) * A.x * B.x * A.y * B.y) := by
    dsimp [C, D]
    rw [hPXA, hPYA, hQXB, hQYB]
    ring
  have hRX : (projAdd P Q).X =
      (A.x * B.y + A.y * B.x) * C ^ 4 *
        (1 - (ed448D : Ed448Field) * A.x * B.x * A.y * B.y) := by
    dsimp [projAdd, C, D]
    rw [hPXA, hPYA, hQXB, hQYB]
    ring
  have hRY : (projAdd P Q).Y =
      (A.y * B.y - A.x * B.x) * C ^ 4 *
        (1 + (ed448D : Ed448Field) * A.x * B.x * A.y * B.y) := by
    dsimp [projAdd, C, D]
    rw [hPXA, hPYA, hQXB, hQYB]
    ring
  have hRZ : (projAdd P Q).Z =
      C ^ 4 * (1 - (ed448D : Ed448Field) * A.x * B.x * A.y * B.y) *
        (1 + (ed448D : Ed448Field) * A.x * B.x * A.y * B.y) := by
    dsimp [projAdd, C, D]
    rw [hPXA, hPYA, hQXB, hQYB]
    ring
  have hZneq : (projAdd P Q).Z ≠ 0 := by
    rw [hRZ]
    exact mul_ne_zero (mul_ne_zero (pow_ne_zero 4 hC) hden2) hden1
  refine ⟨hZneq, ?_, ?_⟩
  · rw [EdwardsModel.add_x]
    unfold EdwardsModel.addX
    apply (div_eq_div_iff hden1 hZneq).mpr
    rw [hRX, hRZ]
    ring
  · rw [EdwardsModel.add_y]
    unfold EdwardsModel.addY
    apply (div_eq_div_iff hden2 hZneq).mpr
    rw [hRY, hRZ]
    ring


private def projBase : ProjPoint := ⟨ed448BaseX, ed448BaseY, 1⟩

private def projSmulBits (P : ProjPoint) : List Nat → ProjPoint
  | [] => ⟨0, 1, 1⟩
  | b :: bs =>
      let P2 := projAdd P P
      let rest := projSmulBits P2 bs
      if b = 1 then projAdd rest P else rest

private def affineSmulBits (A : Ed448CurvePoint) : List Nat → Ed448CurvePoint
  | [] => 0
  | b :: bs =>
      let A2 := A + A
      let rest := affineSmulBits A2 bs
      if b = 1 then rest + A else rest

private lemma projSmulBits_spec (P : ProjPoint) (A : Ed448CurvePoint)
    (hZ : P.Z ≠ 0) (hxA : A.x = P.X / P.Z) (hyA : A.y = P.Y / P.Z)
    (bits : List Nat) :
    (projSmulBits P bits).Z ≠ 0 ∧
      (affineSmulBits A bits).x =
        (projSmulBits P bits).X / (projSmulBits P bits).Z ∧
      (affineSmulBits A bits).y =
        (projSmulBits P bits).Y / (projSmulBits P bits).Z := by
  induction bits generalizing P A with
  | nil =>
      refine ⟨by simp [projSmulBits], ?_, ?_⟩
      · simp [affineSmulBits, projSmulBits]
      · simp [affineSmulBits, projSmulBits]
  | cons b bs ih =>
      have hstep := projAdd_spec (P := P) (Q := P) (A := A) (B := A) hZ hZ hxA hyA hxA hyA
      have hspec2 := ih (P := projAdd P P) (A := A + A) hstep.1 hstep.2.1 hstep.2.2
      by_cases hb : b = 1
      · have hstep2 := projAdd_spec (P := projSmulBits (projAdd P P) bs)
          (Q := P) (A := affineSmulBits (A + A) bs) (B := A)
          hspec2.1 hZ hspec2.2.1 hspec2.2.2 hxA hyA
        simpa [projSmulBits, affineSmulBits, hb] using hstep2
      · simpa [projSmulBits, affineSmulBits, hb] using hspec2


private lemma affineSmulBits_eq_ofDigits (A : Ed448CurvePoint) :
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


private def ed448OrderBits : List Nat := Nat.digits 2 ed448Order

private lemma ed448OrderBits_binary : ∀ b ∈ ed448OrderBits, b = 0 ∨ b = 1 := by
  intro b hb
  have hb' : b ∈ Nat.digits 2 ed448Order := by
    simpa [ed448OrderBits] using hb
  have h := Nat.digits_lt_base (by decide : 1 < 2) hb'
  omega

/-- The concrete Ed448 base point is not the identity. -/
theorem ed448CurveBasePoint_ne_zero : ed448CurveBasePoint ≠ 0 := by
  intro h
  have hx := congrArg (fun P : Ed448CurvePoint => P.x) h
  have hx' : (ed448BaseX : Ed448Field) = 0 := by
    simpa [ed448CurveBasePoint] using hx
  exact (by decide : (ed448BaseX : Ed448Field) ≠ 0) hx'

private lemma ed448OrderBits_ofDigits : Nat.ofDigits 2 ed448OrderBits = ed448Order := by
  simp [ed448OrderBits, Nat.ofDigits_digits]

/-- The Ed448 base point has order dividing `ed448Order`: `[L]B = 0`. -/
theorem ed448CurveBasePoint_nsmul_order :
    ed448Order • ed448CurveBasePoint = 0 := by
  have hZ : projBase.Z ≠ 0 := by norm_num [projBase]
  have hx : ed448CurveBasePoint.x = projBase.X / projBase.Z := by
    simp [projBase, ed448CurveBasePoint]
  have hy : ed448CurveBasePoint.y = projBase.Y / projBase.Z := by
    simp [projBase, ed448CurveBasePoint]
  have hspec := projSmulBits_spec projBase ed448CurveBasePoint hZ hx hy ed448OrderBits
  have hX0 : (projSmulBits projBase ed448OrderBits).X = 0 := by decide
  have hYZ : (projSmulBits projBase ed448OrderBits).Y =
      (projSmulBits projBase ed448OrderBits).Z := by decide
  have hAeq : affineSmulBits ed448CurveBasePoint ed448OrderBits = 0 := by
    ext
    · simp only [EdwardsModel.zero_x]
      rw [hspec.2.1, hX0]
      simp
    · simp only [EdwardsModel.zero_y]
      rw [hspec.2.2, hYZ]
      exact div_self hspec.1
  have hsmul := affineSmulBits_eq_ofDigits ed448CurveBasePoint ed448OrderBits
    ed448OrderBits_binary
  rw [ed448OrderBits_ofDigits] at hsmul
  rw [← hsmul]
  exact hAeq


/-- The Ed448 base point has exact order `ed448Order`. -/
theorem ed448CurveBasePoint_exact_order :
    ∀ k : Nat, 1 ≤ k → k < ed448Order → k • ed448CurveBasePoint ≠ 0 := by
  have hL := ed448CurveBasePoint_nsmul_order
  have horder_dvd : addOrderOf ed448CurveBasePoint ∣ ed448Order :=
    addOrderOf_dvd_of_nsmul_eq_zero hL
  have horder_ne1 : addOrderOf ed448CurveBasePoint ≠ 1 := by
    intro h
    have hzero : ed448CurveBasePoint = 0 := AddMonoid.addOrderOf_eq_one_iff.mp h
    exact ed448CurveBasePoint_ne_zero hzero
  have horder_eq : addOrderOf ed448CurveBasePoint = ed448Order := by
    rcases (Nat.dvd_prime ed448Order_prime).mp horder_dvd with h | h
    · exact absurd h horder_ne1
    · exact h
  intro k hk hlt hk0
  have hkdvd : ed448Order ∣ k := by
    rw [← horder_eq]
    exact addOrderOf_dvd_of_nsmul_eq_zero hk0
  have hle : ed448Order ≤ k := Nat.le_of_dvd (by omega) hkdvd
  omega



private theorem byteStringValueLE_map_ofNat (ds : List Nat) (h : ∀ d ∈ ds, d < 256) :
    byteStringValueLE (ds.map (fun d => UInt8.ofNat d)) = Nat.ofDigits 256 ds := by
  induction ds with
  | nil => simp
  | cons d rest ih =>
      have hd : d < 256 := h d (by simp)
      have hrest : ∀ x ∈ rest, x < 256 := fun x hx => h x (by simp [hx])
      have hdto : (UInt8.ofNat d).toNat = d := UInt8.toNat_ofNat_of_lt' hd
      rw [List.map_cons, byteStringValueLE_cons, hdto, ih hrest]
      simp [Nat.ofDigits]


private theorem byteStringValueLE_eq_ofDigits (bs : ByteString) :
    byteStringValueLE bs = Nat.ofDigits 256 (bs.map UInt8.toNat) := by
  induction bs with
  | nil => simp
  | cons u us ih =>
      rw [byteStringValueLE_cons, List.map_cons, Nat.ofDigits_cons, ih, Nat.mul_comm]

private theorem byteStringValueLE_injective_of_length {a b : ByteString}
    (hlen : a.length = b.length) (hval : byteStringValueLE a = byteStringValueLE b) : a = b := by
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

private lemma ed448P_lt_256_pow_56 : ed448P < 256 ^ 56 := by decide


/-- The square-root exponent `(p + 1) / 4` for the Ed448 prime `p ≡ 3 mod 4`. -/
def ed448SqrtExponent : Nat := 2 ^ 446 - 2 ^ 222

theorem ed448SqrtExponent_spec : 4 * ed448SqrtExponent = ed448P + 1 := by
  unfold ed448SqrtExponent ed448P
  decide

theorem ed448SqrtExponent_ne_zero : ed448SqrtExponent ≠ 0 := by
  unfold ed448SqrtExponent
  decide

/-- Square root in `F_p` for quadratic residues, computed by the exponent
`(p + 1) / 4`.  If `a` is a square, `(ed448Sqrt a)^2 = a`. -/
def ed448Sqrt (a : Ed448Field) : Ed448Field := a ^ ed448SqrtExponent

theorem ed448Sqrt_sq {a : Ed448Field} (h : IsSquare a) :
    (ed448Sqrt a) ^ 2 = a := by
  rcases h with ⟨b, rfl⟩
  rw [show b * b = b ^ 2 by ring]
  by_cases hb : b = 0
  · subst hb
    simp [ed448Sqrt, zero_pow ed448SqrtExponent_ne_zero]
  · have hcard : b ^ (ed448P - 1) = 1 := ZMod.pow_card_sub_one_eq_one hb
    have hcalc : ((b ^ 2) ^ ed448SqrtExponent) ^ 2 = b ^ (ed448P + 1) := by
      rw [← pow_mul, ← pow_mul]
      rw [show 2 * (ed448SqrtExponent * 2) = 4 * ed448SqrtExponent by ring]
      rw [ed448SqrtExponent_spec]
    calc
      (ed448Sqrt (b ^ 2)) ^ 2 = ((b ^ 2) ^ ed448SqrtExponent) ^ 2 := rfl
      _ = b ^ (ed448P + 1) := hcalc
      _ = b ^ ((ed448P - 1) + 2) := by
        have hp2 : 2 ≤ ed448P := ed448P_prime.two_le
        have hexp : ed448P + 1 = (ed448P - 1) + 2 := by omega
        rw [hexp]
      _ = b ^ (ed448P - 1) * b ^ 2 := by rw [pow_add]
      _ = 1 * b ^ 2 := by rw [hcard]
      _ = b ^ 2 := one_mul _

attribute [irreducible] ed448Sqrt


private def ed448YBytes (y : Ed448Field) : ByteString :=
  (Nat.digitsAppend 256 56 y.val).map (fun d => UInt8.ofNat d)

private lemma ed448YBytes_value (y : Ed448Field) :
    byteStringValueLE (ed448YBytes y) = y.val := by
  unfold ed448YBytes
  rw [byteStringValueLE_map_ofNat]
  · rw [Nat.digitsAppend, Nat.ofDigits_append_replicate_zero, Nat.ofDigits_digits]
  · intro d hd
    exact Nat.lt_of_mem_digitsAppend (by decide : 1 < 256) 56 d hd

private lemma ed448YBytes_length (y : Ed448Field) :
    (ed448YBytes y).length = 56 := by
  unfold ed448YBytes
  rw [List.length_map]
  apply Nat.length_digitsAppend (by decide : 1 < 256) 56
  exact lt_of_lt_of_le (ZMod.val_lt y) (le_of_lt ed448P_lt_256_pow_56)

private lemma ed448YBytes_injective : Function.Injective ed448YBytes := by
  intro y z h
  have hval : y.val = z.val := by
    have := congrArg byteStringValueLE h
    simpa [ed448YBytes_value] using this
  have : NeZero ed448P := ⟨ed448P_prime.ne_zero⟩
  exact (ZMod.val_injective ed448P) hval

private def ed448SignByte (x : Ed448Field) : UInt8 :=
  if x.val % 2 = 1 then 128 else 0

private lemma ed448SignByte_parity {x y : Ed448Field}
    (h : ed448SignByte x = ed448SignByte y) : x.val % 2 = y.val % 2 := by
  unfold ed448SignByte at h
  have hx2 : x.val % 2 < 2 := Nat.mod_lt _ (by decide)
  have hy2 : y.val % 2 < 2 := Nat.mod_lt _ (by decide)
  by_cases hx : x.val % 2 = 1 <;> by_cases hy : y.val % 2 = 1
  · simp [hx, hy]
  · simp [hx, hy] at h
  · simp [hx, hy] at h
  · omega

private lemma ed448Neg_val_parity_ne {x : Ed448Field} (hx : x ≠ 0) :
    ((-x).val % 2) ≠ (x.val % 2) := by
  have : NeZero ed448P := ⟨ed448P_prime.ne_zero⟩
  have : NeZero x := ⟨hx⟩
  have hval : (-x).val = ed448P - x.val := ZMod.val_neg_of_ne_zero x
  have hpos : 0 < x.val := ZMod.val_pos.mpr hx
  have hlt : x.val < ed448P := ZMod.val_lt x
  have hpodd : ed448P % 2 = 1 := by decide
  omega


private lemma ed448Neg_val_parity_eq {x : Ed448Field} (hx : x ≠ 0) :
    ((-x).val % 2) = 1 - x.val % 2 := by
  have h := ed448Neg_val_parity_ne hx
  have h1 : x.val % 2 < 2 := Nat.mod_lt _ (by decide)
  have h2 : (-x).val % 2 < 2 := Nat.mod_lt _ (by decide)
  omega

/-- The sign bit of the last point-encoding octet (its top bit). -/
def ed448SignBit (b : UInt8) : Nat := b.toNat / 128

private lemma ed448SignBit_le_one (b : UInt8) : ed448SignBit b ≤ 1 := by
  unfold ed448SignBit
  have h : b.toNat < 256 := b.toNat_lt
  omega

private lemma ed448SignBit_signByte (x : Ed448Field) :
    ed448SignBit (ed448SignByte x) = x.val % 2 := by
  unfold ed448SignBit ed448SignByte
  have hlt : x.val % 2 < 2 := Nat.mod_lt _ (by decide)
  by_cases h : x.val % 2 = 1
  · simp [h]
  · have h0 : x.val % 2 = 0 := by omega
    simp [h0]

private lemma ed448SignByte_lowBits (x : Ed448Field) :
    (ed448SignByte x).toNat % 128 = 0 := by
  unfold ed448SignByte
  by_cases h : x.val % 2 = 1 <;> simp [h]

/-- Choose the square root whose low bit matches the encoded sign bit.  The
first branch is the RFC 8032 rule that `x = 0` must be accompanied by sign bit
`0`. -/
def ed448ChooseX (x0 : Ed448Field) (sign : Nat) : Option Ed448Field :=
  if x0 = 0 ∧ sign = 1 then none
  else if x0.val % 2 = sign then some x0 else some (-x0)

theorem ed448ChooseX_sq {x0 x : Ed448Field} {sign : Nat}
    (h : ed448ChooseX x0 sign = some x) : x ^ 2 = x0 ^ 2 := by
  unfold ed448ChooseX at h
  split_ifs at h with hg hpar
  · have hx : x0 = x := by injection h
    rw [hx]
  · have hx : -x0 = x := by injection h
    rw [← hx]
    ring

theorem ed448ChooseX_parity {x0 x : Ed448Field} {sign : Nat}
    (hsign : sign ≤ 1) (h : ed448ChooseX x0 sign = some x) :
    x.val % 2 = sign := by
  unfold ed448ChooseX at h
  split_ifs at h with hg hpar
  · have hx : x0 = x := by injection h
    rw [← hx]
    exact hpar
  · have hx : -x0 = x := by injection h
    have hx0 : x0 ≠ 0 := by
      intro hx0z
      have hpar' : ¬ (0 = sign) := by
        simpa [hx0z] using hpar
      have hsign_ne0 : sign ≠ 0 := by
        intro hs0
        exact hpar' hs0.symm
      have hsign1 : sign = 1 := by omega
      exact hg ⟨hx0z, hsign1⟩
    have hparity := ed448Neg_val_parity_eq hx0
    rw [← hx, hparity]
    have hlt : x0.val % 2 < 2 := Nat.mod_lt _ (by decide)
    omega

theorem ed448ChooseX_spec {x0 x : Ed448Field} {sign : Nat}
    (hx0 : x0 ^ 2 = x ^ 2) (hsign : sign = x.val % 2) :
    ed448ChooseX x0 sign = some x := by
  have hguard : ¬ (x0 = 0 ∧ sign = 1) := by
    rintro ⟨hx0zero, hsign1⟩
    have hx2 : x ^ 2 = 0 := by rw [← hx0, hx0zero]; simp
    have hxzero : x = 0 := sq_eq_zero_iff.mp hx2
    have hxpar : x.val % 2 = 0 := by rw [hxzero]; simp
    omega
  rcases (sq_eq_sq_iff_eq_or_eq_neg).mp hx0 with hx | hx
  · have hpar : x0.val % 2 = sign := by rw [hx, ← hsign]
    unfold ed448ChooseX
    rw [ite_eq_right hguard, ite_eq_left hpar]
    rw [hx]
  · by_cases hxzero : x = 0
    · have hx0zero : x0 = 0 := by rw [hx, hxzero]; simp
      have hsign0 : sign = 0 := by rw [hsign, hxzero]; simp
      have hpar : x0.val % 2 = sign := by rw [hx0zero, hsign0]; simp
      unfold ed448ChooseX
      rw [ite_eq_right hguard, ite_eq_left hpar]
      rw [hx0zero, hxzero]
    · have hpar : ¬ (x0.val % 2 = sign) := by
        rw [hx, hsign]
        exact ed448Neg_val_parity_ne hxzero
      unfold ed448ChooseX
      rw [ite_eq_right hguard, ite_eq_right hpar]
      rw [hx]
      simp

theorem ed448ChooseX_eq_none_of_zero_sign {x0 : Ed448Field} {sign : Nat}
    (hx0 : x0 = 0) (hsign : sign = 1) : ed448ChooseX x0 sign = none := by
  unfold ed448ChooseX
  rw [ite_eq_left (by simp [hx0, hsign])]

attribute [irreducible] ed448ChooseX

private theorem ed448SignByte_eq_of_lowBits {b : UInt8} {x : Ed448Field}
    (hlow : b.toNat % 128 = 0)
    (hsign : ed448SignBit b = x.val % 2) :
    ed448SignByte x = b := by
  apply UInt8.toNat_inj.mp
  have hb_lt : b.toNat < 256 := b.toNat_lt
  have hb_cases : b.toNat = 0 ∨ b.toNat = 128 := by omega
  rcases hb_cases with hb | hb
  · have hsign0 : x.val % 2 = 0 := by
      have h0 : ed448SignBit b = 0 := by
        unfold ed448SignBit
        rw [hb]
      omega
    simp [ed448SignByte, hsign0, hb]
  · have hsign1 : x.val % 2 = 1 := by
      have h1 : ed448SignBit b = 1 := by
        unfold ed448SignBit
        rw [hb]
      omega
    simp [ed448SignByte, hsign1, hb]

private lemma ed448D_ne_one : (ed448D : Ed448Field) ≠ 1 := by
  intro h
  apply ed448D_not_isSquare
  rw [h]
  exact ⟨1, by ring⟩

private lemma ed448DenY_ne_zero (P : Ed448CurvePoint) :
    1 - (ed448D : Ed448Field) * P.y ^ 2 ≠ 0 := by
  intro h
  have hP := P.on
  unfold EdwardsModel.OnCurve at hP
  have hdy : (ed448D : Ed448Field) * P.y ^ 2 = 1 := by
    linear_combination -h
  have hP' : P.x ^ 2 + P.y ^ 2 = 1 + P.x ^ 2 := by
    have h2 : P.x ^ 2 + P.y ^ 2 = 1 + P.x ^ 2 * ((ed448D : Ed448Field) * P.y ^ 2) := by
      rw [hP]
      ring
    rw [hdy, mul_one] at h2
    exact h2
  have hy2 : P.y ^ 2 = 1 := by
    linear_combination hP'
  have hd : (ed448D : Ed448Field) = 1 := by
    rw [hy2] at hdy
    simpa using hdy
  exact ed448D_ne_one hd

private lemma ed448CurvePoint_x_sq_eq_of_y_eq {P Q : Ed448CurvePoint} (hy : P.y = Q.y) :
    P.x ^ 2 = Q.x ^ 2 := by
  have hP := P.on
  have hQ := Q.on
  unfold EdwardsModel.OnCurve at hP hQ
  rw [← hy] at hQ
  have hsub : (P.x ^ 2 - Q.x ^ 2) * (1 - (ed448D : Ed448Field) * P.y ^ 2) = 0 := by
    linear_combination hP - hQ
  have hden := ed448DenY_ne_zero P
  have hzero : P.x ^ 2 - Q.x ^ 2 = 0 := (mul_eq_zero.mp hsub).resolve_right hden
  exact sub_eq_zero.mp hzero


/-- A point whose `x ^ 2` is the decompression ratio
`(y^2 - 1) / (d y^2 - 1)` lies on the Edwards curve. -/
private lemma ed448OnCurve_of_ratio {x y : Ed448Field}
    (hden : (ed448D : Ed448Field) * y ^ 2 - 1 ≠ 0)
    (hx : x ^ 2 = (y ^ 2 - 1) / ((ed448D : Ed448Field) * y ^ 2 - 1)) :
    EdwardsModel.OnCurve (ed448D : Ed448Field) x y := by
  unfold EdwardsModel.OnCurve
  have hxden : x ^ 2 * ((ed448D : Ed448Field) * y ^ 2 - 1) = y ^ 2 - 1 := by
    rw [hx]
    exact div_mul_cancel₀ (y ^ 2 - 1) hden
  apply mul_right_cancel₀ hden
  linear_combination (1 - (ed448D : Ed448Field) * y ^ 2) * hxden

/-- The 57-byte point encoding used by the concrete `PointLayer`: the 56-byte
little-endian y-coordinate followed by one byte whose top bit is the low bit
of the x-coordinate. -/
def ed448PointEncode (P : Ed448CurvePoint) : ByteString :=
  ed448YBytes P.y ++ [ed448SignByte P.x]

/-- The point encoding always has `ed448PointBytes = 57` bytes. -/
theorem ed448PointEncode_length (P : Ed448CurvePoint) :
    (ed448PointEncode P).length = ed448PointBytes := by
  simp [ed448PointEncode, ed448YBytes_length, ed448PointBytes]

/-- The 57-byte point encoding is injective.  Given `y`, the curve equation
determines `x ^ 2`, and the sign bit selects between `x` and `-x`. -/
theorem ed448PointEncode_injective : Function.Injective ed448PointEncode := by
  intro P Q h
  have hsplit := List.append_inj' h (by simp)
  have hy : P.y = Q.y := ed448YBytes_injective hsplit.1
  have hsign : ed448SignByte P.x = ed448SignByte Q.x := by
    simpa using hsplit.2
  have hpar : P.x.val % 2 = Q.x.val % 2 := ed448SignByte_parity hsign
  have hxsq : P.x ^ 2 = Q.x ^ 2 := ed448CurvePoint_x_sq_eq_of_y_eq hy
  have hxcase := (sq_eq_sq_iff_eq_or_eq_neg).mp hxsq
  have hx : P.x = Q.x := by
    rcases hxcase with hx | hx
    · exact hx
    · by_cases hQx : Q.x = 0
      · rw [hx, hQx]
        simp
      · exfalso
        have hp := ed448Neg_val_parity_ne hQx
        rw [hx] at hpar
        exact hp hpar
  apply EdwardsModel.EPoint.ext
  · exact hx
  · exact hy

/-- The decompression ratio `(y^2 - 1) / (d y^2 - 1)` for an affine
`(x, y)` candidate.  For a point on the Edwards curve this equals `x^2`. -/
def ed448DecodeRatio (y : Ed448Field) : Ed448Field :=
  (y ^ 2 - 1) / ((ed448D : Ed448Field) * y ^ 2 - 1)

private lemma ed448OnCurve_of_decodeRatio {x y : Ed448Field}
    (hden : (ed448D : Ed448Field) * y ^ 2 - 1 ≠ 0)
    (hx : x ^ 2 = ed448DecodeRatio y) :
    EdwardsModel.OnCurve (ed448D : Ed448Field) x y := by
  apply ed448OnCurve_of_ratio hden
  simpa [ed448DecodeRatio] using hx

private theorem ed448DecodeRatio_eq_of_onCurve {x y : Ed448Field}
    (hden : (ed448D : Ed448Field) * y ^ 2 - 1 ≠ 0)
    (hcurve : EdwardsModel.OnCurve (ed448D : Ed448Field) x y) :
    ed448DecodeRatio y = x ^ 2 := by
  unfold ed448DecodeRatio
  rw [div_eq_iff hden]
  have h := hcurve
  unfold EdwardsModel.OnCurve at h
  linear_combination h

attribute [irreducible] ed448DecodeRatio


private opaque ed448DecideYRange (y : Nat) : Decidable (y < ed448P) :=
  inferInstance

private opaque ed448DecideDenZero (y : Ed448Field) :
    Decidable ((ed448D : Ed448Field) * y ^ 2 - 1 = 0) :=
  inferInstance

private opaque ed448DecideSquare (y x0 : Ed448Field) :
    Decidable (x0 ^ 2 = ed448DecodeRatio y) :=
  inferInstance

/-- Computational decompression core for an already parsed `y` integer and
sign bit.  It checks `y < p`, rejects the zero denominator, computes `x^2` by
field division, takes the square root by the exponent `(p + 1) / 4`, rejects a
non-square, and selects the root with the requested sign bit. -/
private def ed448PointDecodeChoose (x0 y : Ed448Field) (sign : Nat)
    (hden : (ed448D : Ed448Field) * y ^ 2 - 1 ≠ 0)
    (hsq : x0 ^ 2 = ed448DecodeRatio y) : Option Ed448CurvePoint :=
  (ed448ChooseX x0 sign).attach.map
    (fun sx : {x : Ed448Field // ed448ChooseX x0 sign = some x} =>
    have hx2 : sx.1 ^ 2 = ed448DecodeRatio y := by
      rw [ed448ChooseX_sq sx.2]
      exact hsq
    ⟨sx.1, y, ed448OnCurve_of_decodeRatio hden hx2⟩)

private theorem ed448PointDecodeChoose_of_encode (P : Ed448CurvePoint) (x0 : Ed448Field)
    (sign : Nat) (hden : (ed448D : Ed448Field) * P.y ^ 2 - 1 ≠ 0)
    (hsq : x0 ^ 2 = ed448DecodeRatio P.y)
    (hx0 : x0 ^ 2 = P.x ^ 2) (hsign : sign = P.x.val % 2) :
    ed448PointDecodeChoose x0 P.y sign hden hsq = some P := by
  unfold ed448PointDecodeChoose
  have hchoose : ed448ChooseX x0 sign = some P.x :=
    ed448ChooseX_spec hx0 hsign
  have hattach : (ed448ChooseX x0 sign).attach = some ⟨P.x, hchoose⟩ :=
    Option.attach_eq_some _ _
  rw [hattach]
  simp only [Option.map_some]

private theorem ed448PointDecodeChoose_sound {x0 y : Ed448Field} {sign : Nat}
    {hden : (ed448D : Ed448Field) * y ^ 2 - 1 ≠ 0}
    {hsq : x0 ^ 2 = ed448DecodeRatio y} {P : Ed448CurvePoint}
    (hsign : sign ≤ 1)
    (h : ed448PointDecodeChoose x0 y sign hden hsq = some P) :
    P.y = y ∧ P.x.val % 2 = sign := by
  unfold ed448PointDecodeChoose at h
  obtain ⟨sx, hsx, hf⟩ := Option.map_eq_some_iff.mp h
  have hchoose : ed448ChooseX x0 sign = some sx.1 := Option.attach_eq_some_iff.mp hsx
  constructor
  · rw [← hf]
  · rw [← hf]
    exact ed448ChooseX_parity hsign hchoose

attribute [irreducible] ed448PointDecodeChoose

private def ed448PointDecodeSqrt (y : Ed448Field) (sign : Nat)
    (hden : (ed448D : Ed448Field) * y ^ 2 - 1 ≠ 0) : Option Ed448CurvePoint :=
  let x0 : Ed448Field := ed448Sqrt (ed448DecodeRatio y)
  letI : Decidable (x0 ^ 2 = ed448DecodeRatio y) := ed448DecideSquare y x0
  if hsq : x0 ^ 2 = ed448DecodeRatio y then
    ed448PointDecodeChoose x0 y sign hden hsq
  else none

private theorem ed448PointDecodeSqrt_of_encode (P : Ed448CurvePoint) (sign : Nat)
    (hsign : sign = P.x.val % 2)
    (hden : (ed448D : Ed448Field) * P.y ^ 2 - 1 ≠ 0) :
    ed448PointDecodeSqrt P.y sign hden = some P := by
  unfold ed448PointDecodeSqrt
  dsimp only
  have hratio : ed448DecodeRatio P.y = P.x ^ 2 :=
    ed448DecodeRatio_eq_of_onCurve hden P.on
  have hsquare : IsSquare (ed448DecodeRatio P.y) := by
    refine ⟨P.x, ?_⟩
    rw [hratio]
    ring
  have hsq : (ed448Sqrt (ed448DecodeRatio P.y)) ^ 2 = ed448DecodeRatio P.y :=
    ed448Sqrt_sq hsquare
  rw [dite_eq_left hsq]
  have hx0 : (ed448Sqrt (ed448DecodeRatio P.y)) ^ 2 = P.x ^ 2 := by
    rw [hsq, hratio]
  exact ed448PointDecodeChoose_of_encode P (ed448Sqrt (ed448DecodeRatio P.y))
    sign hden hsq hx0 hsign

private theorem ed448PointDecodeSqrt_sound {y : Ed448Field} {sign : Nat}
    {hden : (ed448D : Ed448Field) * y ^ 2 - 1 ≠ 0} {P : Ed448CurvePoint}
    (hsign : sign ≤ 1) (h : ed448PointDecodeSqrt y sign hden = some P) :
    P.y = y ∧ P.x.val % 2 = sign := by
  unfold ed448PointDecodeSqrt at h
  dsimp only at h
  by_cases hsq : (ed448Sqrt (ed448DecodeRatio y)) ^ 2 = ed448DecodeRatio y
  · rw [dite_eq_left hsq] at h
    exact ed448PointDecodeChoose_sound hsign h
  · rw [dite_eq_right hsq] at h
    cases h

private theorem ed448PointDecodeSqrt_eq_none_of_not_square {y : Ed448Field} {sign : Nat}
    {hden : (ed448D : Ed448Field) * y ^ 2 - 1 ≠ 0}
    (hnot : ¬ (ed448Sqrt (ed448DecodeRatio y)) ^ 2 = ed448DecodeRatio y) :
    ed448PointDecodeSqrt y sign hden = none := by
  unfold ed448PointDecodeSqrt
  dsimp only
  rw [dite_eq_right hnot]

attribute [irreducible] ed448PointDecodeSqrt

private def ed448PointDecodeAfterY (yNat : Nat) (sign : Nat) : Option Ed448CurvePoint :=
  let y : Ed448Field := (yNat : Ed448Field)
  letI : Decidable ((ed448D : Ed448Field) * y ^ 2 - 1 = 0) :=
    ed448DecideDenZero y
  if hden : (ed448D : Ed448Field) * y ^ 2 - 1 = 0 then none
  else ed448PointDecodeSqrt y sign hden

private theorem ed448PointDecodeAfterY_of_encode (P : Ed448CurvePoint) (sign : Nat)
    (hsign : sign = P.x.val % 2) :
    ed448PointDecodeAfterY P.y.val sign = some P := by
  unfold ed448PointDecodeAfterY
  dsimp only
  have hy : ((P.y.val : Nat) : Ed448Field) = P.y := ZMod.natCast_zmod_val P.y
  rw [hy]
  have hden0 : (ed448D : Ed448Field) * P.y ^ 2 - 1 ≠ 0 := by
    intro h
    have h0 := ed448DenY_ne_zero P
    apply h0
    linear_combination -h
  rw [dite_eq_right hden0]
  exact ed448PointDecodeSqrt_of_encode P sign hsign hden0

private theorem ed448PointDecodeAfterY_sound {yNat : Nat} {sign : Nat}
    {P : Ed448CurvePoint} (hsign : sign ≤ 1)
    (h : ed448PointDecodeAfterY yNat sign = some P) :
    P.y = (yNat : Ed448Field) ∧ P.x.val % 2 = sign := by
  unfold ed448PointDecodeAfterY at h
  dsimp only at h
  by_cases hden : (ed448D : Ed448Field) * ((yNat : Ed448Field) ^ 2) - 1 = 0
  · rw [dite_eq_left hden] at h
    cases h
  · rw [dite_eq_right hden] at h
    exact ed448PointDecodeSqrt_sound hsign h

private theorem ed448PointDecodeAfterY_eq_none_of_den_zero {yNat : Nat} {sign : Nat}
    (h : (ed448D : Ed448Field) * ((yNat : Ed448Field) ^ 2) - 1 = 0) :
    ed448PointDecodeAfterY yNat sign = none := by
  unfold ed448PointDecodeAfterY
  dsimp only
  rw [dite_eq_left h]

private theorem ed448PointDecodeAfterY_eq_none_of_not_square {yNat : Nat} {sign : Nat}
    (hden : (ed448D : Ed448Field) * ((yNat : Ed448Field) ^ 2) - 1 ≠ 0)
    (hnot : ¬ (ed448Sqrt (ed448DecodeRatio (yNat : Ed448Field))) ^ 2 =
      ed448DecodeRatio (yNat : Ed448Field)) :
    ed448PointDecodeAfterY yNat sign = none := by
  unfold ed448PointDecodeAfterY
  dsimp only
  rw [dite_eq_right hden]
  exact ed448PointDecodeSqrt_eq_none_of_not_square hnot

attribute [irreducible] ed448PointDecodeAfterY

/-- Computational decompression core for an already parsed `y` integer and
sign bit.  It checks `y < p`, rejects the zero denominator, computes `x^2` by
field division, takes the square root by the exponent `(p + 1) / 4`, rejects a
non-square, and selects the root with the requested sign bit. -/
def ed448PointDecodeCore (yNat : Nat) (sign : Nat) : Option Ed448CurvePoint :=
  letI : Decidable (yNat < ed448P) := ed448DecideYRange yNat
  if _hY : yNat < ed448P then ed448PointDecodeAfterY yNat sign else none

theorem ed448PointDecodeCore_eq_none_of_y_ge (yNat : Nat) (sign : Nat)
    (h : ed448P ≤ yNat) : ed448PointDecodeCore yNat sign = none := by
  unfold ed448PointDecodeCore
  have hnot : ¬ yNat < ed448P := not_lt.mpr h
  rw [dite_eq_right hnot]

theorem ed448PointDecodeCore_eq_none_of_den_zero (yNat : Nat) (sign : Nat)
    (hY : yNat < ed448P)
    (hden : (ed448D : Ed448Field) * ((yNat : Ed448Field) ^ 2) - 1 = 0) :
    ed448PointDecodeCore yNat sign = none := by
  unfold ed448PointDecodeCore
  rw [dite_eq_left hY]
  exact ed448PointDecodeAfterY_eq_none_of_den_zero hden

theorem ed448PointDecodeCore_eq_none_of_not_square (yNat : Nat) (sign : Nat)
    (hY : yNat < ed448P)
    (hden : (ed448D : Ed448Field) * ((yNat : Ed448Field) ^ 2) - 1 ≠ 0)
    (hnot : ¬ (ed448Sqrt (ed448DecodeRatio (yNat : Ed448Field))) ^ 2 =
      ed448DecodeRatio (yNat : Ed448Field)) :
    ed448PointDecodeCore yNat sign = none := by
  unfold ed448PointDecodeCore
  rw [dite_eq_left hY]
  exact ed448PointDecodeAfterY_eq_none_of_not_square hden hnot

/-- Extract the final octet of a 57-byte encoding: the byte after the 56-byte
y-coordinate prefix. -/
def ed448DecodeLastByte (bs : ByteString) : Option UInt8 :=
  match bs.drop 56 with
  | [last] => some last
  | _ => none

/-- Given the final octet, check its unused low seven bits and run the
decompression core. -/
def ed448PointDecodeFromLastByte (bs : ByteString) (last : UInt8) :
    Option Ed448CurvePoint :=
  if _hlow : last.toNat % 128 = 0 then
    ed448PointDecodeCore (byteStringValueLE (bs.take 56)) (ed448SignBit last)
  else none

/-- The computational 57-byte Ed448 point decoder.  It checks the total
length, extracts the last octet, rejects non-zero unused bits, and runs the
square-root decompression core. -/
def ed448PointDecode (bs : ByteString) : Option Ed448CurvePoint :=
  if _hlen : bs.length = ed448PointBytes then
    (ed448DecodeLastByte bs).bind (fun last => ed448PointDecodeFromLastByte bs last)
  else none

private theorem ed448PointDecodeCore_of_encode (P : Ed448CurvePoint) (sign : Nat)
    (hsign : sign = P.x.val % 2) :
    ed448PointDecodeCore P.y.val sign = some P := by
  unfold ed448PointDecodeCore
  have hY : P.y.val < ed448P := ZMod.val_lt P.y
  rw [dite_eq_left hY]
  exact ed448PointDecodeAfterY_of_encode P sign hsign

private theorem ed448PointDecodeCore_sound {yNat sign : Nat} {P : Ed448CurvePoint}
    (hsign : sign ≤ 1) (h : ed448PointDecodeCore yNat sign = some P) :
    yNat < ed448P ∧ P.y = (yNat : Ed448Field) ∧ P.x.val % 2 = sign := by
  unfold ed448PointDecodeCore at h
  by_cases hY : yNat < ed448P
  · rw [dite_eq_left hY] at h
    have h2 := ed448PointDecodeAfterY_sound hsign h
    exact ⟨hY, h2⟩
  · rw [dite_eq_right hY] at h
    cases h

private theorem ed448DecodeLastByte_eq_some_iff (bs : ByteString) (last : UInt8) :
    ed448DecodeLastByte bs = some last ↔ bs.drop 56 = [last] := by
  unfold ed448DecodeLastByte
  constructor
  · intro h
    cases hd : bs.drop 56 with
    | nil =>
        rw [hd] at h
        simp at h
    | cons u rest =>
        cases rest with
        | nil =>
            rw [hd] at h
            simp at h
            rw [h]
        | cons v rest2 =>
            rw [hd] at h
            simp at h
  · intro h
    rw [h]

private theorem ed448DecodePoint_encode (P : Ed448CurvePoint) :
    ed448PointDecode (ed448PointEncode P) = some P := by
  have hlen : (ed448PointEncode P).length = ed448PointBytes := ed448PointEncode_length P
  have htake : (ed448PointEncode P).take 56 = ed448YBytes P.y := by
    unfold ed448PointEncode
    rw [← ed448YBytes_length P.y]
    exact List.take_append_length
  have hdrop : (ed448PointEncode P).drop 56 = [ed448SignByte P.x] := by
    unfold ed448PointEncode
    rw [← ed448YBytes_length P.y]
    exact List.drop_append_length
  have hlast : ed448DecodeLastByte (ed448PointEncode P) = some (ed448SignByte P.x) := by
    rw [ed448DecodeLastByte_eq_some_iff]
    exact hdrop
  have hlow : (ed448SignByte P.x).toNat % 128 = 0 := ed448SignByte_lowBits P.x
  unfold ed448PointDecode
  rw [dite_eq_left hlen]
  rw [hlast, Option.bind_some]
  unfold ed448PointDecodeFromLastByte
  rw [dite_eq_left hlow]
  rw [htake, ed448YBytes_value, ed448SignBit_signByte]
  exact ed448PointDecodeCore_of_encode P (P.x.val % 2) rfl

private theorem ed448PointDecode_sound {bs : ByteString} {P : Ed448CurvePoint}
    (h : ed448PointDecode bs = some P) : ed448PointEncode P = bs := by
  unfold ed448PointDecode at h
  by_cases hlen : bs.length = ed448PointBytes
  · rw [dite_eq_left hlen] at h
    cases hlast : ed448DecodeLastByte bs with
    | none =>
        rw [hlast, Option.bind_none] at h
        cases h
    | some last =>
        rw [hlast, Option.bind_some] at h
        unfold ed448PointDecodeFromLastByte at h
        by_cases hlow : last.toNat % 128 = 0
        · rw [dite_eq_left hlow] at h
          have hcore := ed448PointDecodeCore_sound (ed448SignBit_le_one last) h
          have hdrop : bs.drop 56 = [last] := (ed448DecodeLastByte_eq_some_iff bs last).mp hlast
          have htake_len : (bs.take 56).length = 56 := by
            rw [List.length_take, hlen]
            norm_num [ed448PointBytes]
          have hyval : P.y.val = byteStringValueLE (bs.take 56) := by
            rw [hcore.2.1]
            exact ZMod.val_natCast_of_lt hcore.1
          have hybytes : ed448YBytes P.y = bs.take 56 := by
            apply byteStringValueLE_injective_of_length
            · rw [ed448YBytes_length, htake_len]
            · rw [ed448YBytes_value, hyval]
          have hsignByte : ed448SignByte P.x = last :=
            ed448SignByte_eq_of_lowBits hlow hcore.2.2.symm
          unfold ed448PointEncode
          rw [hybytes, hsignByte]
          rw [← hdrop]
          exact List.take_append_drop 56 bs
        · rw [dite_eq_right hlow] at h
          cases h
  · rw [dite_eq_right hlen] at h
    cases h


theorem ed448PointDecode_eq_some_iff (bs : ByteString) (P : Ed448CurvePoint) :
    ed448PointDecode bs = some P ↔ ed448PointEncode P = bs := by
  constructor
  · exact ed448PointDecode_sound
  · intro h
    have hdec := ed448DecodePoint_encode P
    rwa [h] at hdec

theorem ed448PointDecode_eq_none_of_length (bs : ByteString)
    (h : bs.length ≠ ed448PointBytes) : ed448PointDecode bs = none := by
  unfold ed448PointDecode
  exact dite_eq_right h

theorem ed448PointDecodeFromLastByte_eq_none_of_lowBits (bs : ByteString) (last : UInt8)
    (h : last.toNat % 128 ≠ 0) : ed448PointDecodeFromLastByte bs last = none := by
  unfold ed448PointDecodeFromLastByte
  exact dite_eq_right h

theorem ed448PointDecode_eq_none_of_lowBits (bs : ByteString) (last : UInt8)
    (hlen : bs.length = ed448PointBytes)
    (hdrop : bs.drop 56 = [last])
    (hlow : last.toNat % 128 ≠ 0) :
    ed448PointDecode bs = none := by
  unfold ed448PointDecode
  rw [dite_eq_left hlen]
  have hlast : ed448DecodeLastByte bs = some last :=
    (ed448DecodeLastByte_eq_some_iff bs last).mpr hdrop
  rw [hlast, Option.bind_some]
  exact ed448PointDecodeFromLastByte_eq_none_of_lowBits bs last hlow

theorem ed448PointDecode_eq_none_of_y_ge (bs : ByteString) (last : UInt8)
    (hlen : bs.length = ed448PointBytes)
    (hdrop : bs.drop 56 = [last])
    (hlow : last.toNat % 128 = 0)
    (hy : ed448P ≤ byteStringValueLE (bs.take 56)) :
    ed448PointDecode bs = none := by
  unfold ed448PointDecode
  rw [dite_eq_left hlen]
  have hlast : ed448DecodeLastByte bs = some last :=
    (ed448DecodeLastByte_eq_some_iff bs last).mpr hdrop
  rw [hlast, Option.bind_some]
  unfold ed448PointDecodeFromLastByte
  rw [dite_eq_left hlow]
  exact ed448PointDecodeCore_eq_none_of_y_ge (byteStringValueLE (bs.take 56))
    (ed448SignBit last) hy

/-- The concrete `PointLayer` instance for `Ed448CurvePoint`.

The base point is the standard edwards448 base point and its order facts are
proved above.  `decodePoint` is the computational decoder: it checks the
57-byte length and unused sign-bit byte bits, parses `y`, computes
`x^2 = (y^2 - 1)/(d y^2 - 1)`, takes a square root via `(p + 1)/4`, and
selects the root with the requested sign bit.  Its acceptance set is exactly
the canonical encodings (`ed448PointLayer_decodePoint_eq_some_iff`), and every
non-canonical byte string is rejected. -/
def ed448PointLayer : PointLayer Ed448CurvePoint :=
  { base := ed448CurveBasePoint
    order_dvd := ed448CurveBasePoint_nsmul_order
    base_exact_order := ed448CurveBasePoint_exact_order
    encodePoint := ed448PointEncode
    encodePoint_length := ed448PointEncode_length
    decodePoint := ed448PointDecode
    decodePoint_encode := ed448DecodePoint_encode
    decodePoint_sound := fun _ _ h => ed448PointDecode_sound h }



/-- Extensionality for the coordinate pair `Ed448Point`. -/
theorem ed448Point_ext {P Q : Ed448Point} (hx : P.x = Q.x) (hy : P.y = Q.y) : P = Q := by
  cases P
  cases Q
  simp_all

/-- The affine Ed448 addition of two on-curve points is again on the curve.
This is the closure part of the Edwards group law, with completeness supplied
by `ed448D_not_isSquare`. -/
theorem ed448OnCurve_add {P Q : Ed448Point}
    (hP : ed448OnCurve P) (hQ : ed448OnCurve Q) :
    ed448OnCurve (ed448Add P Q) := by
  have h := EdwardsModel.onCurve_add (d := (ed448D : Ed448Field)) ed448Params hP hQ
  change EdwardsModel.OnCurve (ed448D : Ed448Field) (ed448Add P Q).x (ed448Add P Q).y
  rw [show (ed448Add P Q).x =
        EdwardsModel.addX (ed448D : Ed448Field) P.x P.y Q.x Q.y from rfl,
      show (ed448Add P Q).y =
        EdwardsModel.addY (ed448D : Ed448Field) P.x P.y Q.x Q.y from rfl]
  exact h

/-- Associativity of the affine Ed448 addition on on-curve points. -/
theorem ed448Add_assoc_of_onCurve {P Q R : Ed448Point}
    (hP : ed448OnCurve P) (hQ : ed448OnCurve Q) (hR : ed448OnCurve R) :
    ed448Add (ed448Add P Q) R = ed448Add P (ed448Add Q R) := by
  have hx := EdwardsModel.add_assoc_x (d := (ed448D : Ed448Field)) ed448Params hP hQ hR
  have hy := EdwardsModel.add_assoc_y (d := (ed448D : Ed448Field)) ed448Params hP hQ hR
  apply ed448Point_ext
  · have hL : (ed448Add (ed448Add P Q) R).x =
        EdwardsModel.addX (ed448D : Ed448Field)
          (EdwardsModel.addX (ed448D : Ed448Field) P.x P.y Q.x Q.y)
          (EdwardsModel.addY (ed448D : Ed448Field) P.x P.y Q.x Q.y) R.x R.y := by
      rw [show (ed448Add (ed448Add P Q) R).x =
          EdwardsModel.addX (ed448D : Ed448Field) (ed448Add P Q).x (ed448Add P Q).y R.x R.y
          from rfl]
      rw [show (ed448Add P Q).x =
            EdwardsModel.addX (ed448D : Ed448Field) P.x P.y Q.x Q.y from rfl,
          show (ed448Add P Q).y =
            EdwardsModel.addY (ed448D : Ed448Field) P.x P.y Q.x Q.y from rfl]
    have hR' : (ed448Add P (ed448Add Q R)).x =
        EdwardsModel.addX (ed448D : Ed448Field) P.x P.y
          (EdwardsModel.addX (ed448D : Ed448Field) Q.x Q.y R.x R.y)
          (EdwardsModel.addY (ed448D : Ed448Field) Q.x Q.y R.x R.y) := by
      rw [show (ed448Add P (ed448Add Q R)).x =
          EdwardsModel.addX (ed448D : Ed448Field) P.x P.y (ed448Add Q R).x (ed448Add Q R).y
          from rfl]
      rw [show (ed448Add Q R).x =
            EdwardsModel.addX (ed448D : Ed448Field) Q.x Q.y R.x R.y from rfl,
          show (ed448Add Q R).y =
            EdwardsModel.addY (ed448D : Ed448Field) Q.x Q.y R.x R.y from rfl]
    rw [hL, hR']
    exact hx
  · have hL : (ed448Add (ed448Add P Q) R).y =
        EdwardsModel.addY (ed448D : Ed448Field)
          (EdwardsModel.addX (ed448D : Ed448Field) P.x P.y Q.x Q.y)
          (EdwardsModel.addY (ed448D : Ed448Field) P.x P.y Q.x Q.y) R.x R.y := by
      rw [show (ed448Add (ed448Add P Q) R).y =
          EdwardsModel.addY (ed448D : Ed448Field) (ed448Add P Q).x (ed448Add P Q).y R.x R.y
          from rfl]
      rw [show (ed448Add P Q).x =
            EdwardsModel.addX (ed448D : Ed448Field) P.x P.y Q.x Q.y from rfl,
          show (ed448Add P Q).y =
            EdwardsModel.addY (ed448D : Ed448Field) P.x P.y Q.x Q.y from rfl]
    have hR' : (ed448Add P (ed448Add Q R)).y =
        EdwardsModel.addY (ed448D : Ed448Field) P.x P.y
          (EdwardsModel.addX (ed448D : Ed448Field) Q.x Q.y R.x R.y)
          (EdwardsModel.addY (ed448D : Ed448Field) Q.x Q.y R.x R.y) := by
      rw [show (ed448Add P (ed448Add Q R)).y =
          EdwardsModel.addY (ed448D : Ed448Field) P.x P.y (ed448Add Q R).x (ed448Add Q R).y
          from rfl]
      rw [show (ed448Add Q R).x =
            EdwardsModel.addX (ed448D : Ed448Field) Q.x Q.y R.x R.y from rfl,
          show (ed448Add Q R).y =
            EdwardsModel.addY (ed448D : Ed448Field) Q.x Q.y R.x R.y from rfl]
    rw [hL, hR']
    exact hy


/-- The `1 + d x₁x₂y₁y₂` denominator of the affine Ed448 addition never
vanishes on on-curve points. -/
theorem ed448Add_den_add_ne {P Q : Ed448Point}
    (hP : ed448OnCurve P) (hQ : ed448OnCurve Q) :
    (1 : Ed448Field) + (ed448D : Ed448Field) * P.x * Q.x * P.y * Q.y ≠ 0 :=
  EdwardsModel.den_add_ne (d := (ed448D : Ed448Field)) ed448Params hP hQ

/-- The `1 - d x₁x₂y₁y₂` denominator of the affine Ed448 addition never
vanishes on on-curve points. -/
theorem ed448Add_den_sub_ne {P Q : Ed448Point}
    (hP : ed448OnCurve P) (hQ : ed448OnCurve Q) :
    (1 : Ed448Field) - (ed448D : Ed448Field) * P.x * Q.x * P.y * Q.y ≠ 0 :=
  EdwardsModel.den_sub_ne (d := (ed448D : Ed448Field)) ed448Params hP hQ

/-- The negation law for the affine Ed448 addition on on-curve points. -/
theorem ed448Add_neg_of_onCurve {P : Ed448Point} (hP : ed448OnCurve P) :
    ed448Add P (ed448Neg P) = ed448Identity := by
  apply ed448Add_neg_of_mul_inv_eq_one hP
  have hne : (1 : Ed448Field) + (ed448D : Ed448Field) * P.x * P.x * P.y * P.y ≠ 0 :=
    EdwardsModel.den_add_ne (d := (ed448D : Ed448Field)) ed448Params hP hP
  have hne' : (1 : Ed448Field) + (ed448D : Ed448Field) * P.x ^ 2 * P.y ^ 2 ≠ 0 := by
    simpa [pow_two, mul_assoc] using hne
  exact mul_inv_cancel₀ hne'

/-- Forget the on-curve proof of a concrete curve point, obtaining the
coordinate pair used by the original affine model. -/
def ed448CurvePointToPoint (P : Ed448CurvePoint) : Ed448Point := ⟨P.x, P.y⟩

@[simp] theorem ed448CurvePointToPoint_x (P : Ed448CurvePoint) :
    (ed448CurvePointToPoint P).x = P.x := rfl

@[simp] theorem ed448CurvePointToPoint_y (P : Ed448CurvePoint) :
    (ed448CurvePointToPoint P).y = P.y := rfl

/-- The original affine `ed448Add` agrees with the group addition on
`Ed448CurvePoint`. -/
theorem ed448Add_curvePoint (P Q : Ed448CurvePoint) :
    ed448Add (ed448CurvePointToPoint P) (ed448CurvePointToPoint Q) =
      ed448CurvePointToPoint (P + Q) := by
  apply ed448Point_ext
  · simp [ed448CurvePointToPoint, ed448Add, EdwardsModel.addX, div_eq_mul_inv]
  · simp [ed448CurvePointToPoint, ed448Add, EdwardsModel.addY, div_eq_mul_inv]



/-- Canonical 57-byte little-endian encoding of an Ed448 scalar.  For scalars
below `256^57` (in particular all scalars below `ed448Order`) this is the
57-byte integer encoding used by RFC 8032 signatures. -/
def ed448ScalarEncode (s : Nat) : ByteString :=
  (Nat.digitsAppend 256 57 s).map (fun d => UInt8.ofNat d)

/-- The scalar encoding has exactly 57 bytes when `s < 256^57`. -/
theorem ed448ScalarEncode_length {s : Nat} (h : s < 256 ^ 57) :
    (ed448ScalarEncode s).length = ed448ScalarBytes := by
  unfold ed448ScalarEncode
  rw [List.length_map]
  rw [ed448ScalarBytes]
  exact Nat.length_digitsAppend (by decide : 1 < 256) 57 h

/-- The little-endian scalar encoding round-trips the integer value. -/
theorem ed448ScalarEncode_value (s : Nat) :
    byteStringValueLE (ed448ScalarEncode s) = s := by
  unfold ed448ScalarEncode
  rw [byteStringValueLE_map_ofNat]
  · rw [Nat.digitsAppend, Nat.ofDigits_append_replicate_zero, Nat.ofDigits_digits]
  · intro d hd
    exact Nat.lt_of_mem_digitsAppend (by decide : 1 < 256) 57 d hd

/-- Every Ed448 scalar is below `256^57`, so its 57-byte encoding has the
standard length. -/
theorem ed448Order_lt_256_pow_57 : ed448Order < 256 ^ 57 := by decide

/-- Completeness of the byte-level verifier for the *encoded* signature
`encode(R) || encode(S)`.  The R component is the canonical point encoding of
`[r]B`, and S is the 57-byte scalar encoding of the signer scalar
`(r + k a) mod L`.  The SHAKE256 and point-encoding layers are the explicit
interface parameters; the deterministic seed/signing flow and the concrete
SHAKE256 instantiations are supplied later in this module. -/
theorem ed448VerifyBytes_of_encoded_signature {G : Type*} [AddCommGroup G]
    (I : PointLayer G) (H : SHAKE256Interface) (a r : Nat) (msg : ByteString) :
    ed448VerifyBytes I H (I.encodePoint (ed448PublicKeyFromScalar I a)) msg
      (I.encodePoint (ed448SignNonce I r) ++
        ed448ScalarEncode (ed448SignScalar I H a r msg)) = true := by
  have hslt : ed448SignScalar I H a r msg < ed448Order :=
    ed448SignScalar_lt I H a r msg
  have hencLen : (ed448ScalarEncode (ed448SignScalar I H a r msg)).length =
      ed448ScalarBytes :=
    ed448ScalarEncode_length (lt_of_lt_of_le hslt (le_of_lt ed448Order_lt_256_pow_57))
  have hRlen : (I.encodePoint (ed448SignNonce I r)).length = ed448PointBytes :=
    I.encodePoint_length _
  have hlen : (I.encodePoint (ed448SignNonce I r) ++
      ed448ScalarEncode (ed448SignScalar I H a r msg)).length =
      ed448SignatureBytes := by
    rw [List.length_append, hRlen, hencLen]
    norm_num [ed448PointBytes, ed448ScalarBytes, ed448SignatureBytes]
  have hR : ed448SignatureRBytes
      (I.encodePoint (ed448SignNonce I r) ++
        ed448ScalarEncode (ed448SignScalar I H a r msg)) =
      I.encodePoint (ed448SignNonce I r) := by
    unfold ed448SignatureRBytes
    rw [← hRlen]
    exact List.take_append_length
  have hs : ed448SignatureScalar
      (I.encodePoint (ed448SignNonce I r) ++
        ed448ScalarEncode (ed448SignScalar I H a r msg)) =
      ed448SignScalar I H a r msg := by
    unfold ed448SignatureScalar ed448SignatureScalarBytes
    have hdrop : (I.encodePoint (ed448SignNonce I r) ++
        ed448ScalarEncode (ed448SignScalar I H a r msg)).drop ed448PointBytes =
        ed448ScalarEncode (ed448SignScalar I H a r msg) := by
      rw [← hRlen]
      exact List.drop_append_length
    rw [hdrop, ed448ScalarEncode_value]
  exact ed448VerifyBytes_of_signature I H a r msg _ hlen hR hs




/-! ## Concrete SHAKE256 instantiation and RFC 8032 seed/signing flow

The generic hash and signature theorems above keep `SHAKE256Interface` as an
explicit parameter, so any SHAKE256 implementation satisfying the length
interface can be substituted.  The corollaries below instantiate that parameter
with the concrete functional model from `NexusForce.Crypto.Shake256`.  This
does not turn the abstract FIPS 202 dependency into a proved equivalence with
the prose standard; it merely supplies a concrete interface value.

The seed flow follows RFC 8032 §5.2.5-§5.2.7: expand the 57-byte seed to 114
bytes, clamp the first 57 bytes into the secret scalar, use the second 57
bytes as the nonce prefix, derive the nonce scalar from
`dom4 || prefix || message`, and form the signature from the encoded nonce
point and the reduced signer scalar. -/

/-- The concrete SHAKE256 functional model from `NexusForce.Crypto.Shake256`,
packaged as the replaceable `SHAKE256Interface`. -/
abbrev ed448Shake256 : SHAKE256Interface :=
  NexusForce.Crypto.Shake256.shake256Interface

/-- The natural-number representative of the hash-to-scalar value is reduced
modulo `L`. -/
theorem ed448HashToScalar_val_lt (H : SHAKE256Interface) (input : ByteString) :
    (ed448HashToScalar H input).val < ed448Order := by
  unfold ed448HashToScalar
  rw [ZMod.val_natCast]
  exact Nat.mod_lt _ ed448Order_pos

/-- Concrete SHAKE256 hash-to-scalar: definitionally the 114-byte `shake256`
output interpreted little-endian modulo `L`. -/
theorem ed448HashToScalar_shake256 (input : ByteString) :
    ed448HashToScalar ed448Shake256 input =
      (byteStringValueLE
        (NexusForce.Crypto.Shake256.shake256 input ed448DigestBytes) : Ed448Scalar) := rfl

/-- Concrete SHAKE256 challenge value. -/
theorem ed448Challenge_shake256 (R A msg : ByteString) :
    ed448Challenge ed448Shake256 R A msg =
      (byteStringValueLE
        (NexusForce.Crypto.Shake256.shake256 (ed448ChallengeInput R A msg)
          ed448DigestBytes) : Ed448Scalar) := rfl

/-- RFC 8032 §5.2.5 Ed448 scalar clamping: clear the two least significant
bits of the first octet, clear the last octet, and set the highest bit of the
second-to-last octet. -/
def ed448PruneScalar (n : Nat) : Nat :=
  ((n % 2 ^ 447) / 4) * 4 + 2 ^ 447

/-- The clamped scalar is below `2^448`. -/
theorem ed448PruneScalar_lt_pow448 (n : Nat) : ed448PruneScalar n < 2 ^ 448 := by
  unfold ed448PruneScalar
  have hmod : n % 2 ^ 447 < 2 ^ 447 := Nat.mod_lt _ (by positivity)
  have hdiv : (n % 2 ^ 447) / 4 * 4 ≤ n % 2 ^ 447 := Nat.div_mul_le_self _ _
  omega

theorem ed448PruneScalar_mod_four (n : Nat) : ed448PruneScalar n % 4 = 0 := by
  unfold ed448PruneScalar
  have hpow : (2 ^ 447 : Nat) % 4 = 0 := by norm_num
  omega

theorem ed448PruneScalar_ge_two_pow_447 (n : Nat) : 2 ^ 447 ≤ ed448PruneScalar n := by
  unfold ed448PruneScalar
  omega

/-- The 114-byte SHAKE256 expansion of an Ed448 seed. -/
def ed448ExpandedSeed (H : SHAKE256Interface) (seed : ByteString) : ByteString :=
  H.hash seed ed448DigestBytes

/-- The seed expansion has exactly 114 bytes. -/
theorem ed448ExpandedSeed_length (H : SHAKE256Interface) (seed : ByteString) :
    (ed448ExpandedSeed H seed).length = ed448DigestBytes :=
  H.hash_length seed ed448DigestBytes

/-- The RFC 8032 Ed448 secret scalar from the first 57 bytes of the seed
expansion. -/
def ed448SecretScalarFromSeed (H : SHAKE256Interface) (seed : ByteString) : Nat :=
  ed448PruneScalar (byteStringValueLE
    ((ed448ExpandedSeed H seed).take ed448ScalarBytes))

/-- The RFC 8032 Ed448 nonce prefix from the second 57 bytes of the seed
expansion. -/
def ed448PrefixFromSeed (H : SHAKE256Interface) (seed : ByteString) : ByteString :=
  (ed448ExpandedSeed H seed).drop ed448ScalarBytes

/-- The nonce prefix has exactly 57 bytes. -/
theorem ed448PrefixFromSeed_length (H : SHAKE256Interface) (seed : ByteString) :
    (ed448PrefixFromSeed H seed).length = ed448ScalarBytes := by
  unfold ed448PrefixFromSeed ed448ExpandedSeed
  rw [List.length_drop, H.hash_length]
  norm_num [ed448DigestBytes, ed448ScalarBytes]

/-- The RFC 8032 Ed448 nonce scalar
`SHAKE256(dom4 || prefix || message, 114) mod L`. -/
def ed448NonceFromSeed (H : SHAKE256Interface) (seed msg : ByteString) : Nat :=
  (ed448HashToScalar H (ed448NonceInput (ed448PrefixFromSeed H seed) msg)).val

/-- The seed-derived nonce scalar is reduced modulo `L`. -/
theorem ed448NonceFromSeed_lt (H : SHAKE256Interface) (seed msg : ByteString) :
    ed448NonceFromSeed H seed msg < ed448Order :=
  ed448HashToScalar_val_lt H (ed448NonceInput (ed448PrefixFromSeed H seed) msg)

/-- A valid Ed448 seed is exactly 57 bytes. -/
def ed448SeedValid (seed : ByteString) : Prop :=
  seed.length = ed448ScalarBytes

/-- A valid seed has the standard 57-byte length. -/
theorem ed448SeedValid_length {seed : ByteString} (h : ed448SeedValid seed) :
    seed.length = 57 := by
  simpa [ed448SeedValid, ed448ScalarBytes] using h

/-- The all-zero 57-byte seed. -/
def ed448ZeroSeed : ByteString := List.replicate ed448ScalarBytes 0

theorem ed448ZeroSeed_length : ed448ZeroSeed.length = ed448ScalarBytes := by
  unfold ed448ZeroSeed
  simp

/-- The C++ runtime nonzero-seed check used by `public_from_private` and
`sign`: the accumulated bitwise OR of the seed bytes must be nonzero, which is
equivalent to at least one seed byte being nonzero. -/
def ed448SeedInitialized (seed : ByteString) : Prop :=
  ∃ b, b ∈ seed ∧ b ≠ 0

/-- Executable form of the runtime seed initialization check. -/
def ed448SeedNonZeroBool (seed : ByteString) : Bool :=
  seed.any (fun b => b != 0)

theorem ed448SeedNonZeroBool_eq_true_iff (seed : ByteString) :
    ed448SeedNonZeroBool seed = true ↔ ed448SeedInitialized seed := by
  unfold ed448SeedNonZeroBool ed448SeedInitialized
  rw [List.any_eq_true]
  constructor
  · rintro ⟨b, hb, hne⟩
    exact ⟨b, hb, bne_iff_ne.mp hne⟩
  · rintro ⟨b, hb, hne⟩
    exact ⟨b, hb, bne_iff_ne.mpr hne⟩

theorem ed448ZeroSeed_not_initialized : ¬ ed448SeedInitialized ed448ZeroSeed := by
  rintro ⟨b, hb, hne⟩
  have hb0 : b = 0 := by
    have hb' := hb
    simp [ed448ZeroSeed] at hb'
    exact hb'.2
  exact hne hb0

/-- A seed is API-ready when it has the fixed 57-byte size and passes the
runtime nonzero-seed check. -/
def ed448SeedReady (seed : ByteString) : Prop :=
  ed448SeedValid seed ∧ ed448SeedInitialized seed

/-- Executable check used by the API wrappers. -/
def ed448SeedCheck (seed : ByteString) : Bool :=
  (seed.length == ed448ScalarBytes) && ed448SeedNonZeroBool seed

theorem ed448SeedCheck_eq_true_iff (seed : ByteString) :
    ed448SeedCheck seed = true ↔ ed448SeedReady seed := by
  unfold ed448SeedCheck ed448SeedReady ed448SeedValid
  simp [ed448SeedNonZeroBool_eq_true_iff]

theorem ed448ZeroSeed_not_ready : ¬ ed448SeedReady ed448ZeroSeed := by
  rintro ⟨_, h⟩
  exact ed448ZeroSeed_not_initialized h

section SeedSignature

variable {G : Type*} [AddCommGroup G]

/-- Public-key point derived from an Ed448 seed. -/
def ed448PublicKeyFromSeed (I : PointLayer G) (H : SHAKE256Interface)
    (seed : ByteString) : G :=
  ed448PublicKeyFromScalar I (ed448SecretScalarFromSeed H seed)

/-- Encoded Ed448 public key derived from an Ed448 seed. -/
def ed448PublicKeyBytesFromSeed (I : PointLayer G) (H : SHAKE256Interface)
    (seed : ByteString) : ByteString :=
  I.encodePoint (ed448PublicKeyFromSeed I H seed)

/-- Deterministic RFC 8032 Ed448 signature from a seed and a message. -/
def ed448SignatureFromSeed (I : PointLayer G) (H : SHAKE256Interface)
    (seed msg : ByteString) : ByteString :=
  I.encodePoint (ed448SignNonce I (ed448NonceFromSeed H seed msg)) ++
    ed448ScalarEncode (ed448SignScalar I H
      (ed448SecretScalarFromSeed H seed) (ed448NonceFromSeed H seed msg) msg)

/-- Completeness of the deterministic seed signing flow: for a valid seed, the
seed-derived public key and signature verify. -/
theorem ed448VerifyBytes_of_seed_signature (I : PointLayer G) (H : SHAKE256Interface)
    (seed msg : ByteString) (_hseed : ed448SeedValid seed) :
    ed448VerifyBytes I H (ed448PublicKeyBytesFromSeed I H seed) msg
      (ed448SignatureFromSeed I H seed msg) = true := by
  unfold ed448PublicKeyBytesFromSeed ed448SignatureFromSeed ed448PublicKeyFromSeed
  exact ed448VerifyBytes_of_encoded_signature I H
    (ed448SecretScalarFromSeed H seed) (ed448NonceFromSeed H seed msg) msg

theorem ed448PublicKeyBytesFromSeed_length (I : PointLayer G) (H : SHAKE256Interface)
    (seed : ByteString) :
    (ed448PublicKeyBytesFromSeed I H seed).length = ed448PointBytes := by
  unfold ed448PublicKeyBytesFromSeed
  exact I.encodePoint_length _

theorem ed448PublicKeyBytesFromSeed_decode (I : PointLayer G) (H : SHAKE256Interface)
    (seed : ByteString) :
    I.decodePoint (ed448PublicKeyBytesFromSeed I H seed) =
      some (ed448PublicKeyFromSeed I H seed) := by
  unfold ed448PublicKeyBytesFromSeed
  exact I.decodePoint_encode _

theorem ed448SignatureFromSeed_RBytes (I : PointLayer G) (H : SHAKE256Interface)
    (seed msg : ByteString) :
    ed448SignatureRBytes (ed448SignatureFromSeed I H seed msg) =
      I.encodePoint (ed448SignNonce I (ed448NonceFromSeed H seed msg)) := by
  unfold ed448SignatureFromSeed ed448SignatureRBytes
  have hRlen :
      (I.encodePoint (ed448SignNonce I (ed448NonceFromSeed H seed msg))).length =
        ed448PointBytes := I.encodePoint_length _
  rw [← hRlen]
  exact List.take_append_length

theorem ed448SignatureFromSeed_scalar (I : PointLayer G) (H : SHAKE256Interface)
    (seed msg : ByteString) :
    ed448SignatureScalar (ed448SignatureFromSeed I H seed msg) =
      ed448SignScalar I H (ed448SecretScalarFromSeed H seed)
        (ed448NonceFromSeed H seed msg) msg := by
  unfold ed448SignatureFromSeed ed448SignatureScalar ed448SignatureScalarBytes
  have hRlen :
      (I.encodePoint (ed448SignNonce I (ed448NonceFromSeed H seed msg))).length =
        ed448PointBytes := I.encodePoint_length _
  have hdrop :
      (I.encodePoint (ed448SignNonce I (ed448NonceFromSeed H seed msg)) ++
        ed448ScalarEncode (ed448SignScalar I H (ed448SecretScalarFromSeed H seed)
          (ed448NonceFromSeed H seed msg) msg)).drop ed448PointBytes =
      ed448ScalarEncode (ed448SignScalar I H (ed448SecretScalarFromSeed H seed)
        (ed448NonceFromSeed H seed msg) msg) := by
    rw [← hRlen]
    exact List.drop_append_length
  rw [hdrop, ed448ScalarEncode_value]

theorem ed448SignatureFromSeed_scalar_lt (I : PointLayer G) (H : SHAKE256Interface)
    (seed msg : ByteString) :
    ed448SignatureScalar (ed448SignatureFromSeed I H seed msg) < ed448Order := by
  rw [ed448SignatureFromSeed_scalar]
  exact ed448SignScalar_lt I H (ed448SecretScalarFromSeed H seed)
    (ed448NonceFromSeed H seed msg) msg

theorem ed448SignatureFromSeed_length (I : PointLayer G) (H : SHAKE256Interface)
    (seed msg : ByteString) :
    (ed448SignatureFromSeed I H seed msg).length = ed448SignatureBytes := by
  unfold ed448SignatureFromSeed
  have hRlen :
      (I.encodePoint (ed448SignNonce I (ed448NonceFromSeed H seed msg))).length =
        ed448PointBytes := I.encodePoint_length _
  have hslt := ed448SignScalar_lt I H (ed448SecretScalarFromSeed H seed)
    (ed448NonceFromSeed H seed msg) msg
  have hSlen :
      (ed448ScalarEncode (ed448SignScalar I H (ed448SecretScalarFromSeed H seed)
        (ed448NonceFromSeed H seed msg) msg)).length = ed448ScalarBytes :=
    ed448ScalarEncode_length (lt_of_lt_of_le hslt (le_of_lt ed448Order_lt_256_pow_57))
  rw [List.length_append, hRlen, hSlen]
  norm_num [ed448PointBytes, ed448ScalarBytes, ed448SignatureBytes]

theorem ed448SignatureFromSeed_RBytes_decode (I : PointLayer G) (H : SHAKE256Interface)
    (seed msg : ByteString) :
    I.decodePoint (ed448SignatureRBytes (ed448SignatureFromSeed I H seed msg)) =
      some (ed448SignNonce I (ed448NonceFromSeed H seed msg)) := by
  rw [ed448SignatureFromSeed_RBytes]
  exact I.decodePoint_encode _

end SeedSignature

/-- Concrete-SHAKE256 version of the encoded-signature completeness theorem. -/
theorem ed448VerifyBytes_of_encoded_signature_shake256 {G : Type*} [AddCommGroup G]
    (I : PointLayer G) (a r : Nat) (msg : ByteString) :
    ed448VerifyBytes I ed448Shake256
      (I.encodePoint (ed448PublicKeyFromScalar I a)) msg
      (I.encodePoint (ed448SignNonce I r) ++
        ed448ScalarEncode (ed448SignScalar I ed448Shake256 a r msg)) = true :=
  ed448VerifyBytes_of_encoded_signature I ed448Shake256 a r msg

/-- Fully concrete encoded-signature completeness with `ed448PointLayer` and
`ed448Shake256`. -/
theorem ed448Concrete_verifyBytes_of_encoded_signature_shake256
    (a r : Nat) (msg : ByteString) :
    ed448VerifyBytes ed448PointLayer ed448Shake256
      (ed448PointLayer.encodePoint (ed448PublicKeyFromScalar ed448PointLayer a)) msg
      (ed448PointLayer.encodePoint (ed448SignNonce ed448PointLayer r) ++
        ed448ScalarEncode (ed448SignScalar ed448PointLayer ed448Shake256 a r msg)) = true :=
  ed448VerifyBytes_of_encoded_signature ed448PointLayer ed448Shake256 a r msg

/-- Concrete end-to-end seed-signing completeness with `ed448PointLayer` and
`ed448Shake256`. -/
theorem ed448VerifyBytes_of_seed_signature_shake256 (seed msg : ByteString)
    (hseed : ed448SeedValid seed) :
    ed448VerifyBytes ed448PointLayer ed448Shake256
      (ed448PublicKeyBytesFromSeed ed448PointLayer ed448Shake256 seed) msg
      (ed448SignatureFromSeed ed448PointLayer ed448Shake256 seed msg) = true :=
  ed448VerifyBytes_of_seed_signature ed448PointLayer ed448Shake256 seed msg hseed



/-! ## Canonical decoding specification

The concrete `PointLayer` decoder is the computational square-root decoder
defined above.  The theorems below expose its acceptance/rejection behavior:
`ed448PointLayer.decodePoint bs` returns a point exactly when `bs` is the
canonical encoding of that point, and returns `none` for every other byte
string.  The earlier decoder section also proves the individual length,
sign-bit, y-range, denominator, non-square and zero-sign guard rejections
directly. -/

/-- A byte string is the canonical encoding of some curve point. -/
def ed448CanonicalPointEncoding (bs : ByteString) : Prop :=
  ∃ P : Ed448CurvePoint, ed448PointEncode P = bs

/-- A canonical point encoding has 57 bytes. -/
theorem ed448CanonicalPointEncoding_length {bs : ByteString}
    (h : ed448CanonicalPointEncoding bs) : bs.length = ed448PointBytes := by
  obtain ⟨P, rfl⟩ := h
  exact ed448PointEncode_length P

/-- The concrete decoder returns `some P` exactly for the canonical encoding of
`P`; every other byte string is rejected. -/
theorem ed448PointLayer_decodePoint_eq_some_iff (bs : ByteString)
    (P : Ed448CurvePoint) :
    ed448PointLayer.decodePoint bs = some P ↔ ed448PointEncode P = bs := by
  constructor
  · intro h
    have h' : ed448PointDecode bs = some P := by
      simpa [ed448PointLayer] using h
    exact ed448PointDecode_sound h'
  · intro h
    have hdec := ed448DecodePoint_encode P
    have h' : ed448PointDecode bs = some P := by
      rwa [h] at hdec
    simpa [ed448PointLayer] using h'

/-- The concrete decoder rejects exactly the byte strings that are not the
canonical encoding of any curve point. -/
theorem ed448PointLayer_decodePoint_eq_none_iff (bs : ByteString) :
    ed448PointLayer.decodePoint bs = none ↔ ¬ ed448CanonicalPointEncoding bs := by
  constructor
  · intro hnone hex
    obtain ⟨P, hP⟩ := hex
    have hsome : ed448PointLayer.decodePoint bs = some P :=
      (ed448PointLayer_decodePoint_eq_some_iff bs P).mpr hP
    rw [hnone] at hsome
    cases hsome
  · intro h
    cases hdec : ed448PointLayer.decodePoint bs with
    | none => rfl
    | some P =>
        exact (h ⟨P, (ed448PointLayer_decodePoint_eq_some_iff bs P).mp hdec⟩).elim

/-- The computational decoder rejects exactly the byte strings that are not the
canonical encoding of any curve point. -/
theorem ed448PointDecode_eq_none_iff (bs : ByteString) :
    ed448PointDecode bs = none ↔ ¬ ed448CanonicalPointEncoding bs := by
  constructor
  · intro hnone hex
    obtain ⟨P, hP⟩ := hex
    have hsome : ed448PointDecode bs = some P :=
      (ed448PointDecode_eq_some_iff bs P).mpr hP
    rw [hnone] at hsome
    cases hsome
  · intro h
    cases hdec : ed448PointDecode bs with
    | none => rfl
    | some P =>
        exact (h ⟨P, (ed448PointDecode_eq_some_iff bs P).mp hdec⟩).elim

/-- Wrong-length public-key encodings are rejected. -/
theorem ed448PointLayer_decodePoint_eq_none_of_length (bs : ByteString)
    (h : bs.length ≠ ed448PointBytes) :
    ed448PointLayer.decodePoint bs = none := by
  rw [ed448PointLayer_decodePoint_eq_none_iff]
  rintro ⟨P, hP⟩
  apply h
  rw [← hP, ed448PointEncode_length]


/-! ## C++ API boundary

The C++ class `NeForce::Crypto::ed448` exposes `generate_private`,
`public_from_private`, `sign` and `verify`.  The deterministic parts are
modelled below with the concrete `ed448PointLayer` and `ed448Shake256`.
`generate_private` is modelled as drawing the first 57 bytes from an explicit
randomness byte string; the distribution and unpredictability of that source
are outside the deterministic model.  `public_from_private` and `sign` return
`Option` because the C++ implementation throws a `value_exception` on an
all-zero seed with otherwise fixed 57-byte storage; `none` models that
exception (and the byte-string boundary's fixed-size check). -/

/-- Deterministic model of `ed448::generate_private`: draw 57 seed bytes from
an explicit entropy byte string.  The quality of the entropy source is not
modelled. -/
def ed448GeneratePrivate (randomness : ByteString) : ByteString :=
  randomness.take ed448ScalarBytes

theorem ed448GeneratePrivate_length {randomness : ByteString}
    (h : ed448ScalarBytes ≤ randomness.length) :
    (ed448GeneratePrivate randomness).length = ed448ScalarBytes := by
  unfold ed448GeneratePrivate
  rw [List.length_take, Nat.min_eq_left h]

theorem ed448GeneratePrivate_seedValid {randomness : ByteString}
    (h : ed448ScalarBytes ≤ randomness.length) :
    ed448SeedValid (ed448GeneratePrivate randomness) := by
  unfold ed448SeedValid
  exact ed448GeneratePrivate_length h

/-- Concrete `ed448::public_from_private` boundary.  `none` models the C++
`value_exception` when the seed is uninitialized (all zero); the length check
models the fixed 57-byte array type at the byte-string boundary. -/
def ed448PublicFromPrivate (seed : ByteString) : Option ByteString :=
  if _hcheck : ed448SeedCheck seed = true then
    some (ed448PublicKeyBytesFromSeed ed448PointLayer ed448Shake256 seed)
  else none

theorem ed448PublicFromPrivate_eq_some {seed : ByteString} (h : ed448SeedReady seed) :
    ed448PublicFromPrivate seed =
      some (ed448PublicKeyBytesFromSeed ed448PointLayer ed448Shake256 seed) := by
  have hcheck : ed448SeedCheck seed = true := (ed448SeedCheck_eq_true_iff seed).mpr h
  simp [ed448PublicFromPrivate, hcheck]

theorem ed448PublicFromPrivate_eq_none {seed : ByteString} (h : ¬ ed448SeedReady seed) :
    ed448PublicFromPrivate seed = none := by
  have hcheck : ¬ ed448SeedCheck seed = true := by
    intro hc
    exact h ((ed448SeedCheck_eq_true_iff seed).mp hc)
  simp [ed448PublicFromPrivate, hcheck]

theorem ed448PublicFromPrivate_zeroSeed : ed448PublicFromPrivate ed448ZeroSeed = none :=
  ed448PublicFromPrivate_eq_none ed448ZeroSeed_not_ready

theorem ed448PublicFromPrivate_eq_none_of_length {seed : ByteString}
    (h : seed.length ≠ ed448ScalarBytes) : ed448PublicFromPrivate seed = none := by
  apply ed448PublicFromPrivate_eq_none
  rintro ⟨hvalid, _⟩
  exact h hvalid

theorem ed448PublicFromPrivate_seedReady {seed : ByteString} {publicKey : ByteString}
    (h : ed448PublicFromPrivate seed = some publicKey) : ed448SeedReady seed := by
  unfold ed448PublicFromPrivate at h
  by_cases hcheck : ed448SeedCheck seed = true
  · rw [dite_eq_left hcheck] at h
    exact (ed448SeedCheck_eq_true_iff seed).mp hcheck
  · rw [dite_eq_right hcheck] at h
    cases h

theorem ed448PublicFromPrivate_publicKeyFromSeed {seed : ByteString} {publicKey : ByteString}
    (h : ed448PublicFromPrivate seed = some publicKey) :
    publicKey = ed448PublicKeyBytesFromSeed ed448PointLayer ed448Shake256 seed := by
  unfold ed448PublicFromPrivate at h
  by_cases hcheck : ed448SeedCheck seed = true
  · rw [dite_eq_left hcheck] at h
    have hpk : ed448PublicKeyBytesFromSeed ed448PointLayer ed448Shake256 seed = publicKey :=
      Option.some.inj h
    exact hpk.symm
  · rw [dite_eq_right hcheck] at h
    cases h

theorem ed448PublicFromPrivate_length {seed publicKey : ByteString}
    (h : ed448PublicFromPrivate seed = some publicKey) :
    publicKey.length = ed448PointBytes := by
  unfold ed448PublicFromPrivate at h
  by_cases hcheck : ed448SeedCheck seed = true
  · rw [dite_eq_left hcheck] at h
    have hpk : ed448PublicKeyBytesFromSeed ed448PointLayer ed448Shake256 seed = publicKey :=
      Option.some.inj h
    rw [← hpk]
    exact ed448PublicKeyBytesFromSeed_length ed448PointLayer ed448Shake256 seed
  · rw [dite_eq_right hcheck] at h
    cases h

theorem ed448PublicFromPrivate_decode {seed publicKey : ByteString}
    (h : ed448PublicFromPrivate seed = some publicKey) :
    ed448PointDecode publicKey =
      some (ed448PublicKeyFromSeed ed448PointLayer ed448Shake256 seed) := by
  have hpk := ed448PublicFromPrivate_publicKeyFromSeed h
  rw [hpk]
  simpa [ed448PointLayer] using
    ed448PublicKeyBytesFromSeed_decode ed448PointLayer ed448Shake256 seed

/-- Concrete `ed448::sign` boundary.  `none` models the C++ `value_exception`
on an uninitialized (all-zero) seed. -/
def ed448Sign (seed message : ByteString) : Option ByteString :=
  if _hcheck : ed448SeedCheck seed = true then
    some (ed448SignatureFromSeed ed448PointLayer ed448Shake256 seed message)
  else none

theorem ed448Sign_eq_some {seed message : ByteString} (h : ed448SeedReady seed) :
    ed448Sign seed message =
      some (ed448SignatureFromSeed ed448PointLayer ed448Shake256 seed message) := by
  have hcheck : ed448SeedCheck seed = true := (ed448SeedCheck_eq_true_iff seed).mpr h
  simp [ed448Sign, hcheck]

theorem ed448Sign_eq_none {seed message : ByteString} (h : ¬ ed448SeedReady seed) :
    ed448Sign seed message = none := by
  have hcheck : ¬ ed448SeedCheck seed = true := by
    intro hc
    exact h ((ed448SeedCheck_eq_true_iff seed).mp hc)
  simp [ed448Sign, hcheck]

theorem ed448Sign_zeroSeed (message : ByteString) : ed448Sign ed448ZeroSeed message = none :=
  ed448Sign_eq_none ed448ZeroSeed_not_ready

theorem ed448Sign_seedReady {seed message : ByteString} {signature : ByteString}
    (h : ed448Sign seed message = some signature) : ed448SeedReady seed := by
  unfold ed448Sign at h
  by_cases hcheck : ed448SeedCheck seed = true
  · rw [dite_eq_left hcheck] at h
    exact (ed448SeedCheck_eq_true_iff seed).mp hcheck
  · rw [dite_eq_right hcheck] at h
    cases h

theorem ed448Sign_eq_some_signatureFromSeed {seed message signature : ByteString}
    (h : ed448Sign seed message = some signature) :
    signature = ed448SignatureFromSeed ed448PointLayer ed448Shake256 seed message := by
  unfold ed448Sign at h
  by_cases hcheck : ed448SeedCheck seed = true
  · rw [dite_eq_left hcheck] at h
    have hsig : ed448SignatureFromSeed ed448PointLayer ed448Shake256 seed message = signature :=
      Option.some.inj h
    exact hsig.symm
  · rw [dite_eq_right hcheck] at h
    cases h

theorem ed448Sign_length {seed message signature : ByteString}
    (h : ed448Sign seed message = some signature) :
    signature.length = ed448SignatureBytes := by
  unfold ed448Sign at h
  by_cases hcheck : ed448SeedCheck seed = true
  · rw [dite_eq_left hcheck] at h
    have hsig : ed448SignatureFromSeed ed448PointLayer ed448Shake256 seed message = signature :=
      Option.some.inj h
    rw [← hsig]
    exact ed448SignatureFromSeed_length ed448PointLayer ed448Shake256 seed message
  · rw [dite_eq_right hcheck] at h
    cases h

theorem ed448Sign_RBytes_decode {seed message signature : ByteString}
    (h : ed448Sign seed message = some signature) :
    ed448PointDecode (ed448SignatureRBytes signature) =
      some (ed448SignNonce ed448PointLayer
        (ed448NonceFromSeed ed448Shake256 seed message)) := by
  have hsig := ed448Sign_eq_some_signatureFromSeed h
  rw [hsig]
  simpa [ed448PointLayer] using
    ed448SignatureFromSeed_RBytes_decode ed448PointLayer ed448Shake256 seed message

theorem ed448Sign_scalar_lt {seed message signature : ByteString}
    (h : ed448Sign seed message = some signature) :
    ed448SignatureScalar signature < ed448Order := by
  have hsig := ed448Sign_eq_some_signatureFromSeed h
  rw [hsig]
  exact ed448SignatureFromSeed_scalar_lt ed448PointLayer ed448Shake256 seed message

/-- Concrete `ed448::verify` boundary using the computational decoder,
canonical point encoding and concrete SHAKE256. -/
def ed448Verify (publicKey message signature : ByteString) : Bool :=
  ed448VerifyBytes ed448PointLayer ed448Shake256 publicKey message signature

theorem ed448Verify_eq_true_iff (publicKey message signature : ByteString) :
    ed448Verify publicKey message signature = true ↔
      ed448VerifyEncoded ed448PointLayer ed448Shake256 publicKey message signature :=
  ed448VerifyBytes_eq_true_iff ed448PointLayer ed448Shake256 publicKey message signature

theorem ed448Verify_of_seed_signature {seed message : ByteString}
    (hseed : ed448SeedReady seed) :
    ed448Verify
      (ed448PublicKeyBytesFromSeed ed448PointLayer ed448Shake256 seed)
      message
      (ed448SignatureFromSeed ed448PointLayer ed448Shake256 seed message) = true :=
  ed448VerifyBytes_of_seed_signature_shake256 seed message hseed.1

theorem ed448Verify_false_of_signature_length (publicKey message signature : ByteString)
    (h : signature.length ≠ ed448SignatureBytes) :
    ed448Verify publicKey message signature = false :=
  ed448VerifyBytes_false_of_length ed448PointLayer ed448Shake256 publicKey message signature h

theorem ed448Verify_false_of_signature_scalar_ge (publicKey message signature : ByteString)
    (hlen : signature.length = ed448SignatureBytes)
    (hge : ed448Order ≤ ed448SignatureScalar signature) :
    ed448Verify publicKey message signature = false :=
  ed448VerifyBytes_false_of_scalar_ge ed448PointLayer ed448Shake256
    publicKey message signature hlen hge

theorem ed448Verify_false_of_publicKey_length (publicKey message signature : ByteString)
    (h : publicKey.length ≠ ed448PointBytes) :
    ed448Verify publicKey message signature = false := by
  by_cases hsig : signature.length = ed448SignatureBytes
  · have hnone : ed448PointLayer.decodePoint publicKey = none :=
      ed448PointLayer_decodePoint_eq_none_of_length publicKey h
    exact ed448VerifyBytes_false_of_decode_none ed448PointLayer ed448Shake256
      publicKey message signature hsig hnone
  · exact ed448VerifyBytes_false_of_length ed448PointLayer ed448Shake256
      publicKey message signature hsig

theorem ed448Verify_false_of_publicKey_not_canonical (publicKey message signature : ByteString)
    (hsig : signature.length = ed448SignatureBytes)
    (h : ¬ ed448CanonicalPointEncoding publicKey) :
    ed448Verify publicKey message signature = false := by
  have hnone : ed448PointLayer.decodePoint publicKey = none :=
    (ed448PointLayer_decodePoint_eq_none_iff publicKey).mpr h
  exact ed448VerifyBytes_false_of_decode_none ed448PointLayer ed448Shake256
    publicKey message signature hsig hnone

/-- If both `public_from_private` and `sign` succeeded, their result is the
canonical public key/signature pair and the API verifier accepts it. -/
theorem ed448Verify_publicFromPrivate_sign {seed message publicKey signature : ByteString}
    (hpk : ed448PublicFromPrivate seed = some publicKey)
    (hsig : ed448Sign seed message = some signature) :
    ed448Verify publicKey message signature = true := by
  have hready := ed448PublicFromPrivate_seedReady hpk
  rw [ed448PublicFromPrivate_publicKeyFromSeed hpk,
    ed448Sign_eq_some_signatureFromSeed hsig]
  exact ed448Verify_of_seed_signature hready

end NexusForce.Crypto.Ed448
