import Mathlib

/-!
# Hash dependency interfaces for the M2 models

This module records the SHA-512 and SHAKE256 dependencies used by the EdDSA
models (Ed25519 uses SHA-512; Ed448 uses SHAKE256).  It is deliberately an
*interface* layer.  The concrete functional models live in the sibling modules
`NexusForce.Crypto.Sha512` (FIPS 180-4 SHA-512) and
`NexusForce.Crypto.Shake256` (FIPS 202 SHAKE256); those modules also package
their functions as instances of the interfaces below:

* `SHA512Interface` exposes a function on byte strings whose output length is
  `sha512DigestBytes` (64) on the FIPS 180-4 message domain
  (`sha512Domain`).
* `SHAKE256Interface` exposes a function `hash input outputLength` whose output
  length is exactly `outputLength`.  SHAKE256 accepts every finite byte string;
  `shake256Domain` is therefore `True`.

This module itself defines no compression function, sponge state, padding
rule, permutation, initial value or test vector.  In particular, the digest
*contents* of an arbitrary interface value are not constrained beyond their
length, and no theorem here claims that an arbitrary interface value computes
FIPS 180-4 SHA-512 or FIPS 202 SHAKE256.  Every EdDSA statement that consumes
a hash function keeps the hash interface as an explicit parameter; a caller
may instantiate that parameter with the concrete functions above or with any
other value satisfying the interface.  The concrete modules are functional
models only: they do not establish cryptographic security, C++ refinement or
machine-code constant-time behaviour.  This module declares no logical
assumptions of its own and makes no cryptographic claim.

The expected security levels are recorded as public constants only for
documentation and domain budgeting; they are not theorems.
-/

namespace NexusForce.Crypto.HashSpec

/-- A finite sequence of bytes (the representation used by the hash
interfaces and the EdDSA message/domain-separator builders). -/
abbrev ByteString := List UInt8

/-- Length of a byte string, in bytes. -/
def byteLength (bs : ByteString) : Nat := bs.length

@[simp] theorem byteLength_eq_length (bs : ByteString) :
    byteLength bs = bs.length := rfl

/-! ## SHA-512 (FIPS 180-4) length and domain data -/

/-- SHA-512 digest length: 512 bits = 64 bytes. -/
def sha512DigestBytes : Nat := 64

/-- SHA-512 compression block length: 1024 bits = 128 bytes. -/
def sha512BlockBytes : Nat := 128

/-- Maximum SHA-512 message length in bits: `2^128 - 1` (FIPS 180-4 §5.1.2,
which appends the message length modulo `2^128`). -/
def sha512MaxMessageBits : Nat := 2 ^ 128 - 1

/-- The SHA-512 input domain: messages whose bit length fits the 128-bit
length field of FIPS 180-4. -/
def sha512Domain (msg : ByteString) : Prop :=
  8 * msg.length ≤ sha512MaxMessageBits

@[simp] theorem sha512DigestBytes_eq : sha512DigestBytes = 64 := rfl

@[simp] theorem sha512BlockBytes_eq : sha512BlockBytes = 128 := rfl

theorem sha512DigestBytes_pos : 0 < sha512DigestBytes := by
  norm_num [sha512DigestBytes]

theorem sha512BlockBytes_pos : 0 < sha512BlockBytes := by
  norm_num [sha512BlockBytes]

theorem sha512Domain_empty : sha512Domain [] := by
  unfold sha512Domain sha512MaxMessageBits
  norm_num

theorem sha512Domain_of_le {small large : ByteString} (hsize : small.length ≤ large.length)
    (hlarge : sha512Domain large) : sha512Domain small := by
  unfold sha512Domain at hlarge ⊢
  omega

theorem sha512Domain_append_left {pref suffix : ByteString}
    (h : sha512Domain (pref ++ suffix)) : sha512Domain pref := by
  apply sha512Domain_of_le (large := pref ++ suffix) _ h
  simp

theorem sha512Domain_append_right {pref suffix : ByteString}
    (h : sha512Domain (pref ++ suffix)) : sha512Domain suffix := by
  apply sha512Domain_of_le (large := pref ++ suffix) _ h
  simp

