import NexusForce.Crypto.CtArithMod
import NexusForce.Crypto.CtArithMul

/-!
# Montgomery arithmetic and modular exponentiation model

This module models the Montgomery routines of `src/core/crypto/ct_arith.hpp`:
`ct_mont_context`, `ct_mont_mul`, `ct_mont_pow`, `ct_mod_exp_normal` and
`ct_mod_inverse_prime`.  The limb arrays and the auxiliary `ct_mul`,
`ct_cond_sub_high` models are reused from `NexusForce.Crypto.CtArithMul` and
`NexusForce.Crypto.CtArithMod`; the Montgomery-specific inner loops are modelled
here with the same little-endian 32-bit limbs.

`ct_mont_init` is intentionally out of scope for M1.  The theorems therefore
take a `ct_mont_context` together with `ct_mont_context.WellFormed`, which
records the mathematical invariants a correctly initialised context satisfies:
the modulus is an odd prime stored in `count` valid limbs, `n0` satisfies
`n0 * modulus[0] ≡ -1 (mod 2^32)`, `minus_two = modulus - 2`,
`r2 = R^2 mod modulus`, `one_mont = R mod modulus` for
`R = (2^32)^count`, and `bits ≤ 32 * count` with `minus_two` fitting in
`bits` bits.  `ct_mont_pow` additionally takes an explicit bound on the supplied
exponent so that its bits are covered by the public width.  The proofs are
value-level; they do not establish C++ refinement or constant-time properties.
-/

namespace NexusForce.Crypto

/-- One carry-propagating row of the Montgomery inner loops: add
`factor * ys` to `xs` with incoming carry `c`, returning the low limbs and the
carry that leaves the top limb. -/
def montAddMulCarry (factor : Nat) : List Nat → List Nat → Nat → List Nat × Nat
  | x :: xs, y :: ys, c =>
      let cur := x + factor * y + c
      let rest := montAddMulCarry factor xs ys (cur / limbBase)
      ((cur % limbBase) :: rest.1, rest.2)
  | [], _, c => ([], c)
  | x :: xs, [], c =>
      let cur := x + c
      let rest := montAddMulCarry factor xs [] (cur / limbBase)
      ((cur % limbBase) :: rest.1, rest.2)

theorem montAddMulCarry_spec (factor : Nat) :
    ∀ (xs ys : List Nat) (c : Nat), xs.length = ys.length →
      ValidLimbs xs → ValidLimbs ys →
      (montAddMulCarry factor xs ys c).1.length = xs.length ∧
      ValidLimbs (montAddMulCarry factor xs ys c).1 ∧
      limbValue (montAddMulCarry factor xs ys c).1 +
        limbBase ^ xs.length * (montAddMulCarry factor xs ys c).2 =
        limbValue xs + factor * limbValue ys + c := by
  intro xs
  induction xs with
  | nil =>
      intro ys c hlen hx hy
      cases ys with
      | nil => simp [montAddMulCarry, ValidLimbs]
      | cons y ys => simp at hlen
  | cons x xs ih =>
      intro ys c hlen hx hy
      cases ys with
      | nil => simp at hlen
      | cons y ys =>
          have hlen' : xs.length = ys.length := by simpa using hlen
          have hx' : ValidLimbs xs := validLimbs_tail hx
          have hy' : ValidLimbs ys := validLimbs_tail hy
          have hrec := ih ys ((x + factor * y + c) / limbBase) hlen' hx' hy'
          obtain ⟨hrec_len, hrec_valid, hrec_val⟩ := hrec
          simp only [montAddMulCarry]
          refine ⟨?_, ?_, ?_⟩
          · simpa using hrec_len
          · intro z hz
            rcases List.mem_cons.mp hz with rfl | hz
            · exact Nat.mod_lt _ limbBase_pos
            · exact hrec_valid z hz
          · have hmod : (x + factor * y + c) % limbBase +
                limbBase * ((x + factor * y + c) / limbBase) = x + factor * y + c :=
              Nat.mod_add_div _ _
            simp only [limbValue_cons, List.length_cons, pow_succ]
            have hfac : (x + factor * y + c) % limbBase +
                  limbBase * limbValue (montAddMulCarry factor xs ys ((x + factor * y + c) / limbBase)).1 +
                limbBase ^ xs.length * limbBase *
                  (montAddMulCarry factor xs ys ((x + factor * y + c) / limbBase)).2
                = (x + factor * y + c) % limbBase +
                  limbBase * (limbValue (montAddMulCarry factor xs ys ((x + factor * y + c) / limbBase)).1 +
                    limbBase ^ xs.length *
                      (montAddMulCarry factor xs ys ((x + factor * y + c) / limbBase)).2) := by ring
            rw [hfac, hrec_val]
            have hsplit : (x + factor * y + c) % limbBase +
                  limbBase * (limbValue xs + factor * limbValue ys + (x + factor * y + c) / limbBase)
                = (x + factor * y + c) + limbBase * (limbValue xs + factor * limbValue ys) := by
              calc
                (x + factor * y + c) % limbBase +
                    limbBase * (limbValue xs + factor * limbValue ys + (x + factor * y + c) / limbBase)
                    = ((x + factor * y + c) % limbBase +
                        limbBase * ((x + factor * y + c) / limbBase)) +
                        limbBase * (limbValue xs + factor * limbValue ys) := by ring
                _ = (x + factor * y + c) + limbBase * (limbValue xs + factor * limbValue ys) := by
                    rw [hmod]
            rw [hsplit]
            ring

end NexusForce.Crypto

namespace NexusForce.Crypto

def montPadTo (targetLen : Nat) (xs : List Nat) : List Nat :=
  xs ++ List.replicate (targetLen - xs.length) 0

theorem montPadTo_length {targetLen : Nat} {xs : List Nat} (h : xs.length ≤ targetLen) :
    (montPadTo targetLen xs).length = targetLen := by
  simp [montPadTo, List.length_append, List.length_replicate]
  omega

theorem montPadTo_valid {targetLen : Nat} {xs : List Nat} (h : ValidLimbs xs) :
    ValidLimbs (montPadTo targetLen xs) := by
  rw [montPadTo, validLimbs_append_iff]
  refine ⟨h, ?_⟩
  exact validLimbs_replicate _ _ limbBase_pos

theorem montPadTo_value (targetLen : Nat) (xs : List Nat) :
    limbValue (montPadTo targetLen xs) = limbValue xs := by
  rw [montPadTo, limbValue_append]
  simp [limbValue_replicate_zero]

/-- Add `factor * modulus * limbBase^i` to a fixed-width limb array,
modelling the inner loops of `ct_mont_mul` at limb index `i`. -/
def montAddShifted (temp modulus : List Nat) (i factor : Nat) : List Nat :=
  let pre := temp.take i
  let suf := temp.drop i
  let padded := montPadTo suf.length modulus
  pre ++ (montAddMulCarry factor suf padded 0).1

theorem montValidLimbs_drop {xs : List Nat} (h : ValidLimbs xs) (n : Nat) :
    ValidLimbs (xs.drop n) := by
  intro x hx
  exact h x (List.mem_of_mem_drop hx)

