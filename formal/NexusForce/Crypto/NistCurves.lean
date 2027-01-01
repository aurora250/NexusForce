import Mathlib.Algebra.Field.ZMod
import Mathlib.AlgebraicGeometry.EllipticCurve.Affine.Point
import Mathlib.FieldTheory.Finite.Basic
import Mathlib.Tactic.Primality

/-!
# NIST prime curves P-256, P-384 and P-521: model layer

This module starts the M2 model layer for the three NIST prime-order short
Weierstrass curves used by `src/core/crypto/ecc.cpp`:
`secp256r1` (P-256), `secp384r1` (P-384) and `secp521r1` (P-521).

## Model

* `NistCurve.Params` records the public curve data: field prime `p`, curve
  coefficient `a = p - 3`, coefficient `b`, order `n`, generator `(gx, gy)`,
  cofactor and the field/order bit widths used by the hash-to-scalar step.
  `NistCurve.p256`, `p384` and `p521` are concrete data copied from the
  standard parameters (see also `ecc.cpp`).
* `NistCurve.shortWeierstrass p b` is the Mathlib `WeierstrassCurve (ZMod p)`
  with equation `Y² = X³ - 3X + b`.  `NistCurve.Point b` is Mathlib's affine
  point type: a nonsingular affine point or the point at infinity.  The group
  law and natural-number scalar multiplication are Mathlib's `AddCommGroup`
  instance on `WeierstrassCurve.Affine.Point`; this module specialises and
  re-exports the basic laws (unit, inverse, scalar recursion).
* `NistCurve.ECDH` specifies the ECDH shared point and x-coordinate.
* `NistCurve.ECDSA` specifies signing from a caller-supplied digest and nonce
  and verification of a caller-supplied digest and signature.

## Proved parameter facts

All numerical components of `Params.Good` are proved in this module for P-256,
P-384 and P-521:

* The field primes and the subgroup orders of all three curves are proved prime by
  kernel-checked Lucas certificates (`p256_p_prime`, `p256_n_prime`,
  `p384_p_prime`, `p384_n_prime`, `p521_p_prime`, `p521_n_prime`).  For P-521 the
  certificate uses the complete prime factorization
  `n - 1 = 2 ^ 3 * 7 * 11 * 1283 * 1458105463 * 1647781915921980690468599 *
  3615194794881930010216942559103847593050265703173292383701371712350878926821661243755933835426896058418509759880171943`,
  where the last two factors are a 25-digit and a 118-digit prime.  The witness list
  `nistLucasWitnesses` records a primitive root and the distinct prime factors of
  `q - 1` for each prime `q`, including the recursive witnesses for those factors;
  Mathlib's `primality` tactic builds the proof term and the Lean kernel checks it.
  No compiled evaluation (`native_decide`) is used.
* The cofactor is one (`p256_cofactor_one`, ...), the short Weierstrass discriminant
  is nonzero (`shortWeierstrass_discriminant`, `p256_discriminant_ne_zero`, ...), and
  the standard generators satisfy the curve equation and are nonsingular
  (`p256_onCurve`, `p256_generator_nonsingular`, ...).
* The recorded `fieldBits` and `orderBits` are the bit lengths (`Nat.size`) of the
  field prime and the subgroup order for all three curves (`p256_fieldBits_eq`,
  `p256_orderBits_eq`, ...).
* The generators of P-256, P-384 and P-521 have additive order exactly `n`
  (`p256_generator_order`, `p384_generator_order`, `p521_generator_order`).  This is
  proved by a kernel-checked binary scalar-multiplication chain: the chain data are
  the binary digits of `n - 1`, and a soundness lemma relates the chain to `nsmul`.
  Field inverses in the chain are computed as `a ^ (p - 2)` (Fermat's little
  theorem), which the kernel reduces; no `native_decide` is used.
* Consequently `p256_good : p256.Good`, `p384_good : p384.Good` and
  `p521_good : p521.Good` hold unconditionally, and the parameter-level ECDH/ECDSA
  corollaries (`p256_sign_verify`, `p521_sign_verify`,
  `p256_ecdh_sharedX_agree`, ...) follow without numerical assumptions.

## API boundary specifications and excluded checks

The parameter-level ECDH/ECDSA theorems are unconditional at the model level, while
the following boundary checks remain explicit:

* Digest: `digest` is a caller-supplied `List UInt8`.  `digestInteger` is the
  FIPS 186-4 truncation of the leftmost `orderBits` bits; `digestInteger_lt`
  records that the result is below `2 ^ bits`, and `digestScalar_val` gives its
  canonical `ZMod n` value.  No hash function (SHA-256/SHA-384/SHA-512) is modelled.
* Signing: `ValidScalar n d` and `ValidScalar n k` model the `[1, n)` private-key
  and nonce range checks, matching the public C++ API boundary.  The
  `sign_eq_none_of_not_valid` theorem rejects out-of-range inputs; `signAt_eq_none_iff`
  and `sign_eq_none_iff` characterize exactly when signing returns `none` (zero
  `r`/`s`, an infinite `k • G`, or an invalid range).  Nonces are caller-supplied:
  RFC 6979 deterministic generation, entropy and nonce-reuse protection are not
  modelled.
* Verification: `verify_eq_false_of_not_valid` rejects out-of-range signature
  components; `verify_eq_true_iff` characterizes acceptance through the
  verification point `verifyPoint`; `verify_eq_false_of_verifyPoint_xCoord_none`
  rejects an infinite verification point.
* ECDH: `sharedX_eq_none_iff` identifies the `none` result with the point at
  infinity; `sharedX_infty` and `sharedX_zero` record the degenerate inputs;
  `sharedX_ne_none_of_order` says that a valid scalar times a point of order `n`
  stays finite.  Private-scalar range checks, peer-point subgroup/order checks and
  curve-mismatch handling are not modelled.
* Excluded from this module: SEC1 point encoding/decoding (including the C++
  validity flag and rejection of invalid prefixes or coordinates), byte
  serialization of keys/scalars/shared secrets, ECDH exception/return codes,
  RFC 6979/RNG, hash functions, side channels and C++ refinement.  The model's
  `Point` type contains only nonsingular affine points plus infinity; no
  independent order or subgroup check is performed on a peer point.

This is an L1 model.  It is not a refinement of the C++ implementation, does
not prove constant-time behaviour, and makes no production or cryptographic
security claim.  Byte serialisation of keys and the ECDH shared secret, the
ECDH curve-mismatch/validity exceptions, and SEC1 point parsing are separate
`bigint`/`ecc` API boundaries and are not modelled here.
-/

noncomputable section

set_option linter.style.haveILetI false
set_option maxRecDepth 100000

namespace NexusForce.Crypto
namespace NistCurve

/-! ## Public curve parameters -/

/-- Public parameter record of an NIST prime-order short Weierstrass curve.

For the three NIST curves `a = p - 3`, the field is `ZMod p`, the curve order
is `n` and the cofactor is `1`.  `orderBits` is the number of digest bits used
when truncating a caller-supplied digest to an integer (FIPS 186-4 ECDSA). -/
structure Params where
  /-- Standard curve name, for diagnostics and documentation. -/
  name : String
  /-- Bit width of the field prime. -/
  fieldBits : Nat
  /-- Bit width of the subgroup order (`n` has exactly this many bits). -/
  orderBits : Nat
  /-- Field prime. -/
  p : Nat
  /-- Curve coefficient `a` (`a = p - 3` for the three NIST curves). -/
  a : Nat
  /-- Curve coefficient `b`. -/
  b : Nat
  /-- Order of the generator subgroup (prime for the three NIST curves). -/
  n : Nat
  /-- Affine `x` coordinate of the generator. -/
  gx : Nat
  /-- Affine `y` coordinate of the generator. -/
  gy : Nat
  /-- Cofactor of the generator subgroup. -/
  cofactor : Nat
  deriving Repr

/-- NIST P-256 (`secp256r1`) public parameters. -/
def p256 : Params :=
  { name := "P-256", fieldBits := 256, orderBits := 256,
    p := 0xFFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF,
    a := 0xFFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFC,
    b := 0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B,
    n := 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551,
    gx := 0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296,
    gy := 0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5,
    cofactor := 1 }

/-- NIST P-384 (`secp384r1`) public parameters. -/
def p384 : Params :=
  { name := "P-384", fieldBits := 384, orderBits := 384,
    p := 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFFFF0000000000000000FFFFFFFF,
    a := 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEFFFFFFFF0000000000000000FFFFFFFC,
    b := 0xB3312FA7E23EE7E4988E056BE3F82D19181D9C6EFE8141120314088F5013875AC656398D8A2ED19D2A85C8EDD3EC2AEF,
    n := 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFC7634D81F4372DDF581A0DB248B0A77AECEC196ACCC52973,
    gx := 0xAA87CA22BE8B05378EB1C71EF320AD746E1D3B628BA79B9859F741E082542A385502F25DBF55296C3A545E3872760AB7,
    gy := 0x3617DE4A96262C6F5D9E98BF9292DC29F8F41DBD289A147CE9DA3113B5F0B8C00A60B1CE1D7E819D7A431D7C90EA0E5F,
    cofactor := 1 }

/-- NIST P-521 (`secp521r1`) public parameters. -/
def p521 : Params :=
  { name := "P-521", fieldBits := 521, orderBits := 521,
    p := 0x1FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF,
    a := 0x1FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFC,
    b := 0x0051953EB9618E1C9A1F929A21A0B68540EEA2DA725B99B315F3B8B489918EF109E156193951EC7E937B1652C0BD3BB1BF073573DF883D2C34F1EF451FD46B503F00,
    n := 0x01FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFA51868783BF2F966B7FCC0148F709A5D03BB5C9B8899C47AEBB6FB71E91386409,
    gx := 0x00C6858E06B70404E9CD9E3ECB662395B4429C648139053FB521F828AF606B4D3DBAA14B5E77EFE75928FE1DC127A2FFA8DE3348B3C1856A429BF97E7E31C2E5BD66,
    gy := 0x011839296A789A3BC0045C8A5FB42C7D1BD998F54449579B446817AFBD17273E662C97EE72995EF42640C550B9013FAD0761353C7086A272C24088BE94769FD16650,
    cofactor := 1 }

/-- The three NIST curves covered by this module, in the order used by the
C++ `ec_curve` enum (`secp256r1`, `secp384r1`, `secp521r1`). -/
def all : List Params := [p256, p384, p521]

theorem p256_name : p256.name = "P-256" := rfl

theorem p384_name : p384.name = "P-384" := rfl

theorem p521_name : p521.name = "P-521" := rfl

theorem all_length : all.length = 3 := rfl

/-! ## Primality of the standard parameters

The field primes and the orders of all three curves are proved prime by
kernel-checked Lucas certificates.  The witness list `nistLucasWitnesses` records a
primitive root and the distinct prime factors of `q - 1` for each prime `q`,
including the recursive witnesses for the P-521 order factorization; Mathlib's
`primality` tactic builds the proof term and the Lean kernel checks it.  No compiled
evaluation (`native_decide`) is used.
-/

