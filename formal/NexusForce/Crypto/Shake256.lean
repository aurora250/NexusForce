import Mathlib
import NexusForce.Crypto.HashSpec

/-!
# SHAKE256 functional model (FIPS 202)

This module supplies a computable, concrete SHAKE256 model for the M2 hash
dependency.  The complete FIPS 202 sponge is defined:

* the 1600-bit Keccak state as 25 lanes of 64 bits, indexed by `x + 5*y`;
* Keccak-f[1600] with 24 rounds, each consisting of θ, ρ, π, χ and ι, using
  the standard rotation offsets and round constants;
* SHAKE256 parameters: rate 1088 bits = 136 bytes (17 lanes), capacity
  512 bits = 64 bytes (8 lanes);
* SHAKE domain separation and pad10*1: the message is followed by the byte
  `0x1F` (domain bits `1111` and the first pad bit) and then zeros up to the
  rate boundary, with the final pad bit in the last byte of the final rate
  block (so the byte is `0x9F` when the suffix fills the block);
* absorption by XORing each rate block into the state and applying
  Keccak-f[1600], and squeezing rate-sized blocks (with a final permutation
  between blocks) until exactly the requested number of output bytes exists.

The proved structural contract is the output-length contract of the
`HashSpec.SHAKE256Interface`: `shake256 msg outLen` has exactly `outLen` bytes
for every message and every requested length.  The padding and block
decomposition lemmas (rate-divisible padded length, 136-byte blocks), the
rate/capacity lane counts and the permutation's 24 round constants are also
proved.  `shake256Interface` packages the concrete function as the existing
interface.

## What is not proved

* There is no kernel-checked proof that the definitions below agree with the
  prose of FIPS 202, with a test vector, or with the C++ implementation.  The
  digest *contents* are given by the concrete definitions here rather than by
  an assumption, but no cryptographic security property (collision or
  preimage resistance, etc.) is claimed.  The implementation is not refined
  and no constant-time property is proved.
* SHAKE256 callers in `Ed448.lean` still take an explicit
  `HashSpec.SHAKE256Interface` parameter; this module only provides a concrete
  witness for that parameter.
-/

namespace NexusForce.Crypto.Shake256

open NexusForce.Crypto.HashSpec

/-! ## The Keccak state and lane indexing -/

/-- A 64-bit Keccak lane. -/
abbrev Lane := BitVec 64

/-- The 1600-bit Keccak state: 25 lanes, indexed by `x + 5*y` with
`x, y ∈ {0,1,2,3,4}`.  The state is a materialized vector (rather than a
function) so that the concrete evaluation of `keccakF` shares the lanes of
each round. -/
abbrev State := Vector Lane 25

/-- The all-zero initial state. -/
def zeroState : State := Vector.ofFn (fun _ => 0)

/-- Index of the lane at coordinates `(x, y)`.  Coordinates are reduced modulo
25; all callers pass coordinates in `{0,1,2,3,4}`. -/
def laneIndex (x y : Nat) : Fin 25 :=
  ⟨(x + 5 * y) % 25, Nat.mod_lt _ (by norm_num)⟩

/-- Read lane `(x, y)`. -/
def getLane (s : State) (x y : Nat) : Lane := s.get (laneIndex x y)

/-- Replace one lane of the state. -/
def setLane (s : State) (i : Fin 25) (v : Lane) : State :=
  s.set i.val v i.isLt

/-! ## Keccak-f[1600] -/

/-- Column parity `C[x] = A[x,0] ⊕ ... ⊕ A[x,4]`. -/
def columnParity (s : State) (x : Nat) : Lane :=
  getLane s x 0 ^^^ getLane s x 1 ^^^ getLane s x 2 ^^^ getLane s x 3 ^^^
    getLane s x 4

/-- The θ step: `A'[x,y] = A[x,y] ⊕ D[x]` with
`D[x] = C[x-1] ⊕ ROTL(C[x+1], 1)`. -/
def theta (s : State) : State :=
  Vector.ofFn (fun i =>
    let x := i.val % 5
    s.get i ^^^ (columnParity s ((x + 4) % 5) ^^^
      (columnParity s ((x + 1) % 5)).rotateLeft 1))

