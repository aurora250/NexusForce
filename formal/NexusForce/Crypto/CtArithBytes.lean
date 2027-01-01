import NexusForce.Crypto.CtArith

/-!
# Byte conversion reference model for `ct_arith`

This module models the byte conversion routines declared in
`src/core/crypto/ct_arith.hpp`.

* C++ `ct_from_bytes` interprets its input as a big-endian byte string, writes
  it into little-endian 32-bit limbs, zeroes limbs not covered by the input,
  and ignores input bytes whose byte position is at least `4 * count`.
* C++ `ct_to_bytes` emits a big-endian byte string, reading the low bytes of
  the configured limbs and using zero for limb indices at or above `count`.

The models are pure functions over `List Nat` limbs and byte lists, keeping the
public `count`/`bytes` parameters.  `ValidBytes` records the byte-type
invariant (`< 256`) that the C++ `byte_t` inputs always satisfy.

The machine-checked statements are value-level and structural:

* `ct_from_bytes_length`, `ct_from_bytes_valid` and `ct_from_bytes_value`
  state the output length, limb validity, and value
  `bytesToValueBE data % 2^(32 * count)`; the latter is the explicit
  high-byte truncation.
* `ct_from_bytes_drop_high_bytes` shows that bytes above the configured limb
  range do not affect the output.
* `ct_to_bytes_length`, `ct_to_bytes_valid`, `ct_to_bytes_getD` and
  `ct_to_bytes_getD_eq` state the output length, byte range, and per-byte
  specification; `ct_to_bytes_value` gives the big-endian value of the output.
* The `ct_to_bytes_ct_from_bytes*` and `ct_from_bytes_ct_to_bytes*` theorems
  give the round-trip specifications when `bytes` fits inside, exceeds, or
  falls short of the `count` limbs.

This is an M1 model-level result only.  There is no Lean/C++ refinement proof
from the loops in `src/core/crypto/ct_arith.hpp` to these models, and no
machine-code constant-time proof; see
`docs/design/CRYPTO_VERIFICATION_STATUS.md` for the verification status.
-/

namespace NexusForce.Crypto

def ValidBytes (bs : List Nat) : Prop := ∀ b ∈ bs, b < 256

def bytesToValueBE (bs : List Nat) : Nat := Nat.ofDigits 256 bs.reverse

theorem bytesToValueBE_nil : bytesToValueBE [] = 0 := rfl

theorem bytesToValueBE_cons (b : Nat) (bs : List Nat) :
    bytesToValueBE (b :: bs) = bytesToValueBE bs + 256 ^ bs.length * b := by
  unfold bytesToValueBE
  rw [List.reverse_cons, Nat.ofDigits_append]
  simp

theorem bytesToValueBE_lt {bs : List Nat} (h : ValidBytes bs) :
    bytesToValueBE bs < 256 ^ bs.length := by
  unfold bytesToValueBE
  have h' : ValidBytes bs.reverse := by
    intro b hb
    exact h b (List.mem_reverse.mp hb)
  rw [← List.length_reverse]
  exact Nat.ofDigits_lt_base_pow_length (by norm_num) h'

private theorem limbBase_eq_256_pow_four : limbBase = 256 ^ 4 := by
  rw [limbBase, limbBits]
  norm_num

private theorem limbValue_eq_ofDigits (xs : List Nat) :
    limbValue xs = Nat.ofDigits limbBase xs := by
  induction xs with
  | nil => rfl
  | cons x xs ih =>
      simp only [limbValue_cons, ih, Nat.ofDigits_cons]

def bytesToLimb (le : List Nat) (limb : Nat) : Nat :=
  Nat.ofDigits 256 ((le.drop (4 * limb)).take 4)

def ct_from_bytes (count : Nat) (data : List Nat) : List Nat :=
  (List.range count).map (fun limb => bytesToLimb data.reverse limb)

