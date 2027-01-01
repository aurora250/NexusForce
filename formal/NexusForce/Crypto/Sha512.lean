import Mathlib
import NexusForce.Crypto.HashSpec

/-!
# SHA-512 functional model (FIPS 180-4)

This module supplies a computable, concrete SHA-512 model for the M2 hash
dependency.  The full message-processing pipeline is defined:

* big-endian parsing of 64-bit words and 128-byte blocks;
* the FIPS 180-4 padding rule `0x80 || 0^k || len_128`, where `k` is the
  smallest non-negative integer making the padded length a multiple of 128;
* the 80-word message schedule (`σ0`, `σ1`, and the big-endian words of a
  block);
* the 80-round compression function with the standard initial value and
  round constants, chained over every padded block;
* the 64-byte big-endian digest output.

The EdDSA dependencies only need the length/domain contract of the hash, and
this file proves the corresponding structural facts: the padded length is
divisible by 128, every extracted block has 128 bytes, a block parses to 16
words, the schedule has length 80, and the final output has exactly 64 bytes.
`sha512Interface` packages the concrete function as the existing
`HashSpec.SHA512Interface`, so Ed25519/Ed448 callers can instantiate their
hash parameter with this function rather than with an unconstrained interface
value.

## What is not proved

* There is no kernel-checked proof that the definitions below agree with the
  prose of FIPS 180-4, with a test vector, or with the C++ implementation.
  The digest *contents* are given by the concrete definitions here, not by an
  assumption, but no cryptographic security property (collision resistance,
  preimage resistance, etc.) is claimed.  The implementation is not refined
  and no constant-time property is proved.
* SHA-512 callers in `Curve25519.lean` still take an explicit
  `HashSpec.SHA512Interface` parameter; this module only provides a concrete
  witness for that parameter.
* The digest is total on all byte strings.  FIPS 180-4's message-length bound
  is recorded by `HashSpec.sha512Domain`; the bit-length field itself is the
  low 128 bits of the message bit length, as in the standard.
-/

namespace NexusForce.Crypto.Sha512

open NexusForce.Crypto.HashSpec

/-! ## 64-bit words and byte conversion -/

/-- A 64-bit SHA-512 word. -/
abbrev Word := BitVec 64

/-- Big-endian decoding of bytes into a 64-bit word.  Repeated left shifts
implement `b0 * 2^56 + ... + b7`; extra bytes would affect higher bits and are
dropped by `BitVec` reduction. -/
def wordOfBytesBE (bs : ByteString) : Word :=
  bs.foldl (fun acc b => (acc <<< 8) + BitVec.ofNat 64 b.toNat) 0

/-- Big-endian encoding of a 64-bit word as exactly 8 bytes. -/
def bytesOfWordBE (w : Word) : ByteString :=
  (List.range 8).map (fun i => UInt8.ofNat ((w.toNat / 256 ^ (7 - i)) % 256))

theorem bytesOfWordBE_length (w : Word) : (bytesOfWordBE w).length = 8 := by
  simp [bytesOfWordBE]

/-- Big-endian encoding of the low `len` bytes of a natural number. -/
def natToBytesBE (len n : Nat) : ByteString :=
  (List.range len).map (fun i => UInt8.ofNat ((n / 256 ^ (len - 1 - i)) % 256))

theorem natToBytesBE_length (len n : Nat) : (natToBytesBE len n).length = len := by
  simp [natToBytesBE]

/-! ## Padding -/

/-- Number of zero padding bytes appended after the `0x80` byte and before the
16-byte length field.  It is the least non-negative integer such that the
padded length is a multiple of 128. -/
def sha512PadZeros (L : Nat) : Nat := (240 - (L + 1) % 128) % 128

/-- FIPS 180-4 padding:
`M || 0x80 || 0^k || len_128(M)`, where `k = sha512PadZeros M.length` and the
length field is the 128-bit big-endian encoding of the message bit length. -/
def sha512Pad (msg : ByteString) : ByteString :=
  msg ++ [0x80] ++ List.replicate (sha512PadZeros msg.length) (0 : UInt8) ++
    natToBytesBE 16 (8 * msg.length)

theorem sha512PadZeros_spec (L : Nat) :
    (L + 1 + sha512PadZeros L + 16) % 128 = 0 := by
  unfold sha512PadZeros
  omega

theorem sha512PadZeros_lt (L : Nat) : sha512PadZeros L < 128 := by
  unfold sha512PadZeros
  exact Nat.mod_lt _ (by norm_num)