/-- The ρ rotation offset of lane `(x, y)` in row-major `x + 5*y` order. -/
def rhoOffset (i : Fin 25) : Nat :=
  ([ 0, 1, 62, 28, 27,
     36, 44, 6, 55, 20,
     3, 10, 43, 25, 39,
     41, 45, 15, 21, 8,
     18, 2, 61, 56, 14 ] : List Nat).getD i.val 0

/-- ρ followed by π.  FIPS 202 maps a source lane `(x, y)` to destination
`(x', y') = (y, 2x + 3y)` with a left rotation by `rhoOffset` of the source.  Here we
compute the source of each destination: given `(x', y')`, the source is
`((x' + 3y') mod 5, x')`. -/
def rhoPi (s : State) : State :=
  Vector.ofFn (fun k =>
    let xd := k.val % 5
    let yd := k.val / 5
    let xs := (xd + 3 * yd) % 5
    (getLane s xs xd).rotateLeft (rhoOffset (laneIndex xs xd)))

/-- The χ step: `A'[x,y] = A[x,y] ⊕ (¬A[x+1,y] ∧ A[x+2,y])`. -/
def chi (s : State) : State :=
  Vector.ofFn (fun i =>
    let x := i.val % 5
    let y := i.val / 5
    getLane s x y ^^^
      ((~~~getLane s ((x + 1) % 5) y) &&& getLane s ((x + 2) % 5) y))

/-- The ι step: XOR the round constant into lane `(0, 0)`. -/
def iota (s : State) (rc : Lane) : State :=
  setLane s (laneIndex 0 0) (getLane s 0 0 ^^^ rc)

/-- The 24 Keccak-f[1600] round constants. -/
def sha3RoundConstants : List Lane :=
  [ 0x0000000000000001, 0x0000000000008082, 0x800000000000808a,
    0x8000000080008000, 0x000000000000808b, 0x0000000080000001,
    0x8000000080008081, 0x8000000000008009, 0x000000000000008a,
    0x0000000000000088, 0x0000000080008009, 0x000000008000000a,
    0x000000008000808b, 0x800000000000008b, 0x8000000000008089,
    0x8000000000008003, 0x8000000000008002, 0x8000000000000080,
    0x000000000000800a, 0x800000008000000a, 0x8000000080008081,
    0x8000000000008080, 0x0000000080000001, 0x8000000080008008 ]

theorem sha3RoundConstants_length : sha3RoundConstants.length = 24 := by
  decide

/-- One Keccak-f[1600] round. -/
def keccakRound (rc : Lane) (s : State) : State :=
  iota (chi (rhoPi (theta s))) rc

/-- Keccak-f[1600]: the 24 rounds are applied in order. -/
def keccakF (s : State) : State :=
  sha3RoundConstants.foldl (fun st rc => keccakRound rc st) s

/-! ## Rate and byte/lane conversion -/

/-- Number of lanes absorbed per rate block: 136 bytes / 8 = 17. -/
def shake256RateLanes : Nat := 17

/-- Number of capacity lanes: 64 bytes / 8 = 8. -/
def shake256CapacityLanes : Nat := 8

theorem shake256RateLanes_eq : shake256RateLanes = shake256RateBytes / 8 := rfl

theorem shake256CapacityLanes_eq : shake256CapacityLanes = shake256CapacityBytes / 8 := rfl

theorem shake256RateLanes_add_capacityLanes :
    shake256RateLanes + shake256CapacityLanes = 25 := rfl

/-- Little-endian decoding of bytes into a lane.  The first byte is the least
significant byte, as required by FIPS 202. -/
def laneOfBytesLE (bs : ByteString) : Lane :=
  bs.foldr (fun b acc => (acc <<< 8) + BitVec.ofNat 64 b.toNat) 0

/-- Little-endian encoding of one byte of a lane. -/
def laneByteLE (w : Lane) (j : Nat) : UInt8 :=
  UInt8.ofNat ((w.toNat / 256 ^ j) % 256)

/-- Little-endian serialization of the first `n` bytes of a state, starting
at lane `0`.  For `n = shake256RateBytes` this is exactly the rate block. -/
def stateToBytes (s : State) (n : Nat) : ByteString :=
  (List.range n).map (fun i =>
    let laneIdx := i / 8
    laneByteLE (getLane s (laneIdx % 5) (laneIdx / 5)) (i % 8))

theorem stateToBytes_length (s : State) (n : Nat) :
    (stateToBytes s n).length = n := by
  simp [stateToBytes]

