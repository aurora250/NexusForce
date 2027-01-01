import NexusForce.Crypto.CtArith
import NexusForce.Crypto.CtArithMul
import NexusForce.Crypto.CtArithMod
import NexusForce.Crypto.CtArithBytes

/-!
# `ct_arith` conformance vector generator

Run this file with `lake env lean --run` from `formal/` to print a deterministic
TSV reference stream produced by the Lean models in `NexusForce.Crypto`.
`scripts/generate_ct_arith_vectors.py` converts the stream into the C++ header
used by `tests/unit/core/crypto/test_ct_arith.cpp`.

The stream covers base limb arithmetic, multiplication and 2^32 inversion, the
modular add/sub/reduce helpers and byte conversion.  Montgomery context
operations are intentionally outside this minimal conformance bridge.

This file is a vector generator, not an implementation-level refinement proof.
-/

open NexusForce.Crypto

namespace CtArithVectorOutput

/-- Render one lowercase hexadecimal digit. -/
def hexDigit (digit : Nat) : Char :=
  if digit < 10 then Char.ofNat (48 + digit) else Char.ofNat (87 + digit)

/-- Render `value` with exactly `digits` hexadecimal digits. -/
def hexFixedAux (digits initial : Nat) : String :=
  let rec go (remaining current : Nat) (acc : List Char) : List Char :=
    match remaining with
    | 0 => acc
    | remaining' + 1 => go remaining' (current / 16) (hexDigit (current % 16) :: acc)
  String.ofList (go digits initial [])

/-- Render a 32-bit limb as `0x` plus eight digits. -/
def hexWord (value : Nat) : String := "0x" ++ hexFixedAux 8 value

/-- Render a byte as `0x` plus two digits. -/
def hexByte (value : Nat) : String := "0x" ++ hexFixedAux 2 value

/-- Render a list of limbs as a comma-separated TSV field. -/
def renderWords (values : List Nat) : String :=
  String.intercalate "," (values.map hexWord)

/-- Render a list of bytes as a comma-separated TSV field. -/
def renderBytes (values : List Nat) : String :=
  String.intercalate "," (values.map hexByte)

/-- Render one TSV line: operation name followed by `key=value` fields. -/
def render (op : String) (fields : List (String × String)) : String :=
  String.intercalate "\t" (op :: fields.map (fun (field, value) => field ++ "=" ++ value))

def emitAdd (count : Nat) (lhs rhs : List Nat) : IO Unit := do
  let sum := ct_add count lhs rhs
  IO.println (render "add" [
    ("count", toString count),
    ("lhs", renderWords lhs),
    ("rhs", renderWords rhs),
    ("result", renderWords sum.1),
    ("carry", toString sum.2)
  ])

def emitSub (count : Nat) (lhs rhs : List Nat) : IO Unit := do
  let difference := ct_sub count lhs rhs
  IO.println (render "sub" [
    ("count", toString count),
    ("lhs", renderWords lhs),
    ("rhs", renderWords rhs),
    ("result", renderWords difference.1),
    ("borrow", toString difference.2)
  ])

def emitCompare (count : Nat) (lhs rhs : List Nat) : IO Unit :=
  IO.println (render "compare" [
    ("count", toString count),
    ("lhs", renderWords lhs),
    ("rhs", renderWords rhs),
    ("result", toString (ct_compare count lhs rhs))
  ])

def emitNonzero (count : Nat) (value : List Nat) : IO Unit :=
  IO.println (render "nonzero" [
    ("count", toString count),
    ("value", renderWords value),
    ("result", toString (ct_nonzero count value))
  ])

def emitBitMask (count : Nat) (value : List Nat) (bit : Nat) : IO Unit :=
  IO.println (render "bit_mask" [
    ("count", toString count),
    ("value", renderWords value),
    ("bit", toString bit),
    ("result", renderWords [ct_bit_mask value bit])
  ])

def emitSelect (count : Nat) (lhs rhs : List Nat) (mask : Nat) : IO Unit :=
  IO.println (render "select" [
    ("count", toString count),
    ("lhs", renderWords lhs),
    ("rhs", renderWords rhs),
    ("mask", renderWords [mask]),
    ("result", renderWords (ct_select count lhs rhs mask))
  ])