/-- A SHA-512 implementation supplied as an explicit external dependency.  The
only behaviour recorded by this interface is that in-domain inputs produce
exactly 64 output bytes.  No digest content, compression function, padding or
FIPS 180-4 conformance statement is asserted. -/
structure SHA512Interface where
  /-- The digest function, including padding and compression in a future model. -/
  hash : ByteString → ByteString
  /-- In-domain outputs have exactly `sha512DigestBytes` bytes. -/
  hash_length : ∀ msg, sha512Domain msg → (hash msg).length = sha512DigestBytes

theorem sha512Interface_hash_length_eq (H : SHA512Interface) {msg : ByteString}
    (hmsg : sha512Domain msg) : (H.hash msg).length = sha512DigestBytes :=
  H.hash_length msg hmsg

/-- SHA-512 domain separator for Ed25519 (`dom2`, RFC 8032 §5.1). -/
def ed25519Dom2 : ByteString := [0x53, 0x69]

/-- The SHA-512 input of Ed25519's challenge hash: `dom2 || prefix || message`
where `prefix` is the 32-byte second half of the expanded secret key. -/
def ed25519ChallengeInput (pref msg : ByteString) : ByteString :=
  ed25519Dom2 ++ pref ++ msg

/-- Domain condition for Ed25519's SHA-512 hashing: the prefix has the
standard 32-byte length and the whole hash input is in the SHA-512 domain. -/
def ed25519MessageDomain (pref msg : ByteString) : Prop :=
  pref.length = 32 ∧ sha512Domain (ed25519ChallengeInput pref msg)

theorem ed25519MessageDomain_sha512Domain {pref msg : ByteString}
    (h : ed25519MessageDomain pref msg) :
    sha512Domain (ed25519ChallengeInput pref msg) := h.2

theorem ed25519MessageDomain_prefix_length {pref msg : ByteString}
    (h : ed25519MessageDomain pref msg) : pref.length = 32 := h.1

/-! ## SHAKE256 (FIPS 202) length and domain data -/

/-- SHAKE256 rate: 1088 bits = 136 bytes. -/
def shake256RateBytes : Nat := 136

/-- SHAKE256 capacity: 512 bits = 64 bytes. -/
def shake256CapacityBytes : Nat := 64

/-- SHAKE256 rate in bits. -/
def shake256RateBits : Nat := 1088

/-- SHAKE256 capacity in bits. -/
def shake256CapacityBits : Nat := 512

/-- Nominal SHAKE256 security strength in bits (the capacity is twice this). -/
def shake256SecurityBits : Nat := 256

/-- The SHAKE256 input domain.  FIPS 202 defines the sponge for every finite
byte string, so this predicate is `True`; it is a named predicate so that later
FIPS 202 refinements can restrict it without changing the signatures of the
EdDSA model. -/
def shake256Domain (_msg : ByteString) : Prop := True

@[simp] theorem shake256Domain_of_any (msg : ByteString) : shake256Domain msg := trivial

@[simp] theorem shake256RateBytes_eq : shake256RateBytes = 136 := rfl

@[simp] theorem shake256CapacityBytes_eq : shake256CapacityBytes = 64 := rfl

@[simp] theorem shake256RateBits_eq : shake256RateBits = 1088 := rfl

@[simp] theorem shake256CapacityBits_eq : shake256CapacityBits = 512 := rfl

@[simp] theorem shake256SecurityBits_eq : shake256SecurityBits = 256 := rfl

/-- A SHAKE256 implementation supplied as an explicit external dependency.  The
only behaviour recorded by this interface is that every requested output length
is honoured.  No Keccak-f permutation, sponge state, padding or FIPS 202
conformance statement is asserted. -/
structure SHAKE256Interface where
  /-- `hash input outputLength` produces the requested number of bytes. -/
  hash : ByteString → Nat → ByteString
  /-- The output has exactly the requested byte length. -/
  hash_length : ∀ msg outLen, (hash msg outLen).length = outLen

theorem shake256Interface_hash_length_eq (H : SHAKE256Interface)
    (msg : ByteString) (outLen : Nat) : (H.hash msg outLen).length = outLen :=
  H.hash_length msg outLen

