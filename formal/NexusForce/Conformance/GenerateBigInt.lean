import NexusForce.Crypto.BigInt

/-!
# `bigint` conformance vector generator

Run this file with `lake env lean --run` from `formal/` to print a deterministic
TSV reference stream produced by the Lean value model in
`NexusForce.Crypto.BigInt`.  `scripts/generate_bigint_vectors.py` converts the
stream into the C++ header used by
`tests/unit/core/crypto/test_bigint_conformance.cpp`.

The stream covers constructors, byte conversion, numeric predicates, fixed
width arithmetic and the modular operations of the public `bigint` API.  It
records the model error category for documentation, but the C++ public API
exposes neither a width accessor nor distinct exception types; the bridge test
compares public values, bytes, optional emptiness and success or throwing
behaviour only.

This file is a vector generator, not an implementation-level refinement proof.
-/

open NexusForce.Crypto

namespace BigIntVectorOutput

/-- Render one lowercase hexadecimal digit. -/
def hexDigit (digit : Nat) : Char :=
  if digit < 10 then Char.ofNat (48 + digit) else Char.ofNat (87 + digit)

/-- Render the hexadecimal digits of a natural number. -/
def hexCharsAux (fuel value : Nat) (acc : List Char) : List Char :=
  match fuel with
  | 0 => acc
  | remaining + 1 =>
      if value < 16 then
        hexDigit value :: acc
      else
        hexCharsAux remaining (value / 16) (hexDigit (value % 16) :: acc)

/-- Render a natural number as an even-length big-endian hexadecimal string;
zero is rendered as `00`. -/
def hexEven (value : Nat) : String :=
  let digits := hexCharsAux 5000 value []
  let digits := if digits.length % 2 = 0 then digits else '0' :: digits
  String.ofList digits

/-- Render a byte as two hexadecimal digits. -/
def renderBytesAux : List Nat → List Char
  | [] => []
  | byte :: rest => hexDigit (byte / 16) :: hexDigit (byte % 16) :: renderBytesAux rest

/-- Render a list of bytes as a lowercase hexadecimal string. -/
def renderBytes (bytes : List Nat) : String :=
  String.ofList (renderBytesAux bytes)

/-- Numeric value of one hexadecimal character. -/
def nibble (character : Char) : Nat :=
  let code := character.toNat
  if 48 ≤ code ∧ code ≤ 57 then code - 48
  else if 97 ≤ code ∧ code ≤ 102 then code - 97 + 10
  else if 65 ≤ code ∧ code ≤ 70 then code - 65 + 10
  else 0

/-- Parse an even-length hexadecimal string into bytes. -/
def parseBytesAux : List Char → List Nat
  | high :: low :: rest => (nibble high * 16 + nibble low) :: parseBytesAux rest
  | _ => []

/-- Parse an even-length hexadecimal string into bytes. -/
def parseBytes (text : String) : List Nat :=
  parseBytesAux text.toList

/-- Build the Lean model value by the same big-endian `fromBytes` path used by
the C++ test for hexadecimal operands. -/
def model (text : String) : BigInt :=
  match BigInt.fromBytes (parseBytes text) true with
  | .ok value => value
  | .error _ => BigInt.zero

/-- Render one TSV line: operation name followed by `key=value` fields. -/
def render (op : String) (fields : List (String × String)) : String :=
  String.intercalate "\t" (op :: fields.map (fun (field, value) => field ++ "=" ++ value))

/-- Emit one vector line. -/
def emit (op : String) (fields : List (String × String)) : IO Unit :=
  IO.println (render op fields)

/-- Stable name of a model error category. -/
def errorName : BigIntError → String
  | .inputTooLarge => "inputTooLarge"
  | .outputTooLarge => "outputTooLarge"
  | .outputTooSmall => "outputTooSmall"
  | .fixedLengthOutOfRange => "fixedLengthOutOfRange"
  | .addOverflow => "addOverflow"
  | .subUnderflow => "subUnderflow"
  | .mulOverflow => "mulOverflow"
  | .shlOverflow => "shlOverflow"
  | .divisionByZero => "divisionByZero"
  | .modulusZero => "modulusZero"

/-- Render a boolean field as `0` or `1`. -/
def boolField (value : Bool) : String :=
  if value then "1" else "0"

/-- Render the value result of an operation, including its model error. -/
def valueResultFields (result : Except BigIntError BigInt) : List (String × String) :=
  match result with
  | .ok value => [("status", "ok"), ("result", hexEven value.value), ("error", "none")]
  | .error error => [("status", "error"), ("result", "none"), ("error", errorName error)]