/-- The lane read from a rate block for state lane `i`; capacity lanes read
zero.  The block supplies bytes `8*i .. 8*i+7` in little-endian order. -/
def shakeBlockLane (block : ByteString) (i : Fin 25) : Lane :=
  if i.val < shake256RateLanes then
    laneOfBytesLE ((block.drop (8 * i.val)).take 8)
  else 0

/-- XOR one rate block into the state. -/
def shakeXorBlock (s : State) (block : ByteString) : State :=
  Vector.ofFn (fun i => s.get i ^^^ shakeBlockLane block i)

/-! ## Padding -/

/-- Number of zero bytes between the `0x1F` domain-separation/pad byte and the
final `0x80` pad byte.  It is the least non-negative integer such that the
padded length is a multiple of the rate. -/
def shakePadZeros (L : Nat) : Nat :=
  (shake256RateBytes - (L + 1) % shake256RateBytes) % shake256RateBytes

/-- SHAKE pad10*1 suffix: `0x1F`, `k-1` zero bytes, and the final `0x80`.
When `k = 0`, the domain byte and the final pad bit share one byte (`0x9F`). -/
def shakePadSuffix (L : Nat) : ByteString :=
  let k := shakePadZeros L
  if k = 0 then [0x9F]
  else [0x1F] ++ List.replicate (k - 1) (0 : UInt8) ++ [0x80]

/-- SHAKE256 padding of a message. -/
def shakePad (msg : ByteString) : ByteString :=
  msg ++ shakePadSuffix msg.length

theorem shakePadZeros_spec (L : Nat) :
    (L + 1 + shakePadZeros L) % shake256RateBytes = 0 := by
  unfold shakePadZeros shake256RateBytes
  omega

theorem shakePadZeros_lt (L : Nat) : shakePadZeros L < shake256RateBytes := by
  unfold shakePadZeros
  exact Nat.mod_lt _ (by norm_num [shake256RateBytes])

theorem shakePadSuffix_length (L : Nat) :
    (shakePadSuffix L).length = 1 + shakePadZeros L := by
  unfold shakePadSuffix
  dsimp only
  split
  · rename_i h
    simp [h]
  · rename_i h
    have hpos : 0 < shakePadZeros L := Nat.pos_of_ne_zero h
    simp
    omega

theorem shakePad_length (msg : ByteString) :
    (shakePad msg).length = msg.length + 1 + shakePadZeros msg.length := by
  simp [shakePad, shakePadSuffix_length]
  omega

theorem shakePad_length_mod (msg : ByteString) :
    (shakePad msg).length % shake256RateBytes = 0 := by
  rw [shakePad_length]
  exact shakePadZeros_spec msg.length

theorem shakePad_length_pos (msg : ByteString) : 0 < (shakePad msg).length := by
  rw [shakePad_length]
  omega

theorem shakePad_length_ge_rate (msg : ByteString) :
    shake256RateBytes ≤ (shakePad msg).length := by
  have hpos : 0 < (shakePad msg).length := shakePad_length_pos msg
  have hdvd : shake256RateBytes ∣ (shakePad msg).length :=
    Nat.dvd_of_mod_eq_zero (shakePad_length_mod msg)
  exact Nat.le_of_dvd hpos hdvd

/-! ## Rate blocks and absorption -/

/-- The `i`-th rate-sized block of `bs`. -/
def shakeBlockAt (bs : ByteString) (i : Nat) : ByteString :=
  (bs.drop (shake256RateBytes * i)).take shake256RateBytes

/-- Split `bs` into `bs.length / shake256RateBytes` rate blocks.  The caller
is expected to use a padded message whose length is rate-divisible. -/
def shakeBlocks (bs : ByteString) : List ByteString :=
  (List.range (bs.length / shake256RateBytes)).map (shakeBlockAt bs)

theorem shakeBlocks_length (bs : ByteString) :
    (shakeBlocks bs).length = bs.length / shake256RateBytes := by
  simp [shakeBlocks]

theorem shakeBlockAt_length {bs : ByteString}
    (hmod : bs.length % shake256RateBytes = 0)
    {i : Nat} (hi : i < bs.length / shake256RateBytes) :
    (shakeBlockAt bs i).length = shake256RateBytes := by
  unfold shakeBlockAt
  simp only [List.length_take, List.length_drop]
  unfold shake256RateBytes at hmod hi ⊢
  have hle : 136 ≤ bs.length - 136 * i := by
    have hdiv : i + 1 ≤ bs.length / 136 := Nat.succ_le_of_lt hi
    have hmul : 136 * (i + 1) ≤ 136 * (bs.length / 136) :=
      Nat.mul_le_mul_left 136 hdiv
    have hdecomp : 136 * (bs.length / 136) = bs.length := by
      have h := Nat.div_add_mod bs.length 136
      omega
    omega
  rw [Nat.min_eq_left hle]