theorem shake256Interface_hash_zero (H : SHAKE256Interface) (msg : ByteString) :
    H.hash msg 0 = [] := by
  have hlen : (H.hash msg 0).length = 0 := H.hash_length msg 0
  exact List.eq_nil_of_length_eq_zero hlen

/-- SHAKE256 domain separator for Ed448 (`dom4`, RFC 8032 §5.2). -/
def ed448Dom4 : ByteString :=
  [0x53, 0x69, 0x67, 0x45, 0x64, 0x34, 0x34, 0x38, 0x00, 0x00]

/-- The Ed448 challenge hash input:
`dom4 || R || A || message` (RFC 8032 §5.2.7). -/
def ed448ChallengeInput (R A msg : ByteString) : ByteString :=
  ed448Dom4 ++ R ++ A ++ msg

/-- The Ed448 nonce hash input:
`dom4 || expanded-prefix || message` (RFC 8032 §5.2.6). -/
def ed448NonceInput (pref msg : ByteString) : ByteString :=
  ed448Dom4 ++ pref ++ msg

theorem ed448Dom4_length : ed448Dom4.length = 10 := rfl

theorem ed448ChallengeInput_length (R A msg : ByteString) :
    (ed448ChallengeInput R A msg).length = 10 + R.length + A.length + msg.length := by
  simp [ed448ChallengeInput, ed448Dom4]
  omega

theorem ed448NonceInput_length (pref msg : ByteString) :
    (ed448NonceInput pref msg).length = 10 + pref.length + msg.length := by
  simp [ed448NonceInput, ed448Dom4]
  omega

theorem ed448ChallengeInput_domain (R A msg : ByteString) :
    shake256Domain (ed448ChallengeInput R A msg) := trivial

theorem ed448NonceInput_domain (pref msg : ByteString) :
    shake256Domain (ed448NonceInput pref msg) := trivial

/-! ## Little-endian byte-string value -/

/-- Interpret a byte string as an unsigned little-endian integer.  This is the
value-level bridge used by the EdDSA hash-to-scalar step; the hash interfaces
above only fix the byte length, so the actual bytes remain an explicit hash
value. -/
def byteStringValueLE : ByteString → Nat
  | [] => 0
  | b :: rest => b.toNat + 256 * byteStringValueLE rest

@[simp] theorem byteStringValueLE_nil : byteStringValueLE [] = 0 := rfl

@[simp] theorem byteStringValueLE_cons (b : UInt8) (rest : ByteString) :
    byteStringValueLE (b :: rest) = b.toNat + 256 * byteStringValueLE rest := rfl

theorem byteStringValueLE_append (a b : ByteString) :
    byteStringValueLE (a ++ b) =
      byteStringValueLE a + 256 ^ a.length * byteStringValueLE b := by
  induction a with
  | nil => simp
  | cons x xs ih =>
      simp only [List.cons_append, byteStringValueLE_cons, List.length_cons, ih,
        Nat.pow_succ]
      ring

theorem byteStringValueLE_lt_pow (bs : ByteString) :
    byteStringValueLE bs < 256 ^ bs.length := by
  induction bs with
  | nil => norm_num
  | cons b rest ih =>
      rw [byteStringValueLE_cons, List.length_cons, Nat.pow_succ]
      have hb : b.toNat < 256 := b.toNat_lt
      have hpos : 0 < 256 := by decide
      have hmul : 256 * byteStringValueLE rest < 256 * 256 ^ rest.length :=
        Nat.mul_lt_mul_of_pos_left ih hpos
      omega

theorem byteStringValueLE_lt_256_pow (bs : ByteString) (n : Nat)
    (hlen : bs.length = n) : byteStringValueLE bs < 256 ^ n := by
  simpa [hlen] using byteStringValueLE_lt_pow bs

/-! ## EdDSA hash-to-scalar values -/

/-- A SHA-512 digest is interpreted as a little-endian 64-byte integer. -/
def sha512DigestValueLE (digest : ByteString) : Nat := byteStringValueLE digest

/-- A SHAKE256 digest of the requested length is interpreted as a
little-endian integer. -/
def shake256DigestValueLE (digest : ByteString) : Nat := byteStringValueLE digest


end NexusForce.Crypto.HashSpec