private theorem ofDigits_map_blocks (le : List Nat) (count : Nat) :
    Nat.ofDigits limbBase ((List.range count).map (fun limb => bytesToLimb le limb))
      = Nat.ofDigits 256 (le.take (4 * count)) := by
  induction count generalizing le with
  | zero => simp [bytesToLimb]
  | succ n ih =>
      rw [List.range_succ_eq_map]
      have htail : (List.map (bytesToLimb le) (List.map Nat.succ (List.range n)))
          = (List.range n).map (bytesToLimb (le.drop 4)) := by
        rw [List.map_map]
        apply List.map_congr_left
        intro i hi
        simp only [Function.comp_apply, bytesToLimb]
        congr 2
        rw [List.drop_drop]
        congr 1
        omega
      rw [List.map_cons, htail, Nat.ofDigits_cons]
      have h0 : bytesToLimb le 0 = Nat.ofDigits 256 (le.take 4) := by
        simp [bytesToLimb]
      rw [h0, ih (le.drop 4)]
      by_cases h4 : 4 ≤ le.length
      · have hlen4 : (le.take 4).length = 4 := by
          simp [List.length_take, h4]
        rw [show 4 * (n + 1) = 4 + 4 * n by omega, List.take_add, Nat.ofDigits_append,
          hlen4, limbBase_eq_256_pow_four]
      · have hlt : le.length < 4 := Nat.lt_of_not_ge h4
        have htake : le.take 4 = le := List.take_of_length_le (by omega)
        have hdrop : le.drop 4 = [] := List.drop_eq_nil_of_le (by omega)
        have htakeLong : le.take (4 * (n + 1)) = le := List.take_of_length_le (by omega)
        simp [hdrop, htake, htakeLong]

/-- The value of the output limbs is the big-endian input value reduced modulo
`limbBase ^ count`; this is the explicit high-byte truncation. -/
theorem ct_from_bytes_value (count : Nat) (data : List Nat) (h : ValidBytes data) :
    limbValue (ct_from_bytes count data) = bytesToValueBE data % limbBase ^ count := by
  rw [limbValue_eq_ofDigits]
  unfold ct_from_bytes
  rw [ofDigits_map_blocks]
  unfold bytesToValueBE
  have hrev : ∀ b ∈ data.reverse, b < 256 := by
    intro b hb
    exact h b (List.mem_reverse.mp hb)
  have hmod := Nat.ofDigits_mod_pow_eq_ofDigits_take (p := 256) (i := 4 * count)
    (by norm_num) (digits := data.reverse) hrev
  rw [← hmod, limbBase_eq_256_pow_four, ← pow_mul]

theorem bytesToLimb_lt {le : List Nat} (h : ValidBytes le) (limb : Nat) :
    bytesToLimb le limb < limbBase := by
  unfold bytesToLimb
  have hsub : ∀ x ∈ (le.drop (4 * limb)).take 4, x < 256 := by
    intro x hx
    exact h x (List.mem_of_mem_drop (List.mem_of_mem_take hx))
  have hlt := Nat.ofDigits_lt_base_pow_length (b := 256) (by norm_num) hsub
  have hlen : ((le.drop (4 * limb)).take 4).length ≤ 4 := List.length_take_le _ _
  have hle : 256 ^ ((le.drop (4 * limb)).take 4).length ≤ 256 ^ 4 :=
    Nat.pow_le_pow_right (by norm_num) hlen
  rw [limbBase_eq_256_pow_four]
  exact lt_of_lt_of_le hlt hle

/-- `ct_from_bytes` always returns exactly `count` limbs. -/
theorem ct_from_bytes_length (count : Nat) (data : List Nat) :
    (ct_from_bytes count data).length = count := by
  simp [ct_from_bytes]

