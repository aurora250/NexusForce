import NexusForce.Crypto.CtArith

/-!
# Fixed-width multiplication and 2^32 modular inversion

This module models the `ct_mul` and `ct_inverse_mod_2_32` routines from
`src/core/crypto/ct_arith.hpp` on little-endian 32-bit limb lists.

`ct_mul` is modelled by the same two-stage carry loops as the C++ routine: the
inner `ct_mulAddAux` folds one row of the schoolbook product into a limb suffix
and propagates the row carry, while `ct_mulAux` advances the row position by
finalising one limb per row.  The C++ routine writes exactly `2 * count` limbs
and returns no separate final carry.  The model keeps the carry explicit in
`ct_mulAddAux`; the value theorem shows that for valid inputs the carry never
leaves the `2 * count`-limb buffer, so the returned value is the exact integer
product.  Inputs longer than `count` are truncated to their first `count` limbs;
missing limbs behave as zero padding, in the same spirit as the base layer's
`take`-based specifications.

`ct_inverse_mod_2_32` performs six Newton iterations `x ← x * (2 - value * x)`
in 32-bit wrapping arithmetic starting from `x = 1`.  The proof tracks the
2-adic precision: the fifth iteration already satisfies
`value * x ≡ 1 (mod 2^32)`, and the sixth preserves that invariant.
-/

namespace NexusForce.Crypto

/-! ## Multiplication -/

/-- The inner `j`/`k` carry loops of C++ `ct_mul`: fold `a * rhs` into a limb
suffix with an incoming carry, returning the updated suffix and the carry that
leaves its top limb.  Once the `rhs` limbs are exhausted the remaining suffix
limbs only absorb the carry, which is the `k` loop of the C++ routine. -/
def ct_mulAddAux : List Nat → Nat → List Nat → Nat → List Nat × Nat
  | s :: ss, a, y :: ys, carry =>
      let current := s + a * y + carry
      let rest := ct_mulAddAux ss a ys (current / limbBase)
      ((current % limbBase) :: rest.1, rest.2)
  | s :: ss, _, [], carry =>
      let current := s + carry
      let rest := ct_mulAddAux ss 0 [] (current / limbBase)
      ((current % limbBase) :: rest.1, rest.2)
  | [], _, _, carry => ([], carry)

theorem ct_mulAddAux_spec (suffix : List Nat) :
    ∀ (a : Nat) (rhs : List Nat) (carry : Nat),
      ValidLimbs suffix → ValidLimbs rhs → rhs.length ≤ suffix.length →
      (ct_mulAddAux suffix a rhs carry).1.length = suffix.length ∧
      ValidLimbs (ct_mulAddAux suffix a rhs carry).1 ∧
      limbValue (ct_mulAddAux suffix a rhs carry).1 +
          limbBase ^ suffix.length * (ct_mulAddAux suffix a rhs carry).2 =
        limbValue suffix + a * limbValue rhs + carry := by
  induction suffix with
  | nil =>
      intro a rhs carry _ hrhs hle
      have hnil : rhs = [] := by
        cases rhs with
        | nil => rfl
        | cons y ys => simp at hle
      subst hnil
      simp [ct_mulAddAux, ValidLimbs]
  | cons s ss ih =>
      intro a rhs carry hs hrhs hle
      have hs' : ValidLimbs ss := validLimbs_tail hs
      cases rhs with
      | nil =>
          have hrec := ih 0 [] ((s + carry) / limbBase) hs' validLimbs_nil (Nat.zero_le _)
          simp only [ct_mulAddAux]
          refine ⟨?_, ?_, ?_⟩
          · simp [hrec.1]
          · intro z hz
            rcases List.mem_cons.mp hz with rfl | hz
            · exact Nat.mod_lt _ limbBase_pos
            · exact hrec.2.1 z hz
          · have hmod : (s + carry) % limbBase + limbBase * ((s + carry) / limbBase) =
                s + carry := Nat.mod_add_div _ _
            have hpow : limbBase ^ (ss.length + 1) = limbBase ^ ss.length * limbBase := by
              rw [pow_succ]
            simp only [limbValue_cons, limbValue_nil, List.length_cons, Nat.mul_zero, Nat.add_zero]
            nlinarith [hrec.2.2, hmod, hpow]
      | cons y ys =>
          have hle_rec : ys.length ≤ ss.length := by
            simp only [List.length_cons] at hle
            omega
          have hrec := ih a ys ((s + a * y + carry) / limbBase) hs'
            (validLimbs_tail hrhs) hle_rec
          simp only [ct_mulAddAux]
          refine ⟨?_, ?_, ?_⟩
          · simp [hrec.1]
          · intro z hz
            rcases List.mem_cons.mp hz with rfl | hz
            · exact Nat.mod_lt _ limbBase_pos
            · exact hrec.2.1 z hz
          · have hmod : (s + a * y + carry) % limbBase +
                limbBase * ((s + a * y + carry) / limbBase) = s + a * y + carry :=
              Nat.mod_add_div _ _
            have hpow : limbBase ^ (ss.length + 1) = limbBase ^ ss.length * limbBase := by
              rw [pow_succ]
            simp only [limbValue_cons, List.length_cons]
            nlinarith [hrec.2.2, hmod, hpow]