/-- Emit an operation that returns one model value or an error. -/
def emitValueResult (op : String) (inputs : List (String × String))
    (result : Except BigIntError BigInt) : IO Unit :=
  emit op (inputs ++ valueResultFields result)

/-- Emit an addition, subtraction or multiplication vector. -/
def emitBinary (op : String) (a b : String) : IO Unit :=
  emitValueResult op [("a", a), ("b", b)]
    (if op == "add" then BigInt.add (model a) (model b)
     else if op == "sub" then BigInt.sub (model a) (model b)
     else BigInt.mul (model a) (model b))

/-- Emit a left-shift vector. -/
def emitShl (a : String) (bits : Nat) : IO Unit :=
  emitValueResult "shl" [("a", a), ("bits", toString bits)] (BigInt.shl (model a) bits)

/-- Emit a right-shift vector; right shift never reports an error. -/
def emitShr (a : String) (bits : Nat) : IO Unit :=
  emit "shr" [("a", a), ("bits", toString bits),
    ("result", hexEven (BigInt.shr (model a) bits).value)]

/-- Emit a division vector. -/
def emitDivMod (a b : String) : IO Unit :=
  match BigInt.divMod (model a) (model b) with
  | .ok (quotient, remainder) =>
      emit "divmod" [("a", a), ("b", b), ("status", "ok"),
        ("quotient", hexEven quotient.value), ("remainder", hexEven remainder.value),
        ("error", "none")]
  | .error error =>
      emit "divmod" [("a", a), ("b", b), ("status", "error"),
        ("quotient", "none"), ("remainder", "none"), ("error", errorName error)]

/-- Emit a remainder vector. -/
def emitMod (a modulus : String) : IO Unit :=
  emitValueResult "mod" [("a", a), ("modulus", modulus)] (BigInt.mod (model a) (model modulus))

/-- Emit a modular binary-operation vector. -/
def emitModBinary (op : String) (a b modulus : String) : IO Unit :=
  emitValueResult op [("a", a), ("b", b), ("modulus", modulus)]
    (if op == "modadd" then BigInt.modAdd (model a) (model b) (model modulus)
     else if op == "modsub" then BigInt.modSub (model a) (model b) (model modulus)
     else BigInt.modMul (model a) (model b) (model modulus))

/-- Emit a modular-exponentiation vector. -/
def emitModExp (op base exponent modulus : String) : IO Unit :=
  let result :=
    if op == "modexppublic" then
      BigInt.modExpPublic (model base) (model exponent) (model modulus)
    else
      BigInt.modExp (model base) (model exponent) (model modulus)
  emitValueResult op [("base", base), ("exponent", exponent), ("modulus", modulus)] result

/-- Emit a modular-inverse vector. -/
def emitModInverse (a modulus : String) : IO Unit :=
  match BigInt.modInverse (model a) (model modulus) with
  | .ok (some value) =>
      emit "modinverse" [("a", a), ("modulus", modulus), ("status", "ok"),
        ("result", hexEven value.value), ("error", "none")]
  | .ok none =>
      emit "modinverse" [("a", a), ("modulus", modulus), ("status", "none"),
        ("result", "none"), ("error", "none")]
  | .error error =>
      emit "modinverse" [("a", a), ("modulus", modulus), ("status", "error"),
        ("result", "none"), ("error", errorName error)]

/-- Emit the value-level properties of one operand. -/
def emitProperties (x : String) : IO Unit :=
  let value := model x
  emit "properties" [("x", x), ("is_zero", boolField (BigInt.isZero value)),
    ("is_odd", boolField (BigInt.isOdd value)), ("bit_length", toString (BigInt.bitLength value))]

/-- Emit one bit-read vector. -/
def emitBit (x : String) (index : Nat) : IO Unit :=
  emit "bit" [("x", x), ("index", toString index),
    ("result", boolField (BigInt.bit (model x) index))]

/-- Emit one comparison vector. -/
def emitCompare (a b : String) : IO Unit :=
  emit "compare" [("a", a), ("b", b), ("result", toString (BigInt.compare (model a) (model b)))]

/-- Emit one `bigint(uint64_t)` constructor vector. -/
def emitFromUInt64 (value : Nat) : IO Unit :=
  emit "fromu64" [("value", toString value),
    ("result", hexEven (BigInt.fromUInt64 value).value)]

