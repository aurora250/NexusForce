import NexusLift.P1.Types
import NexusLift.P1.Safety

/-!
# NexusLift P1 unsigned word semantics

P1 uses fixed-width unsigned arithmetic.  The semantic value of a `uint8`,
`uint16`, `uint32` or `uint64` object is represented by `BitVec` of the same
width, so out-of-range values cannot be represented.  Addition, subtraction,
multiplication, negation and bitwise complement wrap modulo `2^width` as C++20
requires for unsigned types.

Operations that can be undefined in C++ take an `Outcome`: division and modulo
by zero, and shift counts outside `[0, width)`, return `ub`.  Conversions
between allowed scalar types follow C++ unsigned conversion rules: `bool` to a
word produces 0/1, a word to `bool` tests non-zero, and width conversion
truncates or zero-extends via `BitVec.setWidth`.

Only word values and their basic operations are defined here.  Pointer/region
access and expression evaluation are separate modules.
-/

namespace NexusLift.P1

/-- Unsigned addition with 32/64/.. width wrap-around. -/
def wordAdd (w : WordWidth) (a b : Word w) : Word w := a + b

/-- Unsigned subtraction with wrap-around. -/
def wordSub (w : WordWidth) (a b : Word w) : Word w := a - b

/-- Unsigned multiplication with wrap-around. -/
def wordMul (w : WordWidth) (a b : Word w) : Word w := a * b

/-- Unsigned negation modulo `2^width`. -/
def wordNeg (w : WordWidth) (a : Word w) : Word w := -a

/-- Bitwise complement of an unsigned word. -/
def wordNot (w : WordWidth) (a : Word w) : Word w := ~~~a

@[simp] theorem wordAdd_toNat (w : WordWidth) (a b : Word w) :
    (wordAdd w a b).toNat = (a.toNat + b.toNat) % 2 ^ w.bits := by
  simp [wordAdd]

@[simp] theorem wordSub_toNat (w : WordWidth) (a b : Word w) :
    (wordSub w a b).toNat =
      ((2 ^ w.bits - b.toNat) + a.toNat) % 2 ^ w.bits := by
  simp [wordSub]

@[simp] theorem wordMul_toNat (w : WordWidth) (a b : Word w) :
    (wordMul w a b).toNat = (a.toNat * b.toNat) % 2 ^ w.bits := by
  simp [wordMul]

@[simp] theorem wordNeg_toNat (w : WordWidth) (a : Word w) :
    (wordNeg w a).toNat = (2 ^ w.bits - a.toNat) % 2 ^ w.bits := by
  simp [wordNeg]

@[simp] theorem wordNot_toNat (w : WordWidth) (a : Word w) :
    (wordNot w a).toNat = 2 ^ w.bits - 1 - a.toNat := by
  simp [wordNot]

/-- Unsigned division.  Division by zero is a P1 UB obligation, not a value. -/
def wordUdiv? (w : WordWidth) (a b : Word w) : Outcome (Word w) :=
  if b = (0 : Word w) then .ub else .ok (a / b)

/-- Unsigned remainder.  Modulo by zero is a P1 UB obligation. -/
def wordUmod? (w : WordWidth) (a b : Word w) : Outcome (Word w) :=
  if b = (0 : Word w) then .ub else .ok (a % b)

/-- Left shift.  A count outside `[0, width)` is UB; in-range unsigned left
shift is defined modulo `2^width`. -/
def wordShl? (w : WordWidth) (a : Word w) (count : Nat) : Outcome (Word w) :=
  if count < w.bits then .ok (a <<< count) else .ub

/-- Logical right shift.  A count outside `[0, width)` is UB. -/
def wordShr? (w : WordWidth) (a : Word w) (count : Nat) : Outcome (Word w) :=
  if count < w.bits then .ok (a >>> count) else .ub

@[simp] theorem wordUdiv?_zero (w : WordWidth) (a : Word w) :
    wordUdiv? w a 0 = .ub := by
  simp [wordUdiv?]

@[simp] theorem wordUmod?_zero (w : WordWidth) (a : Word w) :
    wordUmod? w a 0 = .ub := by
  simp [wordUmod?]