/-- The outer `i` loop of C++ `ct_mul`: process the rows of `lhs` one at a
time.  Each row updates the suffix beginning at the current row position and
finalises the low limb of that row into `pref`. -/
def ct_mulAux : List Nat → List Nat → List Nat → List Nat → List Nat
  | [], _, pref, suffix => pref ++ suffix
  | a :: as, rhs, pref, suffix =>
      match (ct_mulAddAux suffix a rhs 0).1 with
      | [] => pref ++ suffix
      | l :: ls => ct_mulAux as rhs (pref ++ [l]) ls

theorem ct_mulAux_spec (n : Nat) (rhs : List Nat) :
    ∀ (rows pref suffix : List Nat) (total : Nat),
      ValidLimbs rhs →
      rhs.length ≤ n →
      rows.length + pref.length ≤ n →
      suffix.length = 2 * n - pref.length →
      ValidLimbs rows →
      ValidLimbs pref →
      ValidLimbs suffix →
      limbValue pref + limbBase ^ pref.length * limbValue suffix +
          limbBase ^ pref.length * limbValue rows * limbValue rhs = total →
      total < limbBase ^ (2 * n) →
      (ct_mulAux rows rhs pref suffix).length = 2 * n ∧
      ValidLimbs (ct_mulAux rows rhs pref suffix) ∧
      limbValue (ct_mulAux rows rhs pref suffix) = total := by
  intro rows
  induction rows with
  | nil =>
      intro pref suffix total hrhs hrhslen hlen hslen hrows hpre hsuf hval htotal
      have hplen : pref.length ≤ n := by simpa using hlen
      have hsum : pref.length + suffix.length = 2 * n := by omega
      have hval' : limbValue pref + limbBase ^ pref.length * limbValue suffix = total := by
        simpa using hval
      refine ⟨?_, ?_, ?_⟩
      · simp [ct_mulAux, List.length_append, hsum]
      · simpa [ct_mulAux] using
          (validLimbs_append_iff (xs := pref) (ys := suffix)).mpr ⟨hpre, hsuf⟩
      · rw [ct_mulAux, limbValue_append]
        exact hval'
  | cons a as ih =>
      intro pref suffix total hrhs hrhslen hlen hslen hrows hpre hsuf hval htotal
      have hrows' : ValidLimbs as := validLimbs_tail hrows
      simp only [List.length_cons] at hlen
      have hplen_le : pref.length ≤ n := by omega
      have hrowslen : as.length + pref.length ≤ n := by omega
      have hrhs_suffix : rhs.length ≤ suffix.length := by omega
      have hsuffix_pos : 0 < suffix.length := by omega
      have hout := ct_mulAddAux_spec suffix a rhs 0 hsuf hrhs hrhs_suffix
      have houtval : limbValue (ct_mulAddAux suffix a rhs 0).1 +
            limbBase ^ suffix.length * (ct_mulAddAux suffix a rhs 0).2 =
          limbValue suffix + a * limbValue rhs := by
        simpa using hout.2.2
      have hle_total : limbBase ^ pref.length * (limbValue suffix + a * limbValue rhs) ≤ total := by
        rw [← hval]
        simp only [limbValue_cons]
        have h1 : limbBase ^ pref.length * (limbValue suffix + a * limbValue rhs) =
            limbBase ^ pref.length * limbValue suffix +
              limbBase ^ pref.length * a * limbValue rhs := by ring
        have h2 : limbBase ^ pref.length * (a + limbBase * limbValue as) * limbValue rhs =
            limbBase ^ pref.length * a * limbValue rhs +
              limbBase ^ pref.length * limbBase * limbValue as * limbValue rhs := by ring
        rw [h1, h2]
        omega
      have hpow_split : limbBase ^ (2 * n) =
          limbBase ^ pref.length * limbBase ^ (2 * n - pref.length) := by
        rw [← pow_add]
        congr 1
        omega
      have hlt_total : limbBase ^ pref.length * (limbValue suffix + a * limbValue rhs) <
          limbBase ^ (2 * n) := lt_of_le_of_lt hle_total htotal
      have hltX : limbValue suffix + a * limbValue rhs < limbBase ^ (2 * n - pref.length) := by
        have hlt' : limbBase ^ pref.length * (limbValue suffix + a * limbValue rhs) <
            limbBase ^ pref.length * limbBase ^ (2 * n - pref.length) := by
          rw [← hpow_split]
          exact hlt_total
        exact Nat.lt_of_mul_lt_mul_left hlt'
      have hbound : limbValue suffix + a * limbValue rhs < limbBase ^ suffix.length := by
        rwa [hslen]
      have hcarry_zero : (ct_mulAddAux suffix a rhs 0).2 = 0 := by
        have hcle : limbBase ^ suffix.length * (ct_mulAddAux suffix a rhs 0).2 ≤
            limbValue suffix + a * limbValue rhs := by
          have hle : limbBase ^ suffix.length * (ct_mulAddAux suffix a rhs 0).2 ≤
              limbValue (ct_mulAddAux suffix a rhs 0).1 +
                limbBase ^ suffix.length * (ct_mulAddAux suffix a rhs 0).2 := Nat.le_add_left _ _
          rw [houtval] at hle
          exact hle
        by_contra hc
        have hcpos : 0 < (ct_mulAddAux suffix a rhs 0).2 := Nat.pos_of_ne_zero hc
        have hle_pow : limbBase ^ suffix.length ≤
            limbBase ^ suffix.length * (ct_mulAddAux suffix a rhs 0).2 :=
          Nat.le_mul_of_pos_right _ hcpos
        have hlt : limbBase ^ suffix.length < limbBase ^ suffix.length :=
          lt_of_le_of_lt hle_pow (lt_of_le_of_lt hcle hbound)
        exact Nat.lt_irrefl _ hlt
      have houtval0 : limbValue (ct_mulAddAux suffix a rhs 0).1 =
          limbValue suffix + a * limbValue rhs := by
        have h := houtval
        rw [hcarry_zero, Nat.mul_zero, Nat.add_zero] at h
        exact h
      have houtpos : 0 < (ct_mulAddAux suffix a rhs 0).1.length := by
        rw [hout.1]
        exact hsuffix_pos
      obtain ⟨l, ls, hout_eq⟩ := List.exists_cons_of_length_pos houtpos
      have hl_lt : l < limbBase := by
        have hv := hout.2.1
        rw [hout_eq] at hv
        exact validLimbs_head hv
      have hls_valid : ValidLimbs ls := by
        have hv := hout.2.1
        rw [hout_eq] at hv
        exact validLimbs_tail hv
      have hls_len : ls.length = suffix.length - 1 := by
        have hlenout := hout.1
        rw [hout_eq] at hlenout
        simp only [List.length_cons] at hlenout
        omega
      have hplen1 : (pref ++ [l]).length = pref.length + 1 := by simp
      have hpre' : ValidLimbs (pref ++ [l]) :=
        (validLimbs_append_iff (xs := pref) (ys := [l])).mpr
          ⟨hpre, (validLimbs_singleton l).mpr hl_lt⟩
      have hlen' : as.length + (pref ++ [l]).length ≤ n := by
        rw [hplen1]
        omega
      have hslen' : ls.length = 2 * n - (pref ++ [l]).length := by
        rw [hplen1]
        omega
      have hout_ls : l + limbBase * limbValue ls = limbValue suffix + a * limbValue rhs := by
        have h := houtval0
        rw [hout_eq] at h
        simpa using h
      have hval' : limbValue (pref ++ [l]) +
            limbBase ^ (pref ++ [l]).length * limbValue ls +
            limbBase ^ (pref ++ [l]).length * limbValue as * limbValue rhs = total := by
        have hprefixval : limbValue (pref ++ [l]) =
            limbValue pref + limbBase ^ pref.length * l := by
          rw [limbValue_append]
          simp
        have hls_eq : limbBase ^ pref.length * l +
            limbBase ^ (pref.length + 1) * limbValue ls =
            limbBase ^ pref.length * (limbValue suffix + a * limbValue rhs) := by
          rw [pow_succ]
          calc
            limbBase ^ pref.length * l + limbBase ^ pref.length * limbBase * limbValue ls
                = limbBase ^ pref.length * (l + limbBase * limbValue ls) := by ring
            _ = limbBase ^ pref.length * (limbValue suffix + a * limbValue rhs) := by rw [hout_ls]
        calc
          limbValue (pref ++ [l]) + limbBase ^ (pref ++ [l]).length * limbValue ls +
                limbBase ^ (pref ++ [l]).length * limbValue as * limbValue rhs
              = (limbValue pref + limbBase ^ pref.length * l) +
                    limbBase ^ (pref.length + 1) * limbValue ls +
                    limbBase ^ (pref.length + 1) * limbValue as * limbValue rhs := by
                  rw [hprefixval, hplen1]
          _ = limbValue pref +
                (limbBase ^ pref.length * l + limbBase ^ (pref.length + 1) * limbValue ls) +
                limbBase ^ (pref.length + 1) * limbValue as * limbValue rhs := by ring
          _ = limbValue pref + limbBase ^ pref.length * (limbValue suffix + a * limbValue rhs) +
                limbBase ^ (pref.length + 1) * limbValue as * limbValue rhs := by rw [hls_eq]
          _ = limbValue pref + limbBase ^ pref.length * limbValue suffix +
                limbBase ^ pref.length * (a + limbBase * limbValue as) * limbValue rhs := by
                  rw [pow_succ]; ring
          _ = limbValue pref + limbBase ^ pref.length * limbValue suffix +
                limbBase ^ pref.length * limbValue (a :: as) * limbValue rhs := by
                  rw [limbValue_cons]
          _ = total := hval
      have hres := ih (pref ++ [l]) ls total hrhs hrhslen hlen' hslen' hrows' hpre' hls_valid hval' htotal
      have hgoal : ct_mulAux (a :: as) rhs pref suffix =
          ct_mulAux as rhs (pref ++ [l]) ls := by
        simp only [ct_mulAux, hout_eq]
      rw [hgoal]
      exact hres