/-- Emit one conditional-assignment vector. -/
def emitConditional (x other : String) (condition : Bool) : IO Unit :=
  emit "conditional_assign" [("x", x), ("other", other), ("condition", boolField condition),
    ("result", hexEven (BigInt.conditionalAssign (model x) (model other) condition).value)]

/-- Emit one clear vector. -/
def emitClear (x : String) : IO Unit :=
  emit "clear" [("x", x), ("result", hexEven (BigInt.clear (model x)).value)]

/-- Emit one `fromBytes` vector. -/
def emitFromBytes (data : String) (bigEndian : Bool) : IO Unit :=
  emitValueResult "frombytes" [("data", data), ("big_endian", boolField bigEndian)]
    (BigInt.fromBytes (parseBytes data) bigEndian)

/-- Emit one byte-result operation vector. -/
def emitByteResult (op : String) (inputs : List (String × String))
    (result : Except BigIntError (List Nat)) : IO Unit :=
  match result with
  | .ok bytes =>
      emit op (inputs ++ [("status", "ok"), ("result", renderBytes bytes), ("error", "none")])
  | .error error =>
      emit op (inputs ++ [("status", "error"), ("result", "none"), ("error", errorName error)])

/-- Emit one `toBytes` vector. -/
def emitToBytes (x : String) (length : Nat) (bigEndian : Bool) : IO Unit :=
  emitByteResult "tobytes" [("x", x), ("length", toString length),
    ("big_endian", boolField bigEndian)] (BigInt.toBytes (model x) length bigEndian)

/-- Emit one `toFixedBytes` vector. -/
def emitToFixedBytes (x : String) (length : Nat) (bigEndian : Bool) : IO Unit :=
  emitByteResult "tofixedbytes" [("x", x), ("length", toString length),
    ("big_endian", boolField bigEndian)] (BigInt.toFixedBytes (model x) length bigEndian)

def allOnes (count : Nat) : List Nat := List.replicate count 0xff

def allZeros (count : Nat) : List Nat := List.replicate count 0

def maxHex : String := renderBytes (allOnes 2048)

def maxMinusOneHex : String := renderBytes (allOnes 2047 ++ [0xfe])

def topBitHex : String := renderBytes (0x80 :: allZeros 2047)

def topBitMinusOneHex : String := renderBytes (0x7f :: allOnes 2047)

def wideZeroHex : String := renderBytes (allZeros 2048)

def wideOneHex : String := renderBytes (allZeros 2047 ++ [0x01])

def overMaxHex : String := renderBytes (allOnes 2049)

def pow2_8191Hex : String := renderBytes (0x80 :: allZeros 1023)

def pow2_8192Hex : String := renderBytes (0x01 :: allZeros 1024)

def p521Hex : String := renderBytes (0x01 :: allOnes 65)

def p521MinusOneHex : String := renderBytes (0x01 :: allOnes 64 ++ [0xfe])

def p521MinusTwoHex : String := renderBytes (0x01 :: allOnes 64 ++ [0xfd])

end BigIntVectorOutput

open BigIntVectorOutput