/-- The `limb`-th output limb is the four-byte block at byte positions
`4 * limb` through `4 * limb + 3` of the reversed (little-endian) input, or
zero when the limb is outside the configured count. -/
theorem ct_from_bytes_getD (count : Nat) (data : List Nat) (limb : Nat) :
    (ct_from_bytes count data).getD limb 0 =
      if limb < count then bytesToLimb data.reverse limb else 0 := by
  unfold ct_from_bytes
  by_cases hl : limb < count
  · have hlen : limb < ((List.range count).map
        (fun limb => bytesToLimb data.reverse limb)).length := by
      simp [hl]
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hlen]
    simp [hl]
  · have hge : ((List.range count).map
        (fun limb => bytesToLimb data.reverse limb)).length ≤ limb := by
      simp [Nat.le_of_not_lt hl]
    rw [List.getD_eq_default _ _ hge]
    simp [hl]

/-- Every output limb of `ct_from_bytes` is a valid 32-bit limb. -/
theorem ct_from_bytes_valid {count : Nat} {data : List Nat} (h : ValidBytes data) :
    ValidLimbs (ct_from_bytes count data) := by
  unfold ct_from_bytes
  intro x hx
  rcases List.mem_map.mp hx with ⟨limb, _hlimb, rfl⟩
  apply bytesToLimb_lt
  intro b hb
  exact h b (List.mem_reverse.mp hb)

private theorem limbValue_inj {xs ys : List Nat} (hx : ValidLimbs xs) (hy : ValidLimbs ys)
    (hlen : xs.length = ys.length) (hval : limbValue xs = limbValue ys) : xs = ys := by
  apply List.ext_getElem hlen
  intro i hix hiy
  have hgd : ∀ (l : List Nat) (hl : i < l.length), l.getD i 0 = l[i] := by
    intro l hl
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hl]
    rfl
  rw [← hgd xs hix, ← hgd ys hiy, ← limbValue_digit hx i, ← limbValue_digit hy i, hval]

private theorem bytesToLimb_take (le : List Nat) {count limb : Nat} (hl : limb < count) :
    bytesToLimb (le.take (4 * count)) limb = bytesToLimb le limb := by
  unfold bytesToLimb
  rw [List.drop_take, List.take_take]
  have hmin : min 4 (4 * count - 4 * limb) = 4 := by omega
  rw [hmin]

/-- When the input does not reach all configured limb positions, the missing
high bytes are zero and the value is the plain big-endian input value. -/
theorem ct_from_bytes_value_of_length_le {count : Nat} {data : List Nat}
    (hdata : ValidBytes data) (hlen : data.length ≤ 4 * count) :
    limbValue (ct_from_bytes count data) = bytesToValueBE data := by
  rw [ct_from_bytes_value count data hdata]
  have hbase : limbBase ^ count = 256 ^ (4 * count) := by
    rw [limbBase_eq_256_pow_four, ← pow_mul]
  rw [hbase]
  exact Nat.mod_eq_of_lt (lt_of_lt_of_le (bytesToValueBE_lt hdata)
    (Nat.pow_le_pow_right (by norm_num) hlen))

/-- Input bytes at positions `4 * count` and above do not affect the output. -/
theorem ct_from_bytes_drop_high_bytes (count : Nat) (data : List Nat)
    (hbytes : 4 * count ≤ data.length) :
    ct_from_bytes count data =
      ct_from_bytes count (data.drop (data.length - 4 * count)) := by
  unfold ct_from_bytes
  have hrev : (data.drop (data.length - 4 * count)).reverse
      = data.reverse.take (4 * count) := by
    rw [List.reverse_drop]
    congr 1
    omega
  rw [hrev]
  apply List.map_congr_left
  intro limb hmem
  have hl : limb < count := by
    have := List.mem_range.mp hmem
    exact this
  exact (bytesToLimb_take (le := data.reverse) (count := count) (limb := limb) hl).symm

private theorem list_eq_of_getD {xs ys : List Nat} (hlen : xs.length = ys.length)
    (h : ∀ i, xs.getD i 0 = ys.getD i 0) : xs = ys := by
  apply List.ext_getElem hlen
  intro i hx hy
  have hi := h i
  have hx' : xs.getD i 0 = xs[i] := by
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hx]
    rfl
  have hy' : ys.getD i 0 = ys[i] := by
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hy]
    rfl
  rw [← hx', ← hy', hi]