theorem sha512Pad_length (msg : ByteString) :
    (sha512Pad msg).length = msg.length + 1 + sha512PadZeros msg.length + 16 := by
  simp [sha512Pad, natToBytesBE_length]
  omega

theorem sha512Pad_length_mod (msg : ByteString) :
    (sha512Pad msg).length % 128 = 0 := by
  rw [sha512Pad_length]
  exact sha512PadZeros_spec msg.length

theorem sha512Pad_length_pos (msg : ByteString) : 0 < (sha512Pad msg).length := by
  rw [sha512Pad_length]
  omega

theorem sha512Pad_length_ge_128 (msg : ByteString) : 128 ≤ (sha512Pad msg).length := by
  have hpos : 0 < (sha512Pad msg).length := sha512Pad_length_pos msg
  have hdvd : 128 ∣ (sha512Pad msg).length :=
    Nat.dvd_of_mod_eq_zero (sha512Pad_length_mod msg)
  exact Nat.le_of_dvd hpos hdvd

/-- The 128-bit length field is exact on the FIPS 180-4 domain. -/
theorem sha512Pad_bitLength_lt {msg : ByteString} (h : sha512Domain msg) :
    8 * msg.length < 2 ^ 128 := by
  unfold sha512Domain sha512MaxMessageBits at h
  norm_num at h ⊢
  omega

/-! ## Block decomposition -/

/-- The `i`-th 128-byte block of `bs`. -/
def sha512BlockAt (bs : ByteString) (i : Nat) : ByteString :=
  (bs.drop (128 * i)).take 128

/-- Split `bs` into `bs.length / 128` blocks of 128 bytes.  The caller is
expected to use a padded message, whose length is a multiple of 128. -/
def sha512Blocks (bs : ByteString) : List ByteString :=
  (List.range (bs.length / 128)).map (sha512BlockAt bs)

theorem sha512Blocks_length (bs : ByteString) :
    (sha512Blocks bs).length = bs.length / 128 := by
  simp [sha512Blocks]

theorem sha512BlockAt_length {bs : ByteString} (hmod : bs.length % 128 = 0)
    {i : Nat} (hi : i < bs.length / 128) :
    (sha512BlockAt bs i).length = 128 := by
  unfold sha512BlockAt
  simp only [List.length_take, List.length_drop]
  have hle : 128 ≤ bs.length - 128 * i := by
    have hdiv : i + 1 ≤ bs.length / 128 := Nat.succ_le_of_lt hi
    have hmul : 128 * (i + 1) ≤ 128 * (bs.length / 128) :=
      Nat.mul_le_mul_left 128 hdiv
    have hdecomp : 128 * (bs.length / 128) = bs.length := by
      have h := Nat.div_add_mod bs.length 128
      omega
    omega
  rw [Nat.min_eq_left hle]

theorem sha512Blocks_forall_length (msg : ByteString) :
    ∀ block ∈ sha512Blocks (sha512Pad msg), block.length = 128 := by
  intro block hblock
  simp only [sha512Blocks, List.mem_map, List.mem_range] at hblock
  obtain ⟨i, hi, rfl⟩ := hblock
  exact sha512BlockAt_length (sha512Pad_length_mod msg) hi

theorem sha512Blocks_nonempty (msg : ByteString) :
    sha512Blocks (sha512Pad msg) ≠ [] := by
  have hlen : (sha512Blocks (sha512Pad msg)).length ≠ 0 := by
    rw [sha512Blocks_length]
    have hge : 128 ≤ (sha512Pad msg).length := sha512Pad_length_ge_128 msg
    have : 0 < (sha512Pad msg).length / 128 := Nat.div_pos hge (by norm_num)
    omega
  intro h
  rw [h] at hlen
  simp at hlen

/-! ## Message schedule -/

/-- `Σ0(x) = ROTR^28(x) ⊕ ROTR^34(x) ⊕ ROTR^39(x)`. -/
def bigSigma0 (x : Word) : Word :=
  x.rotateRight 28 ^^^ x.rotateRight 34 ^^^ x.rotateRight 39

/-- `Σ1(x) = ROTR^14(x) ⊕ ROTR^18(x) ⊕ ROTR^41(x)`. -/
def bigSigma1 (x : Word) : Word :=
  x.rotateRight 14 ^^^ x.rotateRight 18 ^^^ x.rotateRight 41

/-- `σ0(x) = ROTR^1(x) ⊕ ROTR^8(x) ⊕ SHR^7(x)`. -/
def smallSigma0 (x : Word) : Word :=
  x.rotateRight 1 ^^^ x.rotateRight 8 ^^^ (x >>> 7)