def emitMul (count : Nat) (lhs rhs : List Nat) : IO Unit :=
  IO.println (render "mul" [
    ("count", toString count),
    ("lhs", renderWords lhs),
    ("rhs", renderWords rhs),
    ("result", renderWords (ct_mul count lhs rhs))
  ])

def emitInverse (value : Nat) : IO Unit :=
  IO.println (render "inverse" [
    ("value", renderWords [value]),
    ("result", renderWords [ct_inverse_mod_2_32 value])
  ])

def emitCondSubHigh (count : Nat) (value modulus : List Nat) : IO Unit :=
  IO.println (render "cond_sub_high" [
    ("count", toString count),
    ("value", renderWords value),
    ("modulus", renderWords modulus),
    ("result", renderWords (ct_cond_sub_high count value modulus))
  ])

def emitReduceOnce (count : Nat) (value modulus : List Nat) : IO Unit :=
  IO.println (render "reduce_once" [
    ("count", toString count),
    ("value", renderWords value),
    ("modulus", renderWords modulus),
    ("result", renderWords (ct_reduce_once count value modulus))
  ])

def emitModAdd (count : Nat) (lhs rhs modulus : List Nat) : IO Unit :=
  IO.println (render "mod_add" [
    ("count", toString count),
    ("lhs", renderWords lhs),
    ("rhs", renderWords rhs),
    ("modulus", renderWords modulus),
    ("result", renderWords (ct_mod_add count lhs rhs modulus))
  ])

def emitModSub (count : Nat) (lhs rhs modulus : List Nat) : IO Unit :=
  IO.println (render "mod_sub" [
    ("count", toString count),
    ("lhs", renderWords lhs),
    ("rhs", renderWords rhs),
    ("modulus", renderWords modulus),
    ("result", renderWords (ct_mod_sub count lhs rhs modulus))
  ])

def emitFromBytes (count : Nat) (data : List Nat) : IO Unit :=
  IO.println (render "from_bytes" [
    ("count", toString count),
    ("bytes", toString data.length),
    ("data", renderBytes data),
    ("result", renderWords (ct_from_bytes count data))
  ])

def emitToBytes (count : Nat) (value : List Nat) (bytes : Nat) : IO Unit :=
  IO.println (render "to_bytes" [
    ("count", toString count),
    ("bytes", toString bytes),
    ("value", renderWords value),
    ("result", renderBytes (ct_to_bytes bytes count value))
  ])

def allOnes (count : Nat) : List Nat := List.replicate count 0xffffffff

def allZeros (count : Nat) : List Nat := List.replicate count 0

/-- The 521-bit Mersenne prime `2^521 - 1`, stored in 17 little-endian limbs. -/
def m521 : List Nat := List.replicate 16 0xffffffff ++ [0x1ff]

def m521MinusOne : List Nat := [0xfffffffe] ++ List.replicate 15 0xffffffff ++ [0x1ff]

/-- The largest 64-bit prime `2^64 - 59`, stored in two little-endian limbs. -/
def p64 : List Nat := [0xffffffc5, 0xffffffff]

/-- The largest 32-bit prime `2^32 - 5`. -/
def p32 : Nat := 0xfffffffb

def p251 : Nat := 251

end CtArithVectorOutput

open CtArithVectorOutput