private theorem getD_map_range {f : Nat → Nat} {n i : Nat} :
    ((List.range n).map f).getD i 0 = if i < n then f i else 0 := by
  by_cases hi : i < n
  · have hlen : i < ((List.range n).map f).length := by simp [hi]
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hlen]
    simp [hi]
  · have hge : ((List.range n).map f).length ≤ i := by simp [Nat.le_of_not_lt hi]
    rw [List.getD_eq_default _ _ hge]
    simp [hi]

private theorem getD_digitsAppend (base n v i : Nat) :
    (Nat.digitsAppend base n v).getD i 0 = (base.digits v).getD i 0 := by
  unfold Nat.digitsAppend
  by_cases hi : i < (base.digits v).length
  · rw [List.getD_append _ _ _ _ hi]
  · have hge : (base.digits v).length ≤ i := Nat.le_of_not_lt hi
    rw [List.getD_eq_getElem?_getD, List.getElem?_append]
    simp only [hi, ite_false]
    by_cases hk : i - (base.digits v).length < n - (base.digits v).length
    · rw [List.getElem?_eq_getElem (by simpa using hk)]
      simp
      rw [List.getElem?_eq_none hge]
      rfl
    · rw [List.getElem?_eq_none (by simpa using Nat.le_of_not_lt hk)]
      simp
      rw [List.getElem?_eq_none hge]
      rfl

private theorem div_mod_base_eq_mod_div_pow (v base n i : Nat) (hi : i < n) (hb : 0 < base) :
    (v / base ^ i) % base = (v % base ^ n / base ^ i) % base := by
  let r := v % base ^ n
  let q := v / base ^ n
  have hv : v = r + base ^ n * q := (Nat.mod_add_div v (base ^ n)).symm
  have hdiv : v / base ^ i = r / base ^ i + base ^ (n - i) * q := by
    calc
      v / base ^ i = (r + base ^ n * q) / base ^ i := by rw [hv]
      _ = (r + base ^ i * (base ^ (n - i) * q)) / base ^ i := by
            congr 1
            rw [show base ^ n = base ^ i * base ^ (n - i) by
              rw [← pow_add]
              congr 1
              omega]
            ring
      _ = r / base ^ i + base ^ (n - i) * q :=
            Nat.add_mul_div_left r (base ^ (n - i) * q) (pow_pos hb i)
  rw [hdiv]
  have hpos : 0 < n - i := by omega
  obtain ⟨k, hk⟩ : ∃ k, n - i = k + 1 := Nat.exists_eq_succ_of_ne_zero (by omega)
  rw [hk, pow_succ]
  rw [show base ^ k * base * q = base * (base ^ k * q) by ring]
  rw [Nat.add_mul_mod_self_left]

private theorem ofDigits_map_div_mod (base v n : Nat) (hb : 2 ≤ base) :
    Nat.ofDigits base ((List.range n).map (fun i => (v / base ^ i) % base)) = v % base ^ n := by
  have hbpos : 0 < base := by omega
  set v0 := v % base ^ n with hv0def
  have hv0 : v0 < base ^ n := by
    rw [hv0def]
    exact Nat.mod_lt _ (pow_pos hbpos n)
  have hmap : (List.range n).map (fun i => (v / base ^ i) % base)
      = (List.range n).map (fun i => (v0 / base ^ i) % base) := by
    apply List.ext_getElem
    · simp
    · intro i h1 h2
      simp only [List.getElem_map, List.getElem_range]
      have hi : i < n := by simpa using h1
      exact div_mod_base_eq_mod_div_pow v base n i hi hbpos
  rw [hmap]
  have hdlen : (base.digits v0).length ≤ n :=
    (Nat.digits_length_le_iff (by omega) v0).mpr hv0
  have hdaplen : (Nat.digitsAppend base n v0).length = n :=
    Nat.length_digitsAppend (by omega) n hv0
  have hlist : (List.range n).map (fun i => (v0 / base ^ i) % base)
      = Nat.digitsAppend base n v0 := by
    apply list_eq_of_getD
    · rw [hdaplen]
      simp
    · intro i
      rw [getD_map_range]
      rw [show (Nat.digitsAppend base n v0).getD i 0
          = (base.digits v0).getD i 0 from getD_digitsAppend base n v0 i]
      by_cases hi : i < n
      · simp [hi]
        exact (Nat.getD_digits v0 i hb).symm
      · simp [hi]
        have hge : (base.digits v0).length ≤ i := by omega
        exact (List.getD_eq_default _ _ hge).symm
  rw [hlist]
  unfold Nat.digitsAppend
  rw [Nat.ofDigits_append_replicate_zero, Nat.ofDigits_digits]