/-- C++ `ct_mul`: multiply the first `count` limbs of `lhs` and `rhs` and
return the `2 * count`-limb product buffer written by the C++ routine. -/
def ct_mul (count : Nat) (lhs rhs : List Nat) : List Nat :=
  ct_mulAux (lhs.take count) (rhs.take count) [] (List.replicate (2 * count) 0)

/-- Specification of `ct_mul` for arbitrary valid inputs: the result always has
`2 * count` valid limbs and represents the product of the truncated operands.
In particular the carry that leaves the top limb of the buffer is zero. -/
theorem ct_mul_spec {count : Nat} {lhs rhs : List Nat}
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_mul count lhs rhs).length = 2 * count ∧
    ValidLimbs (ct_mul count lhs rhs) ∧
    limbValue (ct_mul count lhs rhs) =
      limbValue (lhs.take count) * limbValue (rhs.take count) := by
  set rows := lhs.take count with hrowsdef
  set rr := rhs.take count with hrrdef
  have hrows_valid : ValidLimbs rows := validLimbs_take hx count
  have hrhs_valid : ValidLimbs rr := validLimbs_take hy count
  have hrows_len : rows.length ≤ count := by
    rw [hrowsdef, List.length_take]
    exact Nat.min_le_left _ _
  have hrhs_len : rr.length ≤ count := by
    rw [hrrdef, List.length_take]
    exact Nat.min_le_left _ _
  have hzero_valid : ValidLimbs (List.replicate (2 * count) 0) :=
    validLimbs_replicate _ _ limbBase_pos
  have hzero_len : (List.replicate (2 * count) 0).length = 2 * count := by simp
  have hzero_val : limbValue (List.replicate (2 * count) 0) = 0 := limbValue_replicate_zero _
  have hbound : limbValue rows * limbValue rr < limbBase ^ (2 * count) := by
    have h1 : limbValue rows < limbBase ^ count :=
      lt_of_lt_of_le (limbValue_lt_pow hrows_valid)
        (Nat.pow_le_pow_right limbBase_pos hrows_len)
    have h2 : limbValue rr < limbBase ^ count :=
      lt_of_lt_of_le (limbValue_lt_pow hrhs_valid)
        (Nat.pow_le_pow_right limbBase_pos hrhs_len)
    have hpow : limbBase ^ count * limbBase ^ count = limbBase ^ (2 * count) := by
      rw [← pow_add]
      congr 1
      omega
    rw [← hpow]
    exact Nat.mul_lt_mul'' h1 h2
  have hval : limbValue ([] : List Nat) + limbBase ^ ([] : List Nat).length *
        limbValue (List.replicate (2 * count) 0) +
        limbBase ^ ([] : List Nat).length * limbValue rows * limbValue rr =
      limbValue rows * limbValue rr := by
    simp [hzero_val]
  have hmain := ct_mulAux_spec count rr rows [] (List.replicate (2 * count) 0)
    (limbValue rows * limbValue rr) hrhs_valid hrhs_len (by simpa using hrows_len)
    (by simp [hzero_len]) hrows_valid validLimbs_nil hzero_valid hval hbound
  have hct : ct_mul count lhs rhs =
      ct_mulAux rows rr [] (List.replicate (2 * count) 0) := by
    rw [ct_mul, hrowsdef, hrrdef]
  rw [hct]
  simpa [hrowsdef, hrrdef] using hmain