/-- `σ1(x) = ROTR^19(x) ⊕ ROTR^61(x) ⊕ SHR^6(x)`. -/
def smallSigma1 (x : Word) : Word :=
  x.rotateRight 19 ^^^ x.rotateRight 61 ^^^ (x >>> 6)

/-- Parse a 128-byte block into 16 big-endian 64-bit words. -/
def sha512BlockWords (block : ByteString) : List Word :=
  (List.range 16).map (fun i => wordOfBytesBE ((block.drop (8 * i)).take 8))

theorem sha512BlockWords_length (block : ByteString) :
    (sha512BlockWords block).length = 16 := by
  simp [sha512BlockWords]

/-- The next message-schedule word from the current prefix `w`:
`σ1(w[t-2]) + w[t-7] + σ0(w[t-15]) + w[t-16]` with `t = w.length`.
Out-of-range lookups (only possible before the schedule reaches length 16) use
the default `0`; the SHA-512 schedule starts from exactly 16 words. -/
def sha512MessageNext (w : List Word) : Word :=
  let l := w.length
  smallSigma1 (w.getD (l - 2) 0) + w.getD (l - 7) 0 +
    smallSigma0 (w.getD (l - 15) 0) + w.getD (l - 16) 0

/-- Extend a message-schedule prefix by `n` words. -/
def sha512Extend (w : List Word) : Nat → List Word
  | 0 => w
  | n + 1 => sha512Extend (w ++ [sha512MessageNext w]) n

theorem sha512Extend_length (w : List Word) (n : Nat) :
    (sha512Extend w n).length = w.length + n := by
  induction n generalizing w with
  | zero => rfl
  | succ n ih =>
      simp [sha512Extend, ih, Nat.add_assoc, Nat.add_comm]

/-- The 80-word message schedule of FIPS 180-4.  It is defined for a prefix of
at most 80 words; a 16-word block prefix yields length 80. -/
def sha512MessageSchedule (w : List Word) : List Word :=
  sha512Extend w (80 - w.length)

theorem sha512MessageSchedule_length {w : List Word} (h : w.length ≤ 80) :
    (sha512MessageSchedule w).length = 80 := by
  unfold sha512MessageSchedule
  rw [sha512Extend_length]
  omega

theorem sha512Schedule_of_block (block : ByteString) :
    (sha512MessageSchedule (sha512BlockWords block)).length = 80 := by
  apply sha512MessageSchedule_length
  rw [sha512BlockWords_length]
  norm_num

/-! ## Compression function -/

/-- The working variables of one SHA-512 compression invocation. -/
structure SHA512State where
  /-- Working variable `a`. -/
  a : Word
  /-- Working variable `b`. -/
  b : Word
  /-- Working variable `c`. -/
  c : Word
  /-- Working variable `d`. -/
  d : Word
  /-- Working variable `e`. -/
  e : Word
  /-- Working variable `f`. -/
  f : Word
  /-- Working variable `g`. -/
  g : Word
  /-- Working variable `h`. -/
  h : Word

/-- `Ch(x,y,z) = (x ∧ y) ⊕ (¬x ∧ z)`. -/
def chooseWord (x y z : Word) : Word :=
  (x &&& y) ^^^ ((~~~x) &&& z)

/-- `Maj(x,y,z) = (x ∧ y) ⊕ (x ∧ z) ⊕ (y ∧ z)`. -/
def majorityWord (x y z : Word) : Word :=
  (x &&& y) ^^^ (x &&& z) ^^^ (y &&& z)

/-- The FIPS 180-4 SHA-512 round constants `K[0..79]`. -/
def sha512RoundConstants : List Word :=
  [ 0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc,
    0x3956c25bf348b538, 0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118,
    0xd807aa98a3030242, 0x12835b0145706fbe, 0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2,
    0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235, 0xc19bf174cf692694,
    0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
    0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5,
    0x983e5152ee66dfab, 0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4,
    0xc6e00bf33da88fc2, 0xd5a79147930aa725, 0x06ca6351e003826f, 0x142929670a0e6e70,
    0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed, 0x53380d139d95b3df,
    0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30,
    0xd192e819d6ef5218, 0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8,
    0x19a4c116b8d2d0c8, 0x1e376c085141ab53, 0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8,
    0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373, 0x682e6ff3d6b2b8a3,
    0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b,
    0xca273eceea26619c, 0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178,
    0x06f067aa72176fba, 0x0a637dc5a2c898a6, 0x113f9804bef90dae, 0x1b710b35131c471b,
    0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc, 0x431d67c49c100d4c,
    0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817 ]