def main : IO Unit := do
  IO.println "# nexusforce-bigint-conformance v1"

  -- uint64 constructor
  emitFromUInt64 0
  emitFromUInt64 1
  emitFromUInt64 0xffffffff
  emitFromUInt64 0x100000000
  emitFromUInt64 0x8000000000000000
  emitFromUInt64 0xffffffffffffffff

  -- numeric predicates
  emitProperties "00"
  emitProperties "01"
  emitProperties "02"
  emitProperties "ff"
  emitProperties "0100"
  emitProperties topBitHex
  emitProperties maxHex

  -- bit access
  emitBit "00" 0
  emitBit "01" 0
  emitBit "01" 1
  emitBit "ff" 7
  emitBit "ff" 8
  emitBit "0100" 8
  emitBit "0100" 7
  emitBit topBitHex 16383
  emitBit topBitHex 16384
  emitBit maxHex 16383
  emitBit maxHex 20000

  -- comparison
  emitCompare "00" "00"
  emitCompare "00" "01"
  emitCompare "01" "00"
  emitCompare "ff" "0100"
  emitCompare "0100" "ff"
  emitCompare "0102030405060708" "0102030405060709"
  emitCompare "0000000000000001" "01"
  emitCompare topBitHex maxMinusOneHex
  emitCompare maxHex maxMinusOneHex
  emitCompare maxHex maxHex

  -- addition
  emitBinary "add" "00" "00"
  emitBinary "add" "01" "01"
  emitBinary "add" "ff" "01"
  emitBinary "add" "ffffffff" "01"
  emitBinary "add" maxHex "00"
  emitBinary "add" maxHex "01"
  emitBinary "add" maxHex maxHex
  emitBinary "add" topBitHex topBitHex
  emitBinary "add" topBitHex topBitMinusOneHex
  emitBinary "add" wideZeroHex maxHex

  -- subtraction
  emitBinary "sub" "01" "01"
  emitBinary "sub" "00" "01"
  emitBinary "sub" "ff" "01"
  emitBinary "sub" "0100" "01"
  emitBinary "sub" maxHex "00"
  emitBinary "sub" maxHex "01"
  emitBinary "sub" "01" maxHex
  emitBinary "sub" topBitHex topBitMinusOneHex
  emitBinary "sub" maxHex maxHex

  -- multiplication
  emitBinary "mul" "00" maxHex
  emitBinary "mul" "01" maxHex
  emitBinary "mul" maxHex "01"
  emitBinary "mul" "02" "03"
  emitBinary "mul" "ffffffff" "ffffffff"
  emitBinary "mul" maxHex maxHex
  emitBinary "mul" pow2_8192Hex pow2_8192Hex
  emitBinary "mul" pow2_8191Hex pow2_8192Hex
  emitBinary "mul" wideOneHex "01"
  emitBinary "mul" wideZeroHex maxHex

  -- left shift
  emitShl "01" 0
  emitShl "01" 1
  emitShl "01" 32
  emitShl maxHex 0
  emitShl "01" 16383
  emitShl topBitHex 1
  emitShl "00" 16384
  emitShl "01" 16384
  emitShl "00" 16385

  -- right shift
  emitShr "00" 0
  emitShr "ff" 1
  emitShr "0100" 8
  emitShr topBitHex 16383
  emitShr maxHex 16384
  emitShr maxHex 16383
  emitShr "01" 1000
  emitShr maxHex 20000

  -- division
  emitDivMod "00" "01"
  emitDivMod "00" "07"
  emitDivMod "07" "03"
  emitDivMod "0100" "10"
  emitDivMod "0102030405060708" "010203"
  emitDivMod "01" maxHex
  emitDivMod maxHex "01"
  emitDivMod maxHex maxHex
  emitDivMod maxHex "02"
  emitDivMod "07" "00"

  -- remainder
  emitMod "00" "01"
  emitMod "00" "07"
  emitMod "07" "03"
  emitMod "64" "03e8"
  emitMod maxHex "01"
  emitMod maxHex "02"
  emitMod maxHex maxHex
  emitMod maxHex topBitHex
  emitMod "07" "00"

  -- modular addition
  emitModBinary "modadd" "00" "00" "07"
  emitModBinary "modadd" "05" "06" "07"
  emitModBinary "modadd" "0a" "14" "07"
  emitModBinary "modadd" "64" "c8" "11"
  emitModBinary "modadd" "06" "06" "0c"
  emitModBinary "modadd" "05" "07" "01"
  emitModBinary "modadd" p521MinusOneHex p521MinusOneHex p521Hex
  emitModBinary "modadd" "05" "07" "00"

  -- modular subtraction
  emitModBinary "modsub" "03" "05" "07"
  emitModBinary "modsub" "05" "03" "07"
  emitModBinary "modsub" "05" "05" "07"
  emitModBinary "modsub" "64" "c8" "11"
  emitModBinary "modsub" "c8" "64" "11"
  emitModBinary "modsub" "02" "03" "04"
  emitModBinary "modsub" p521MinusOneHex p521MinusTwoHex p521Hex
  emitModBinary "modsub" p521MinusTwoHex p521MinusOneHex p521Hex
  emitModBinary "modsub" "05" "07" "00"

  -- modular multiplication
  emitModBinary "modmul" "03" "05" "07"
  emitModBinary "modmul" "06" "07" "0a"
  emitModBinary "modmul" "0c" "0c" "0c"
  emitModBinary "modmul" "12345678" "9abcdef0" "03e8"
  emitModBinary "modmul" p521MinusOneHex p521MinusOneHex p521Hex
  emitModBinary "modmul" "01" "05" "01"
  emitModBinary "modmul" "05" "07" "00"

  -- modular exponentiation (secret and public exponent interfaces)
  emitModExp "modexp" "02" "00" "03e8"
  emitModExp "modexp" "02" "0a" "03e8"
  emitModExp "modexp" "00" "00" "07"
  emitModExp "modexp" "00" "05" "07"
  emitModExp "modexp" "05" "05" "01"
  emitModExp "modexp" "0a" "05" "07"
  emitModExp "modexp" "03" "04" "0a"
  emitModExp "modexp" "02" "010001" p521Hex
  emitModExp "modexp" "02" "00" "00"
  emitModExp "modexppublic" "02" "00" "03e8"
  emitModExp "modexppublic" "02" "0a" "03e8"
  emitModExp "modexppublic" "00" "00" "07"
  emitModExp "modexppublic" "00" "05" "07"
  emitModExp "modexppublic" "05" "05" "01"
  emitModExp "modexppublic" "0a" "05" "07"
  emitModExp "modexppublic" "03" "04" "0a"
  emitModExp "modexppublic" "02" "010001" p521Hex
  emitModExp "modexppublic" "02" "00" "00"

  -- modular inverse
  emitModInverse "03" "0b"
  emitModInverse "0a" "11"
  emitModInverse "07" "0f"
  emitModInverse "0e" "0f"
  emitModInverse "05" "06"
  emitModInverse "03" "08"
  emitModInverse "05" "0c"
  emitModInverse "07" "10"
  emitModInverse "03" "0a"
  emitModInverse "0f" "07"
  emitModInverse "01" "02"
  emitModInverse "02" "04"
  emitModInverse "06" "09"
  emitModInverse "00" "07"
  emitModInverse "01" "01"
  emitModInverse "05" "01"
  emitModInverse "07" "00"
  emitModInverse "02" p521Hex

  -- conditional assignment
  emitConditional "05" "09" true
  emitConditional "05" "09" false
  emitConditional "00" "00" true
  emitConditional wideOneHex "02" true
  emitConditional wideOneHex "02" false
  emitConditional maxHex "00" true
  emitConditional maxHex "00" false

  -- clear
  emitClear "00"
  emitClear "ff"
  emitClear wideOneHex
  emitClear maxHex

  -- fromBytes
  emitFromBytes "" true
  emitFromBytes "" false
  emitFromBytes "00" true
  emitFromBytes "01" true
  emitFromBytes "0102" true
  emitFromBytes "0102" false
  emitFromBytes "010203" true
  emitFromBytes "0102030405" true
  emitFromBytes "0102030405" false
  emitFromBytes "010203040506" true
  emitFromBytes "01020304050607" true
  emitFromBytes "0102030405060708" true
  emitFromBytes "010203040506070809" true
  emitFromBytes "0000000000000001" true
  emitFromBytes "00000001" true
  emitFromBytes "ffffffff" true
  emitFromBytes "ffffffffffffffff" true
  emitFromBytes wideZeroHex true
  emitFromBytes wideOneHex true
  emitFromBytes p521Hex true
  emitFromBytes maxHex true
  emitFromBytes maxHex false
  emitFromBytes overMaxHex true

  -- toBytes
  emitToBytes "00" 0 true
  emitToBytes "00" 1 true
  emitToBytes "00" 1 false
  emitToBytes "00" 8 true
  emitToBytes "01" 0 true
  emitToBytes "01" 2 true
  emitToBytes "01" 2 false
  emitToBytes "ff" 0 true
  emitToBytes "0100" 0 true
  emitToBytes "12345678" 0 true
  emitToBytes "12345678" 0 false
  emitToBytes "12345678" 4 true
  emitToBytes "12345678" 5 true
  emitToBytes "12345678" 2 true
  emitToBytes maxHex 0 true
  emitToBytes maxHex 2048 true
  emitToBytes maxHex 2047 true
  emitToBytes maxHex 2049 true
  emitToBytes wideOneHex 0 true

  -- toFixedBytes
  emitToFixedBytes "1234" 0 true
  emitToFixedBytes "1234" 2049 true
  emitToFixedBytes "00" 1 true
  emitToFixedBytes "00" 1 false
  emitToFixedBytes "1234" 4 true
  emitToFixedBytes "1234" 4 false
  emitToFixedBytes "123456" 2 true
  emitToFixedBytes "123456" 2 false
  emitToFixedBytes "0102" 1 true
  emitToFixedBytes "01" 4 true
  emitToFixedBytes maxHex 2048 true
  emitToFixedBytes maxHex 16 true