/-- Inputs whose lengths are at most `count` are multiplied exactly: the
`take` in `ct_mul` is the identity on them. -/
theorem ct_mul_spec_of_length_le {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length ≤ count) (hr : rhs.length ≤ count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_mul count lhs rhs).length = 2 * count ∧
    ValidLimbs (ct_mul count lhs rhs) ∧
    limbValue (ct_mul count lhs rhs) = limbValue lhs * limbValue rhs := by
  have h := ct_mul_spec (count := count) (lhs := lhs) (rhs := rhs) hx hy
  have htl : lhs.take count = lhs := List.take_of_length_le hl
  have htr : rhs.take count = rhs := List.take_of_length_le hr
  simpa [htl, htr] using h

/-- When both operands have exactly `count` limbs, `ct_mul` returns their exact
integer product in the `2 * count`-limb representation. -/
theorem ct_mul_spec_of_length {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_mul count lhs rhs).length = 2 * count ∧
    ValidLimbs (ct_mul count lhs rhs) ∧
    limbValue (ct_mul count lhs rhs) = limbValue lhs * limbValue rhs := by
  have h := ct_mul_spec (count := count) (lhs := lhs) (rhs := rhs) hx hy
  have htl : lhs.take count = lhs := List.take_of_length_le (by omega)
  have htr : rhs.take count = rhs := List.take_of_length_le (by omega)
  simpa [htl, htr] using h