theorem sha512RoundConstants_length : sha512RoundConstants.length = 80 := by
  decide

/-- The SHA-512 initial hash value `H^(0)`. -/
def sha512InitialState : SHA512State :=
  { a := 0x6a09e667f3bcc908
    b := 0xbb67ae8584caa73b
    c := 0x3c6ef372fe94f82b
    d := 0xa54ff53a5f1d36f1
    e := 0x510e527fade682d1
    f := 0x9b05688c2b3e6c1f
    g := 0x1f83d9abfb41bd6b
    h := 0x5be0cd19137e2179 }

/-- One SHA-512 round with message word `w` and round constant `k`. -/
def sha512Round (s : SHA512State) (w k : Word) : SHA512State :=
  let t1 := s.h + bigSigma1 s.e + chooseWord s.e s.f s.g + k + w
  let t2 := bigSigma0 s.a + majorityWord s.a s.b s.c
  { a := t1 + t2
    b := s.a
    c := s.b
    d := s.c
    e := s.d + t1
    f := s.e
    g := s.f
    h := s.g }

/-- Apply a list of round/message-word pairs.  The schedule and constant list
both have length 80, so every pair is consumed in `sha512Compress`. -/
def sha512Rounds (s : SHA512State) : List (Word × Word) → SHA512State
  | [] => s
  | (w, k) :: rest => sha512Rounds (sha512Round s w k) rest

/-- Pair the 80 schedule words with the 80 round constants. -/
def sha512RoundPairs (ws : List Word) : List (Word × Word) :=
  List.zip ws sha512RoundConstants

theorem sha512RoundPairs_length {ws : List Word} (h : ws.length = 80) :
    (sha512RoundPairs ws).length = 80 := by
  simp [sha512RoundPairs, List.length_zip, h, sha512RoundConstants_length]

/-- The SHA-512 compression function: expand one 128-byte block, run the 80
rounds, and add the working variables to the chaining value. -/
def sha512Compress (cv : SHA512State) (block : ByteString) : SHA512State :=
  let ws := sha512MessageSchedule (sha512BlockWords block)
  let st := sha512Rounds cv (sha512RoundPairs ws)
  { a := cv.a + st.a
    b := cv.b + st.b
    c := cv.c + st.c
    d := cv.d + st.d
    e := cv.e + st.e
    f := cv.f + st.f
    g := cv.g + st.g
    h := cv.h + st.h }

/-- Chain the compression function over a list of blocks. -/
def sha512FoldBlocks (cv : SHA512State) : List ByteString → SHA512State
  | [] => cv
  | block :: rest => sha512FoldBlocks (sha512Compress cv block) rest

/-- The digest state after padding, block decomposition and compression. -/
def sha512DigestState (msg : ByteString) : SHA512State :=
  sha512FoldBlocks sha512InitialState (sha512Blocks (sha512Pad msg))

/-- Encode the eight digest state words as 64 big-endian bytes. -/
def sha512StateBytes (s : SHA512State) : ByteString :=
  bytesOfWordBE s.a ++ bytesOfWordBE s.b ++ bytesOfWordBE s.c ++ bytesOfWordBE s.d ++
    bytesOfWordBE s.e ++ bytesOfWordBE s.f ++ bytesOfWordBE s.g ++ bytesOfWordBE s.h

theorem sha512StateBytes_length (s : SHA512State) :
    (sha512StateBytes s).length = 64 := by
  simp [sha512StateBytes, bytesOfWordBE_length]

/-- The concrete SHA-512 function on finite byte strings. -/
def sha512 (msg : ByteString) : ByteString :=
  sha512StateBytes (sha512DigestState msg)

theorem sha512_length (msg : ByteString) : (sha512 msg).length = 64 := by
  unfold sha512
  exact sha512StateBytes_length _

/-- The concrete SHA-512 function packaged as the interface used by the EdDSA
models.  The interface asks for 64 output bytes on `sha512Domain`; the
concrete function has 64 output bytes on every byte string. -/
def sha512Interface : SHA512Interface where
  hash := sha512
  hash_length := by
    intro msg _
    rw [sha512_length, sha512DigestBytes_eq]

@[simp] theorem sha512Interface_hash (msg : ByteString) :
    sha512Interface.hash msg = sha512 msg := rfl

end NexusForce.Crypto.Sha512