private meta def nistLucasWitnesses : List Mathlib.Tactic.Primality.Witness :=
  [
    .lucas { root := 6, primeFactors := [2, 3, 5, 17, 257, 641, 1531, 65537, 490463, 6700417, 835945042244614951780389953367877943453916927241] },
    .lucas { root := 2, primeFactors := [2, 3, 5, 17] },
    .lucas { root := 3, primeFactors := [2] },
    .lucas { root := 14, primeFactors := [2, 7, 53, 661] },
    .lucas { root := 5, primeFactors := [2, 3, 17449] },
    .lucas { root := 14, primeFactors := [2, 3, 727] },
    .lucas { root := 11, primeFactors := [2, 3, 5, 774023187263532362759620327192479577272145303] },
    .lucas { root := 3, primeFactors := [2, 3, 2411, 34282281433, 11290956913871, 46076956964474543] },
    .lucas { root := 6, primeFactors := [2, 5, 241] },
    .lucas { root := 17, primeFactors := [2, 3, 7, 204061199] },
    .lucas { root := 11, primeFactors := [2, 11, 23, 107, 3769] },
    .lucas { root := 7, primeFactors := [2, 3, 157] },
    .lucas { root := 13, primeFactors := [2, 5, 17, 66417393611] },
    .lucas { root := 6, primeFactors := [2, 5, 53, 173, 197, 3677] },
    .lucas { root := 2, primeFactors := [2, 919] },
    .lucas { root := 5, primeFactors := [2, 23, 18169, 78283, 704251] },
    .lucas { root := 11, primeFactors := [2, 3, 757] },
    .lucas { root := 3, primeFactors := [2, 3, 4349] },
    .lucas { root := 2, primeFactors := [2, 1087] },
    .lucas { root := 3, primeFactors := [2, 3, 181] },
    .lucas { root := 2, primeFactors := [2, 3, 5, 313] },
    .lucas { root := 7, primeFactors := [2, 3, 71, 131, 373, 3407, 17449, 38189, 187019741, 622491383, 1002328039319, 2624747550333869278416773953] },
    .lucas { root := 5, primeFactors := [2, 13, 131] },
    .lucas { root := 2, primeFactors := [2, 9547] },
    .lucas { root := 2, primeFactors := [2, 3, 37, 43] },
    .lucas { root := 2, primeFactors := [2, 5, 9350987] },
    .lucas { root := 2, primeFactors := [2, 17, 229, 1201] },
    .lucas { root := 11, primeFactors := [2, 3, 5] },
    .lucas { root := 5, primeFactors := [2, 311245691] },
    .lucas { root := 2, primeFactors := [2, 5, 7, 17, 29, 311] },
    .lucas { root := 19, primeFactors := [2, 126241, 3969899] },
    .lucas { root := 7, primeFactors := [2, 3, 5, 263] },
    .lucas { root := 2, primeFactors := [2, 19, 104471] },
    .lucas { root := 11, primeFactors := [2, 5, 31, 337] },
    .lucas { root := 7, primeFactors := [2, 3, 1297, 16879, 208150935158385979] },
    .lucas { root := 10, primeFactors := [2, 3] },
    .lucas { root := 3, primeFactors := [2, 3, 29, 97] },
    .lucas { root := 2, primeFactors := [2, 3, 11, 43, 127, 3023, 191039911] },
    .lucas { root := 5, primeFactors := [2, 1511] },
    .lucas { root := 11, primeFactors := [2, 5, 151] },
    .lucas { root := 3, primeFactors := [2, 3, 5, 41, 155317] },
    .lucas { root := 5, primeFactors := [2, 3, 7, 43] },
    .lucas { root := 19, primeFactors := [2, 19, 67, 807145746439, 19173790298027098165721053155794528970226934547887232785722672956982046098136719667167519737147526097] },
    .lucas { root := 3, primeFactors := [2, 3, 47, 2862218959] },
    .lucas { root := 3, primeFactors := [2, 3, 157, 1373, 2213] },
    .lucas { root := 2, primeFactors := [2, 7] },
    .lucas { root := 2, primeFactors := [2, 7, 79] },
    .lucas { root := 3, primeFactors := [2, 11, 8389, 38557, 312289, 1357291859799823621, 529709925838459440593, 12397338596863679689524759770405177749801411] },
    .lucas { root := 6, primeFactors := [2, 3, 233] },
    .lucas { root := 2, primeFactors := [2, 3, 7, 17] },
    .lucas { root := 14, primeFactors := [2, 3, 3253] },
    .lucas { root := 2, primeFactors := [2, 3, 271] },
    .lucas { root := 2, primeFactors := [2, 3, 5, 67, 6317, 53448597593] },
    .lucas { root := 2, primeFactors := [2, 1579] },
    .lucas { root := 3, primeFactors := [2, 3, 263] },
    .lucas { root := 3, primeFactors := [2, 13, 513928823] },
    .lucas { root := 5, primeFactors := [2, 11, 59, 599, 661] },
    .lucas { root := 3, primeFactors := [2, 7, 181, 105957871, 246608641] },
    .lucas { root := 3, primeFactors := [2, 3, 5, 19, 211, 881] },
    .lucas { root := 19, primeFactors := [2, 3, 5, 21407] },
    .lucas { root := 5, primeFactors := [2, 7, 11, 139] },
    .lucas { root := 2, primeFactors := [2, 3, 5, 413244619895455989650825325680172591660047] },
    .lucas { root := 5, primeFactors := [2, 17, 97, 6051631, 20705423504133292078628634597817] },
    .lucas { root := 6, primeFactors := [2, 3, 5, 13, 59, 263] },
    .lucas { root := 5, primeFactors := [2, 3, 862725979338887169942859774909] },
    .lucas { root := 2, primeFactors := [2, 3, 23964610537191310276190549303] },
    .lucas { root := 5, primeFactors := [2, 336757, 35581458644053887931343] },
    .lucas { root := 2, primeFactors := [2, 3, 7, 19, 211] },
    .lucas { root := 5, primeFactors := [2, 17, 41, 568151, 44925942675193] },
    .lucas { root := 17, primeFactors := [2, 5, 11, 1033] },
    .lucas { root := 5, primeFactors := [2, 3, 43] },
    .lucas { root := 5, primeFactors := [2, 3, 3517, 532247449] },
    .lucas { root := 2, primeFactors := [2, 3, 293] },
    .lucas { root := 7, primeFactors := [2, 3, 61, 363557] },
    .lucas { root := 2, primeFactors := [2, 97, 937] },
    .lucas { root := 2, primeFactors := [2, 3, 7, 13, 1124679999981664229965379347, 3055465788140352002733946906144561090641249606160407884365391979704929268480326390471] },
    .lucas { root := 2, primeFactors := [2, 3, 1553, 120699720968197491947347] },
    .lucas { root := 3, primeFactors := [2, 97] },
    .lucas { root := 3, primeFactors := [2, 3, 13, 34429, 154950581, 290064143] },
    .lucas { root := 2, primeFactors := [2, 3, 19, 151] },
    .lucas { root := 2, primeFactors := [2, 5, 17, 455737] },
    .lucas { root := 11, primeFactors := [2, 3, 17, 1117] },
    .lucas { root := 2, primeFactors := [2, 3, 31] },
    .lucas { root := 5, primeFactors := [2, 79, 491, 3739] },
    .lucas { root := 7, primeFactors := [2, 3, 7, 89] },
    .lucas { root := 12, primeFactors := [2, 3, 5, 151, 347, 1276987, 1436833069313, 1059392654943455286185473617842338478315215895509773412096307] },
    .lucas { root := 2, primeFactors := [2, 3, 29, 41, 179] },
    .lucas { root := 3, primeFactors := [2, 16979, 330563] },
    .lucas { root := 2, primeFactors := [2, 13, 653] },
    .lucas { root := 2, primeFactors := [2, 19, 8699] },
    .lucas { root := 2, primeFactors := [2, 4349] },
    .lucas { root := 2, primeFactors := [2, 251, 248431, 8463023, 55942463741690639, 17942392077136950785977011829] },
    .lucas { root := 3, primeFactors := [2, 3, 5, 7, 13] },
    .lucas { root := 5, primeFactors := [2, 113, 37447] },
    .lucas { root := 3, primeFactors := [2, 3, 79] },
    .lucas { root := 7, primeFactors := [2, 7, 107, 37344768852931] },
    .lucas { root := 3, primeFactors := [2, 3, 5, 7, 11, 149, 9863677] },
    .lucas { root := 5, primeFactors := [2, 3, 311, 881] },
    .lucas { root := 6, primeFactors := [2, 3, 1495199339761412565498084319] },
    .lucas { root := 6, primeFactors := [2, 3, 64901, 426632512014427833817] },
    .lucas { root := 2, primeFactors := [2, 5, 11, 59] },
    .lucas { root := 11, primeFactors := [2, 3, 13, 89, 659, 23314383343543] },
    .lucas { root := 3, primeFactors := [2, 3, 17, 228572385721] },
    .lucas { root := 23, primeFactors := [2, 3, 5, 7, 272109983] },
    .lucas { root := 5, primeFactors := [2, 19, 73, 233, 421] },
    .lucas { root := 3, primeFactors := [2, 3, 5, 11, 17, 31, 41, 53, 131, 157, 521, 1613, 2731, 8191, 42641, 51481, 61681, 409891, 858001, 5746001, 7623851, 34110701, 308761441, 2400573761, 65427463921, 108140989558681, 145295143558111, 173308343918874810521923841] },
    .lucas { root := 3, primeFactors := [2, 13, 31] },
    .lucas { root := 3, primeFactors := [2, 3, 5, 7, 13] },
    .lucas { root := 17, primeFactors := [2, 3, 5, 7, 13] },
    .lucas { root := 3, primeFactors := [2, 5, 13, 41] },
    .lucas { root := 17, primeFactors := [2, 3, 5, 11, 13] },
    .lucas { root := 29, primeFactors := [2, 3, 5, 257] },
    .lucas { root := 14, primeFactors := [2, 3, 5, 13, 1051] },
    .lucas { root := 7, primeFactors := [2, 3, 5, 7] },
    .lucas { root := 17, primeFactors := [2, 3, 5, 11, 13] },
    .lucas { root := 15, primeFactors := [2, 5, 13, 17] },
    .lucas { root := 6, primeFactors := [2, 5, 13, 37, 317] },
    .lucas { root := 15, primeFactors := [2, 5, 13, 19, 1381] },
    .lucas { root := 2, primeFactors := [2, 3, 5, 23] },
    .lucas { root := 17, primeFactors := [2, 3, 5, 13, 49481] },
    .lucas { root := 3, primeFactors := [2, 5, 1237] },
    .lucas { root := 2, primeFactors := [2, 3, 103] },
    .lucas { root := 3, primeFactors := [2, 5, 13, 347, 1663] },
    .lucas { root := 3, primeFactors := [2, 3, 277] },
    .lucas { root := 17, primeFactors := [2, 3, 5, 7, 13, 2995763] },
    .lucas { root := 2, primeFactors := [2, 7, 11, 397] },
    .lucas { root := 17, primeFactors := [2, 3, 5, 13, 683, 1433, 23609] },
    .lucas { root := 3, primeFactors := [2, 179] },
    .lucas { root := 6, primeFactors := [2, 13, 227] },
    .lucas { root := 7, primeFactors := [2, 3, 5, 7, 13, 2534364967] },
    .lucas { root := 3, primeFactors := [2, 3, 7, 8620289] },
    .lucas { root := 3, primeFactors := [2, 151, 223] },
    .lucas { root := 3, primeFactors := [2, 5, 13, 28793, 361725589517273017] },
    .lucas { root := 3, primeFactors := [2, 59, 61] },
    .lucas { root := 17, primeFactors := [2, 3, 7, 3191, 674750394557] },
    .lucas { root := 11, primeFactors := [2, 5, 11, 29] },
    .lucas { root := 2, primeFactors := [2, 7, 24098228377] },
    .lucas { root := 7, primeFactors := [2, 3, 109, 9211861] },
    .lucas { root := 2, primeFactors := [2, 3, 5, 7, 2437] },
    .lucas { root := 2, primeFactors := [2, 3, 7, 29] },
    .lucas { root := 5, primeFactors := [2, 3, 257] },
    .lucas { root := 2, primeFactors := [2, 7, 659] },
    .lucas { root := 2, primeFactors := [2, 3, 13, 421] },
    .lucas { root := 7, primeFactors := [2, 3, 11, 131] },
    .lucas { root := 7, primeFactors := [2, 59, 92581] },
    .lucas { root := 2, primeFactors := [2, 3, 79, 17293] },
    .lucas { root := 7, primeFactors := [2, 3, 5, 17, 127] },
    .lucas { root := 5, primeFactors := [2, 3, 19, 53] },
    .lucas { root := 3, primeFactors := [2, 3, 97, 229] },
    .lucas { root := 2, primeFactors := [2, 3, 61, 193, 60018716061994831] },
    .lucas { root := 2, primeFactors := [2, 593] },
    .lucas { root := 2, primeFactors := [2, 7, 495527] },
    .lucas { root := 3, primeFactors := [2, 3, 11, 31, 161969, 3636410625392624440351547907325502812950802686368714273274221490761556277859337865760708490235892541081304511] },
    .lucas { root := 6, primeFactors := [2, 3, 5, 1543] },
    .lucas { root := 3, primeFactors := [2, 3, 5, 53, 233] },
    .lucas { root := 5, primeFactors := [2, 41, 6043] },
    .lucas { root := 17, primeFactors := [2, 5, 13, 20341] },
    .lucas { root := 3, primeFactors := [2, 7, 11, 1283, 1458105463, 1647781915921980690468599, 3615194794881930010216942559103847593050265703173292383701371712350878926821661243755933835426896058418509759880171943] },
    .lucas { root := 3, primeFactors := [2, 5, 43800962361397, 4239602065187190872179] },
    .lucas { root := 3, primeFactors := [2, 53, 191] },
    .lucas { root := 6, primeFactors := [2, 3, 41, 10861, 8196883] },
    .lucas { root := 2, primeFactors := [2, 3, 13, 19, 59, 9227, 65677, 10924559] },
    .lucas { root := 3, primeFactors := [2, 3, 41, 71] },
    .lucas { root := 19, primeFactors := [2, 5, 19, 263, 5449, 15601, 370471, 144471089338257942164514676806340723, 15994076126984618329123851002118749004583184815459808099] },
    .lucas { root := 7, primeFactors := [2, 3, 61, 157, 811] },
    .lucas { root := 7, primeFactors := [2, 3, 227] },
    .lucas { root := 2, primeFactors := [2, 10577321, 101785224689, 7427946019382605513260578233234962521] },
    .lucas { root := 7, primeFactors := [2, 3, 5, 7, 19, 777241, 19353437] },
    .lucas { root := 11, primeFactors := [2, 3, 11, 109, 14461, 133279, 3473195323567808068309] },
    .lucas { root := 2, primeFactors := [2, 277, 17467] },
    .lucas { root := 11, primeFactors := [2, 3, 5, 19, 281, 1187, 186406729] },
    .lucas { root := 13, primeFactors := [2, 17, 547, 88599952463812275001] },
    .lucas { root := 2, primeFactors := [2, 3, 5, 181] },
    .lucas { root := 23, primeFactors := [2, 3, 5, 13] },
    .lucas { root := 3, primeFactors := [2, 7, 131, 6937379] },
    .lucas { root := 2, primeFactors := [2, 3, 5, 113] },
    .lucas { root := 2, primeFactors := [2, 3, 5, 241] },
    .lucas { root := 2, primeFactors := [2, 641] },
    .lucas { root := 3, primeFactors := [2, 3, 11, 311, 877] },
  ]

theorem p256_p_prime : Nat.Prime p256.p := by
  unfold p256
  primality (cert := .witnesses nistLucasWitnesses)

theorem p256_n_prime : Nat.Prime p256.n := by
  unfold p256
  primality (cert := .witnesses nistLucasWitnesses)

theorem p384_p_prime : Nat.Prime p384.p := by
  unfold p384
  primality (cert := .witnesses nistLucasWitnesses)

theorem p384_n_prime : Nat.Prime p384.n := by
  unfold p384
  primality (cert := .witnesses nistLucasWitnesses)