def main : IO Unit := do
  IO.println "# nexusforce-ct-arith-conformance v1"

  -- Base addition: carry propagation, full-width carry and all-ones inputs.
  emitAdd 1 [0] [0]
  emitAdd 1 [0xffffffff] [0]
  emitAdd 1 [0xffffffff] [1]
  emitAdd 1 [0xffffffff] [0xffffffff]
  emitAdd 2 [0xffffffff, 0] [1, 0]
  emitAdd 2 [0xffffffff, 0] [1, 1]
  emitAdd 2 [0xffffffff, 0xffffffff] [1, 0]
  emitAdd 2 [0x80000000, 0] [0x80000000, 0]
  emitAdd 4 [0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff] [1, 0, 0, 0]
  emitAdd 4 [0, 0, 0, 0] [0, 0, 0, 0]
  emitAdd 17 (allOnes 17) (allOnes 17)

  -- Base subtraction: borrow propagation and underflow at every width.
  emitSub 1 [0] [0]
  emitSub 1 [0] [1]
  emitSub 1 [1] [0]
  emitSub 1 [0xffffffff] [0]
  emitSub 1 [0xffffffff] [0xffffffff]
  emitSub 1 [0] [0xffffffff]
  emitSub 2 [0, 1] [1, 0]
  emitSub 2 [0, 0] [1, 0]
  emitSub 2 [0, 0] [0, 1]
  emitSub 2 [0xffffffff, 0] [0, 1]
  emitSub 2 [0xffffffff, 0xffffffff] [0xffffffff, 0xffffffff]
  emitSub 4 [0, 0, 0, 0] [1, 0, 0, 0]
  emitSub 17 (allOnes 17) (1 :: allZeros 16)
  emitSub 17 (allZeros 17) (1 :: allZeros 16)

  -- Comparison: equal, less, greater, high-limb dominance and full width.
  emitCompare 1 [0] [0]
  emitCompare 1 [1] [0]
  emitCompare 1 [0] [1]
  emitCompare 1 [0xffffffff] [0]
  emitCompare 1 [0] [0xffffffff]
  emitCompare 1 [0xffffffff] [0xffffffff]
  emitCompare 2 [0xffffffff, 0] [0, 1]
  emitCompare 2 [0, 1] [0xffffffff, 0]
  emitCompare 2 [5, 5] [5, 5]
  emitCompare 2 [6, 5] [5, 5]
  emitCompare 2 [5, 5] [6, 5]
  emitCompare 2 [0xfffffffe, 0xffffffff] [0xffffffff, 0xffffffff]
  emitCompare 4 [0, 0, 0, 1] [0xffffffff, 0xffffffff, 0xffffffff, 0]
  emitCompare 17 (allOnes 17) (allOnes 17)

  -- Non-zero test: zero, low limb, high bit and high limb only.
  emitNonzero 1 [0]
  emitNonzero 1 [1]
  emitNonzero 1 [0xffffffff]
  emitNonzero 1 [0x80000000]
  emitNonzero 2 [0, 0]
  emitNonzero 2 [0, 1]
  emitNonzero 2 [1, 0]
  emitNonzero 2 [0xffffffff, 0xffffffff]
  emitNonzero 4 [0, 0, 0, 1]
  emitNonzero 4 [0, 0, 1, 0]
  emitNonzero 17 (allZeros 17)
  emitNonzero 17 (0x1 :: allZeros 16)
  emitNonzero 17 (allZeros 16 ++ [1])

  -- Bit extraction: every limb boundary and the top bit of a full-width value.
  emitBitMask 1 [0x80000001] 0
  emitBitMask 1 [0x80000001] 1
  emitBitMask 1 [0x80000001] 30
  emitBitMask 1 [0x80000001] 31
  emitBitMask 1 [0x12345678] 5
  emitBitMask 1 [0x12345678] 7
  emitBitMask 1 [0] 0
  emitBitMask 1 [0] 31
  emitBitMask 2 [0, 1] 31
  emitBitMask 2 [0, 1] 32
  emitBitMask 2 [0, 1] 63
  emitBitMask 2 [0xffffffff, 0x80000000] 0
  emitBitMask 2 [0xffffffff, 0x80000000] 32
  emitBitMask 2 [0xffffffff, 0x80000000] 63
  emitBitMask 4 [0xdeadbeef, 0xcafebabe, 0x01234567, 0x89abcdef] 0
  emitBitMask 4 [0xdeadbeef, 0xcafebabe, 0x01234567, 0x89abcdef] 31
  emitBitMask 4 [0xdeadbeef, 0xcafebabe, 0x01234567, 0x89abcdef] 32
  emitBitMask 4 [0xdeadbeef, 0xcafebabe, 0x01234567, 0x89abcdef] 63
  emitBitMask 4 [0xdeadbeef, 0xcafebabe, 0x01234567, 0x89abcdef] 64
  emitBitMask 4 [0xdeadbeef, 0xcafebabe, 0x01234567, 0x89abcdef] 95
  emitBitMask 4 [0xdeadbeef, 0xcafebabe, 0x01234567, 0x89abcdef] 96
  emitBitMask 4 [0xdeadbeef, 0xcafebabe, 0x01234567, 0x89abcdef] 127
  emitBitMask 17 (allZeros 16 ++ [0x80000000]) 512
  emitBitMask 17 (allZeros 16 ++ [0x80000000]) 543

  -- Constant-time select: zero, all-ones and arbitrary masks.
  emitSelect 1 [0x12345678] [0x9abcdef0] 0
  emitSelect 1 [0x12345678] [0x9abcdef0] 0xffffffff
  emitSelect 1 [0x12345678] [0x9abcdef0] 0x000000ff
  emitSelect 1 [0x12345678] [0x9abcdef0] 0x80000000
  emitSelect 1 [0x12345678] [0x9abcdef0] 0x7fffffff
  emitSelect 1 [0x12345678] [0x9abcdef0] 0x0f0f0f0f
  emitSelect 2 [0x11111111, 0x22222222] [0xaaaaaaaa, 0xbbbbbbbb] 0
  emitSelect 2 [0x11111111, 0x22222222] [0xaaaaaaaa, 0xbbbbbbbb] 0xffffffff
  emitSelect 2 [0x11111111, 0x22222222] [0xaaaaaaaa, 0xbbbbbbbb] 0x12345678
  emitSelect 4 [1, 2, 3, 4] [5, 6, 7, 8] 0
  emitSelect 4 [1, 2, 3, 4] [5, 6, 7, 8] 0xffffffff
  emitSelect 4 [1, 2, 3, 4] [5, 6, 7, 8] 0xdeadbeef
  emitSelect 17 (allZeros 17) (allOnes 17) 0x80000000

  -- Multiplication: carries, cross products and the maximum limb count.
  emitMul 1 [0] [0]
  emitMul 1 [1] [1]
  emitMul 1 [0xffffffff] [0]
  emitMul 1 [0xffffffff] [1]
  emitMul 1 [0xffffffff] [2]
  emitMul 1 [0xffffffff] [0xffffffff]
  emitMul 1 [0x12345678] [0x9abcdef0]
  emitMul 2 [1, 0] [1, 0]
  emitMul 2 [0xffffffff, 0xffffffff] [1, 0]
  emitMul 2 [0xffffffff, 0xffffffff] [0xffffffff, 0xffffffff]
  emitMul 2 [0xdeadbeef, 0x01234567] [0x89abcdef, 0xfedcba98]
  emitMul 2 [0x80000000, 0] [0x80000000, 0]
  emitMul 4 (allOnes 4) (allOnes 4)
  emitMul 17 (allOnes 17) (allOnes 17)
  emitMul 17 (allOnes 17) (1 :: allZeros 16)

  -- Inversion modulo 2^32 for odd inputs.
  emitInverse 1
  emitInverse 3
  emitInverse 5
  emitInverse 7
  emitInverse 0xff
  emitInverse 0x12345679
  emitInverse 0x80000001
  emitInverse 0xdeadbeef
  emitInverse 0xfffffffb
  emitInverse 0xfffffffd
  emitInverse 0xffffffff

  -- Conditional subtraction on a count + 1 limb value.
  emitCondSubHigh 1 [0, 0] [p251]
  emitCondSubHigh 1 [1, 0] [p251]
  emitCondSubHigh 1 [250, 0] [p251]
  emitCondSubHigh 1 [251, 0] [p251]
  emitCondSubHigh 1 [252, 0] [p251]
  emitCondSubHigh 1 [501, 0] [p251]
  emitCondSubHigh 1 [502, 0] [p251]
  emitCondSubHigh 1 [0xffffffff, 0] [p251]
  emitCondSubHigh 1 [0, 1] [p251]
  emitCondSubHigh 1 [0xffffffff, 1] [p251]
  emitCondSubHigh 1 [0xffffffff, 0xffffffff] [p251]
  emitCondSubHigh 1 [0xfffffffa, 0] [p32]
  emitCondSubHigh 1 [0xfffffffb, 0] [p32]
  emitCondSubHigh 1 [0xfffffffc, 0] [p32]
  emitCondSubHigh 1 [0, 1] [p32]
  emitCondSubHigh 1 [0xffffffff, 0xffffffff] [p32]
  emitCondSubHigh 2 [0xffffffc4, 0xffffffff, 0] p64
  emitCondSubHigh 2 [0xffffffc5, 0xffffffff, 0] p64
  emitCondSubHigh 2 [0xffffffc6, 0xffffffff, 0] p64
  emitCondSubHigh 2 [0, 0, 1] p64
  emitCondSubHigh 2 [0xffffffff, 0xffffffff, 0] p64
  emitCondSubHigh 2 [0xffffffff, 0xffffffff, 0xffffffff] p64
  emitCondSubHigh 17 (m521 ++ [0]) m521
  emitCondSubHigh 17 (m521MinusOne ++ [0]) m521
  emitCondSubHigh 17 (allZeros 17 ++ [1]) m521
  emitCondSubHigh 17 (allOnes 18) m521

  -- Reduce once: values below, at and above the modulus.
  emitReduceOnce 1 [0] [p251]
  emitReduceOnce 1 [1] [p251]
  emitReduceOnce 1 [250] [p251]
  emitReduceOnce 1 [251] [p251]
  emitReduceOnce 1 [252] [p251]
  emitReduceOnce 1 [501] [p251]
  emitReduceOnce 1 [502] [p251]
  emitReduceOnce 1 [0xffffffff] [p251]
  emitReduceOnce 1 [0] [97]
  emitReduceOnce 1 [96] [97]
  emitReduceOnce 1 [97] [97]
  emitReduceOnce 1 [98] [97]
  emitReduceOnce 1 [0xfffffffa] [p32]
  emitReduceOnce 1 [0xfffffffb] [p32]
  emitReduceOnce 1 [0xfffffffc] [p32]
  emitReduceOnce 1 [0xffffffff] [p32]
  emitReduceOnce 2 [0xffffffc4, 0xffffffff] p64
  emitReduceOnce 2 [0xffffffc5, 0xffffffff] p64
  emitReduceOnce 2 [0xffffffc6, 0xffffffff] p64
  emitReduceOnce 2 [0, 1] p64
  emitReduceOnce 2 [0xffffffff, 0xffffffff] p64
  emitReduceOnce 17 m521 m521
  emitReduceOnce 17 m521MinusOne m521
  emitReduceOnce 17 (allOnes 17) m521

  -- Modular addition with canonical operand preconditions.
  emitModAdd 1 [0] [0] [p251]
  emitModAdd 1 [1] [0] [p251]
  emitModAdd 1 [100] [100] [p251]
  emitModAdd 1 [250] [0] [p251]
  emitModAdd 1 [250] [250] [p251]
  emitModAdd 1 [200] [100] [p251]
  emitModAdd 1 [1] [250] [p251]
  emitModAdd 1 [2] [250] [p251]
  emitModAdd 1 [0] [250] [p251]
  emitModAdd 1 [125] [125] [p251]
  emitModAdd 1 [96] [96] [97]
  emitModAdd 1 [0] [96] [97]
  emitModAdd 1 [96] [0] [97]
  emitModAdd 1 [48] [48] [97]
  emitModAdd 1 [0xfffffffa] [1] [p32]
  emitModAdd 1 [0xfffffffa] [0] [p32]
  emitModAdd 1 [0xfffffffa] [0xfffffffa] [p32]
  emitModAdd 1 [2] [0xfffffffa] [p32]
  emitModAdd 2 [0xffffffc4, 0xffffffff] [1, 0] p64
  emitModAdd 2 [0xffffffc4, 0xffffffff] [0xffffffc4, 0xffffffff] p64
  emitModAdd 2 [0, 1] [0, 1] p64
  emitModAdd 2 [0xffffffff, 0] [1, 0] p64
  emitModAdd 17 m521MinusOne (1 :: allZeros 16) m521
  emitModAdd 17 m521MinusOne m521MinusOne m521

  -- Modular subtraction with canonical operand preconditions.
  emitModSub 1 [0] [0] [p251]
  emitModSub 1 [100] [100] [p251]
  emitModSub 1 [200] [100] [p251]
  emitModSub 1 [250] [0] [p251]
  emitModSub 1 [0] [1] [p251]
  emitModSub 1 [1] [0] [p251]
  emitModSub 1 [100] [200] [p251]
  emitModSub 1 [0] [250] [p251]
  emitModSub 1 [1] [250] [p251]
  emitModSub 1 [0] [1] [97]
  emitModSub 1 [50] [96] [97]
  emitModSub 1 [96] [50] [97]
  emitModSub 1 [0] [1] [p32]
  emitModSub 1 [0] [0xfffffffa] [p32]
  emitModSub 1 [1] [0xfffffffa] [p32]
  emitModSub 1 [0xfffffffa] [0] [p32]
  emitModSub 1 [0xfffffffa] [0xfffffffa] [p32]
  emitModSub 2 [0, 0] [1, 0] p64
  emitModSub 2 [0xffffffc4, 0xffffffff] [0, 0] p64
  emitModSub 2 [0, 0] [0xffffffc4, 0xffffffff] p64
  emitModSub 2 [0xffffffc4, 0xffffffff] [0xffffffc3, 0xffffffff] p64
  emitModSub 2 [0xffffffc3, 0xffffffff] [0xffffffc4, 0xffffffff] p64
  emitModSub 2 [0, 1] [0, 0] p64
  emitModSub 17 (allZeros 17) (1 :: allZeros 16) m521
  emitModSub 17 m521MinusOne (allZeros 17) m521
  emitModSub 17 (1 :: allZeros 16) m521MinusOne m521
  emitModSub 17 (allZeros 17) m521MinusOne m521

  -- Big-endian bytes to limbs: padding, truncation, limb boundaries and width.
  emitFromBytes 1 [0x12, 0x34, 0x56, 0x78]
  emitFromBytes 1 [0xff, 0xff, 0xff, 0xff]
  emitFromBytes 1 [0x00, 0x00, 0x00, 0x00]
  emitFromBytes 1 [0x01, 0x02, 0x03]
  emitFromBytes 1 [0x01, 0x02]
  emitFromBytes 1 [0xff]
  emitFromBytes 1 [0x00]
  emitFromBytes 1 [0xaa, 0xbb, 0xcc, 0xdd, 0xee]
  emitFromBytes 1 [0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08]
  emitFromBytes 2 [0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08]
  emitFromBytes 2 [0x01, 0x02, 0x03, 0x04, 0x05, 0x06]
  emitFromBytes 2 [0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88]
  emitFromBytes 2 [0xab, 0xcd]
  emitFromBytes 2 []
  emitFromBytes 4 [0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd,
    0xee, 0xff, 0x01]
  emitFromBytes 4 [0x01, 0x02, 0x03, 0x04, 0x05]
  emitFromBytes 17 [0xde, 0xad, 0xbe, 0xef]
  emitFromBytes 17 (List.range 68)

  -- Limbs to big-endian bytes: truncation, zero extension and width.
  emitToBytes 1 [0x12345678] 4
  emitToBytes 1 [0x12345678] 2
  emitToBytes 1 [0x12345678] 8
  emitToBytes 1 [0x12345678] 1
  emitToBytes 1 [0x12345678] 0
  emitToBytes 1 [0xffffffff] 4
  emitToBytes 1 [0] 4
  emitToBytes 2 [0x12345678, 0x9abcdef0] 8
  emitToBytes 2 [0x12345678, 0x9abcdef0] 4
  emitToBytes 2 [0x12345678, 0x9abcdef0] 10
  emitToBytes 2 [0x12345678, 0x9abcdef0] 5
  emitToBytes 2 [0xffffffff, 0] 8
  emitToBytes 2 [0, 0] 8
  emitToBytes 4 [0x11223344, 0x55667788, 0x99aabbcc, 0xddeeff00] 16
  emitToBytes 4 [0x11223344, 0x55667788, 0x99aabbcc, 0xddeeff00] 5
  emitToBytes 17 (List.range 17) 68