@[simp] theorem wordShl?_invalid (w : WordWidth) (a : Word w) {count : Nat}
    (h : w.bits ≤ count) : wordShl? w a count = .ub := by
  have hnot : ¬ count < w.bits := Nat.not_lt.mpr h
  simp [wordShl?, hnot]

@[simp] theorem wordShr?_invalid (w : WordWidth) (a : Word w) {count : Nat}
    (h : w.bits ≤ count) : wordShr? w a count = .ub := by
  have hnot : ¬ count < w.bits := Nat.not_lt.mpr h
  simp [wordShr?, hnot]

/-- Non-zero test used by `static_cast<bool>`. -/
def wordToBool {w : WordWidth} (a : Word w) : Bool := a != (0 : Word w)

/-- Boolean-to-unsigned conversion used by `static_cast<uintN>`. -/
def boolToWord (b : Bool) (w : WordWidth) : Word w :=
  if b then BitVec.ofNat w.bits 1 else BitVec.ofNat w.bits 0

/-- Width conversion (static_cast / assignment): truncation to the low bits of
the destination width, or zero-extension when widening. -/
def wordCast (dst : WordWidth) {src : WordWidth} (a : Word src) : Word dst :=
  a.setWidth dst.bits

@[simp] theorem wordCast_toNat (dst : WordWidth) {src : WordWidth} (a : Word src) :
    (wordCast dst a).toNat = a.toNat % 2 ^ dst.bits := by
  simp [wordCast]

@[simp] theorem wordToBool_eq_false_iff {w : WordWidth} (a : Word w) :
    wordToBool a = false ↔ a = (0 : Word w) := by
  simp [wordToBool]

@[simp] theorem wordCast_self (w : WordWidth) (a : Word w) : wordCast w a = a := by
  simp [wordCast]

/-- Runtime scalar value used by the expression evaluator.  The width/index is
part of the value, so evaluation can be total while still exposing the dynamic
canonical scalar type. -/
inductive ScalarValue : Type where
  | bool (value : Bool)
  | word (width : WordWidth) (value : Word width)
  deriving Repr, DecidableEq

/-- The canonical scalar type of a runtime scalar value. -/
def ScalarValue.type : ScalarValue → ScalarType
  | .bool _ => .bool
  | .word w _ => w.toScalarType

@[simp] theorem ScalarValue.type_bool (b : Bool) : ScalarValue.type (.bool b) = .bool := rfl

@[simp] theorem ScalarValue.type_word (w : WordWidth) (a : Word w) :
    ScalarValue.type (.word w a) = w.toScalarType := rfl

/-- P1 `static_cast` between canonical scalar types.  It is total on the
allowed scalar domain: `bool` to unsigned is 0/1, unsigned to `bool` is a
non-zero test, and unsigned-to-unsigned conversion truncates or zero-extends. -/
def ScalarValue.cast (dst : ScalarType) : ScalarValue → ScalarValue
  | .bool b =>
      match dst with
      | .bool => .bool b
      | .uint8 => .word .w8 (boolToWord b .w8)
      | .uint16 => .word .w16 (boolToWord b .w16)
      | .uint32 => .word .w32 (boolToWord b .w32)
      | .uint64 => .word .w64 (boolToWord b .w64)
  | .word _ a =>
      match dst with
      | .bool => .bool (wordToBool a)
      | .uint8 => .word .w8 (wordCast .w8 a)
      | .uint16 => .word .w16 (wordCast .w16 a)
      | .uint32 => .word .w32 (wordCast .w32 a)
      | .uint64 => .word .w64 (wordCast .w64 a)

/-- A cast to `bool` never changes the underlying boolean value when the source
is already boolean. -/
@[simp] theorem ScalarValue.cast_bool_bool (b : Bool) :
    (ScalarValue.bool b).cast .bool = .bool b := rfl

/-- Casting a bool to an unsigned width yields zero or one. -/
@[simp] theorem ScalarValue.cast_bool_uint8 (b : Bool) :
    (ScalarValue.bool b).cast .uint8 =
      .word .w8 (boolToWord b .w8) := rfl

/-- A scalar value cast to its own canonical type is unchanged. -/
theorem ScalarValue.cast_type (v : ScalarValue) : v.cast v.type = v := by
  cases v with
  | bool b => rfl
  | word w a =>
      cases w <;> rfl

end NexusLift.P1