/-! ### Little-endian byte extraction -/

/-- The byte slot at `position` (least-significant byte is position zero) of the
first `count` limbs of `value`, mirroring the C++ `ct_to_bytes` indexing. -/
def toByteAt (value : List Nat) (count position : Nat) : Nat :=
  let limb := position / 4
  let current := if limb < count then value.getD limb 0 else 0
  (current >>> (8 * (position % 4))) &&& 255

/-- C++ `ct_to_bytes`: produce `bytes` big-endian bytes from the low bytes of
`value`, treating limbs at or above `count` as zero. -/
def ct_to_bytes (bytes count : Nat) (value : List Nat) : List Nat :=
  ((List.range bytes).map (fun position => toByteAt value count position)).reverse

private theorem shift_and_mask_eq_div_mod (x r : Nat) :
    (x >>> (8 * r)) &&& 255 = (x / 256 ^ r) % 256 := by
  have hpow : 2 ^ (8 * r) = 256 ^ r := by
    rw [show (256 : Nat) = 2 ^ 8 by norm_num, ← pow_mul]
  have h255 : (255 : Nat) = 2 ^ 8 - 1 := by norm_num
  rw [Nat.shiftRight_eq_div_pow, hpow, h255, Nat.and_two_pow_sub_one_eq_mod]

private theorem limb_digit_byte (value position : Nat) :
    ((value / limbBase ^ (position / 4)) % limbBase / 256 ^ (position % 4)) % 256
      = (value / 256 ^ position) % 256 := by
  let q := position / 4
  let r := position % 4
  have hr : r < 4 := Nat.mod_lt _ (by norm_num)
  have hp : position = 4 * q + r := by
    have := Nat.div_add_mod position 4
    dsimp [q, r]
    omega
  rw [show position / 4 = q from rfl, show position % 4 = r from rfl]
  rw [hp, limbBase_eq_256_pow_four, ← pow_mul]
  have hpow : 256 ^ 4 = 256 ^ r * 256 ^ (4 - r) := by
    rw [← pow_add]
    congr 1
    omega
  rw [hpow, Nat.mod_mul_right_div_self, Nat.div_div_eq_div_mul, ← pow_add]
  have hdvd : 256 ∣ 256 ^ (4 - r) := by
    have hle : 1 ≤ 4 - r := by omega
    have := Nat.pow_dvd_pow 256 hle
    simpa using this
  rw [Nat.mod_mod_of_dvd _ hdvd]

/-- For a valid limb list, one byte slot is the corresponding byte of
`limbValue value`. -/
theorem toByteAt_eq (value : List Nat) (count position : Nat)
    (hlen : value.length = count) (hv : ValidLimbs value) :
    toByteAt value count position = (limbValue value / 256 ^ position) % 256 := by
  unfold toByteAt
  by_cases hlimb : position / 4 < count
  · simp only [hlimb, ite_true]
    rw [shift_and_mask_eq_div_mod, ← limbValue_digit hv (position / 4)]
    exact limb_digit_byte (limbValue value) position
  · simp only [hlimb, ite_false]
    have hc : count ≤ position / 4 := Nat.le_of_not_lt hlimb
    have hge : 4 * count ≤ position := by
      have := (Nat.le_div_iff_mul_le (k := 4) (by norm_num : 0 < 4)).mp hc
      omega
    have hvbound : limbValue value < limbBase ^ count := by
      have h := limbValue_lt_pow hv
      simpa [hlen] using h
    have hpowle : limbBase ^ count ≤ 256 ^ position := by
      rw [limbBase_eq_256_pow_four, ← pow_mul]
      exact Nat.pow_le_pow_right (by norm_num) hge
    have hlt : limbValue value < 256 ^ position := lt_of_lt_of_le hvbound hpowle
    rw [Nat.div_eq_of_lt hlt]
    simp