theorem p521_p_prime : Nat.Prime p521.p := by
  unfold p521
  primality (cert := .witnesses nistLucasWitnesses)

theorem p521_n_prime : Nat.Prime p521.n := by
  unfold p521
  primality (cert := .witnesses nistLucasWitnesses)

instance p256_p_fact : Fact (Nat.Prime p256.p) := ⟨p256_p_prime⟩

instance p256_n_fact : Fact (Nat.Prime p256.n) := ⟨p256_n_prime⟩

instance p384_p_fact : Fact (Nat.Prime p384.p) := ⟨p384_p_prime⟩

instance p384_n_fact : Fact (Nat.Prime p384.n) := ⟨p384_n_prime⟩

instance p521_p_fact : Fact (Nat.Prime p521.p) := ⟨p521_p_prime⟩

instance p521_n_fact : Fact (Nat.Prime p521.n) := ⟨p521_n_prime⟩

/-! ## Bit widths of the standard parameters -/

/-- The recorded P-256 field width is the bit length of the field prime. -/
theorem p256_fieldBits_eq : p256.fieldBits = Nat.size p256.p := by decide

/-- The recorded P-256 order width is the bit length of the subgroup order. -/
theorem p256_orderBits_eq : p256.orderBits = Nat.size p256.n := by decide

/-- The recorded P-384 field width is the bit length of the field prime. -/
theorem p384_fieldBits_eq : p384.fieldBits = Nat.size p384.p := by decide

/-- The recorded P-384 order width is the bit length of the subgroup order. -/
theorem p384_orderBits_eq : p384.orderBits = Nat.size p384.n := by decide

/-- The recorded P-521 field width is the bit length of the field prime. -/
theorem p521_fieldBits_eq : p521.fieldBits = Nat.size p521.p := by decide

/-- The recorded P-521 order width is the bit length of the subgroup order. -/
theorem p521_orderBits_eq : p521.orderBits = Nat.size p521.n := by decide

/-- The NIST curves all use the standard short Weierstrass coefficient
`a = p - 3`.  This is a checked property of the concrete parameter data. -/
theorem p256_a : p256.a = p256.p - 3 := rfl

theorem p384_a : p384.a = p384.p - 3 := rfl

theorem p521_a : p521.a = p521.p - 3 := rfl

namespace Params

/-- The recorded coefficient `a` reduces to the short Weierstrass coefficient
`-3` in `ZMod p` whenever `a + 3 = p`. -/
theorem cast_a_eq_neg_three (c : Params) (h : c.a + 3 = c.p) :
    (c.a : ZMod c.p) = -3 := by
  have hle : 3 ≤ c.p := by omega
  have ha : c.a = c.p - 3 := by omega
  rw [ha, Nat.cast_sub hle]
  simp

end Params

theorem p256_a_cast : (p256.a : ZMod p256.p) = -3 := by
  apply Params.cast_a_eq_neg_three
  rfl

theorem p384_a_cast : (p384.a : ZMod p384.p) = -3 := by
  apply Params.cast_a_eq_neg_three
  rfl

theorem p521_a_cast : (p521.a : ZMod p521.p) = -3 := by
  apply Params.cast_a_eq_neg_three
  rfl

/-- The short Weierstrass curve over `ZMod p` with coefficient `a = -3` and the
supplied `b`: `Y² = X³ - 3X + b`.  These are exactly the equations used by
NIST P-256/P-384/P-521 and by the C++ implementation. -/
def shortWeierstrass (p : Nat) (b : ZMod p) : WeierstrassCurve (ZMod p) :=
  { a₁ := 0, a₂ := 0, a₃ := 0, a₄ := -3, a₆ := b }

/-- The short Weierstrass curve associated with a parameter record. -/
def Params.curve (c : Params) : WeierstrassCurve (ZMod c.p) :=
  shortWeierstrass c.p (c.b : ZMod c.p)

namespace Params

@[simp] theorem curve_a1 (c : Params) : c.curve.a₁ = 0 := rfl

@[simp] theorem curve_a2 (c : Params) : c.curve.a₂ = 0 := rfl

@[simp] theorem curve_a3 (c : Params) : c.curve.a₃ = 0 := rfl

@[simp] theorem curve_a4 (c : Params) : c.curve.a₄ = -3 := rfl

@[simp] theorem curve_a6 (c : Params) : c.curve.a₆ = (c.b : ZMod c.p) := rfl

end Params

/-- The affine equation `y² = x³ - 3x + b` of a NIST curve in field form. -/
def Params.OnCurve (c : Params) (x y : ZMod c.p) : Prop :=
  y ^ 2 = x ^ 3 - 3 * x + (c.b : ZMod c.p)

namespace Params

theorem equation_iff_onCurve (c : Params) (x y : ZMod c.p) :
    c.curve.toAffine.Equation x y ↔ c.OnCurve x y := by
  rw [WeierstrassCurve.Affine.equation_iff]
  unfold OnCurve curve shortWeierstrass
  simp
  ring_nf

/-- On a curve with nonzero discriminant, the equation check used by the C++
point parser is equivalent to the model's nonsingularity predicate. -/
theorem onCurve_iff_nonsingular_of_discriminant_ne_zero (c : Params)
    (hΔ : c.curve.Δ ≠ 0) (x y : ZMod c.p) :
    c.OnCurve x y ↔ c.curve.toAffine.Nonsingular x y := by
  rw [← equation_iff_onCurve]
  exact WeierstrassCurve.Affine.equation_iff_nonsingular_of_Δ_ne_zero hΔ

end Params

/-! ## Discriminant and generator facts

The concrete statements below are checked by kernel evaluation of the corresponding
`ZMod` equalities (`decide`), after reducing the discriminant to the short Weierstrass
formula.  No compiled evaluation is used.
-/

/-- The discriminant of the short Weierstrass equation `Y² = X³ - 3X + b`:
`Δ = 432 * (4 - b²)`. -/
theorem shortWeierstrass_discriminant (p : Nat) (b : ZMod p) :
    (shortWeierstrass p b).Δ = 432 * (4 - b ^ 2) := by
  simp [WeierstrassCurve.Δ, WeierstrassCurve.b₂, WeierstrassCurve.b₄, WeierstrassCurve.b₆,
    WeierstrassCurve.b₈, shortWeierstrass]
  ring

theorem p256_cofactor_one : p256.cofactor = 1 := rfl

theorem p384_cofactor_one : p384.cofactor = 1 := rfl

theorem p521_cofactor_one : p521.cofactor = 1 := rfl

theorem p256_discriminant_ne_zero : p256.curve.Δ ≠ 0 := by
  rw [Params.curve, shortWeierstrass_discriminant]
  have h1 : (432 : ZMod p256.p) ≠ 0 := by decide
  have h2 : (4 : ZMod p256.p) - (p256.b : ZMod p256.p) ^ 2 ≠ 0 := by decide
  exact mul_ne_zero h1 h2

theorem p384_discriminant_ne_zero : p384.curve.Δ ≠ 0 := by
  rw [Params.curve, shortWeierstrass_discriminant]
  have h1 : (432 : ZMod p384.p) ≠ 0 := by decide
  have h2 : (4 : ZMod p384.p) - (p384.b : ZMod p384.p) ^ 2 ≠ 0 := by decide
  exact mul_ne_zero h1 h2

theorem p521_discriminant_ne_zero : p521.curve.Δ ≠ 0 := by
  rw [Params.curve, shortWeierstrass_discriminant]
  have h1 : (432 : ZMod p521.p) ≠ 0 := by decide
  have h2 : (4 : ZMod p521.p) - (p521.b : ZMod p521.p) ^ 2 ≠ 0 := by decide
  exact mul_ne_zero h1 h2

theorem p256_onCurve : p256.OnCurve (p256.gx : ZMod p256.p) (p256.gy : ZMod p256.p) := by
  unfold Params.OnCurve
  decide

theorem p384_onCurve : p384.OnCurve (p384.gx : ZMod p384.p) (p384.gy : ZMod p384.p) := by
  unfold Params.OnCurve
  decide

theorem p521_onCurve : p521.OnCurve (p521.gx : ZMod p521.p) (p521.gy : ZMod p521.p) := by
  unfold Params.OnCurve
  decide

theorem p256_generator_nonsingular :
    p256.curve.toAffine.Nonsingular (p256.gx : ZMod p256.p) (p256.gy : ZMod p256.p) :=
  (Params.onCurve_iff_nonsingular_of_discriminant_ne_zero p256 p256_discriminant_ne_zero _ _).mp
    p256_onCurve

theorem p384_generator_nonsingular :
    p384.curve.toAffine.Nonsingular (p384.gx : ZMod p384.p) (p384.gy : ZMod p384.p) :=
  (Params.onCurve_iff_nonsingular_of_discriminant_ne_zero p384 p384_discriminant_ne_zero _ _).mp
    p384_onCurve

theorem p521_generator_nonsingular :
    p521.curve.toAffine.Nonsingular (p521.gx : ZMod p521.p) (p521.gy : ZMod p521.p) :=
  (Params.onCurve_iff_nonsingular_of_discriminant_ne_zero p521 p521_discriminant_ne_zero _ _).mp
    p521_onCurve

/-! ## Points, infinity and the group law

`Point b` is Mathlib's affine point type for `shortWeierstrass p b`, so it has
exactly the two constructors required by the model: the point at infinity
(`0`) and a nonsingular affine point `some x y h`.  All group laws below are
instances/lemmas of Mathlib's `WeierstrassCurve.Affine.Point`; they are
specialised here to make the model interface explicit.
-/

/-- The affine point type of `Y² = X³ - 3X + b` over `ZMod p`: the point at
infinity plus the nonsingular affine points. -/
abbrev Point {p : Nat} (b : ZMod p) := (shortWeierstrass p b).toAffine.Point

/-- The point at infinity (the additive identity of the group). -/
def Point.infty {p : Nat} (b : ZMod p) : Point b := 0

/-- A finite (affine) point with an explicit nonsingularity proof. -/
def Point.finite {p : Nat} (b : ZMod p) (x y : ZMod p)
    (h : (shortWeierstrass p b).toAffine.Nonsingular x y) : Point b :=
  WeierstrassCurve.Affine.Point.some x y h

namespace Point

@[simp] theorem infty_eq_zero {p : Nat} (b : ZMod p) :
    infty b = 0 := rfl

end Point

/-- `x` coordinate of a finite point; `none` for the point at infinity. -/
def Point.xCoord? {p : Nat} (b : ZMod p) : Point b → Option (ZMod p)
  | WeierstrassCurve.Affine.Point.zero => none
  | WeierstrassCurve.Affine.Point.some x _ _ => some x

/-- `y` coordinate of a finite point; `none` for the point at infinity. -/
def Point.yCoord? {p : Nat} (b : ZMod p) : Point b → Option (ZMod p)
  | WeierstrassCurve.Affine.Point.zero => none
  | WeierstrassCurve.Affine.Point.some _ y _ => some y

namespace Point

@[simp] theorem xCoord_infty {p : Nat} (b : ZMod p) :
    (infty b).xCoord? = none := rfl

@[simp] theorem xCoord_finite {p : Nat} (b : ZMod p) (x y : ZMod p)
    (h : (shortWeierstrass p b).toAffine.Nonsingular x y) :
    (finite b x y h).xCoord? = some x := rfl

@[simp] theorem yCoord_infty {p : Nat} (b : ZMod p) :
    (infty b).yCoord? = none := rfl

@[simp] theorem yCoord_finite {p : Nat} (b : ZMod p) (x y : ZMod p)
    (h : (shortWeierstrass p b).toAffine.Nonsingular x y) :
    (finite b x y h).yCoord? = some y := rfl

end Point

/-- The infinity predicate on the point type. -/
def Point.IsInfinity {p : Nat} (b : ZMod p) (P : Point b) : Prop := P = Point.infty b

namespace Point

theorem isInfinity_iff_xCoord_eq_none {p : Nat} (b : ZMod p) (P : Point b) :
    P.IsInfinity b ↔ P.xCoord? = none := by
  cases P with
  | zero => simp [IsInfinity, infty, xCoord?,
      WeierstrassCurve.Affine.Point.zero_def]
  | some x y h => simp [IsInfinity, xCoord?]

end Point

/-- The generator point of a parameter record, given a nonsingularity proof.
The proof is an explicit argument in general; for the three concrete NIST curves
it is supplied by `p256_generator_nonsingular`, `p384_generator_nonsingular` and
`p521_generator_nonsingular`. -/
def Params.generator (c : Params) [Fact c.p.Prime]
    (h : c.curve.toAffine.Nonsingular (c.gx : ZMod c.p) (c.gy : ZMod c.p)) :
    Point (c.b : ZMod c.p) :=
  Point.finite (c.b : ZMod c.p) (c.gx : ZMod c.p) (c.gy : ZMod c.p) h

/-- Explicit numerical assumptions for a parameter record.

A `Good` value records that the field prime and order are prime, the cofactor is
one, the curve discriminant is nonzero, the generator is a nonsingular point, and
the generator has additive order exactly `n`.  Theorems that need these standard
curve facts take a `Good` hypothesis.

For all three curves every component is proved in this module, giving `p256_good`,
`p384_good` and `p521_good`. -/
structure Params.Good (c : Params) : Prop where
  /-- The field modulus is prime. -/
  field_prime : Nat.Prime c.p
  /-- The generator subgroup order is prime. -/
  order_prime : Nat.Prime c.n
  /-- The curve cofactor is one. -/
  cofactor_one : c.cofactor = 1
  /-- The short Weierstrass discriminant is nonzero. -/
  discriminant_ne_zero : c.curve.Δ ≠ 0
  /-- The generator coordinates satisfy the curve equation and are
  nonsingular. -/
  generator_nonsingular :
    letI : Fact c.p.Prime := ⟨field_prime⟩
    c.curve.toAffine.Nonsingular (c.gx : ZMod c.p) (c.gy : ZMod c.p)
  /-- The additive order of the generator is exactly `c.n`. -/
  generator_order :
    letI : Fact c.p.Prime := ⟨field_prime⟩
    ∀ m : Nat, m • c.generator generator_nonsingular = 0 ↔ c.n ∣ m