theorem ct_mul_length (count : Nat) (lhs rhs : List Nat)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    (ct_mul count lhs rhs).length = 2 * count :=
  (ct_mul_spec hx hy).1

theorem ct_mul_valid (count : Nat) (lhs rhs : List Nat)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    ValidLimbs (ct_mul count lhs rhs) :=
  (ct_mul_spec hx hy).2.1

theorem ct_mul_value {count : Nat} {lhs rhs : List Nat}
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    limbValue (ct_mul count lhs rhs) =
      limbValue (lhs.take count) * limbValue (rhs.take count) :=
  (ct_mul_spec hx hy).2.2

theorem ct_mul_value_of_length {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length = count) (hr : rhs.length = count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    limbValue (ct_mul count lhs rhs) = limbValue lhs * limbValue rhs :=
  (ct_mul_spec_of_length hl hr hx hy).2.2

theorem ct_mul_value_of_length_le {count : Nat} {lhs rhs : List Nat}
    (hl : lhs.length ≤ count) (hr : rhs.length ≤ count)
    (hx : ValidLimbs lhs) (hy : ValidLimbs rhs) :
    limbValue (ct_mul count lhs rhs) = limbValue lhs * limbValue rhs :=
  (ct_mul_spec_of_length_le hl hr hx hy).2.2


/-! ## Inversion modulo `2^32` -/

/-- One C++ Newton iteration `x *= 2U - value * x` in 32-bit wrapping
arithmetic. -/
def ct_inverse_mod_2_32_step (value x : Nat) : Nat :=
  (x * ((2 + limbBase - (value * x) % limbBase) % limbBase)) % limbBase

theorem ct_inverse_mod_2_32_step_lt (value x : Nat) :
    ct_inverse_mod_2_32_step value x < limbBase :=
  Nat.mod_lt _ limbBase_pos

/-- One Newton step doubles the 2-adic precision of an inverse: an inverse
modulo `2^m` becomes an inverse modulo `2^(2m)`.  The hypothesis `2 * m ≤ 32`
ensures that reducing modulo `2^32` does not lose the needed precision. -/
theorem ct_inverse_step_double {value x m : Nat}
    (hm1 : 1 ≤ m) (hm : 2 * m ≤ 32)
    (h : (value * x) % 2 ^ m = 1) :
    (value * ct_inverse_mod_2_32_step value x) % 2 ^ (2 * m) = 1 := by
  set M := 2 ^ m with hMdef
  set M2 := 2 ^ (2 * m) with hM2def
  set r := (value * x) % limbBase with hrdef
  set t := (2 + limbBase - r) % limbBase with htdef
  have hM2_dvd : M2 ∣ limbBase := by
    rw [limbBase_eq, hM2def]
    exact Nat.pow_dvd_pow 2 hm
  have hM2_gt_one : 1 < M2 := by
    rw [hM2def]
    exact Nat.one_lt_two_pow (by omega)
  have hr_lt : r < limbBase := by
    rw [hrdef]; exact Nat.mod_lt _ limbBase_pos
  have hcast_mod : ∀ a : Nat, ((a % limbBase : Nat) : ZMod M2) = (a : ZMod M2) := by
    intro a
    rw [ZMod.natCast_eq_natCast_iff']
    exact Nat.mod_mod_of_dvd a hM2_dvd
  have hcast_r : ((r : Nat) : ZMod M2) = (value * x : Nat) := by
    rw [hrdef]
    exact hcast_mod (value * x)
  have hcast_t : ((t : Nat) : ZMod M2) = 2 - (value * x : Nat) := by
    have hsub : ((2 + limbBase - r : Nat) : ZMod M2) =
        (2 : ZMod M2) + (limbBase : ZMod M2) - (r : ZMod M2) := by
      rw [Nat.cast_sub (by omega : r ≤ 2 + limbBase), Nat.cast_add]
      ring
    have hB0 : ((limbBase : Nat) : ZMod M2) = 0 := by
      rw [ZMod.natCast_eq_zero_iff]
      exact hM2_dvd
    calc
      ((t : Nat) : ZMod M2) = ((2 + limbBase - r) % limbBase : Nat) := by rw [htdef]
      _ = ((2 + limbBase - r : Nat) : ZMod M2) := hcast_mod _
      _ = (2 : ZMod M2) + (limbBase : ZMod M2) - (r : ZMod M2) := hsub
      _ = 2 - (value * x : Nat) := by rw [hB0, hcast_r]; ring
  set q := (value * x) / M with hqdef
  have hqeq : value * x = M * q + 1 := by
    have hmodM : (value * x) % M = 1 := by rw [hMdef]; exact h
    have hdiv := Nat.div_add_mod (value * x) M
    rw [hmodM, ← hqdef] at hdiv
    omega
  have hqcast : ((value * x : Nat) : ZMod M2) = 1 + (M : ZMod M2) * (q : ZMod M2) := by
    rw [hqeq]
    push_cast
    ring
  have hM_sq : ((M : ZMod M2) * (M : ZMod M2)) = 0 := by
    have hMeq : M * M = M2 := by
      rw [hMdef, hM2def, ← pow_add]
      congr 1
      omega
    calc
      (M : ZMod M2) * (M : ZMod M2) = ((M * M : Nat) : ZMod M2) := by push_cast; ring
      _ = (M2 : ZMod M2) := by rw [hMeq]
      _ = 0 := ZMod.natCast_self M2
  have hMq_sq : ((M : ZMod M2) * (q : ZMod M2)) ^ 2 = 0 := by
    calc
      ((M : ZMod M2) * (q : ZMod M2)) ^ 2
          = ((M : ZMod M2) * (M : ZMod M2)) * (q : ZMod M2) ^ 2 := by ring
      _ = 0 := by rw [hM_sq, zero_mul]
  have hcast_x : ((ct_inverse_mod_2_32_step value x : Nat) : ZMod M2) =
      (x : ZMod M2) * (t : ZMod M2) := by
    have hmod := hcast_mod (x * t)
    calc
      ((ct_inverse_mod_2_32_step value x : Nat) : ZMod M2) = (((x * t) % limbBase : Nat) : ZMod M2) := by
        rw [ct_inverse_mod_2_32_step, htdef]
      _ = ((x * t : Nat) : ZMod M2) := hmod
      _ = (x : ZMod M2) * (t : ZMod M2) := by push_cast; ring
  have hVXT : ((value * ct_inverse_mod_2_32_step value x : Nat) : ZMod M2) = 1 := by
    calc
      ((value * ct_inverse_mod_2_32_step value x : Nat) : ZMod M2)
          = (value : ZMod M2) * ((ct_inverse_mod_2_32_step value x : Nat) : ZMod M2) := by push_cast; ring
      _ = (value : ZMod M2) * ((x : ZMod M2) * (t : ZMod M2)) := by rw [hcast_x]
      _ = ((value * x : Nat) : ZMod M2) * (t : ZMod M2) := by push_cast; ring
      _ = ((value * x : Nat) : ZMod M2) * (2 - (value * x : Nat)) := by rw [hcast_t]
      _ = (1 + (M : ZMod M2) * (q : ZMod M2)) * (2 - (1 + (M : ZMod M2) * (q : ZMod M2))) := by
          rw [hqcast]
      _ = 1 - ((M : ZMod M2) * (q : ZMod M2)) ^ 2 := by ring
      _ = 1 := by rw [hMq_sq, sub_zero]
  have hVXT' : ((value * ct_inverse_mod_2_32_step value x : Nat) : ZMod M2) =
      ((1 : Nat) : ZMod M2) := by simpa using hVXT
  have hmod := (ZMod.natCast_eq_natCast_iff' (value * ct_inverse_mod_2_32_step value x) 1 M2).mp hVXT'
  have h1 : 1 % M2 = 1 := Nat.mod_eq_of_lt hM2_gt_one
  rw [h1] at hmod
  simpa [M2] using hmod


theorem ct_inverse_step_preserve {value x : Nat}
    (h : (value * x) % limbBase = 1) :
    (value * ct_inverse_mod_2_32_step value x) % limbBase = 1 := by
  unfold ct_inverse_mod_2_32_step
  have hb : 1 < limbBase := limbBase_gt_one
  have ht : (2 + limbBase - (value * x) % limbBase) % limbBase = 1 := by
    rw [h]
    have hsub : 2 + limbBase - 1 = limbBase + 1 := by omega
    rw [hsub, Nat.add_mod_left, Nat.mod_eq_of_lt hb]
  rw [ht]
  simp only [Nat.mul_one]
  rw [Nat.mul_mod_mod, h]

/-- C++ `ct_inverse_mod_2_32`: six Newton iterations starting from `x = 1`. -/
def ct_inverse_mod_2_32 (value : Nat) : Nat :=
  (ct_inverse_mod_2_32_step value)^[6] 1

theorem ct_inverse_iterate_spec {value : Nat} (hodd : value % 2 = 1) :
    ∀ k ≤ 5, (value * (ct_inverse_mod_2_32_step value)^[k] 1) % 2 ^ (2 ^ k) = 1 := by
  intro k
  induction k with
  | zero =>
      intro _
      simpa using hodd
  | succ k ih =>
      intro hk
      have hk' : k ≤ 5 := by omega
      have hprev := ih hk'
      have hm1 : 1 ≤ 2 ^ k := Nat.one_le_two_pow
      have hk4 : k ≤ 4 := by omega
      have hpow : 2 ^ k ≤ 2 ^ 4 := Nat.pow_le_pow_right (by norm_num) hk4
      have hm : 2 * 2 ^ k ≤ 32 := by
        norm_num at hpow
        omega
      have hstep := ct_inverse_step_double (value := value)
        (x := (ct_inverse_mod_2_32_step value)^[k] 1) (m := 2 ^ k) hm1 hm hprev
      have hpow2 : 2 ^ (2 * 2 ^ k) = 2 ^ (2 ^ (k + 1)) := by
        congr 1
        rw [Nat.pow_succ]
        ring
      rw [Function.iterate_succ_apply']
      rw [← hpow2]
      exact hstep

/-- For odd `value`, the modelled routine returns a multiplicative inverse
modulo `2^32`.  Only the oddness of `value` is needed; the input is not
required to be below `2^32`. -/
theorem ct_inverse_mod_2_32_spec {value : Nat} (hodd : value % 2 = 1) :
    (value * ct_inverse_mod_2_32 value) % limbBase = 1 := by
  have h5 := ct_inverse_iterate_spec (value := value) hodd 5 (le_refl 5)
  have h5' : (value * (ct_inverse_mod_2_32_step value)^[5] 1) % limbBase = 1 := by
    have hmod : 2 ^ (2 ^ 5) = limbBase := by
      rw [limbBase_eq]
      norm_num
    rw [← hmod]
    exact h5
  have h6 : (value * (ct_inverse_mod_2_32_step value)^[6] 1) % limbBase = 1 := by
    rw [Function.iterate_succ_apply']
    exact ct_inverse_step_preserve h5'
  simpa [ct_inverse_mod_2_32] using h6



theorem ct_inverse_mod_2_32_step_iterate_lt (value : Nat) :
    ∀ (n : Nat) (x : Nat), x < limbBase →
      (ct_inverse_mod_2_32_step value)^[n] x < limbBase := by
  intro n
  induction n with
  | zero =>
      intro x hx
      simpa using hx
  | succ n ih =>
      intro x hx
      rw [Function.iterate_succ_apply]
      exact ih (ct_inverse_mod_2_32_step value x) (ct_inverse_mod_2_32_step_lt value x)

theorem ct_inverse_mod_2_32_lt (value : Nat) :
    ct_inverse_mod_2_32 value < limbBase := by
  unfold ct_inverse_mod_2_32
  exact ct_inverse_mod_2_32_step_iterate_lt value 6 1 limbBase_gt_one

theorem ct_inverse_mod_2_32_spec_odd {value : Nat} (hodd : Odd value) :
    (value * ct_inverse_mod_2_32 value) % limbBase = 1 := by
  apply ct_inverse_mod_2_32_spec
  obtain ⟨k, rfl⟩ := hodd
  omega

/-- Explicit `2^32` form of `ct_inverse_mod_2_32_spec` (recall
`limbBase = 2^32`). -/
theorem ct_inverse_mod_2_32_spec_pow2 {value : Nat} (hodd : value % 2 = 1) :
    (value * ct_inverse_mod_2_32 value) % 2 ^ 32 = 1 := by
  simpa [limbBase_eq] using ct_inverse_mod_2_32_spec (value := value) hodd

/-- `ZMod` form of `ct_inverse_mod_2_32_spec`. -/
theorem ct_inverse_mod_2_32_spec_zmod {value : Nat} (hodd : value % 2 = 1) :
    (value : ZMod limbBase) * (ct_inverse_mod_2_32 value : ZMod limbBase) = 1 := by
  have h := ct_inverse_mod_2_32_spec (value := value) hodd
  have hcast : ((value * ct_inverse_mod_2_32 value : Nat) : ZMod limbBase) =
      ((1 : Nat) : ZMod limbBase) := by
    rw [ZMod.natCast_eq_natCast_iff', Nat.mod_eq_of_lt limbBase_gt_one]
    exact h
  rw [← Nat.cast_mul, hcast, Nat.cast_one]



end NexusForce.Crypto