theorem shakeBlocks_forall_length (msg : ByteString) :
    ∀ block ∈ shakeBlocks (shakePad msg), block.length = shake256RateBytes := by
  intro block hblock
  simp only [shakeBlocks, List.mem_map, List.mem_range] at hblock
  obtain ⟨i, hi, rfl⟩ := hblock
  exact shakeBlockAt_length (shakePad_length_mod msg) hi

theorem shakeBlocks_nonempty (msg : ByteString) :
    shakeBlocks (shakePad msg) ≠ [] := by
  have hlen : (shakeBlocks (shakePad msg)).length ≠ 0 := by
    rw [shakeBlocks_length]
    have hge : shake256RateBytes ≤ (shakePad msg).length := shakePad_length_ge_rate msg
    have hpos : 0 < (shakePad msg).length / shake256RateBytes :=
      Nat.div_pos hge (by norm_num [shake256RateBytes])
    omega
  intro h
  rw [h] at hlen
  simp at hlen

/-- Absorb a list of rate blocks, permuting after each block. -/
def shakeAbsorbBlocks (s : State) : List ByteString → State
  | [] => s
  | block :: rest => shakeAbsorbBlocks (keccakF (shakeXorBlock s block)) rest

/-- Absorb the padded message. -/
def shakeState (msg : ByteString) : State :=
  shakeAbsorbBlocks zeroState (shakeBlocks (shakePad msg))

/-! ## Squeezing -/

/-- Squeeze `n` rate-sized output blocks: the current state is emitted, then
Keccak-f is applied before the next block. -/
def shakeSqueezeBlocks (s : State) : Nat → ByteString
  | 0 => []
  | n + 1 => stateToBytes s shake256RateBytes ++
      shakeSqueezeBlocks (keccakF s) n

theorem shakeSqueezeBlocks_length (s : State) (n : Nat) :
    (shakeSqueezeBlocks s n).length = n * shake256RateBytes := by
  induction n generalizing s with
  | zero => rfl
  | succ n ih =>
      simp only [shakeSqueezeBlocks, List.length_append, stateToBytes_length, ih,
        Nat.succ_mul]
      omega

/-- The concrete SHAKE256 extendable-output function: absorb `msg`, then
squeeze `outLen` bytes.  The first `outLen / rate` full blocks use states
`s, F(s), ..., F^(q-1)(s)`; a final partial block (if any) uses `F^q(s)`. -/
def shake256 (msg : ByteString) (outLen : Nat) : ByteString :=
  let s := shakeState msg
  let q := outLen / shake256RateBytes
  let r := outLen % shake256RateBytes
  shakeSqueezeBlocks s q ++
    (stateToBytes ((keccakF)^[q] s) shake256RateBytes).take r

theorem shake256_length (msg : ByteString) (outLen : Nat) :
    (shake256 msg outLen).length = outLen := by
  unfold shake256
  simp only [List.length_append, List.length_take, shakeSqueezeBlocks_length,
    stateToBytes_length]
  unfold shake256RateBytes
  have hlt : outLen % 136 < 136 := Nat.mod_lt _ (by norm_num)
  rw [Nat.min_eq_left (Nat.le_of_lt hlt)]
  have hdecomp := Nat.div_add_mod outLen 136
  omega

theorem shake256_zero (msg : ByteString) : shake256 msg 0 = [] := by
  apply List.eq_nil_of_length_eq_zero
  rw [shake256_length]

/-- The concrete SHAKE256 function packaged as the interface used by the
Ed448 model.  SHAKE256 accepts every finite byte string and the concrete
function honours every requested output length. -/
def shake256Interface : SHAKE256Interface where
  hash := shake256
  hash_length := fun msg outLen => shake256_length msg outLen

@[simp] theorem shake256Interface_hash (msg : ByteString) (outLen : Nat) :
    shake256Interface.hash msg outLen = shake256 msg outLen := rfl

end NexusForce.Crypto.Shake256