namespace Params
namespace Good

theorem generator_nsmul_eq_zero {c : Params} (h : c.Good) :
    letI : Fact c.p.Prime := ⟨h.field_prime⟩
    c.n • c.generator h.generator_nonsingular = 0 := by
  letI : Fact c.p.Prime := ⟨h.field_prime⟩
  exact (h.generator_order c.n).mpr (dvd_refl c.n)

theorem generator_smul_ne_zero_of_lt {c : Params} (h : c.Good)
    {m : Nat} (hm0 : 0 < m) (hmn : m < c.n) :
    letI : Fact c.p.Prime := ⟨h.field_prime⟩
    m • c.generator h.generator_nonsingular ≠ 0 := by
  letI : Fact c.p.Prime := ⟨h.field_prime⟩
  intro hzero
  have hdvd : c.n ∣ m := (h.generator_order m).mp hzero
  have hle : c.n ≤ m := Nat.le_of_dvd hm0 hdvd
  omega

end Good
end Params

/-! ### Group laws -/

section GroupLaws

variable {p : Nat} [Fact p.Prime] (b : ZMod p)

theorem infty_add (P : Point b) : Point.infty b + P = P :=
  zero_add P

theorem add_infty (P : Point b) : P + Point.infty b = P :=
  add_zero P

theorem infty_add_infty : Point.infty b + Point.infty b = Point.infty b :=
  zero_add 0

theorem neg_infty : -Point.infty b = Point.infty b :=
  _root_.neg_zero

omit [Fact p.Prime] in
theorem neg_neg (P : Point b) : -(-P) = P :=
  _root_.neg_neg P

theorem add_comm (P Q : Point b) : P + Q = Q + P :=
  _root_.add_comm P Q

theorem add_assoc (P Q R : Point b) : P + Q + R = P + (Q + R) :=
  _root_.add_assoc P Q R

theorem add_neg_cancel (P : Point b) : P + (-P) = Point.infty b :=
  _root_.add_neg_cancel P

theorem neg_add_cancel (P : Point b) : -P + P = Point.infty b :=
  _root_.neg_add_cancel P

/-! ### Affine point formulas -/