/-- `ct_to_bytes` always returns exactly `bytes` bytes. -/
theorem ct_to_bytes_length (bytes count : Nat) (value : List Nat) :
    (ct_to_bytes bytes count value).length = bytes := by
  simp [ct_to_bytes]

/-- Every output element of `ct_to_bytes` is a valid byte. -/
theorem ct_to_bytes_valid (bytes count : Nat) (value : List Nat) :
    ValidBytes (ct_to_bytes bytes count value) := by
  unfold ct_to_bytes
  intro b hb
  rw [List.mem_reverse] at hb
  rcases List.mem_map.mp hb with ⟨position, _hpos, rfl⟩
  unfold toByteAt
  exact lt_of_le_of_lt Nat.and_le_right (by norm_num : (255 : Nat) < 256)

/-- Byte `i` of the output (with `position = bytes - 1 - i`) is the C++
byte slot at that position, or zero when the limb is outside `count`. -/
theorem ct_to_bytes_getD (bytes count : Nat) (value : List Nat) (i : Nat) :
    (ct_to_bytes bytes count value).getD i 0
      = if i < bytes then toByteAt value count (bytes - 1 - i) else 0 := by
  unfold ct_to_bytes
  by_cases hi : i < bytes
  · have hlen : i < (((List.range bytes).map
        (fun position => toByteAt value count position)).reverse).length := by
      simp [hi]
    rw [List.getD_eq_getElem?_getD, List.getElem?_eq_getElem hlen]
    simp only [Option.getD_some]
    simp [List.getElem_reverse, hi]
  · have hge : (((List.range bytes).map
        (fun position => toByteAt value count position)).reverse).length ≤ i := by
      simp [Nat.le_of_not_lt hi]
    rw [List.getD_eq_default _ _ hge]
    simp [hi]

private theorem mod_pow_min (x base n m : Nat) (hb : 0 < base) :
    (x % base ^ n) % base ^ m = x % base ^ min n m := by
  by_cases h : n ≤ m
  · rw [Nat.min_eq_left h]
    have hlt : x % base ^ n < base ^ m :=
      lt_of_lt_of_le (Nat.mod_lt _ (pow_pos hb n)) (Nat.pow_le_pow_right hb h)
    exact Nat.mod_eq_of_lt hlt
  · rw [Nat.min_eq_right (Nat.le_of_not_ge h)]
    have hdvd : base ^ m ∣ base ^ n := Nat.pow_dvd_pow base (Nat.le_of_not_ge h)
    exact Nat.mod_mod_of_dvd x hdvd

/-- The big-endian value of the output bytes is the limb value reduced modulo
`256 ^ bytes`. -/
theorem ct_to_bytes_value {bytes count : Nat} {value : List Nat}
    (hlen : value.length = count) (hv : ValidLimbs value) :
    bytesToValueBE (ct_to_bytes bytes count value) = limbValue value % 256 ^ bytes := by
  unfold bytesToValueBE ct_to_bytes
  simp only [List.reverse_reverse]
  rw [List.map_congr_left (fun position _hposition => toByteAt_eq value count position hlen hv)]
  exact ofDigits_map_div_mod 256 (limbValue value) bytes (by norm_num)

/-- Under the limb invariants, byte `i` is the corresponding byte of
`limbValue value`. -/
theorem ct_to_bytes_getD_eq {bytes count : Nat} {value : List Nat} {i : Nat}
    (hlen : value.length = count) (hv : ValidLimbs value) (hi : i < bytes) :
    (ct_to_bytes bytes count value).getD i 0
      = (limbValue value / 256 ^ (bytes - 1 - i)) % 256 := by
  rw [ct_to_bytes_getD]
  simp only [hi, ite_true]
  exact toByteAt_eq value count (bytes - 1 - i) hlen hv