theorem montAddShifted_spec {temp modulus : List Nat} {i factor : Nat}
    (hi : i ≤ temp.length)
    (hm : modulus.length ≤ temp.length - i)
    (htemp : ValidLimbs temp) (hmod : ValidLimbs modulus)
    (hbound : limbValue temp + factor * limbValue modulus * limbBase ^ i <
      limbBase ^ temp.length) :
    (montAddShifted temp modulus i factor).length = temp.length ∧
    ValidLimbs (montAddShifted temp modulus i factor) ∧
    limbValue (montAddShifted temp modulus i factor) =
      limbValue temp + factor * limbValue modulus * limbBase ^ i := by
  let pre := temp.take i
  let suf := temp.drop i
  let padded := montPadTo suf.length modulus
  have hpre_len : pre.length = i := by
    simp [pre, List.length_take_of_le hi]
  have hsuf_len : suf.length = temp.length - i := by
    simp [suf, List.length_drop]
  have hpad_len : padded.length = suf.length := by
    have hle : modulus.length ≤ suf.length := by omega
    exact montPadTo_length hle
  have hmod_le : modulus.length ≤ suf.length := by omega
  have hpre_valid : ValidLimbs pre := validLimbs_take htemp i
  have hsuf_valid : ValidLimbs suf := montValidLimbs_drop htemp i
  have hpad_valid : ValidLimbs padded := montPadTo_valid hmod
  have hpad_val : limbValue padded = limbValue modulus := montPadTo_value _ _
  have hrec := montAddMulCarry_spec factor suf padded 0 (by rw [hpad_len]) hsuf_valid hpad_valid
  obtain ⟨hrec_len, hrec_valid, hrec_val⟩ := hrec
  have hsplit : limbValue temp = limbValue pre + limbBase ^ i * limbValue suf := by
    have h := limbValue_append pre suf
    have hlen : pre.length = i := hpre_len
    have htake : pre ++ suf = temp := by
      simp [pre, suf]
    rw [htake, hlen] at h
    exact h
  have htot_lt : limbValue suf + factor * limbValue modulus < limbBase ^ suf.length := by
    have htemp_lt : limbValue pre + limbBase ^ i * limbValue suf +
        factor * limbValue modulus * limbBase ^ i < limbBase ^ temp.length := by
      rw [← hsplit]; exact hbound
    have hrearr : limbValue pre + limbBase ^ i * limbValue suf +
        factor * limbValue modulus * limbBase ^ i =
        limbValue pre + limbBase ^ i * (limbValue suf + factor * limbValue modulus) := by
      ring
    rw [hrearr] at htemp_lt
    have hlen_sum : i + suf.length = temp.length := by omega
    have hpow : limbBase ^ temp.length = limbBase ^ i * limbBase ^ suf.length := by
      rw [← hlen_sum, pow_add]
    rw [hpow] at htemp_lt
    have hle : limbBase ^ i * (limbValue suf + factor * limbValue modulus) <
        limbBase ^ i * limbBase ^ suf.length := by omega
    exact Nat.lt_of_mul_lt_mul_left hle
  have hcarry_zero : (montAddMulCarry factor suf padded 0).2 = 0 := by
    by_contra hne
    have hpos : 0 < (montAddMulCarry factor suf padded 0).2 := Nat.pos_of_ne_zero hne
    have hmul : limbBase ^ suf.length ≤ limbBase ^ suf.length *
        (montAddMulCarry factor suf padded 0).2 := by
      exact Nat.le_mul_of_pos_right (limbBase ^ suf.length) hpos
    rw [hpad_val, Nat.add_zero] at hrec_val
    have hrec_lt : limbValue (montAddMulCarry factor suf padded 0).1 <
        limbBase ^ suf.length := by
      have h := limbValue_lt_pow hrec_valid
      rwa [hrec_len] at h
    omega
  have hnew_val : limbValue (montAddMulCarry factor suf padded 0).1 =
      limbValue suf + factor * limbValue modulus := by
    rw [hpad_val, Nat.add_zero] at hrec_val
    rw [hcarry_zero, Nat.mul_zero, Nat.add_zero] at hrec_val
    exact hrec_val
  have hshift : montAddShifted temp modulus i factor =
      pre ++ (montAddMulCarry factor suf padded 0).1 := rfl
  rw [hshift]
  refine ⟨?_, ?_, ?_⟩
  · rw [List.length_append, hpre_len, hrec_len, hsuf_len]
    omega
  · rw [validLimbs_append_iff]
    exact ⟨hpre_valid, hrec_valid⟩
  · rw [limbValue_append, hpre_len, hnew_val, hsplit]
    ring

end NexusForce.Crypto

namespace NexusForce.Crypto

/-- The 32-bit Montgomery factor `(x * n0) mod 2^32` read from one limb. -/
def montFactor (x n0 : Nat) : Nat := ((x % limbBase) * n0) % limbBase

theorem montFactor_lt (x n0 : Nat) : montFactor x n0 < limbBase :=
  Nat.mod_lt _ limbBase_pos