/-- The negation of a finite point `(x, y)` is `(x, -y)` on the short
Weierstrass curve. -/
theorem neg_finite {x y : ZMod p}
    (h : (shortWeierstrass p b).toAffine.Nonsingular x y) :
    -(Point.finite b x y h) =
      Point.finite b x (-y) (by
        have h' := (WeierstrassCurve.Affine.nonsingular_neg
          (W' := (shortWeierstrass p b).toAffine) x y).mpr h
        simpa [WeierstrassCurve.Affine.negY, shortWeierstrass] using h') := by
  dsimp only [Point.finite]
  rw [WeierstrassCurve.Affine.Point.neg_some]
  rw [WeierstrassCurve.Affine.Point.some.injEq]
  simp [WeierstrassCurve.Affine.negY, shortWeierstrass]

/-- The sum of two finite points with distinct x-coordinates has the standard
affine slope formula. -/
theorem add_finite_of_x_ne {x₁ x₂ y₁ y₂ : ZMod p}
    {h₁ : (shortWeierstrass p b).toAffine.Nonsingular x₁ y₁}
    {h₂ : (shortWeierstrass p b).toAffine.Nonsingular x₂ y₂}
    (hx : x₁ ≠ x₂) :
    Point.finite b x₁ y₁ h₁ + Point.finite b x₂ y₂ h₂ =
      Point.finite b
        ((shortWeierstrass p b).toAffine.addX x₁ x₂
          ((shortWeierstrass p b).toAffine.slope x₁ x₂ y₁ y₂))
        ((shortWeierstrass p b).toAffine.addY x₁ x₂ y₁
          ((shortWeierstrass p b).toAffine.slope x₁ x₂ y₁ y₂))
        (by
          apply WeierstrassCurve.Affine.nonsingular_add h₁ h₂
          intro hxy
          exact hx hxy.1) := by
  dsimp only [Point.finite]
  simpa using
    (WeierstrassCurve.Affine.Point.add_of_X_ne
      (W := (shortWeierstrass p b).toAffine) (h₁ := h₁) (h₂ := h₂) hx)

/-- The doubling of a finite point with `y ≠ -y` has the standard affine
slope formula. -/
theorem add_finite_self_of_Y_ne {x y : ZMod p}
    (h : (shortWeierstrass p b).toAffine.Nonsingular x y) (hy : y ≠ -y) :
    Point.finite b x y h + Point.finite b x y h =
      Point.finite b
        ((shortWeierstrass p b).toAffine.addX x x
          ((shortWeierstrass p b).toAffine.slope x x y y))
        ((shortWeierstrass p b).toAffine.addY x x y
          ((shortWeierstrass p b).toAffine.slope x x y y))
        (by
          apply WeierstrassCurve.Affine.nonsingular_add h h
          intro hxy
          apply hy
          simpa [WeierstrassCurve.Affine.negY, shortWeierstrass] using hxy.2) := by
  have hy' : y ≠ (shortWeierstrass p b).toAffine.negY x y := by
    simpa [WeierstrassCurve.Affine.negY, shortWeierstrass] using hy
  dsimp only [Point.finite]
  simpa using
    (WeierstrassCurve.Affine.Point.add_self_of_Y_ne
      (W := (shortWeierstrass p b).toAffine) (h₁ := h) hy')

/-! ### Scalar multiplication -/

theorem zero_nsmul (P : Point b) : (0 : Nat) • P = Point.infty b :=
  _root_.zero_nsmul P

theorem nsmul_infty (k : Nat) : k • Point.infty b = Point.infty b :=
  _root_.nsmul_zero k

/-- The successor recurrence for scalar multiplication. -/
theorem succ_nsmul (k : Nat) (P : Point b) :
    (k + 1) • P = k • P + P :=
  _root_.succ_nsmul P k

/-- Addition of scalar multiples. -/
theorem add_nsmul (k l : Nat) (P : Point b) :
    (k + l) • P = k • P + l • P :=
  _root_.add_nsmul P k l

/-- Scalar multiplication distributes over point addition. -/
theorem nsmul_add (k : Nat) (P Q : Point b) :
    k • (P + Q) = k • P + k • Q :=
  _root_.nsmul_add P Q k

/-- Multiplying scalar multipliers. -/
theorem nsmul_mul (k l : Nat) (P : Point b) :
    (k * l) • P = k • (l • P) :=
  by rw [Nat.mul_comm k l, _root_.mul_nsmul P l k]

/-- Scalar multiples commute: `k • (l • P) = l • (k • P)`. -/
theorem nsmul_comm (k l : Nat) (P : Point b) :
    k • (l • P) = l • (k • P) := by
  rw [← nsmul_mul, ← nsmul_mul, Nat.mul_comm]

/-- A scalar congruent to another scalar modulo the point order acts the same,
provided the order kills the point. -/
theorem nsmul_eq_of_modEq {n a c : Nat} {P : Point b} (hP : n • P = 0)
    (hac : a ≡ c [MOD n]) : a • P = c • P := by
  have hmod : a % n = c % n := hac
  have ha : a • P = (a % n) • P := by
    conv_lhs => rw [← Nat.mod_add_div a n]
    rw [add_nsmul, _root_.mul_nsmul P n (a / n)]
    simp [hP]
  have hc : c • P = (c % n) • P := by
    conv_lhs => rw [← Nat.mod_add_div c n]
    rw [add_nsmul, _root_.mul_nsmul P n (c / n)]
    simp [hP]
  rw [ha, hc, hmod]

/-- A scalar congruent to another scalar modulo the point order (via equality
in `ZMod n`) acts the same, provided the order kills the point. -/
theorem nsmul_eq_of_cast_eq {n a c : Nat} {P : Point b} (hP : n • P = 0)
    (hac : (a : ZMod n) = (c : ZMod n)) : a • P = c • P :=
  nsmul_eq_of_modEq (b := b) (n := n) (a := a) (c := c) (P := P) hP
    ((ZMod.natCast_eq_natCast_iff a c n).mp hac)

/-- A scalar in `[1, n)` does not kill a point of additive order exactly `n`. -/
theorem nsmul_ne_zero_of_order {G : Point b} {n d : Nat}
    (hord : ∀ m : Nat, m • G = 0 ↔ n ∣ m) (hd0 : 0 < d) (hdn : d < n) :
    d • G ≠ 0 := by
  intro hzero
  have hdvd : n ∣ d := (hord d).mp hzero
  have hle : n ≤ d := Nat.le_of_dvd hd0 hdvd
  omega

end GroupLaws

section GeneratorOrder
variable {p : Nat} [Fact p.Prime] (b : ZMod p)

private theorem invP_mul (a : ZMod p) (ha : a ≠ 0) : a ^ (p - 2) * a = 1 := by
  have hprime : Nat.Prime p := Fact.out
  have h1 : a ^ (p - 1) = 1 := ZMod.pow_card_sub_one_eq_one ha
  have hp2 : 2 ≤ p := hprime.two_le
  rw [← pow_succ, show p - 2 + 1 = p - 1 by omega, h1]

private theorem slope_of_ne_eq {x₁ x₂ y₁ y₂ m : ZMod p} (hx : x₁ ≠ x₂)
    (hm : m * (x₁ - x₂) = y₁ - y₂) :
    (shortWeierstrass p b).toAffine.slope x₁ x₂ y₁ y₂ = m := by
  rw [WeierstrassCurve.Affine.slope_of_X_ne hx]
  have hne : x₁ - x₂ ≠ 0 := sub_ne_zero.mpr hx
  rw [div_eq_iff hne, hm]

private theorem slope_self_eq {x y m : ZMod p} (hy : y ≠ -y)
    (hm : m * (y - (-y)) = 3 * x ^ 2 - 3) :
    (shortWeierstrass p b).toAffine.slope x x y y = m := by
  have hneg : y ≠ (shortWeierstrass p b).toAffine.negY x y := by
    simpa [WeierstrassCurve.Affine.negY, shortWeierstrass] using hy
  rw [WeierstrassCurve.Affine.slope_of_Y_ne rfl hneg]
  simp only [shortWeierstrass, WeierstrassCurve.Affine.negY]
  rw [show 3 * x ^ 2 + 2 * 0 * x + -3 - 0 * y = 3 * x ^ 2 - 3 by ring,
      show y - (-y - 0 * x - 0) = y - (-y) by ring]
  rw [div_eq_iff (sub_ne_zero.mpr hy), hm]

private def doubleSlope (x y : ZMod p) : ZMod p :=
  (3 * x ^ 2 - 3) * (y - (-y)) ^ (p - 2)

private def addSlope (gx gy x y : ZMod p) : ZMod p :=
  (y - gy) * (x - gx) ^ (p - 2)

private def doublePoint (x y : ZMod p) : ZMod p × ZMod p :=
  let m := doubleSlope (p := p) x y
  ((shortWeierstrass p b).toAffine.addX x x m,
   (shortWeierstrass p b).toAffine.addY x x y m)

private def addPoint (gx gy x y : ZMod p) : ZMod p × ZMod p :=
  let m := addSlope (p := p) gx gy x y
  ((shortWeierstrass p b).toAffine.addX x gx m,
   (shortWeierstrass p b).toAffine.addY x gx y m)

private theorem doubleSlope_mul {x y : ZMod p} (hy : y ≠ -y) :
    doubleSlope (p := p) x y * (y - (-y)) = 3 * x ^ 2 - 3 := by
  have hne : y - (-y) ≠ 0 := sub_ne_zero.mpr hy
  unfold doubleSlope
  rw [mul_assoc, invP_mul _ hne, mul_one]

private theorem addSlope_mul {gx gy x y : ZMod p} (hx : x ≠ gx) :
    addSlope (p := p) gx gy x y * (x - gx) = y - gy := by
  have hne : x - gx ≠ 0 := sub_ne_zero.mpr hx
  unfold addSlope
  rw [mul_assoc, invP_mul _ hne, mul_one]

private theorem doublePoint_spec {x y m : ZMod p}
    (h : (shortWeierstrass p b).toAffine.Nonsingular x y) (hy : y ≠ -y)
    (hm : m * (y - (-y)) = 3 * x ^ 2 - 3) :
    ∃ h' : (shortWeierstrass p b).toAffine.Nonsingular
        ((shortWeierstrass p b).toAffine.addX x x m)
        ((shortWeierstrass p b).toAffine.addY x x y m),
      Point.finite b x y h + Point.finite b x y h =
        Point.finite b ((shortWeierstrass p b).toAffine.addX x x m)
          ((shortWeierstrass p b).toAffine.addY x x y m) h' := by
  have hslope : (shortWeierstrass p b).toAffine.slope x x y y = m :=
    slope_self_eq (b := b) hy hm
  have hns : (shortWeierstrass p b).toAffine.Nonsingular
      ((shortWeierstrass p b).toAffine.addX x x
        ((shortWeierstrass p b).toAffine.slope x x y y))
      ((shortWeierstrass p b).toAffine.addY x x y
        ((shortWeierstrass p b).toAffine.slope x x y y)) := by
    apply WeierstrassCurve.Affine.nonsingular_add h h
    intro hxy
    exact hy (by simpa [WeierstrassCurve.Affine.negY, shortWeierstrass] using hxy.2)
  have hns' : (shortWeierstrass p b).toAffine.Nonsingular
      ((shortWeierstrass p b).toAffine.addX x x m)
      ((shortWeierstrass p b).toAffine.addY x x y m) := by
    rwa [← hslope]
  refine ⟨hns', ?_⟩
  rw [add_finite_self_of_Y_ne (b := b) h hy]
  simp only [Point.finite]
  rw [WeierstrassCurve.Affine.Point.some.injEq]
  constructor <;> rw [hslope]

private theorem doublePoint_wrap {x y : ZMod p}
    (h : (shortWeierstrass p b).toAffine.Nonsingular x y) (hy : y ≠ -y) :
    ∃ h' : (shortWeierstrass p b).toAffine.Nonsingular
        (doublePoint (p := p) b x y).1 (doublePoint (p := p) b x y).2,
      Point.finite b x y h + Point.finite b x y h =
        Point.finite b (doublePoint (p := p) b x y).1 (doublePoint (p := p) b x y).2 h' := by
  obtain ⟨h', heq⟩ := doublePoint_spec (b := b) (m := doubleSlope (p := p) x y) h hy
    (doubleSlope_mul (p := p) hy)
  exact ⟨by simpa [doublePoint] using h', by simpa [doublePoint] using heq⟩

private theorem addPoint_spec {gx gy x y m : ZMod p}
    (hG : (shortWeierstrass p b).toAffine.Nonsingular gx gy)
    (h : (shortWeierstrass p b).toAffine.Nonsingular x y) (hx : x ≠ gx)
    (hm : m * (x - gx) = y - gy) :
    ∃ h' : (shortWeierstrass p b).toAffine.Nonsingular
        ((shortWeierstrass p b).toAffine.addX x gx m)
        ((shortWeierstrass p b).toAffine.addY x gx y m),
      Point.finite b x y h + Point.finite b gx gy hG =
        Point.finite b ((shortWeierstrass p b).toAffine.addX x gx m)
          ((shortWeierstrass p b).toAffine.addY x gx y m) h' := by
  have hslope : (shortWeierstrass p b).toAffine.slope x gx y gy = m :=
    slope_of_ne_eq (b := b) hx hm
  have hns : (shortWeierstrass p b).toAffine.Nonsingular
      ((shortWeierstrass p b).toAffine.addX x gx
        ((shortWeierstrass p b).toAffine.slope x gx y gy))
      ((shortWeierstrass p b).toAffine.addY x gx y
        ((shortWeierstrass p b).toAffine.slope x gx y gy)) := by
    apply WeierstrassCurve.Affine.nonsingular_add h hG
    intro hxy
    exact hx hxy.1
  have hns' : (shortWeierstrass p b).toAffine.Nonsingular
      ((shortWeierstrass p b).toAffine.addX x gx m)
      ((shortWeierstrass p b).toAffine.addY x gx y m) := by
    rwa [← hslope]
  refine ⟨hns', ?_⟩
  rw [add_finite_of_x_ne (b := b) (x₁ := x) (x₂ := gx) (y₁ := y) (y₂ := gy) hx]
  simp only [Point.finite]
  rw [WeierstrassCurve.Affine.Point.some.injEq]
  constructor <;> rw [hslope]

private theorem addPoint_wrap {gx gy x y : ZMod p}
    (hG : (shortWeierstrass p b).toAffine.Nonsingular gx gy)
    (h : (shortWeierstrass p b).toAffine.Nonsingular x y) (hx : x ≠ gx) :
    ∃ h' : (shortWeierstrass p b).toAffine.Nonsingular
        (addPoint (p := p) b gx gy x y).1 (addPoint (p := p) b gx gy x y).2,
      Point.finite b x y h + Point.finite b gx gy hG =
        Point.finite b (addPoint (p := p) b gx gy x y).1
          (addPoint (p := p) b gx gy x y).2 h' := by
  obtain ⟨h', heq⟩ := addPoint_spec (b := b) (m := addSlope (p := p) gx gy x y) hG h hx
    (addSlope_mul (p := p) hx)
  exact ⟨by simpa [addPoint] using h', by simpa [addPoint] using heq⟩

private def chainScalar (k : Nat) : List Bool → Nat
  | [] => k
  | true :: rest => chainScalar (2 * k) rest
  | false :: rest => chainScalar (2 * k + 1) rest

private def runChain (gx gy : ZMod p) :
    List Bool → (ZMod p × ZMod p) → Option (ZMod p × ZMod p)
  | [], P => some P
  | true :: rest, P =>
      if P.2 - (-P.2) = 0 then none
      else runChain gx gy rest (doublePoint (p := p) b P.1 P.2)
  | false :: rest, P =>
      if P.2 - (-P.2) = 0 then none
      else
        let P1 := doublePoint (p := p) b P.1 P.2
        if P1.1 - gx = 0 then none
        else runChain gx gy rest (addPoint (p := p) b gx gy P1.1 P1.2)

private theorem runChain_spec (gx gy : ZMod p)
    (hG : (shortWeierstrass p b).toAffine.Nonsingular gx gy) :
    ∀ (bits : List Bool) (k : Nat) (x y : ZMod p)
      (h : (shortWeierstrass p b).toAffine.Nonsingular x y) (R : ZMod p × ZMod p),
      Point.finite b x y h = k • Point.finite b gx gy hG →
      runChain (p := p) b gx gy bits (x, y) = some R →
      ∃ hR : (shortWeierstrass p b).toAffine.Nonsingular R.1 R.2,
        Point.finite b R.1 R.2 hR =
          (chainScalar k bits) • Point.finite b gx gy hG := by
  intro bits
  induction bits with
  | nil =>
      intro k x y h R hP hR
      simp only [runChain, Option.some.injEq] at hR
      subst hR
      exact ⟨h, by simpa [chainScalar] using hP⟩
  | cons bit rest ih =>
      intro k x y h R hP hR
      cases bit with
      | true =>
          simp only [runChain] at hR
          split_ifs at hR with hden
          have hy : y ≠ -y := sub_ne_zero.mp hden
          obtain ⟨h', heq⟩ := doublePoint_wrap (b := b) h hy
          have hP1 : Point.finite b (doublePoint (p := p) b x y).1
              (doublePoint (p := p) b x y).2 h' =
              (2 * k) • Point.finite b gx gy hG := by
            rw [← heq, hP, two_mul, add_nsmul]
          obtain ⟨hR, hRspec⟩ := ih (2 * k) (doublePoint (p := p) b x y).1
            (doublePoint (p := p) b x y).2 h' R hP1 hR
          exact ⟨hR, by simpa [chainScalar] using hRspec⟩
      | false =>
          simp only [runChain] at hR
          split_ifs at hR with hden hxeq
          have hy : y ≠ -y := sub_ne_zero.mp hden
          have hx1 : (doublePoint (p := p) b x y).1 ≠ gx := sub_ne_zero.mp hxeq
          obtain ⟨h', heq⟩ := doublePoint_wrap (b := b) h hy
          obtain ⟨h2, heq2⟩ := addPoint_wrap (b := b) hG h' hx1
          have hP1 : Point.finite b (doublePoint (p := p) b x y).1
              (doublePoint (p := p) b x y).2 h' =
              (2 * k) • Point.finite b gx gy hG := by
            rw [← heq, hP, two_mul, add_nsmul]
          have hP2 : Point.finite b
              (addPoint (p := p) b gx gy (doublePoint (p := p) b x y).1
                (doublePoint (p := p) b x y).2).1
              (addPoint (p := p) b gx gy (doublePoint (p := p) b x y).1
                (doublePoint (p := p) b x y).2).2 h2 =
              (2 * k + 1) • Point.finite b gx gy hG := by
            rw [← heq2, hP1, succ_nsmul]
          obtain ⟨hR, hRspec⟩ := ih (2 * k + 1)
            (addPoint (p := p) b gx gy (doublePoint (p := p) b x y).1
              (doublePoint (p := p) b x y).2).1
            (addPoint (p := p) b gx gy (doublePoint (p := p) b x y).1
              (doublePoint (p := p) b x y).2).2 h2 R hP2 hR
          exact ⟨hR, by simpa [chainScalar] using hRspec⟩

end GeneratorOrder

/-! ## Kernel-checked generator order and concrete `Good` instances

The chain lists below encode the binary digits of `n - 1` after the leading `1`: a
`true` entry doubles the accumulator and a `false` entry doubles it and then adds the
generator.  The `*Chain_scalar` lemmas check that a chain evaluates to `n - 1`, and the
`*Chain_check` lemmas check that the kernel evaluation of the chain ends at the
negation of the generator.  These `decide` proofs let the kernel evaluate the chain,
including the Fermat inverses; no `native_decide` is involved.  The heartbeat increases
are needed only by the larger curves' chain evaluations.
-/

private def p256Chain : List Bool :=
  [
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, true,
    true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, true,
    true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    true, false, false, false, false, true, true, false, false, false, true, true, false, false, true, false,
    false, false, false, false, true, false, true, false, true, false, true, false, false, true, false, false,
    true, false, true, true, false, false, false, true, true, true, false, true, false, false, false, false,
    true, true, false, false, false, false, true, false, true, true, true, true, false, true, true, false,
    false, false, false, true, true, false, false, false, true, false, false, false, true, true, false, false,
    false, true, true, false, true, false, true, false, false, true, true, true, true, false, true, false,
    false, false, false, false, false, true, true, true, false, false, true, true, true, false, false, true,
    true, false, true, true, false, true, false, true, false, true, false, true, true, true, true
  ]

private theorem p256Chain_scalar : chainScalar 1 p256Chain = p256.n - 1 := by decide

set_option maxHeartbeats 1000000 in
private theorem p256Chain_check :
    runChain (p := p256.p) (p256.b : ZMod p256.p) (p256.gx : ZMod p256.p) (p256.gy : ZMod p256.p)
      p256Chain ((p256.gx : ZMod p256.p), (p256.gy : ZMod p256.p)) =
      some ((p256.gx : ZMod p256.p), -(p256.gy : ZMod p256.p)) := by decide

private theorem p256_generator_smul_eq_neg :
    (p256.n - 1) • p256.generator p256_generator_nonsingular =
      -(p256.generator p256_generator_nonsingular) := by
  have hG := p256_generator_nonsingular
  have hspec := runChain_spec (p := p256.p) (b := (p256.b : ZMod p256.p))
    (gx := (p256.gx : ZMod p256.p)) (gy := (p256.gy : ZMod p256.p)) hG
    p256Chain 1 (p256.gx : ZMod p256.p) (p256.gy : ZMod p256.p) hG
    ((p256.gx : ZMod p256.p), -(p256.gy : ZMod p256.p)) (by simp) p256Chain_check
  obtain ⟨hR, hRspec⟩ := hspec
  rw [p256Chain_scalar] at hRspec
  have hneg : Point.finite (p256.b : ZMod p256.p) (p256.gx : ZMod p256.p)
      (-(p256.gy : ZMod p256.p)) hR = -(Point.finite (p256.b : ZMod p256.p)
        (p256.gx : ZMod p256.p) (p256.gy : ZMod p256.p) hG) := by
    rw [neg_finite (b := (p256.b : ZMod p256.p)) hG]
  exact (hneg.symm.trans hRspec).symm

private theorem p256_generator_ne_zero :
    p256.generator p256_generator_nonsingular ≠ 0 := by
  unfold Params.generator Point.finite
  exact WeierstrassCurve.Affine.Point.some_ne_zero _

/-- `p256.n • G = 0` for the P-256 generator. -/
theorem p256_generator_nsmul_eq_zero :
    p256.n • p256.generator p256_generator_nonsingular = 0 := by
  have h := p256_generator_smul_eq_neg
  have hn1 : 1 ≤ p256.n := p256_n_prime.one_le
  rw [← Nat.sub_add_cancel hn1]
  rw [succ_nsmul, h]
  exact neg_add_cancel (b := (p256.b : ZMod p256.p)) _

/-- The P-256 generator has additive order exactly `p256.n`. -/
theorem p256_generator_order :
    ∀ m : Nat, m • p256.generator p256_generator_nonsingular = 0 ↔ p256.n ∣ m := by
  intro m
  have : Fact (Nat.Prime p256.n) := ⟨p256_n_prime⟩
  have hord : addOrderOf (p256.generator p256_generator_nonsingular) = p256.n := by
    rw [addOrderOf_eq_prime_iff]
    exact ⟨p256_generator_nsmul_eq_zero, p256_generator_ne_zero⟩
  rw [← addOrderOf_dvd_iff_nsmul_eq_zero, hord]

/-- The P-256 parameters satisfy all components of `Params.Good`. -/
theorem p256_good : p256.Good :=
  { field_prime := p256_p_prime
    order_prime := p256_n_prime
    cofactor_one := p256_cofactor_one
    discriminant_ne_zero := p256_discriminant_ne_zero
    generator_nonsingular := p256_generator_nonsingular
    generator_order := p256_generator_order }

private def p384Chain : List Bool :=
  [
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, true, true, true, false, false, false, true, false, false, true, true, true, false, false, true,
    false, true, true, false, false, true, false, false, true, true, true, true, true, true, false, false,
    false, false, false, true, false, true, true, true, true, false, false, true, false, false, false, true,
    true, false, true, false, false, true, false, false, false, true, false, false, false, false, false, true,
    false, true, false, false, true, true, true, true, true, true, false, false, true, false, true, true,
    true, true, true, false, false, true, false, false, true, false, false, true, true, false, true, true,
    false, true, true, false, true, true, true, false, true, false, false, true, true, true, true, false,
    true, false, true, true, false, false, false, true, false, false, false, false, true, false, true, false,
    false, false, true, false, false, true, true, false, false, false, true, false, false, true, true, true,
    true, true, false, false, true, true, false, true, false, false, true, false, true, false, true, false,
    false, true, true, false, false, true, true, false, false, true, true, true, false, true, false, true,
    true, false, true, false, true, true, false, true, false, false, false, true, true, false, true
  ]

private theorem p384Chain_scalar : chainScalar 1 p384Chain = p384.n - 1 := by decide

set_option maxHeartbeats 1000000 in
private theorem p384Chain_check :
    runChain (p := p384.p) (p384.b : ZMod p384.p) (p384.gx : ZMod p384.p) (p384.gy : ZMod p384.p)
      p384Chain ((p384.gx : ZMod p384.p), (p384.gy : ZMod p384.p)) =
      some ((p384.gx : ZMod p384.p), -(p384.gy : ZMod p384.p)) := by decide

private theorem p384_generator_smul_eq_neg :
    (p384.n - 1) • p384.generator p384_generator_nonsingular =
      -(p384.generator p384_generator_nonsingular) := by
  have hG := p384_generator_nonsingular
  have hspec := runChain_spec (p := p384.p) (b := (p384.b : ZMod p384.p))
    (gx := (p384.gx : ZMod p384.p)) (gy := (p384.gy : ZMod p384.p)) hG
    p384Chain 1 (p384.gx : ZMod p384.p) (p384.gy : ZMod p384.p) hG
    ((p384.gx : ZMod p384.p), -(p384.gy : ZMod p384.p)) (by simp) p384Chain_check
  obtain ⟨hR, hRspec⟩ := hspec
  rw [p384Chain_scalar] at hRspec
  have hneg : Point.finite (p384.b : ZMod p384.p) (p384.gx : ZMod p384.p)
      (-(p384.gy : ZMod p384.p)) hR = -(Point.finite (p384.b : ZMod p384.p)
        (p384.gx : ZMod p384.p) (p384.gy : ZMod p384.p) hG) := by
    rw [neg_finite (b := (p384.b : ZMod p384.p)) hG]
  exact (hneg.symm.trans hRspec).symm

private theorem p384_generator_ne_zero :
    p384.generator p384_generator_nonsingular ≠ 0 := by
  unfold Params.generator Point.finite
  exact WeierstrassCurve.Affine.Point.some_ne_zero _

/-- `p384.n • G = 0` for the P-384 generator. -/
theorem p384_generator_nsmul_eq_zero :
    p384.n • p384.generator p384_generator_nonsingular = 0 := by
  have h := p384_generator_smul_eq_neg
  have hn1 : 1 ≤ p384.n := p384_n_prime.one_le
  rw [← Nat.sub_add_cancel hn1]
  rw [succ_nsmul, h]
  exact neg_add_cancel (b := (p384.b : ZMod p384.p)) _

/-- The P-384 generator has additive order exactly `p384.n`. -/
theorem p384_generator_order :
    ∀ m : Nat, m • p384.generator p384_generator_nonsingular = 0 ↔ p384.n ∣ m := by
  intro m
  have : Fact (Nat.Prime p384.n) := ⟨p384_n_prime⟩
  have hord : addOrderOf (p384.generator p384_generator_nonsingular) = p384.n := by
    rw [addOrderOf_eq_prime_iff]
    exact ⟨p384_generator_nsmul_eq_zero, p384_generator_ne_zero⟩
  rw [← addOrderOf_dvd_iff_nsmul_eq_zero, hord]

/-- The P-384 parameters satisfy all components of `Params.Good`. -/
theorem p384_good : p384.Good :=
  { field_prime := p384_p_prime
    order_prime := p384_n_prime
    cofactor_one := p384_cofactor_one
    discriminant_ne_zero := p384_discriminant_ne_zero
    generator_nonsingular := p384_generator_nonsingular
    generator_order := p384_generator_order }

private def p521Chain : List Bool :=
  [
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, false, false, false, false, false, false, false, false, false, false, false,
    false, false, false, false, false, true, false, true, true, false, true, false, true, true, true, false,
    false, true, true, true, true, false, false, true, false, true, true, true, true, false, false, false,
    false, true, true, true, true, true, false, false, false, true, false, false, false, false, false, false,
    true, true, false, true, false, false, false, false, false, true, true, false, true, false, false, true,
    true, false, false, true, false, true, false, false, true, false, false, false, false, false, false, false,
    false, false, true, true, false, false, true, true, true, true, true, true, true, true, true, false,
    true, false, true, true, false, true, true, true, false, false, false, false, true, false, false, false,
    true, true, true, true, false, true, true, false, false, true, false, true, true, false, true, false,
    false, false, true, false, true, true, true, true, true, true, false, false, false, true, false, false,
    false, true, false, false, true, false, true, false, false, false, true, true, false, true, true, false,
    false, true, false, false, false, true, true, true, false, true, true, true, false, true, true, false,
    false, true, true, false, false, false, true, true, true, false, true, true, true, false, false, false,
    false, true, false, true, false, false, false, true, false, true, false, false, false, true, false, false,
    true, false, false, true, false, false, false, false, false, true, false, false, true, false, false, false,
    true, true, true, false, false, false, false, true, false, true, true, false, true, true, true, false,
    true, true, false, false, false, true, true, true, true, false, false, true, true, false, true, true,
    true, true, true, true, false, true, true, true
  ]

private theorem p521Chain_scalar : chainScalar 1 p521Chain = p521.n - 1 := by decide

set_option maxHeartbeats 1000000 in
private theorem p521Chain_check :
    runChain (p := p521.p) (p521.b : ZMod p521.p) (p521.gx : ZMod p521.p) (p521.gy : ZMod p521.p)
      p521Chain ((p521.gx : ZMod p521.p), (p521.gy : ZMod p521.p)) =
      some ((p521.gx : ZMod p521.p), -(p521.gy : ZMod p521.p)) := by decide

private theorem p521_generator_smul_eq_neg :
    (p521.n - 1) • p521.generator p521_generator_nonsingular =
      -(p521.generator p521_generator_nonsingular) := by
  have hG := p521_generator_nonsingular
  have hspec := runChain_spec (p := p521.p) (b := (p521.b : ZMod p521.p))
    (gx := (p521.gx : ZMod p521.p)) (gy := (p521.gy : ZMod p521.p)) hG
    p521Chain 1 (p521.gx : ZMod p521.p) (p521.gy : ZMod p521.p) hG
    ((p521.gx : ZMod p521.p), -(p521.gy : ZMod p521.p)) (by simp) p521Chain_check
  obtain ⟨hR, hRspec⟩ := hspec
  rw [p521Chain_scalar] at hRspec
  have hneg : Point.finite (p521.b : ZMod p521.p) (p521.gx : ZMod p521.p)
      (-(p521.gy : ZMod p521.p)) hR = -(Point.finite (p521.b : ZMod p521.p)
        (p521.gx : ZMod p521.p) (p521.gy : ZMod p521.p) hG) := by
    rw [neg_finite (b := (p521.b : ZMod p521.p)) hG]
  exact (hneg.symm.trans hRspec).symm

private theorem p521_generator_ne_zero :
    p521.generator p521_generator_nonsingular ≠ 0 := by
  unfold Params.generator Point.finite
  exact WeierstrassCurve.Affine.Point.some_ne_zero _

/-- `p521.n • G = 0` for the P-521 generator. -/
theorem p521_generator_nsmul_eq_zero :
    p521.n • p521.generator p521_generator_nonsingular = 0 := by
  have h := p521_generator_smul_eq_neg
  have hn1 : 1 ≤ p521.n := by decide
  rw [← Nat.sub_add_cancel hn1]
  rw [succ_nsmul, h]
  exact neg_add_cancel (b := (p521.b : ZMod p521.p)) _

/-- The P-521 generator has additive order exactly `p521.n`. -/
theorem p521_generator_order :
    ∀ m : Nat, m • p521.generator p521_generator_nonsingular = 0 ↔ p521.n ∣ m := by
  intro m
  have hord : addOrderOf (p521.generator p521_generator_nonsingular) = p521.n := by
    rw [addOrderOf_eq_prime_iff]
    exact ⟨p521_generator_nsmul_eq_zero, p521_generator_ne_zero⟩
  rw [← addOrderOf_dvd_iff_nsmul_eq_zero, hord]

/-- The P-521 parameters satisfy all components of `Params.Good`. -/
theorem p521_good : p521.Good :=
  { field_prime := p521_p_prime
    order_prime := p521_n_prime
    cofactor_one := p521_cofactor_one
    discriminant_ne_zero := p521_discriminant_ne_zero
    generator_nonsingular := p521_generator_nonsingular
    generator_order := p521_generator_order }

/-! ## Caller-supplied digest boundary -/

/-- Big-endian interpretation of a caller-supplied digest byte string.  The
hash function itself is outside this module: the digest is an input. -/
def os2ip (digest : List UInt8) : Nat :=
  Nat.ofDigits 256 (digest.map UInt8.toNat)

/-- FIPS 186-4 ECDSA hash-to-integer step: interpret the digest as a big-endian
integer and keep its leftmost `bits` bits.  If the digest is shorter than
`bits`, no shift is applied. -/
def digestInteger (bits : Nat) (digest : List UInt8) : Nat :=
  let value := os2ip digest
  if digest.length * 8 > bits then
    value / 2 ^ (digest.length * 8 - bits)
  else
    value

/-- The digest integer reduced to `ZMod n`.  In ECDSA, `bits` is
`Params.orderBits` and `n` is `Params.n`; reduction is by `n` in the usual
mathematical sense. -/
def digestScalar (n bits : Nat) (digest : List UInt8) : ZMod n :=
  (digestInteger bits digest : ZMod n)

@[simp] theorem os2ip_nil : os2ip [] = 0 := by
  simp [os2ip]

theorem digestInteger_of_length_le {bits : Nat} {digest : List UInt8}
    (h : digest.length * 8 ≤ bits) :
    digestInteger bits digest = os2ip digest := by
  simp [digestInteger, h]

@[simp] theorem digestInteger_nil (bits : Nat) :
    digestInteger bits [] = 0 := by
  simp [digestInteger, os2ip]

@[simp] theorem digestScalar_nil (n bits : Nat) :
    digestScalar n bits [] = 0 := by
  simp [digestScalar]

/-- The big-endian digest integer is below `2 ^ (8 * digest.length)`. -/
theorem os2ip_lt (digest : List UInt8) :
    os2ip digest < 2 ^ (digest.length * 8) := by
  unfold os2ip
  have hb : 1 < 256 := by norm_num
  have hl : ∀ x ∈ digest.map UInt8.toNat, x < 256 := by
    intro x hx
    obtain ⟨v, _, rfl⟩ := List.mem_map.mp hx
    simpa using UInt8.toNat_lt_size v
  have h := Nat.ofDigits_lt_base_pow_length hb hl
  rw [List.length_map] at h
  have hpow : (256 : Nat) ^ digest.length = 2 ^ (digest.length * 8) := by
    rw [show (256 : Nat) = 2 ^ 8 by norm_num, ← pow_mul, Nat.mul_comm 8 digest.length]
  simpa [hpow] using h

/-- FIPS 186-4 truncation keeps the digest integer below `2 ^ bits`. -/
theorem digestInteger_lt (bits : Nat) (digest : List UInt8) :
    digestInteger bits digest < 2 ^ bits := by
  unfold digestInteger
  dsimp only
  by_cases h : digest.length * 8 > bits
  · rw [ite_eq_left h]
    have hval := os2ip_lt digest
    have hle : bits ≤ digest.length * 8 := by omega
    rw [Nat.div_lt_iff_lt_mul (by positivity : 0 < 2 ^ (digest.length * 8 - bits))]
    have hpow : 2 ^ bits * 2 ^ (digest.length * 8 - bits) = 2 ^ (digest.length * 8) := by
      rw [← pow_add, Nat.add_sub_cancel' hle]
    rw [hpow]
    exact hval
  · rw [ite_eq_right h]
    have hval := os2ip_lt digest
    have hle : digest.length * 8 ≤ bits := by omega
    exact lt_of_lt_of_le hval (Nat.pow_le_pow_right (by norm_num : 0 < 2) hle)

/-- The canonical `ZMod n` value of a digest scalar is the digest integer reduced
modulo `n`. -/
theorem digestScalar_val (n bits : Nat) (digest : List UInt8) :
    (digestScalar n bits digest).val = digestInteger bits digest % n := by
  rw [digestScalar, ZMod.val_natCast]

/-- Private-key and nonce range predicate used by the ECDSA model. -/
abbrev ValidScalar (n d : Nat) : Prop :=
  1 ≤ d ∧ d < n

/-- Signature component range predicate used by the ECDSA verification model. -/
abbrev ValidSignature (n r s : Nat) : Prop :=
  1 ≤ r ∧ r < n ∧ 1 ≤ s ∧ s < n

/-! ## ECDH model -/

namespace ECDH

section

variable {p : Nat} [Fact p.Prime] (b : ZMod p)

/-- ECDH shared point `d • Q`, where `d` is the caller's private scalar and
`Q` is the peer's public point. -/
def sharedPoint (d : Nat) (Q : Point b) : Point b :=
  d • Q

/-- The ECDH shared secret x-coordinate generated by scalar `d` and point `Q`;
`none` when the resulting point is the point at infinity. -/
def sharedX? (d : Nat) (Q : Point b) : Option (ZMod p) :=
  (sharedPoint b d Q).xCoord?

theorem sharedPoint_eq_smul (d : Nat) (Q : Point b) :
    sharedPoint b d Q = d • Q := rfl

theorem sharedPoint_zero (Q : Point b) :
    sharedPoint b 0 Q = Point.infty b :=
  zero_nsmul (b := b) Q

theorem sharedPoint_infty (d : Nat) :
    sharedPoint b d (Point.infty b) = Point.infty b :=
  nsmul_infty (b := b) d

theorem sharedPoint_one (Q : Point b) :
    sharedPoint b 1 Q = Q :=
  one_nsmul Q

theorem sharedX_eq_smul (d : Nat) (Q : Point b) :
    sharedX? b d Q = (d • Q).xCoord? := rfl

theorem sharedX_eq_none_iff (d : Nat) (Q : Point b) :
    sharedX? b d Q = none ↔ sharedPoint b d Q = Point.infty b := by
  unfold sharedX?
  exact (Point.isInfinity_iff_xCoord_eq_none b (sharedPoint b d Q)).symm

/-- A peer point at infinity gives no shared x-coordinate. -/
theorem sharedX_infty (d : Nat) : sharedX? b d (Point.infty b) = none := by
  rw [sharedX_eq_none_iff, sharedPoint_infty]

/-- A zero private scalar gives no shared x-coordinate. -/
theorem sharedX_zero (Q : Point b) : sharedX? b 0 Q = none := by
  rw [sharedX_eq_none_iff, sharedPoint_zero]

/-- Both parties obtain the same shared point: `d • (e • G) = e • (d • G)`. -/
theorem sharedPoint_comm (d e : Nat) (G : Point b) :
    sharedPoint b d (sharedPoint b e G) = sharedPoint b e (sharedPoint b d G) := by
  unfold sharedPoint
  exact nsmul_comm (b := b) d e G

theorem sharedX_comm (d e : Nat) (G : Point b) :
    sharedX? b d (sharedPoint b e G) = sharedX? b e (sharedPoint b d G) := by
  unfold sharedX? sharedPoint
  rw [nsmul_comm (b := b) d e G]

/-- ECDH correctness at the public-key boundary: if `A = d • G` and
`B = e • G`, then `d • B` and `e • A` yield the same x-coordinate (including
the case where both are the point at infinity). -/
theorem sharedX_agree_of_public {G A B : Point b} {d e : Nat}
    (hA : A = sharedPoint b d G) (hB : B = sharedPoint b e G) :
    sharedX? b d B = sharedX? b e A := by
  subst hA
  subst hB
  exact sharedX_comm b d e G

/-- Under the order hypothesis, a valid private scalar acting on a point of
order `n` is never the point at infinity. -/
theorem sharedPoint_ne_infty_of_order {n d : Nat} {G : Point b}
    (hord : ∀ m : Nat, m • G = 0 ↔ n ∣ m) (hd : ValidScalar n d) :
    sharedPoint b d G ≠ Point.infty b := by
  unfold sharedPoint
  simpa [Point.infty] using
    nsmul_ne_zero_of_order (b := b) (G := G) hord hd.1 hd.2

/-- A valid private scalar times a point of additive order exactly `n` has a
finite shared point, so the shared x-coordinate is present. -/
theorem sharedX_ne_none_of_order {n d : Nat} {G : Point b}
    (hord : ∀ m : Nat, m • G = 0 ↔ n ∣ m) (hd : ValidScalar n d) :
    sharedX? b d G ≠ none := by
  intro hnone
  have hinf : sharedPoint b d G = Point.infty b := (sharedX_eq_none_iff b d G).mp hnone
  exact sharedPoint_ne_infty_of_order (b := b) hord hd hinf

end

end ECDH

/-! ## ECDSA model -/

namespace ECDSA

section

variable {p : Nat} [Fact p.Prime] {b : ZMod p}

/-- Signature computation once `k • G` is known to have finite x-coordinate
`x`.  `e` is the reduced digest integer. -/
def signAt (n : Nat) [Fact n.Prime] (d k : Nat) (e : ZMod n) (x : ZMod p) :
    Option (Nat × Nat) :=
  let r : Nat := (ZMod.val x) % n
  let sZ : ZMod n := ((k : ZMod n)⁻¹) * (e + (r : ZMod n) * (d : ZMod n))
  if r = 0 ∨ sZ.val = 0 then none else some (r, sZ.val)

/-- ECDSA signing with caller-supplied private scalar `d`, nonce `k` and
digest.  The nonce is an input; deterministic RFC 6979 generation and entropy
are outside this module.  The result is `none` when the private key or nonce
is outside `[1, n)`, when `k • G` is the point at infinity, or when the
computed `r` or `s` is zero. -/
def sign (n : Nat) [Fact n.Prime] (bits : Nat) (G : Point b) (d k : Nat)
    (digest : List UInt8) : Option (Nat × Nat) :=
  if ValidScalar n d ∧ ValidScalar n k then
    ((k • G).xCoord?).bind (signAt n d k (digestScalar n bits digest))
  else
    none

/-- ECDSA verification with caller-supplied digest and signature components.
Invalid component ranges, an infinite intermediate point and a mismatch of
the reduced x-coordinate all return `false`. -/
def verify (n : Nat) [Fact n.Prime] (bits : Nat) (G Q : Point b)
    (digest : List UInt8) (r s : Nat) : Bool :=
  if ValidSignature n r s then
    let e : ZMod n := digestScalar n bits digest
    let w : ZMod n := ((s : ZMod n))⁻¹
    let u1 : Nat := (e * w).val
    let u2 : Nat := (((r : ZMod n) * w).val)
    let P : Point b := u1 • G + u2 • Q
    match P.xCoord? with
    | none => false
    | some x => decide ((ZMod.val x) % n = r)
  else
    false

/-- The verification point `u₁ • G + u₂ • Q` computed by `ECDSA.verify`, where
`u₁ = (e * s⁻¹).val` and `u₂ = (r * s⁻¹).val`. -/
def verifyPoint (n : Nat) [Fact n.Prime] (bits : Nat) (G Q : Point b)
    (digest : List UInt8) (r s : Nat) : Point b :=
  let e : ZMod n := digestScalar n bits digest
  let w : ZMod n := ((s : ZMod n))⁻¹
  let u1 : Nat := (e * w).val
  let u2 : Nat := ((r : ZMod n) * w).val
  u1 • G + u2 • Q

/-- Signing returns `none` when the private scalar or nonce is outside
`[1, n)`. -/
theorem sign_eq_none_of_not_valid {n : Nat} [Fact n.Prime] {bits : Nat}
    {G : Point b} {d k : Nat} {digest : List UInt8}
    (h : ¬ (ValidScalar n d ∧ ValidScalar n k)) :
    sign n bits G d k digest = none := by
  unfold sign
  rw [ite_eq_right h]

/-- Signing returns `none` exactly when the private key or nonce is out of range,
`k • G` is infinite, or the signing-at-point step rejects a zero `r` or `s`. -/
theorem sign_eq_none_iff {n : Nat} [Fact n.Prime] {bits : Nat} {G : Point b}
    {d k : Nat} {digest : List UInt8} :
    sign n bits G d k digest = none ↔
      ¬ (ValidScalar n d ∧ ValidScalar n k) ∨
        (k • G).xCoord? = none ∨
        ∃ x : ZMod p, (k • G).xCoord? = some x ∧
          signAt n d k (digestScalar n bits digest) x = none := by
  by_cases hv : ValidScalar n d ∧ ValidScalar n k
  · unfold sign
    rw [ite_eq_left hv]
    cases hx : (k • G).xCoord? with
    | none => simp [hv]
    | some x => simp [hv]
  · unfold sign
    rw [ite_eq_right hv]
    simp [hv]

/-- Verification returns `false` when either signature component is outside
`[1, n)`. -/
theorem verify_eq_false_of_not_valid {n : Nat} [Fact n.Prime] {bits : Nat}
    {G Q : Point b} {digest : List UInt8} {r s : Nat}
    (h : ¬ ValidSignature n r s) :
    verify n bits G Q digest r s = false := by
  unfold verify
  rw [ite_eq_right h]

/-- A successful verification implies the signature components were in
`[1, n)`. -/
theorem validSignature_of_verify {n : Nat} [Fact n.Prime] {bits : Nat}
    {G Q : Point b} {digest : List UInt8} {r s : Nat}
    (h : verify n bits G Q digest r s = true) :
    ValidSignature n r s := by
  unfold verify at h
  by_cases hvalid : ValidSignature n r s
  · exact hvalid
  · rw [ite_eq_right hvalid] at h
    simp at h

/-- Verification accepts exactly when the signature components are in range and
the verification point has a finite x-coordinate congruent to `r` modulo `n`. -/
theorem verify_eq_true_iff {n : Nat} [Fact n.Prime] {bits : Nat} {G Q : Point b}
    {digest : List UInt8} {r s : Nat} :
    verify n bits G Q digest r s = true ↔
      ValidSignature n r s ∧
        ∃ x : ZMod p, (verifyPoint n bits G Q digest r s).xCoord? = some x ∧
          (ZMod.val x) % n = r := by
  unfold verify
  by_cases hv : ValidSignature n r s
  · rw [ite_eq_left hv]
    change (match (verifyPoint n bits G Q digest r s).xCoord? with
        | none => false
        | some x => decide ((ZMod.val x) % n = r)) = true ↔
      ValidSignature n r s ∧
        ∃ x : ZMod p, (verifyPoint n bits G Q digest r s).xCoord? = some x ∧
          (ZMod.val x) % n = r
    constructor
    · intro h
      refine ⟨hv, ?_⟩
      cases hx : (verifyPoint n bits G Q digest r s).xCoord? with
      | none => simp [hx] at h
      | some x => exact ⟨x, rfl, by simpa [hx] using h⟩
    · intro h
      obtain ⟨_, x, hx, hval⟩ := h
      simp [hx, hval]
  · rw [ite_eq_right hv]
    constructor
    · intro h
      simp at h
    · intro h
      exact (hv h.1).elim

/-- An infinite verification point is rejected. -/
theorem verify_eq_false_of_verifyPoint_xCoord_none {n : Nat} [Fact n.Prime]
    {bits : Nat} {G Q : Point b} {digest : List UInt8} {r s : Nat}
    (hP : (verifyPoint n bits G Q digest r s).xCoord? = none) :
    verify n bits G Q digest r s = false := by
  cases h : verify n bits G Q digest r s with
  | false => rfl
  | true =>
    obtain ⟨_, x, hx, _⟩ := (verify_eq_true_iff (p := p) (b := b)).mp h
    rw [hP] at hx
    exact (Option.some_ne_none x hx.symm).elim

omit [Fact p.Prime] in
/-- A successful `signAt` call produces nonzero components with the stated
range and affine formula. -/
theorem signAt_spec {n : Nat} [Fact n.Prime] {d k : Nat} {e : ZMod n} {x : ZMod p}
    {r s : Nat} (h : signAt n d k e x = some (r, s)) :
    r = (ZMod.val x) % n ∧
      s = ((k : ZMod n)⁻¹ * (e + (r : ZMod n) * (d : ZMod n))).val ∧
      r ≠ 0 ∧ s ≠ 0 := by
  unfold signAt at h
  dsimp only at h
  split_ifs at h with hzero
  simp only [Option.some.injEq, Prod.mk.injEq] at h
  obtain ⟨hr, hs⟩ := h
  refine ⟨hr.symm, ?_, ?_, ?_⟩
  · rw [← hs, hr]
  · intro h0
    exact hzero (Or.inl (hr.trans h0))
  · intro h0
    exact hzero (Or.inr (hs.trans h0))

omit [Fact p.Prime] in
/-- Signing at a finite point returns `none` exactly when `r = x mod n` is zero or
the computed `s` is zero. -/
theorem signAt_eq_none_iff {n : Nat} [Fact n.Prime] {d k : Nat} {e : ZMod n}
    {x : ZMod p} :
    signAt n d k e x = none ↔
      (ZMod.val x) % n = 0 ∨
        (((k : ZMod n)⁻¹ * (e + (((ZMod.val x) % n : Nat) : ZMod n) * (d : ZMod n))).val = 0) := by
  unfold signAt
  dsimp only
  by_cases h : (ZMod.val x) % n = 0 ∨
        (((k : ZMod n)⁻¹ * (e + (((ZMod.val x) % n : Nat) : ZMod n) * (d : ZMod n))).val = 0)
  · rw [ite_eq_left h]
    exact ⟨fun _ => h, fun _ => rfl⟩
  · rw [ite_eq_right h]
    refine ⟨?_, ?_⟩
    · intro hh
      exact (Option.some_ne_none _ hh).elim
    · intro hR
      exact (h hR).elim

/-- A successful signing call exposes its inputs and the intermediate values:
the private key and nonce are valid, `k • G` is finite with x-coordinate `x`,
`r = x mod n`, and `s` is the usual affine formula. -/
theorem sign_spec {n : Nat} [Fact n.Prime] {bits : Nat} {G : Point b}
    {d k : Nat} {digest : List UInt8} {r s : Nat}
    (h : sign n bits G d k digest = some (r, s)) :
    ValidScalar n d ∧ ValidScalar n k ∧
      ∃ x : ZMod p,
        (k • G).xCoord? = some x ∧
        r = (ZMod.val x) % n ∧
        r ≠ 0 ∧
        s = ((k : ZMod n)⁻¹ *
              (digestScalar n bits digest + (r : ZMod n) * (d : ZMod n))).val ∧
        s ≠ 0 := by
  unfold sign at h
  by_cases hvalid : ValidScalar n d ∧ ValidScalar n k
  · rw [ite_eq_left hvalid] at h
    rw [Option.bind_eq_some_iff] at h
    obtain ⟨x, hx, hat⟩ := h
    obtain ⟨hr, hs, hrnz, hsnz⟩ :=
      signAt_spec (n := n) (d := d) (k := k) (e := digestScalar n bits digest) (x := x) hat
    exact ⟨hvalid.1, hvalid.2, x, hx, hr, hrnz, hs, hsnz⟩
  · rw [ite_eq_right hvalid] at h
    simp at h

/-- A successful signing call always returns canonical nonzero signature
components in `[1, n)`. -/
theorem validSignature_of_sign {n : Nat} [Fact n.Prime] {bits : Nat} {G : Point b}
    {d k : Nat} {digest : List UInt8} {r s : Nat}
    (h : sign n bits G d k digest = some (r, s)) :
    ValidSignature n r s := by
  have hnprime : Nat.Prime n := Fact.out
  haveI : NeZero n := ⟨hnprime.ne_zero⟩
  obtain ⟨hd, hk, x, hx, hr, hrnz, hs, hsnz⟩ :=
    sign_spec (b := b) (G := G) h
  refine ⟨?_, ?_, ?_, ?_⟩
  · exact Nat.succ_le_of_lt (Nat.pos_of_ne_zero hrnz)
  · rw [hr]
    exact Nat.mod_lt _ hnprime.pos
  · exact Nat.succ_le_of_lt (Nat.pos_of_ne_zero hsnz)
  · rw [hs]
    exact ZMod.val_lt _

/-- ECDSA signing/verification correctness in the model: if the generator has
order `n`, signing a digest with valid private key and nonce and then
verifying against the matching public key `d • G` succeeds. -/
theorem sign_verify {n : Nat} [Fact n.Prime] {bits : Nat} {G : Point b}
    (hord : ∀ m : Nat, m • G = 0 ↔ n ∣ m)
    {d k : Nat} {digest : List UInt8} {r s : Nat}
    (h : sign n bits G d k digest = some (r, s)) :
    verify n bits G (d • G) digest r s = true := by
  have hnprime : Nat.Prime n := Fact.out
  have hnpos : 0 < n := hnprime.pos
  haveI : NeZero n := ⟨hnprime.ne_zero⟩
  obtain ⟨hd, hk, x, hx, hr, hrnz, hs, hsnz⟩ :=
    sign_spec (b := b) (G := G) h
  let e : ZMod n := digestScalar n bits digest
  let A : ZMod n := e + (r : ZMod n) * (d : ZMod n)
  let sZ : ZMod n := (k : ZMod n)⁻¹ * A
  let w : ZMod n := ((s : ZMod n))⁻¹
  let u1 : Nat := (e * w).val
  let u2 : Nat := ((r : ZMod n) * w).val
  have hs' : s = sZ.val := hs
  have hkZ_ne : (k : ZMod n) ≠ 0 := by
    intro hkz
    have hdvd : n ∣ k := (ZMod.natCast_eq_zero_iff k n).mp hkz
    have hle : n ≤ k := Nat.le_of_dvd (by omega) hdvd
    omega
  have hsZ_ne : sZ ≠ 0 := by
    intro hzero
    apply hsnz
    simp [hs', hzero]
  have hA_ne : A ≠ 0 := by
    intro hA
    apply hsZ_ne
    simp [sZ, hA]
  have hs_cast : (s : ZMod n) = sZ := by
    rw [hs']
    exact ZMod.natCast_zmod_val sZ
  have hw : w = sZ⁻¹ := by
    simp [w, hs_cast]
  have hsZ_inv : sZ⁻¹ = A⁻¹ * (k : ZMod n) := by
    simp [sZ, mul_inv_rev]
  have hu1_cast : (u1 : ZMod n) = e * sZ⁻¹ := by
    simp [u1, hw]
  have hu2_cast : (u2 : ZMod n) = (r : ZMod n) * sZ⁻¹ := by
    simp [u2, hw]
  have huZ : ((u1 + u2 * d : Nat) : ZMod n) = (k : ZMod n) := by
    rw [Nat.cast_add, Nat.cast_mul, hu1_cast, hu2_cast, hsZ_inv]
    have hAdef : A = e + (r : ZMod n) * (d : ZMod n) := rfl
    calc
      e * (A⁻¹ * (k : ZMod n)) + (r : ZMod n) * (A⁻¹ * (k : ZMod n)) * (d : ZMod n)
          = (e + (r : ZMod n) * (d : ZMod n)) * (A⁻¹ * (k : ZMod n)) := by ring
      _ = A * (A⁻¹ * (k : ZMod n)) := by rw [← hAdef]
      _ = (A * A⁻¹) * (k : ZMod n) := by ring
      _ = (k : ZMod n) := by rw [mul_inv_cancel₀ hA_ne, one_mul]
  have hGzero : n • G = 0 := (hord n).mpr (dvd_refl n)
  have hP : u1 • G + u2 • (d • G) = k • G := by
    rw [← nsmul_mul (b := b) u2 d G, ← add_nsmul (b := b) u1 (u2 * d) G]
    exact nsmul_eq_of_cast_eq (b := b) (n := n) (a := u1 + u2 * d) (c := k)
      (P := G) hGzero huZ
  have hrlt : r < n := by
    rw [hr]
    exact Nat.mod_lt _ hnpos
  have hslt : s < n := by
    rw [hs']
    exact ZMod.val_lt sZ
  have hvalidSig : ValidSignature n r s := by
    refine ⟨?_, hrlt, ?_, hslt⟩
    · exact Nat.succ_le_of_lt (Nat.pos_of_ne_zero hrnz)
    · exact Nat.succ_le_of_lt (Nat.pos_of_ne_zero hsnz)
  unfold verify
  rw [ite_eq_left hvalidSig]
  dsimp only
  rw [hP, hx]
  simp [hr]

end

end ECDSA

namespace Params

/-- ECDSA correctness for a parameter record under the explicit `Good`
assumptions.  The typeclass arguments are the field and order instances;
callers obtain them from `h.field_prime` and `h.order_prime`.  For the three
concrete curves these and `h` are supplied by the unconditional `p256_good`,
`p384_good` and `p521_good`. -/
theorem sign_verify (c : Params) [Fact c.p.Prime] [Fact c.n.Prime]
    (h : c.Good) {d k : Nat} {digest : List UInt8} {r s : Nat}
    (hsig : ECDSA.sign c.n c.orderBits (c.generator h.generator_nonsingular)
      d k digest = some (r, s)) :
    ECDSA.verify c.n c.orderBits (c.generator h.generator_nonsingular)
      (d • c.generator h.generator_nonsingular) digest r s = true :=
  ECDSA.sign_verify (p := c.p) (b := c.b) (n := c.n) (bits := c.orderBits)
    (G := c.generator h.generator_nonsingular)
    h.generator_order hsig

/-- ECDH agreement for a parameter record under the explicit `Good`
assumptions: multiplying the peer generator multiple `e • G` by `d` and the
other way round gives the same x-coordinate.  The general statement
`ecdh_sharedX_agree_of_nonsingular` drops the `Good` hypothesis. -/
theorem ecdh_sharedX_agree (c : Params) [Fact c.p.Prime] (h : c.Good) (d e : Nat) :
    ECDH.sharedX? (c.b : ZMod c.p) d
        (ECDH.sharedPoint (c.b : ZMod c.p) e
          (c.generator h.generator_nonsingular)) =
      ECDH.sharedX? (c.b : ZMod c.p) e
        (ECDH.sharedPoint (c.b : ZMod c.p) d
          (c.generator h.generator_nonsingular)) :=
  ECDH.sharedX_comm (b := (c.b : ZMod c.p)) d e
    (c.generator h.generator_nonsingular)

/-- The ECDH agreement identity only needs a field prime and a nonsingular
generator; the generator-order hypothesis is not used. -/
theorem ecdh_sharedX_agree_of_nonsingular (c : Params) [Fact c.p.Prime]
    (h : c.curve.toAffine.Nonsingular (c.gx : ZMod c.p) (c.gy : ZMod c.p)) (d e : Nat) :
    ECDH.sharedX? (c.b : ZMod c.p) d
        (ECDH.sharedPoint (c.b : ZMod c.p) e (c.generator h)) =
      ECDH.sharedX? (c.b : ZMod c.p) e
        (ECDH.sharedPoint (c.b : ZMod c.p) d (c.generator h)) :=
  ECDH.sharedX_comm (b := (c.b : ZMod c.p)) d e (c.generator h)

/-- Under `Good`, a valid private scalar times the generator has a finite
shared point, so its x-coordinate is present. -/
theorem ecdh_sharedX_ne_none (c : Params) [Fact c.p.Prime] (h : c.Good)
    {d : Nat} (hd : ValidScalar c.n d) :
    ECDH.sharedX? (c.b : ZMod c.p) d (c.generator h.generator_nonsingular) ≠ none := by
  have hne : ECDH.sharedPoint (c.b : ZMod c.p) d
      (c.generator h.generator_nonsingular) ≠ Point.infty (c.b : ZMod c.p) :=
    ECDH.sharedPoint_ne_infty_of_order (b := (c.b : ZMod c.p))
      (G := c.generator h.generator_nonsingular) h.generator_order hd
  intro hnone
  apply hne
  exact (ECDH.sharedX_eq_none_iff (b := (c.b : ZMod c.p)) d
    (c.generator h.generator_nonsingular)).mp hnone

end Params

/-! ## Unconditional parameter-level corollaries

The `Good` instances `p256_good`, `p384_good` and `p521_good` make the
parameter-level ECDH and ECDSA statements unconditional.  The ECDH agreement identity
needs only a nonsingular generator, so it is stated for all three curves without
`Good`.  The remaining inputs are the model-boundary parameters described at the top
of the file: caller-supplied digests and nonces, the `ValidScalar`/`ValidSignature`
range predicates, and no hash function, RNG or SEC1 point parsing. -/

theorem p256_ecdh_sharedX_agree (d e : Nat) :
    ECDH.sharedX? (p256.b : ZMod p256.p) d
        (ECDH.sharedPoint (p256.b : ZMod p256.p) e
          (p256.generator p256_generator_nonsingular)) =
      ECDH.sharedX? (p256.b : ZMod p256.p) e
        (ECDH.sharedPoint (p256.b : ZMod p256.p) d
          (p256.generator p256_generator_nonsingular)) :=
  Params.ecdh_sharedX_agree_of_nonsingular p256 p256_generator_nonsingular d e

theorem p384_ecdh_sharedX_agree (d e : Nat) :
    ECDH.sharedX? (p384.b : ZMod p384.p) d
        (ECDH.sharedPoint (p384.b : ZMod p384.p) e
          (p384.generator p384_generator_nonsingular)) =
      ECDH.sharedX? (p384.b : ZMod p384.p) e
        (ECDH.sharedPoint (p384.b : ZMod p384.p) d
          (p384.generator p384_generator_nonsingular)) :=
  Params.ecdh_sharedX_agree_of_nonsingular p384 p384_generator_nonsingular d e

theorem p521_ecdh_sharedX_agree (d e : Nat) :
    ECDH.sharedX? (p521.b : ZMod p521.p) d
        (ECDH.sharedPoint (p521.b : ZMod p521.p) e
          (p521.generator p521_generator_nonsingular)) =
      ECDH.sharedX? (p521.b : ZMod p521.p) e
        (ECDH.sharedPoint (p521.b : ZMod p521.p) d
          (p521.generator p521_generator_nonsingular)) :=
  Params.ecdh_sharedX_agree_of_nonsingular p521 p521_generator_nonsingular d e

theorem p256_ecdh_sharedX_ne_none {d : Nat} (hd : ValidScalar p256.n d) :
    ECDH.sharedX? (p256.b : ZMod p256.p) d
      (p256.generator p256_generator_nonsingular) ≠ none :=
  Params.ecdh_sharedX_ne_none p256 p256_good hd

theorem p384_ecdh_sharedX_ne_none {d : Nat} (hd : ValidScalar p384.n d) :
    ECDH.sharedX? (p384.b : ZMod p384.p) d
      (p384.generator p384_generator_nonsingular) ≠ none :=
  Params.ecdh_sharedX_ne_none p384 p384_good hd

theorem p521_ecdh_sharedX_ne_none {d : Nat} (hd : ValidScalar p521.n d) :
    ECDH.sharedX? (p521.b : ZMod p521.p) d
      (p521.generator p521_generator_nonsingular) ≠ none :=
  Params.ecdh_sharedX_ne_none p521 p521_good hd

theorem p256_sign_verify {d k : Nat} {digest : List UInt8} {r s : Nat}
    (hsig : ECDSA.sign p256.n p256.orderBits
      (p256.generator p256_generator_nonsingular) d k digest = some (r, s)) :
    ECDSA.verify p256.n p256.orderBits
      (p256.generator p256_generator_nonsingular)
      (d • p256.generator p256_generator_nonsingular) digest r s = true :=
  Params.sign_verify p256 p256_good hsig

theorem p384_sign_verify {d k : Nat} {digest : List UInt8} {r s : Nat}
    (hsig : ECDSA.sign p384.n p384.orderBits
      (p384.generator p384_generator_nonsingular) d k digest = some (r, s)) :
    ECDSA.verify p384.n p384.orderBits
      (p384.generator p384_generator_nonsingular)
      (d • p384.generator p384_generator_nonsingular) digest r s = true :=
  Params.sign_verify p384 p384_good hsig

theorem p521_sign_verify {d k : Nat} {digest : List UInt8} {r s : Nat}
    (hsig : ECDSA.sign p521.n p521.orderBits
      (p521.generator p521_generator_nonsingular) d k digest = some (r, s)) :
    ECDSA.verify p521.n p521.orderBits
      (p521.generator p521_generator_nonsingular)
      (d • p521.generator p521_generator_nonsingular) digest r s = true :=
  Params.sign_verify p521 p521_good hsig

end NistCurve
end NexusForce.Crypto