theorem validBytes_reverse {bs : List Nat} (h : ValidBytes bs) : ValidBytes bs.reverse := by
  intro b hb
  exact h b (List.mem_reverse.mp hb)

/-- A fixed-length big-endian byte string is determined by its value. -/
theorem bytesToValueBE_inj {xs ys : List Nat} (hx : ValidBytes xs) (hy : ValidBytes ys)
    (hlen : xs.length = ys.length) (h : bytesToValueBE xs = bytesToValueBE ys) : xs = ys := by
  have h' : Nat.ofDigits 256 xs.reverse = Nat.ofDigits 256 ys.reverse := by
    simpa [bytesToValueBE] using h
  have hlen' : xs.reverse.length = ys.reverse.length := by
    simpa [List.length_reverse] using hlen
  have hrev : xs.reverse = ys.reverse :=
    Nat.ofDigits_inj_of_len_eq (by norm_num) hlen' (validBytes_reverse hx)
      (validBytes_reverse hy) h'
  have := congrArg List.reverse hrev
  simpa using this

/-- Every byte of the `ct_from_bytes` value is the corresponding byte of the
big-endian input; the value is the input truncated to the limb width. -/
theorem ct_to_bytes_ct_from_bytes_value (bytes count : Nat) (data : List Nat)
    (hdata : ValidBytes data) :
    bytesToValueBE (ct_to_bytes bytes count (ct_from_bytes count data))
      = bytesToValueBE data % 256 ^ min bytes (4 * count) := by
  have hv : ValidLimbs (ct_from_bytes count data) := ct_from_bytes_valid hdata
  have hlen : (ct_from_bytes count data).length = count := ct_from_bytes_length count data
  rw [ct_to_bytes_value hlen hv, ct_from_bytes_value count data hdata]
  have hbase : limbBase ^ count = 256 ^ (4 * count) := by
    rw [limbBase_eq_256_pow_four, ← pow_mul]
  rw [hbase, Nat.min_comm]
  exact mod_pow_min (bytesToValueBE data) 256 (4 * count) bytes (by norm_num)

/-- When the requested byte count fits inside the configured limbs, converting
back to bytes returns the original big-endian input. -/
theorem ct_to_bytes_ct_from_bytes {bytes count : Nat} {data : List Nat}
    (hbytes : bytes ≤ 4 * count) (hlen : data.length = bytes) (hdata : ValidBytes data) :
    ct_to_bytes bytes count (ct_from_bytes count data) = data := by
  have hv : ValidLimbs (ct_from_bytes count data) := ct_from_bytes_valid hdata
  have hval := ct_to_bytes_ct_from_bytes_value bytes count data hdata
  rw [Nat.min_eq_left hbytes] at hval
  have hlt : bytesToValueBE data < 256 ^ bytes := by
    simpa [hlen] using bytesToValueBE_lt hdata
  rw [Nat.mod_eq_of_lt hlt] at hval
  exact bytesToValueBE_inj (ct_to_bytes_valid bytes count (ct_from_bytes count data)) hdata
    (by rw [ct_to_bytes_length, hlen]) hval

/-- Value of `ct_to_bytes` followed by `ct_from_bytes`: only the bytes that fit
in both buffers survive. -/
theorem ct_from_bytes_ct_to_bytes_value {bytes count : Nat} {value : List Nat}
    (hlen : value.length = count) (hv : ValidLimbs value) :
    limbValue (ct_from_bytes count (ct_to_bytes bytes count value))
      = limbValue value % 256 ^ min bytes (4 * count) := by
  have hvbytes : ValidBytes (ct_to_bytes bytes count value) :=
    ct_to_bytes_valid bytes count value
  rw [ct_from_bytes_value count (ct_to_bytes bytes count value) hvbytes,
    ct_to_bytes_value hlen hv]
  have hbase : limbBase ^ count = 256 ^ (4 * count) := by
    rw [limbBase_eq_256_pow_four, ← pow_mul]
  rw [hbase]
  exact mod_pow_min (limbValue value) 256 bytes (4 * count) (by norm_num)