theorem montStep_dvd {m n0 : Nat} {m0 : Nat}
    (hm0 : m % limbBase = m0)
    (hn0 : (n0 * m0) % limbBase = limbBase - 1) :
    limbBase ∣ x + montFactor x n0 * m := by
  let x0 := x % limbBase
  let q := montFactor x n0
  have hm0lt : m0 < limbBase := by
    rw [← hm0]
    exact Nat.mod_lt _ limbBase_pos
  have hx : x ≡ x0 [MOD limbBase] := (Nat.mod_modEq x limbBase).symm
  have hm : m ≡ m0 [MOD limbBase] := by
    rw [Nat.ModEq, hm0, Nat.mod_eq_of_lt hm0lt]
  have hq : q ≡ x0 * n0 [MOD limbBase] := by
    simpa [q, x0, montFactor] using Nat.mod_modEq (x0 * n0) limbBase
  have hsub_lt : limbBase - 1 < limbBase := Nat.sub_lt limbBase_pos (by norm_num)
  have hnm : n0 * m0 ≡ limbBase - 1 [MOD limbBase] := by
    rw [Nat.ModEq, hn0, Nat.mod_eq_of_lt hsub_lt]
  have hqmul : q * m ≡ (x0 * n0) * m0 [MOD limbBase] := hq.mul hm
  have hqmul' : q * m ≡ x0 * (n0 * m0) [MOD limbBase] := by
    simpa [mul_assoc] using hqmul
  have hnmul : x0 * (n0 * m0) ≡ x0 * (limbBase - 1) [MOD limbBase] :=
    Nat.ModEq.mul_left x0 hnm
  have h1 : q * m ≡ x0 * (limbBase - 1) [MOD limbBase] := hqmul'.trans hnmul
  have hsum : x + q * m ≡ x0 + x0 * (limbBase - 1) [MOD limbBase] :=
    hx.add h1
  have hzero : x0 + x0 * (limbBase - 1) = x0 * limbBase := by
    have hB : 1 ≤ limbBase := Nat.one_le_iff_ne_zero.mpr limbBase_ne_zero
    calc
      x0 + x0 * (limbBase - 1) = x0 * (1 + (limbBase - 1)) := by ring
      _ = x0 * limbBase := by rw [Nat.add_sub_cancel' hB]
  have hlast : x0 * limbBase ≡ 0 [MOD limbBase] := by
    rw [Nat.ModEq]
    exact Nat.mod_eq_zero_of_dvd ⟨x0, by rw [Nat.mul_comm]⟩
  have hsum' : x + q * m ≡ x0 * limbBase [MOD limbBase] := by
    rwa [hzero] at hsum
  exact Nat.modEq_zero_iff_dvd.mp (hsum'.trans hlast)

end NexusForce.Crypto

namespace NexusForce.Crypto

/-- Mathematical state `(H, Q)` after `k` Montgomery reduction steps:
`limbBase^k * H = x + m * Q`. -/
def montReduceState (m n0 : Nat) : Nat → Nat → Nat × Nat
  | 0, x => (x, 0)
  | k + 1, x =>
      let st := montReduceState m n0 k x
      let q := montFactor st.1 n0
      ((st.1 + q * m) / limbBase, st.2 + q * limbBase ^ k)

theorem montReduceState_snd_lt (m n0 : Nat) :
    ∀ (k x : Nat), (montReduceState m n0 k x).2 < limbBase ^ k := by
  intro k
  induction k with
  | zero =>
      intro x
      simp [montReduceState]
  | succ k ih =>
      intro x
      simp only [montReduceState]
      set st := montReduceState m n0 k x with hst
      let q := montFactor st.1 n0
      have hQ : st.2 < limbBase ^ k := ih x
      have hq : q < limbBase := montFactor_lt _ _
      have hle : q + 1 ≤ limbBase := Nat.succ_le_of_lt hq
      have hQle : st.2 + 1 ≤ limbBase ^ k := Nat.succ_le_of_lt hQ
      have h1 : st.2 + q * limbBase ^ k < limbBase ^ k + q * limbBase ^ k :=
        Nat.add_lt_add_right hQ _
      have h2 : limbBase ^ k + q * limbBase ^ k = (q + 1) * limbBase ^ k := by ring
      have h3 : (q + 1) * limbBase ^ k ≤ limbBase * limbBase ^ k :=
        Nat.mul_le_mul_right _ hle
      have hpow : limbBase * limbBase ^ k = limbBase ^ (k + 1) := by
        rw [pow_succ']
      rw [h2] at h1
      exact lt_of_lt_of_le (lt_of_lt_of_le h1 h3) (le_of_eq hpow)

theorem montReduceState_identity {m n0 m0 : Nat}
    (hm0 : m % limbBase = m0)
    (hn0 : (n0 * m0) % limbBase = limbBase - 1) :
    ∀ (k x : Nat),
      limbBase ^ k * (montReduceState m n0 k x).1 =
        x + m * (montReduceState m n0 k x).2 := by
  intro k
  induction k with
  | zero =>
      intro x
      simp [montReduceState]
  | succ k ih =>
      intro x
      simp only [montReduceState]
      set st := montReduceState m n0 k x with hst
      let q := montFactor st.1 n0
      have hrec := ih x
      have hdvd : limbBase ∣ st.1 + q * m := montStep_dvd hm0 hn0
      have hcancel : limbBase * ((st.1 + q * m) / limbBase) = st.1 + q * m :=
        Nat.mul_div_cancel' hdvd
      have hpow : limbBase ^ (k + 1) = limbBase ^ k * limbBase := pow_succ _ _
      rw [hpow]
      calc
        (limbBase ^ k * limbBase) * ((st.1 + q * m) / limbBase)
            = limbBase ^ k * (limbBase * ((st.1 + q * m) / limbBase)) := by ring
        _ = limbBase ^ k * (st.1 + q * m) := by rw [hcancel]
        _ = limbBase ^ k * st.1 + m * q * limbBase ^ k := by ring
        _ = x + m * st.2 + m * q * limbBase ^ k := by rw [hrec]
        _ = x + m * (st.2 + q * limbBase ^ k) := by ring

end NexusForce.Crypto

namespace NexusForce.Crypto

/-- Ascending limb-level Montgomery reduction loop, mirroring the outer loop of
`ct_mont_mul` (indices `0`, ..., `n - 1`). -/
def montReduceLoop (modulus : List Nat) (n0 : Nat) : Nat → List Nat → List Nat
  | 0, temp => temp
  | k + 1, temp =>
      let temp' := montReduceLoop modulus n0 k temp
      let factor := montFactor (temp'.getD k 0) n0
      montAddShifted temp' modulus k factor

theorem montReduceLoop_spec {n m n0 : Nat} {modulus : List Nat}
    (hmod_len : modulus.length = n)
    (hmod_valid : ValidLimbs modulus)
    (hm : limbValue modulus = m)
    (hn0rel : (n0 * modulus.getD 0 0) % limbBase = limbBase - 1) :
    ∀ (k : Nat), k ≤ n → ∀ (temp : List Nat),
      temp.length = 2 * n + 1 → ValidLimbs temp →
      limbValue temp < limbBase ^ (2 * n) →
      (montReduceLoop modulus n0 k temp).length = 2 * n + 1 ∧
      ValidLimbs (montReduceLoop modulus n0 k temp) ∧
      limbValue (montReduceLoop modulus n0 k temp) =
        limbBase ^ k * (montReduceState m n0 k (limbValue temp)).1 ∧
      (montReduceState m n0 k (limbValue temp)).2 < limbBase ^ k := by
  have hm0 : m % limbBase = modulus.getD 0 0 := by
    have h := limbValue_digit hmod_valid 0
    have h' : limbValue modulus % limbBase = modulus.getD 0 0 := by simpa using h
    rw [← hm]
    exact h'
  have hm_lt : m < limbBase ^ n := by
    have h := limbValue_lt_pow hmod_valid
    rw [hmod_len, hm] at h
    exact h
  intro k
  induction k with
  | zero =>
      intro hk temp hlen hvalid hx0
      simp only [montReduceLoop, montReduceState, pow_zero]
      refine ⟨hlen, hvalid, ?_, ?_⟩
      · simp
      · simp
  | succ k ih =>
      intro hk temp hlen hvalid hx0
      have hk_le : k ≤ n := by omega
      have hk_lt : k < n := by omega
      obtain ⟨hloop_len, hloop_valid, hloop_val, hloop_Q_lt⟩ :=
        ih hk_le temp hlen hvalid hx0
      let tempk := montReduceLoop modulus n0 k temp
      let st := montReduceState m n0 k (limbValue temp)
      let H := st.1
      let Q := st.2
      let q := montFactor H n0
      have htempk_len : tempk.length = 2 * n + 1 := hloop_len
      have htempk_valid : ValidLimbs tempk := hloop_valid
      have htempk_val : limbValue tempk = limbBase ^ k * H := hloop_val
      have hQ_lt : Q < limbBase ^ k := hloop_Q_lt
      have hstate : limbBase ^ k * H = limbValue temp + m * Q :=
        montReduceState_identity hm0 hn0rel k (limbValue temp)
      have hdigit := limbValue_digit htempk_valid k
      have hget : tempk.getD k 0 = H % limbBase := by
        rw [← hdigit, htempk_val]
        rw [Nat.mul_div_cancel_left _ (pow_pos limbBase_pos k)]
      have hfactor : montFactor (tempk.getD k 0) n0 = q := by
        rw [hget]
        simp [montFactor, q]
      have hmQ_lt : m * Q < limbBase ^ (2 * n) := by
        have h1 : m * Q < limbBase ^ n * limbBase ^ k :=
          Nat.mul_lt_mul'' hm_lt hQ_lt
        have h2 : limbBase ^ n * limbBase ^ k = limbBase ^ (n + k) := (pow_add _ _ _).symm
        rw [h2] at h1
        exact lt_of_lt_of_le h1 (le_of_lt (Nat.pow_lt_pow_right limbBase_gt_one (by omega)))
      have hq_lt : q < limbBase := montFactor_lt H n0
      have hqterm_lt : q * m * limbBase ^ k < limbBase ^ (2 * n) := by
        have h1 : q * m < limbBase * limbBase ^ n := Nat.mul_lt_mul'' hq_lt hm_lt
        have h2 : q * m * limbBase ^ k < (limbBase * limbBase ^ n) * limbBase ^ k :=
          Nat.mul_lt_mul_of_pos_right h1 (pow_pos limbBase_pos k)
        have h3 : (limbBase * limbBase ^ n) * limbBase ^ k =
            limbBase ^ (n + 1 + k) := by
          rw [pow_add, pow_add]
          ring
        rw [h3] at h2
        exact lt_of_lt_of_le h2 (Nat.pow_le_pow_right limbBase_pos (by omega))
      have hTk_lt : limbValue tempk < 2 * limbBase ^ (2 * n) := by
        have hTk_eq : limbValue tempk = limbValue temp + m * Q := by
          rw [htempk_val, hstate]
        have hadd : limbValue temp + m * Q < limbBase ^ (2 * n) + limbBase ^ (2 * n) :=
          Nat.add_lt_add hx0 hmQ_lt
        rw [show limbBase ^ (2 * n) + limbBase ^ (2 * n) =
            2 * limbBase ^ (2 * n) by ring] at hadd
        rwa [hTk_eq]
      have hfactor_lt : q * m * limbBase ^ k < limbBase ^ (2 * n) := hqterm_lt
      have hbound : limbValue tempk + q * m * limbBase ^ k < limbBase ^ (2 * n + 1) := by
        have hsum : limbValue tempk + q * m * limbBase ^ k <
            3 * limbBase ^ (2 * n) := by
          have h := Nat.add_lt_add hTk_lt hqterm_lt
          rw [show 2 * limbBase ^ (2 * n) + limbBase ^ (2 * n) =
              3 * limbBase ^ (2 * n) by ring] at h
          exact h
        have h3 : 3 < limbBase := by
          rw [limbBase_eq]
          norm_num
        have hlt : 3 * limbBase ^ (2 * n) < limbBase * limbBase ^ (2 * n) :=
          Nat.mul_lt_mul_of_pos_right h3 (pow_pos limbBase_pos (2 * n))
        have hpow : limbBase * limbBase ^ (2 * n) = limbBase ^ (2 * n + 1) := by
          rw [pow_succ']
        exact lt_trans hsum (lt_of_lt_of_eq hlt hpow)
      have hbound_fac : limbValue tempk + montFactor (tempk.getD k 0) n0 *
          limbValue modulus * limbBase ^ k < limbBase ^ tempk.length := by
        rw [hfactor, hm, htempk_len]
        exact hbound
      have hstep := montAddShifted_spec (temp := tempk) (modulus := modulus) (i := k)
        (factor := montFactor (tempk.getD k 0) n0)
        (by rw [htempk_len]; omega)
        (by rw [hmod_len, htempk_len]; omega)
        htempk_valid hmod_valid hbound_fac
      obtain ⟨hstep_len, hstep_valid, hstep_val⟩ := hstep
      have hloop_succ : montReduceLoop modulus n0 (k + 1) temp =
          montAddShifted tempk modulus k (montFactor (tempk.getD k 0) n0) := rfl
      refine ⟨?_, ?_, ?_, ?_⟩
      · rw [hloop_succ, hstep_len, htempk_len]
      · rw [hloop_succ]
        exact hstep_valid
      · rw [hloop_succ, hstep_val, hfactor, htempk_val, hm]
        have hdvd : limbBase ∣ H + q * m := montStep_dvd hm0 hn0rel
        have hcancel : limbBase * ((H + q * m) / limbBase) = H + q * m :=
          Nat.mul_div_cancel' hdvd
        have hHsucc : (montReduceState m n0 (k + 1) (limbValue temp)).1 =
            (H + q * m) / limbBase := by
          simp [montReduceState, st, H, q]
        rw [hHsucc, pow_succ']
        calc
          limbBase ^ k * H + q * m * limbBase ^ k = limbBase ^ k * (H + q * m) := by ring
          _ = limbBase ^ k * (limbBase * ((H + q * m) / limbBase)) := by rw [hcancel]
          _ = limbBase * limbBase ^ k * ((H + q * m) / limbBase) := by ring
      · exact montReduceState_snd_lt m n0 (k + 1) (limbValue temp)

end NexusForce.Crypto

namespace NexusForce.Crypto

theorem montLimbs_drop_value {xs : List Nat} {n H : Nat}
    (hlen : xs.length = 2 * n + 1) (h : ValidLimbs xs)
    (hval : limbValue xs = limbBase ^ n * H) :
    limbValue (xs.drop n) = H := by
  have htake_len : (xs.take n).length = n := by
    rw [List.length_take, hlen]
    omega
  have hsplit : limbValue (xs.take n) + limbBase ^ n * limbValue (xs.drop n) =
      limbValue xs := by
    have h := limbValue_append (xs.take n) (xs.drop n)
    rw [List.take_append_drop, htake_len] at h
    exact h.symm
  have hpre_lt : limbValue (xs.take n) < limbBase ^ n := by
    have h := limbValue_lt_pow (validLimbs_take h n)
    rwa [htake_len] at h
  have hmod : limbValue (xs.take n) % limbBase ^ n = 0 := by
    have hcongr := congrArg (fun z => z % limbBase ^ n) hsplit
    rw [hval] at hcongr
    simpa [Nat.add_mul_mod_self_left, Nat.mul_mod_right] using hcongr
  have hpre_zero : limbValue (xs.take n) = 0 := by
    rw [Nat.mod_eq_of_lt hpre_lt] at hmod
    exact hmod
  have heq : limbBase ^ n * limbValue (xs.drop n) = limbBase ^ n * H := by
    rw [← hval, ← hsplit, hpre_zero, Nat.zero_add]
  exact Nat.mul_left_cancel (pow_pos limbBase_pos n) heq

/-- Lean model of the C++ `ct_mont_context` fields. -/
structure ct_mont_context where
  count : Nat
  bits : Nat
  n0 : Nat
  modulus : List Nat
  minus_two : List Nat
  r2 : List Nat
  one_mont : List Nat

/-- Mathematical preconditions of a Montgomery context.  The C++ `ct_mont_init`
is outside this module; this predicate records the invariants that a correctly
initialised context supplies to the routines below. -/
structure ct_mont_context.WellFormed (ctx : ct_mont_context) : Prop where
  count_pos : 0 < ctx.count
  bits_le : ctx.bits ≤ limbBits * ctx.count
  modulus_length : ctx.modulus.length = ctx.count
  modulus_valid : ValidLimbs ctx.modulus
  modulus_gt_two : 2 < limbValue ctx.modulus
  modulus_odd : limbValue ctx.modulus % 2 = 1
  modulus_prime : Nat.Prime (limbValue ctx.modulus)
  bits_covers_minus_two : limbValue ctx.minus_two < 2 ^ ctx.bits
  n0_lt : ctx.n0 < limbBase
  n0_eq : (ctx.n0 * ctx.modulus.getD 0 0) % limbBase = limbBase - 1
  minus_two_length : ctx.minus_two.length = ctx.count
  minus_two_valid : ValidLimbs ctx.minus_two
  minus_two_value : limbValue ctx.minus_two = limbValue ctx.modulus - 2
  r2_length : ctx.r2.length = ctx.count
  r2_valid : ValidLimbs ctx.r2
  r2_value : limbValue ctx.r2 =
    (limbBase ^ ctx.count) ^ 2 % limbValue ctx.modulus
  one_mont_length : ctx.one_mont.length = ctx.count
  one_mont_valid : ValidLimbs ctx.one_mont
  one_mont_value : limbValue ctx.one_mont =
    limbBase ^ ctx.count % limbValue ctx.modulus

theorem montCoprime_R_of_odd {n m : Nat} (hodd : m % 2 = 1) :
    Nat.Coprime (limbBase ^ n) m := by
  have hcop2 : Nat.Coprime 2 m := Nat.coprime_two_left.mpr (Nat.odd_iff.mpr hodd)
  have hcopB : Nat.Coprime limbBase m := by
    have h : limbBase = 2 ^ limbBits := rfl
    rw [h]
    exact Nat.Coprime.pow_left limbBits hcop2
  exact Nat.Coprime.pow_left n hcopB

theorem montProduct_lt_pow {a b n : Nat}
    (ha : a < limbBase ^ n) (hb : b < limbBase ^ n) :
    a * b < limbBase ^ (2 * n) := by
  have h1 : a * b < limbBase ^ n * limbBase ^ n := Nat.mul_lt_mul'' ha hb
  have h2 : limbBase ^ n * limbBase ^ n = limbBase ^ (2 * n) := by
    rw [← pow_add]
    congr 1
    omega
  rwa [h2] at h1

end NexusForce.Crypto

namespace NexusForce.Crypto

/-- C++ `ct_mont_mul`: multiply the normal-form values `lhs` and `rhs` in
Montgomery form, i.e. return a `count`-limb representative of
`lhs * rhs * R⁻¹ mod modulus`. -/
def ct_mont_mul (lhs rhs : List Nat) (ctx : ct_mont_context) : List Nat :=
  let n := ctx.count
  let temp0 := ct_mul n lhs rhs ++ [0]
  let temp := montReduceLoop ctx.modulus ctx.n0 n temp0
  let high := temp.drop n
  let reduced := ct_cond_sub_high n high ctx.modulus
  reduced.take n

theorem ct_mont_mul_spec {lhs rhs : List Nat} {ctx : ct_mont_context}
    (hctx : ctx.WellFormed)
    (hl : lhs.length = ctx.count) (hr : rhs.length = ctx.count)
    (hxl : ValidLimbs lhs) (hxr : ValidLimbs rhs)
    (hltl : limbValue lhs < limbValue ctx.modulus)
    (hltr : limbValue rhs < limbValue ctx.modulus) :
    (ct_mont_mul lhs rhs ctx).length = ctx.count ∧
    ValidLimbs (ct_mont_mul lhs rhs ctx) ∧
    limbValue (ct_mont_mul lhs rhs ctx) < limbValue ctx.modulus ∧
    (limbValue (ct_mont_mul lhs rhs ctx) * limbBase ^ ctx.count) %
        limbValue ctx.modulus = (limbValue lhs * limbValue rhs) % limbValue ctx.modulus ∧
    ((limbValue (ct_mont_mul lhs rhs ctx) : ZMod (limbValue ctx.modulus)) =
      (limbValue lhs : ZMod (limbValue ctx.modulus)) *
      (limbValue rhs : ZMod (limbValue ctx.modulus)) *
      (((limbBase ^ ctx.count : Nat) : ZMod (limbValue ctx.modulus))⁻¹)) := by
  let n := ctx.count
  let m := limbValue ctx.modulus
  let R := limbBase ^ n
  let A := limbValue lhs
  let Bv := limbValue rhs
  have hnpos : 0 < n := hctx.count_pos
  have hmodlen : ctx.modulus.length = n := hctx.modulus_length
  have hmodvalid : ValidLimbs ctx.modulus := hctx.modulus_valid
  have hmgt : 2 < m := hctx.modulus_gt_two
  have hmpos : 0 < m := by omega
  have hm_lt_R : m < R := by
    have h := limbValue_lt_pow hmodvalid
    rw [hmodlen] at h
    exact h
  have hodd : m % 2 = 1 := hctx.modulus_odd
  have hn0rel : (ctx.n0 * ctx.modulus.getD 0 0) % limbBase = limbBase - 1 := hctx.n0_eq
  have hm0 : m % limbBase = ctx.modulus.getD 0 0 := by
    have h := limbValue_digit hmodvalid 0
    simpa using h
  have hA_lt : A < limbBase ^ n := by
    have h := limbValue_lt_pow hxl
    rwa [hl] at h
  have hB_lt : Bv < limbBase ^ n := by
    have h := limbValue_lt_pow hxr
    rwa [hr] at h
  have hmul := ct_mul_spec_of_length (count := n) (lhs := lhs) (rhs := rhs) hl hr hxl hxr
  obtain ⟨hmul_len, hmul_valid, hmul_val⟩ := hmul
  let temp0 := ct_mul n lhs rhs ++ [0]
  have htemp0_len : temp0.length = 2 * n + 1 := by
    simp [temp0, hmul_len]
  have htemp0_valid : ValidLimbs temp0 := by
    change ValidLimbs (ct_mul n lhs rhs ++ [0])
    rw [validLimbs_append_iff]
    exact ⟨hmul_valid, by simp [ValidLimbs, limbBase_pos]⟩
  have htemp0_val : limbValue temp0 = A * Bv := by
    simp [temp0, limbValue_append, hmul_val, A, Bv]
  let temp := montReduceLoop ctx.modulus ctx.n0 n temp0
  let st := montReduceState m ctx.n0 n (A * Bv)
  let H := st.1
  let Q := st.2
  have hloop := montReduceLoop_spec (n := n) (m := m) (n0 := ctx.n0)
    (modulus := ctx.modulus) hmodlen hmodvalid rfl hn0rel n (le_refl n) temp0
    htemp0_len htemp0_valid (by rw [htemp0_val]; exact montProduct_lt_pow hA_lt hB_lt)
  obtain ⟨htemp_len, htemp_valid, htemp_val, hQ_lt⟩ := hloop
  have hQ_ltR : Q < R := by
    have h := hQ_lt
    rw [htemp0_val] at h
    simpa [Q, st, R] using h
  have htemp_valR : limbValue temp = R * H := by
    have h := htemp_val
    rw [htemp0_val] at h
    simpa [temp, R, H, st] using h
  have hstate : R * H = A * Bv + m * Q :=
    montReduceState_identity hm0 hn0rel n (A * Bv)
  have hAB_lt : A * Bv < m * m := Nat.mul_lt_mul'' hltl hltr
  have hQm_lt : m * Q < m * R := Nat.mul_lt_mul_of_pos_left hQ_ltR hmpos
  have hmR_lt : m * m < m * R := Nat.mul_lt_mul_of_pos_left hm_lt_R hmpos
  have hH_lt_two : H < 2 * m := by
    have hlt : R * H < R * (2 * m) := by
      rw [hstate]
      calc
        A * Bv + m * Q < m * m + m * R := Nat.add_lt_add hAB_lt hQm_lt
        _ < m * R + m * R := Nat.add_lt_add_right hmR_lt (m * R)
        _ = R * (2 * m) := by ring
    exact Nat.lt_of_mul_lt_mul_left hlt
  have hhigh_len : (temp.drop n).length = n + 1 := by
    rw [List.length_drop, htemp_len]
    omega
  have hhigh_valid : ValidLimbs (temp.drop n) := montValidLimbs_drop htemp_valid n
  have hhigh_val : limbValue (temp.drop n) = H :=
    montLimbs_drop_value htemp_len htemp_valid htemp_valR
  let cond := ct_cond_sub_high n (temp.drop n) ctx.modulus
  have hcond := ct_cond_sub_high_spec (count := n) (value := temp.drop n)
    (modulus := ctx.modulus) hhigh_len hmodlen hhigh_valid hmodvalid
  obtain ⟨hcond_len, hcond_valid, hcond_val⟩ := hcond
  have hcond_len' : cond.length = n + 1 := hcond_len
  have hcond_val_eq : limbValue cond = H % m := by
    rw [hcond_val, hhigh_val]
    change (if m ≤ H then H - m else H) = H % m
    by_cases hge : m ≤ H
    · have hsub_lt : H - m < m := by omega
      simp [hge, Nat.mod_eq_sub_mod hge, Nat.mod_eq_of_lt hsub_lt]
    · have hlt : H < m := Nat.lt_of_not_le hge
      simp [hge, Nat.mod_eq_of_lt hlt]
  have hcond_lt_BN : limbValue cond < limbBase ^ n := by
    rw [hcond_val_eq]
    exact lt_trans (Nat.mod_lt H hmpos) hm_lt_R
  have htake_len : (cond.take n).length = n := by
    rw [List.length_take, hcond_len']
    omega
  have htake_valid : ValidLimbs (cond.take n) := validLimbs_take hcond_valid n
  have htake_val : limbValue (cond.take n) = limbValue cond :=
    limbValue_take_eq_of_lt_pow (xs := cond) (k := n) (by omega) hcond_lt_BN
  have hresult_def : ct_mont_mul lhs rhs ctx = cond.take n := rfl
  have hresult_len : (ct_mont_mul lhs rhs ctx).length = ctx.count := by
    rw [hresult_def, htake_len]
  have hresult_valid : ValidLimbs (ct_mont_mul lhs rhs ctx) := by
    rw [hresult_def]
    exact htake_valid
  have hresult_lt : limbValue (ct_mont_mul lhs rhs ctx) < m := by
    rw [hresult_def, htake_val, hcond_val_eq]
    exact Nat.mod_lt H hmpos
  have hresult_val : limbValue (ct_mont_mul lhs rhs ctx) = H % m := by
    rw [hresult_def, htake_val, hcond_val_eq]
  have hresult_mod : limbValue (ct_mont_mul lhs rhs ctx) ≡ H [MOD m] := by
    rw [hresult_val]
    exact Nat.mod_modEq H m
  have hcong : (limbValue (ct_mont_mul lhs rhs ctx) * limbBase ^ ctx.count) % m =
      (A * Bv) % m := by
    have h1 : limbValue (ct_mont_mul lhs rhs ctx) * R ≡ H * R [MOD m] :=
      hresult_mod.mul_right R
    have h2 : H * R ≡ A * Bv [MOD m] := by
      rw [Nat.mul_comm H R, Nat.ModEq, hstate, Nat.add_mul_mod_self_left]
    have h3 : limbValue (ct_mont_mul lhs rhs ctx) * R ≡ A * Bv [MOD m] := h1.trans h2
    exact h3
  have hcop : Nat.Coprime (limbBase ^ n) m := montCoprime_R_of_odd hodd
  have hunit : IsUnit ((R : Nat) : ZMod m) :=
    (ZMod.isUnit_iff_coprime (limbBase ^ n) m).mpr hcop
  have hzT : (R : ZMod m) * (H : ZMod m) = (A : ZMod m) * (Bv : ZMod m) := by
    have hcast := congrArg (fun z : Nat => (z : ZMod m)) hstate
    simpa [Nat.cast_mul, Nat.cast_add, ZMod.natCast_self] using hcast
  have hzR : (limbValue (ct_mont_mul lhs rhs ctx) : ZMod m) = (H : ZMod m) := by
    rw [hresult_val]
    exact (ZMod.natCast_eq_natCast_iff (H % m) H m).mpr (Nat.mod_modEq H m)
  have hz : (limbValue (ct_mont_mul lhs rhs ctx) : ZMod m) * (R : ZMod m) =
      (A : ZMod m) * (Bv : ZMod m) := by
    rw [hzR]
    calc
      (H : ZMod m) * (R : ZMod m) = (R : ZMod m) * (H : ZMod m) := by ring
      _ = (A : ZMod m) * (Bv : ZMod m) := hzT
  have hzfinal : (limbValue (ct_mont_mul lhs rhs ctx) : ZMod m) =
      (A : ZMod m) * (Bv : ZMod m) * ((R : ZMod m)⁻¹) := by
    calc
      (limbValue (ct_mont_mul lhs rhs ctx) : ZMod m)
          = (limbValue (ct_mont_mul lhs rhs ctx) : ZMod m) * 1 := by ring
      _ = (limbValue (ct_mont_mul lhs rhs ctx) : ZMod m) *
            ((R : ZMod m) * (R : ZMod m)⁻¹) := by
            rw [ZMod.mul_inv_of_unit (R : ZMod m) hunit]
      _ = ((limbValue (ct_mont_mul lhs rhs ctx) : ZMod m) * (R : ZMod m)) *
            (R : ZMod m)⁻¹ := by ring
      _ = ((A : ZMod m) * (Bv : ZMod m)) * (R : ZMod m)⁻¹ := by rw [hz]
      _ = (A : ZMod m) * (Bv : ZMod m) * ((R : ZMod m)⁻¹) := by ring
  refine ⟨hresult_len, hresult_valid, ?_, ?_, ?_⟩
  · simpa [m] using hresult_lt
  · simpa [R, A, Bv] using hcong
  · simpa [R, A, Bv] using hzfinal

end NexusForce.Crypto

namespace NexusForce.Crypto

theorem montSelectBit {count : Nat} {lhs rhs exponent : List Nat} {bit : Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hxl : ValidLimbs lhs) (hxr : ValidLimbs rhs)
    (hexp : ValidLimbs exponent) :
    ct_select count lhs rhs (ct_bit_mask exponent bit) =
      if Nat.testBit (limbValue exponent) bit then rhs else lhs := by
  have hmask := ct_bit_mask_eq hexp bit
  have hsel := ct_select_mask_of (count := count) (lhs := lhs) (rhs := rhs)
    (condition := Nat.testBit (limbValue exponent) bit) hl hr hxl hxr
  simpa [hmask] using hsel

theorem montR_ne_zero {ctx : ct_mont_context} (hctx : ctx.WellFormed) :
    ((limbBase ^ ctx.count : Nat) : ZMod (limbValue ctx.modulus)) ≠ 0 := by
  let m := limbValue ctx.modulus
  have hprime : Nat.Prime m := hctx.modulus_prime
  intro hzero
  have hdvd : m ∣ limbBase ^ ctx.count :=
    (ZMod.natCast_eq_zero_iff (limbBase ^ ctx.count) m).mp hzero
  have hdvd2 : m ∣ 2 ^ (limbBits * ctx.count) := by
    have h := hdvd
    rw [limbBase_pow_eq] at h
    exact h
  have h2 : m ∣ 2 := hprime.dvd_of_dvd_pow hdvd2
  have hmle : m ≤ 2 := Nat.le_of_dvd (by norm_num) h2
  have hmgt : 2 < m := hctx.modulus_gt_two
  omega

/-- A `count`-limb exponent together with the public bit width covers every
limb index read by `ct_bit_mask` during `ct_mont_pow`.  This is the memory-safety
content of the length precondition on the exponent. -/
theorem montPowBitsInBounds {ctx : ct_mont_context} (hctx : ctx.WellFormed)
    {exponent : List Nat} (hexp_len : exponent.length = ctx.count) :
    ∀ bit, bit < ctx.bits → bit / limbBits < exponent.length := by
  intro bit hbit
  have hbits := hctx.bits_le
  have hlt : bit < limbBits * ctx.count := lt_of_lt_of_le hbit hbits
  rw [hexp_len]
  rw [Nat.div_lt_iff_lt_mul (by decide : 0 < limbBits)]
  rw [Nat.mul_comm]
  exact hlt

/-- Descending-bit Montgomery exponentiation loop.  `montPowLoop ctx base
exponent k acc` processes exponent bits `k-1`, ..., `0` starting from the
Montgomery-form accumulator `acc`. -/
def montPowLoop (ctx : ct_mont_context) (base exponent : List Nat) : Nat → List Nat → List Nat
  | 0, acc => acc
  | k + 1, acc =>
      let doubled := ct_mont_mul acc acc ctx
      let candidate := ct_mont_mul doubled base ctx
      let selected := ct_select ctx.count doubled candidate (ct_bit_mask exponent k)
      montPowLoop ctx base exponent k selected

theorem montPowLoop_spec {ctx : ct_mont_context} (hctx : ctx.WellFormed)
    {base exponent acc : List Nat} {b : ZMod (limbValue ctx.modulus)} {q k : Nat}
    (hbase_len : base.length = ctx.count)
    (hbase_valid : ValidLimbs base)
    (hbase_lt : limbValue base < limbValue ctx.modulus)
    (hbase_val : (limbValue base : ZMod (limbValue ctx.modulus)) =
      b * ((limbBase ^ ctx.count : Nat) : ZMod (limbValue ctx.modulus)))
    (hexp_valid : ValidLimbs exponent)
    (hacc_len : acc.length = ctx.count)
    (hacc_valid : ValidLimbs acc)
    (hacc_lt : limbValue acc < limbValue ctx.modulus)
    (hacc_val : (limbValue acc : ZMod (limbValue ctx.modulus)) =
      b ^ q * ((limbBase ^ ctx.count : Nat) : ZMod (limbValue ctx.modulus))) :
    (montPowLoop ctx base exponent k acc).length = ctx.count ∧
    ValidLimbs (montPowLoop ctx base exponent k acc) ∧
    limbValue (montPowLoop ctx base exponent k acc) < limbValue ctx.modulus ∧
    ((limbValue (montPowLoop ctx base exponent k acc) : ZMod (limbValue ctx.modulus)) =
      b ^ (q * 2 ^ k + limbValue exponent % 2 ^ k) *
        ((limbBase ^ ctx.count : Nat) : ZMod (limbValue ctx.modulus))) := by
  let m := limbValue ctx.modulus
  let R : ZMod m := ((limbBase ^ ctx.count : Nat) : ZMod m)
  have : Fact (Nat.Prime m) := ⟨hctx.modulus_prime⟩
  have hRne : R ≠ 0 := montR_ne_zero hctx
  have hRne' : ((limbBase ^ ctx.count : Nat) : ZMod m) ≠ 0 := hRne
  revert acc q
  induction k with
  | zero =>
      intro acc q hacc_len hacc_valid hacc_lt hacc_val
      simp only [montPowLoop]
      refine ⟨hacc_len, hacc_valid, hacc_lt, ?_⟩
      rw [pow_zero, Nat.mul_one, Nat.mod_one, Nat.add_zero]
      exact hacc_val
  | succ k ih =>
      intro acc q hacc_len hacc_valid hacc_lt hacc_val
      let doubled := ct_mont_mul acc acc ctx
      let candidate := ct_mont_mul doubled base ctx
      let selected := ct_select ctx.count doubled candidate (ct_bit_mask exponent k)
      let bbit := limbValue exponent / 2 ^ k % 2
      have hdouble := ct_mont_mul_spec (lhs := acc) (rhs := acc) hctx
        hacc_len hacc_len hacc_valid hacc_valid hacc_lt hacc_lt
      obtain ⟨hd_len, hd_valid, hd_lt, hd_cong, hd_z⟩ := hdouble
      have hd_val : (limbValue doubled : ZMod m) = b ^ (2 * q) * R := by
        rw [hd_z, hacc_val]
        field_simp [hRne']
        ring
      have hcand := ct_mont_mul_spec (lhs := doubled) (rhs := base) hctx
        hd_len hbase_len hd_valid hbase_valid hd_lt hbase_lt
      obtain ⟨hc_len, hc_valid, hc_lt, hc_cong, hc_z⟩ := hcand
      have hc_val : (limbValue candidate : ZMod m) = b ^ (2 * q + 1) * R := by
        rw [hc_z, hd_val, hbase_val]
        field_simp [hRne']
        ring
      have hsel_eq := montSelectBit (count := ctx.count) (lhs := doubled)
        (rhs := candidate) (exponent := exponent) (bit := k)
        hd_len hc_len hd_valid hc_valid hexp_valid
      have hsel_len : selected.length = ctx.count := by
        by_cases hb : Nat.testBit (limbValue exponent) k
        · have hs : selected = candidate := by simp [selected, hsel_eq, hb]
          rw [hs]
          exact hc_len
        · have hs : selected = doubled := by simp [selected, hsel_eq, hb]
          rw [hs]
          exact hd_len
      have hsel_valid : ValidLimbs selected := by
        by_cases hb : Nat.testBit (limbValue exponent) k
        · have hs : selected = candidate := by simp [selected, hsel_eq, hb]
          rw [hs]
          exact hc_valid
        · have hs : selected = doubled := by simp [selected, hsel_eq, hb]
          rw [hs]
          exact hd_valid
      have hsel_lt : limbValue selected < m := by
        by_cases hb : Nat.testBit (limbValue exponent) k
        · have hs : selected = candidate := by simp [selected, hsel_eq, hb]
          rw [hs]
          exact hc_lt
        · have hs : selected = doubled := by simp [selected, hsel_eq, hb]
          rw [hs]
          exact hd_lt
      have hsel_val : (limbValue selected : ZMod m) = b ^ (2 * q + bbit) * R := by
        by_cases hb : Nat.testBit (limbValue exponent) k
        · have hbbit : bbit = 1 := by
            have htest := Nat.testBit_eq_decide_div_mod_eq (i := k) (x := limbValue exponent)
            rw [hb] at htest
            have hb1 : limbValue exponent / 2 ^ k % 2 = 1 := by simpa using htest
            simpa [bbit] using hb1
          have hs : selected = candidate := by simp [selected, hsel_eq, hb]
          rw [hs, hbbit, hc_val]
        · have hbbit : bbit = 0 := by
            have hnot : bbit ≠ 1 := by
              intro h1
              have htest : Nat.testBit (limbValue exponent) k = true := by
                rw [Nat.testBit_eq_decide_div_mod_eq]
                have hb1 : limbValue exponent / 2 ^ k % 2 = 1 := by
                  simpa [bbit] using h1
                simp [hb1]
              exact hb htest
            have hlt : bbit < 2 := by
              simpa [bbit] using Nat.mod_lt (limbValue exponent / 2 ^ k) (y := 2) (by norm_num)
            omega
          have hs : selected = doubled := by simp [selected, hsel_eq, hb]
          rw [hs, hbbit, add_zero, hd_val]
      have hrec := ih (acc := selected) (q := 2 * q + bbit) hsel_len hsel_valid hsel_lt hsel_val
      obtain ⟨hres_len, hres_valid, hres_lt, hres_val⟩ := hrec
      have hloop_succ : montPowLoop ctx base exponent (k + 1) acc =
          montPowLoop ctx base exponent k selected := rfl
      have hmod : limbValue exponent % 2 ^ (k + 1) =
          limbValue exponent % 2 ^ k + bbit * 2 ^ k := by
        have h := Nat.mod_mul (a := 2 ^ k) (b := 2) (x := limbValue exponent)
        rw [← pow_succ] at h
        rw [h, Nat.mul_comm]
      have hexp_id : (2 * q + bbit) * 2 ^ k + limbValue exponent % 2 ^ k =
          q * 2 ^ (k + 1) + limbValue exponent % 2 ^ (k + 1) := by
        rw [hmod, pow_succ]
        ring
      refine ⟨?_, ?_, ?_, ?_⟩
      · rw [hloop_succ]
        exact hres_len
      · rw [hloop_succ]
        exact hres_valid
      · rw [hloop_succ]
        exact hres_lt
      · rw [hloop_succ, hres_val, hexp_id]

end NexusForce.Crypto

namespace NexusForce.Crypto

/-- C++ `ct_mont_pow`: Montgomery exponentiation from `base` (which is already
in Montgomery form) and a `count`-limb exponent. -/
def ct_mont_pow (base exponent : List Nat) (ctx : ct_mont_context) : List Nat :=
  montPowLoop ctx base exponent ctx.bits ctx.one_mont

theorem ct_mont_pow_spec {base exponent : List Nat} {ctx : ct_mont_context}
    (hctx : ctx.WellFormed)
    (hbase_len : base.length = ctx.count)
    (hbase_valid : ValidLimbs base)
    (hbase_lt : limbValue base < limbValue ctx.modulus)
    (hexp_len : exponent.length = ctx.count)
    (hexp_valid : ValidLimbs exponent)
    (hbits : limbValue exponent < 2 ^ ctx.bits) :
    (ct_mont_pow base exponent ctx).length = ctx.count ∧
    ValidLimbs (ct_mont_pow base exponent ctx) ∧
    limbValue (ct_mont_pow base exponent ctx) < limbValue ctx.modulus ∧
    ((limbValue (ct_mont_pow base exponent ctx) : ZMod (limbValue ctx.modulus)) =
      (((limbValue base : ZMod (limbValue ctx.modulus)) *
          (((limbBase ^ ctx.count : Nat) : ZMod (limbValue ctx.modulus))⁻¹)) ^
        (limbValue exponent)) *
        ((limbBase ^ ctx.count : Nat) : ZMod (limbValue ctx.modulus))) := by
  let m := limbValue ctx.modulus
  let R : ZMod m := ((limbBase ^ ctx.count : Nat) : ZMod m)
  have : Fact (Nat.Prime m) := ⟨hctx.modulus_prime⟩
  have : ∀ bit, bit < ctx.bits → bit / limbBits < exponent.length :=
    montPowBitsInBounds hctx hexp_len
  have hRne : R ≠ 0 := montR_ne_zero hctx
  have hRne' : ((limbBase ^ ctx.count : Nat) : ZMod m) ≠ 0 := hRne
  let b : ZMod m := (limbValue base : ZMod m) * R⁻¹
  have hbase_val : (limbValue base : ZMod m) = b * R := by
    simp [b]
    field_simp [hRne']
  have hone_len : ctx.one_mont.length = ctx.count := hctx.one_mont_length
  have hone_valid : ValidLimbs ctx.one_mont := hctx.one_mont_valid
  have hone_lt : limbValue ctx.one_mont < m := by
    rw [hctx.one_mont_value]
    exact Nat.mod_lt _ (by omega)
  have hone_val : (limbValue ctx.one_mont : ZMod m) = b ^ 0 * R := by
    rw [pow_zero, one_mul]
    rw [hctx.one_mont_value]
    exact (ZMod.natCast_eq_natCast_iff _ _ m).mpr (Nat.mod_modEq _ m)
  have hloop := montPowLoop_spec (ctx := ctx) hctx (base := base) (exponent := exponent)
    (acc := ctx.one_mont) (b := b) (q := 0) (k := ctx.bits)
    hbase_len hbase_valid hbase_lt hbase_val hexp_valid
    hone_len hone_valid hone_lt hone_val
  obtain ⟨hres_len, hres_valid, hres_lt, hres_val⟩ := hloop
  have hres_val' : (limbValue (ct_mont_pow base exponent ctx) : ZMod m) =
      b ^ (limbValue exponent) * R := by
    have h := hres_val
    rw [zero_mul, zero_add, Nat.mod_eq_of_lt hbits] at h
    exact h
  have hfinal : (limbValue (ct_mont_pow base exponent ctx) : ZMod m) =
      (((limbValue base : ZMod m) * R⁻¹) ^ (limbValue exponent)) * R := by
    simpa [b] using hres_val'
  refine ⟨?_, ?_, ?_, ?_⟩
  · simpa [ct_mont_pow] using hres_len
  · simpa [ct_mont_pow] using hres_valid
  · simpa [ct_mont_pow, m] using hres_lt
  · simpa [ct_mont_pow, m, R] using hfinal

end NexusForce.Crypto

namespace NexusForce.Crypto

/-- C++ `ct_mod_exp_normal` constructs the `count`-limb value `1`. -/
def montOne (count : Nat) : List Nat :=
  1 :: List.replicate (count - 1) 0

theorem montOne_length {count : Nat} (hpos : 0 < count) :
    (montOne count).length = count := by
  simp [montOne]
  omega

theorem montOne_valid (count : Nat) : ValidLimbs (montOne count) := by
  intro x hx
  rw [montOne] at hx
  rcases List.mem_cons.mp hx with rfl | hx
  · exact limbBase_gt_one
  · rw [List.eq_of_mem_replicate hx]
    exact limbBase_pos

theorem montOne_value (count : Nat) : limbValue (montOne count) = 1 := by
  simp [montOne, limbValue_replicate_zero]

/-- C++ `ct_mod_exp_normal`: convert the normal-form base to Montgomery form
with `r2`, run `ct_mont_pow`, then convert the result back with `1`. -/
def ct_mod_exp_normal (base exponent : List Nat) (ctx : ct_mont_context) : List Nat :=
  let one := montOne ctx.count
  let base_mont := ct_mont_mul base ctx.r2 ctx
  let accumulator := ct_mont_pow base_mont exponent ctx
  ct_mont_mul accumulator one ctx

theorem ct_mod_exp_normal_spec {base exponent : List Nat} {ctx : ct_mont_context}
    (hctx : ctx.WellFormed)
    (hbase_len : base.length = ctx.count)
    (hbase_valid : ValidLimbs base)
    (hbase_lt : limbValue base < limbValue ctx.modulus)
    (hexp_len : exponent.length = ctx.count)
    (hexp_valid : ValidLimbs exponent)
    (hbits : limbValue exponent < 2 ^ ctx.bits) :
    (ct_mod_exp_normal base exponent ctx).length = ctx.count ∧
    ValidLimbs (ct_mod_exp_normal base exponent ctx) ∧
    limbValue (ct_mod_exp_normal base exponent ctx) < limbValue ctx.modulus ∧
    ((limbValue (ct_mod_exp_normal base exponent ctx) : ZMod (limbValue ctx.modulus)) =
      (limbValue base : ZMod (limbValue ctx.modulus)) ^ (limbValue exponent)) ∧
    (limbValue (ct_mod_exp_normal base exponent ctx) =
      (limbValue base ^ limbValue exponent) % limbValue ctx.modulus) := by
  let m := limbValue ctx.modulus
  let R : ZMod m := ((limbBase ^ ctx.count : Nat) : ZMod m)
  have : Fact (Nat.Prime m) := ⟨hctx.modulus_prime⟩
  have hRne : R ≠ 0 := montR_ne_zero hctx
  have hRne' : ((limbBase ^ ctx.count : Nat) : ZMod m) ≠ 0 := hRne
  have hmpos : 0 < m := by omega
  have hr2_len : ctx.r2.length = ctx.count := hctx.r2_length
  have hr2_valid : ValidLimbs ctx.r2 := hctx.r2_valid
  have hr2_lt : limbValue ctx.r2 < m := by
    rw [hctx.r2_value]
    exact Nat.mod_lt _ hmpos
  have hbm := ct_mont_mul_spec (lhs := base) (rhs := ctx.r2) hctx
    hbase_len hr2_len hbase_valid hr2_valid hbase_lt hr2_lt
  obtain ⟨hbm_len, hbm_valid, hbm_lt, hbm_cong, hbm_z⟩ := hbm
  have hr2_cast : (limbValue ctx.r2 : ZMod m) = R ^ 2 := by
    rw [hctx.r2_value, ← Nat.cast_pow]
    exact (ZMod.natCast_eq_natCast_iff _ _ m).mpr (Nat.mod_modEq _ m)
  have hbm_z' : (limbValue (ct_mont_mul base ctx.r2 ctx) : ZMod m) =
      (limbValue base : ZMod m) * R := by
    rw [hbm_z, hr2_cast]
    field_simp [hRne']
    ring
  have hpow := ct_mont_pow_spec (base := ct_mont_mul base ctx.r2 ctx)
    (exponent := exponent) hctx hbm_len hbm_valid hbm_lt hexp_len hexp_valid hbits
  obtain ⟨hpow_len, hpow_valid, hpow_lt, hpow_z⟩ := hpow
  have hbm_div : (limbValue (ct_mont_mul base ctx.r2 ctx) : ZMod m) * R⁻¹ =
      (limbValue base : ZMod m) := by
    rw [hbm_z']
    field_simp [hRne']
  have hacc_z : (limbValue (ct_mont_pow (ct_mont_mul base ctx.r2 ctx) exponent ctx) :
      ZMod m) = (limbValue base : ZMod m) ^ (limbValue exponent) * R := by
    rw [hpow_z, hbm_div]
  have hone_len : (montOne ctx.count).length = ctx.count :=
    montOne_length hctx.count_pos
  have hone_valid : ValidLimbs (montOne ctx.count) := montOne_valid ctx.count
  have hone_value : limbValue (montOne ctx.count) = 1 := montOne_value ctx.count
  have hone_lt : limbValue (montOne ctx.count) < m := by
    rw [hone_value]
    have hgt := hctx.modulus_gt_two
    omega
  have hfin := ct_mont_mul_spec
    (lhs := ct_mont_pow (ct_mont_mul base ctx.r2 ctx) exponent ctx)
    (rhs := montOne ctx.count) hctx hpow_len hone_len hpow_valid hone_valid hpow_lt hone_lt
  obtain ⟨hfin_len, hfin_valid, hfin_lt, hfin_cong, hfin_z⟩ := hfin
  have hfin_z' : (limbValue (ct_mont_mul
      (ct_mont_pow (ct_mont_mul base ctx.r2 ctx) exponent ctx) (montOne ctx.count) ctx) :
      ZMod m) = (limbValue base : ZMod m) ^ (limbValue exponent) := by
    rw [hfin_z, hacc_z, hone_value]
    field_simp [hRne']
    ring
  have hfin_z_nat : (limbValue (ct_mont_mul
      (ct_mont_pow (ct_mont_mul base ctx.r2 ctx) exponent ctx) (montOne ctx.count) ctx) :
      ZMod m) = ((limbValue base ^ limbValue exponent : Nat) : ZMod m) := by
    rw [hfin_z', ← Nat.cast_pow]
  have hfin_nat : limbValue (ct_mont_mul
      (ct_mont_pow (ct_mont_mul base ctx.r2 ctx) exponent ctx) (montOne ctx.count) ctx) =
      (limbValue base ^ limbValue exponent) % m := by
    have hmod : limbValue (ct_mont_mul
        (ct_mont_pow (ct_mont_mul base ctx.r2 ctx) exponent ctx) (montOne ctx.count) ctx) % m =
        (limbValue base ^ limbValue exponent) % m :=
      (ZMod.natCast_eq_natCast_iff _ _ m).mp hfin_z_nat
    have hlt : limbValue (ct_mont_mul
        (ct_mont_pow (ct_mont_mul base ctx.r2 ctx) exponent ctx) (montOne ctx.count) ctx) < m :=
      hfin_lt
    rwa [Nat.mod_eq_of_lt hlt] at hmod
  refine ⟨?_, ?_, ?_, ?_, ?_⟩
  · simpa [ct_mod_exp_normal] using hfin_len
  · simpa [ct_mod_exp_normal] using hfin_valid
  · simpa [ct_mod_exp_normal, m] using hfin_lt
  · simpa [ct_mod_exp_normal, m] using hfin_z'
  · simpa [ct_mod_exp_normal, m] using hfin_nat

end NexusForce.Crypto

namespace NexusForce.Crypto

/-- C++ `ct_mod_inverse_prime`: exponentiate the value to `modulus - 2`, the
Fermat exponent stored in `context.minus_two`. -/
def ct_mod_inverse_prime (value : List Nat) (ctx : ct_mont_context) : List Nat :=
  ct_mod_exp_normal value ctx.minus_two ctx

theorem ct_mod_inverse_prime_spec {value : List Nat} {ctx : ct_mont_context}
    (hctx : ctx.WellFormed)
    (hvalue_len : value.length = ctx.count)
    (hvalue_valid : ValidLimbs value)
    (hvalue_lt : limbValue value < limbValue ctx.modulus) :
    (ct_mod_inverse_prime value ctx).length = ctx.count ∧
    ValidLimbs (ct_mod_inverse_prime value ctx) ∧
    limbValue (ct_mod_inverse_prime value ctx) < limbValue ctx.modulus ∧
    ((limbValue (ct_mod_inverse_prime value ctx) : ZMod (limbValue ctx.modulus)) =
      (limbValue value : ZMod (limbValue ctx.modulus)) ^ (limbValue ctx.modulus - 2)) ∧
    (limbValue (ct_mod_inverse_prime value ctx) =
      (limbValue value ^ (limbValue ctx.modulus - 2)) % limbValue ctx.modulus) := by
  have h := ct_mod_exp_normal_spec (base := value) (exponent := ctx.minus_two) hctx
    hvalue_len hvalue_valid hvalue_lt hctx.minus_two_length hctx.minus_two_valid
    hctx.bits_covers_minus_two
  obtain ⟨hlen, hvalid, hlt, hz, hnat⟩ := h
  have hz' : (limbValue (ct_mod_exp_normal value ctx.minus_two ctx) :
      ZMod (limbValue ctx.modulus)) =
      (limbValue value : ZMod (limbValue ctx.modulus)) ^ (limbValue ctx.modulus - 2) := by
    simpa [hctx.minus_two_value] using hz
  have hnat' : limbValue (ct_mod_exp_normal value ctx.minus_two ctx) =
      (limbValue value ^ (limbValue ctx.modulus - 2)) % limbValue ctx.modulus := by
    simpa [hctx.minus_two_value] using hnat
  refine ⟨?_, ?_, ?_, ?_, ?_⟩
  · simpa [ct_mod_inverse_prime] using hlen
  · simpa [ct_mod_inverse_prime] using hvalid
  · simpa [ct_mod_inverse_prime] using hlt
  · simpa [ct_mod_inverse_prime] using hz'
  · simpa [ct_mod_inverse_prime] using hnat'

theorem ct_mod_inverse_prime_eq_inv {value : List Nat} {ctx : ct_mont_context}
    (hctx : ctx.WellFormed)
    (hvalue_len : value.length = ctx.count)
    (hvalue_valid : ValidLimbs value)
    (hvalue_lt : limbValue value < limbValue ctx.modulus)
    (hvalue_ne : limbValue value ≠ 0) :
    ((limbValue (ct_mod_inverse_prime value ctx) : ZMod (limbValue ctx.modulus)) =
      (limbValue value : ZMod (limbValue ctx.modulus))⁻¹) := by
  let m := limbValue ctx.modulus
  have : Fact (Nat.Prime m) := ⟨hctx.modulus_prime⟩
  have hspec := ct_mod_inverse_prime_spec (value := value) hctx
    hvalue_len hvalue_valid hvalue_lt
  obtain ⟨_, _, _, hz, _⟩ := hspec
  have hz' : (limbValue (ct_mod_inverse_prime value ctx) : ZMod m) =
      (limbValue value : ZMod m) ^ (m - 2) := by
    simpa [m] using hz
  have hval_ne : (limbValue value : ZMod m) ≠ 0 := by
    intro hzero
    have hdvd : m ∣ limbValue value :=
      (ZMod.natCast_eq_zero_iff (limbValue value) m).mp hzero
    have hpos : 0 < limbValue value := Nat.pos_of_ne_zero hvalue_ne
    have hmle : m ≤ limbValue value := Nat.le_of_dvd hpos hdvd
    have hlt : limbValue value < m := hvalue_lt
    omega
  have hmgt : 2 < m := hctx.modulus_gt_two
  have hfermat : (limbValue value : ZMod m) ^ (m - 1) = 1 :=
    ZMod.pow_card_sub_one_eq_one (p := m) (a := (limbValue value : ZMod m)) hval_ne
  have hsplit : (limbValue value : ZMod m) ^ (m - 1) =
      (limbValue value : ZMod m) ^ (m - 2) * (limbValue value : ZMod m) := by
    have hm1 : m - 1 = m - 2 + 1 := by omega
    rw [hm1, pow_succ]
  have hprod : (limbValue value : ZMod m) ^ (m - 2) * (limbValue value : ZMod m) = 1 := by
    rw [← hsplit]
    exact hfermat
  have hinv : (limbValue value : ZMod m) ^ (m - 2) = (limbValue value : ZMod m)⁻¹ := by
    calc
      (limbValue value : ZMod m) ^ (m - 2)
          = (limbValue value : ZMod m) ^ (m - 2) * 1 := by ring
      _ = (limbValue value : ZMod m) ^ (m - 2) *
            ((limbValue value : ZMod m) * (limbValue value : ZMod m)⁻¹) := by
            rw [mul_inv_cancel₀ hval_ne]
      _ = ((limbValue value : ZMod m) ^ (m - 2) * (limbValue value : ZMod m)) *
            (limbValue value : ZMod m)⁻¹ := by ring
      _ = 1 * (limbValue value : ZMod m)⁻¹ := by rw [hprod]
      _ = (limbValue value : ZMod m)⁻¹ := by ring
  rw [hz', hinv]

end NexusForce.Crypto