/-- When `bytes` covers all `count` limbs, `ct_from_bytes` after
`ct_to_bytes` restores the limb list exactly. -/
theorem ct_from_bytes_ct_to_bytes {bytes count : Nat} {value : List Nat}
    (hbytes : 4 * count ≤ bytes) (hlen : value.length = count) (hv : ValidLimbs value) :
    ct_from_bytes count (ct_to_bytes bytes count value) = value := by
  have hval := ct_from_bytes_ct_to_bytes_value (bytes := bytes) hlen hv
  rw [Nat.min_eq_right hbytes] at hval
  have hvbound : limbValue value < 256 ^ (4 * count) := by
    have h := limbValue_lt_pow hv
    rw [hlen] at h
    have hbase : limbBase ^ count = 256 ^ (4 * count) := by
      rw [limbBase_eq_256_pow_four, ← pow_mul]
    rwa [hbase] at h
  rw [Nat.mod_eq_of_lt hvbound] at hval
  exact limbValue_inj (ct_from_bytes_valid (ct_to_bytes_valid bytes count value)) hv
    (by rw [ct_from_bytes_length, ← hlen]) hval

/-- When `bytes` exceeds all limbs, the round trip keeps the low bytes and
leading zero-pads the excess. -/
theorem ct_to_bytes_ct_from_bytes_of_ge {bytes count : Nat} {data : List Nat}
    (hbytes : 4 * count ≤ bytes) (hlen : data.length = bytes) (hdata : ValidBytes data) :
    ct_to_bytes bytes count (ct_from_bytes count data)
      = List.replicate (bytes - 4 * count) 0 ++ data.drop (bytes - 4 * count) := by
  let k := bytes - 4 * count
  have hklen : bytes - k = 4 * count := by
    dsimp [k]
    omega
  have hvalidRhs : ValidBytes (List.replicate k 0 ++ data.drop k) := by
    intro b hb
    rcases List.mem_append.mp hb with hb | hb
    · have hb' : b = 0 := List.eq_of_mem_replicate hb
      subst hb'
      norm_num
    · exact hdata b (List.mem_of_mem_drop hb)
  have hlenRhs : (List.replicate k 0 ++ data.drop k).length = bytes := by
    rw [List.length_append, List.length_replicate, List.length_drop, hlen]
    have hk : k ≤ bytes := by
      dsimp [k]
      omega
    exact Nat.add_sub_of_le hk
  have hrhsval : bytesToValueBE (List.replicate k 0 ++ data.drop k)
      = bytesToValueBE (data.drop k) := by
    unfold bytesToValueBE
    rw [List.reverse_append, List.reverse_replicate, Nat.ofDigits_append_replicate_zero]
  have hlowval : bytesToValueBE (data.drop k) = bytesToValueBE data % 256 ^ (4 * count) := by
    unfold bytesToValueBE
    have hrev : (data.drop k).reverse = data.reverse.take (4 * count) := by
      rw [List.reverse_drop]
      congr 1
      rw [hlen, hklen]
    rw [hrev]
    exact (Nat.ofDigits_mod_pow_eq_ofDigits_take (p := 256) (i := 4 * count) (by norm_num)
      (digits := data.reverse) (validBytes_reverse hdata)).symm
  have hlhsval := ct_to_bytes_ct_from_bytes_value bytes count data hdata
  rw [Nat.min_eq_right hbytes] at hlhsval
  refine bytesToValueBE_inj (ct_to_bytes_valid bytes count (ct_from_bytes count data))
    hvalidRhs ?hlen ?hval
  · rw [ct_to_bytes_length, hlenRhs]
  · rw [hrhsval, hlowval]
    exact hlhsval

end NexusForce.Crypto
