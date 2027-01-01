import Init

/-!
# NexusLift P1 types

This module defines the trusted type-level foundation of the NexusLift P1
semantics:

* fixed-width unsigned scalar types (`uint8`, `uint16`, `uint32`, `uint64`) and
  the logical `bool` type;
* fixed-size one-dimensional unsigned arrays;
* simple by-value structs with per-field scalar/array types and their required
  default values;
* the canonical P1 type syntax used by expressions and functions.

The definitions deliberately use `BitVec` for unsigned words, so every word
value is already in range.  Struct fields store their resolved default value,
which is the semantic result of the P1 rule that every field has a mandatory
default member initializer (scalar constant or `{}` for arrays).

Only the type foundation is defined here.  The source-level AST, expressions,
statements, memory and contracts live in sibling modules.
-/

namespace NexusLift.P1

/-- A source position attached to canonical AST nodes.  Line and column numbers
are one-based, matching the canonical AST schema. -/
structure SourceSpan where
  file : String
  beginLine : Nat
  beginColumn : Nat
  endLine : Nat
  endColumn : Nat
  deriving Repr, DecidableEq

/-- The five canonical scalar types of P1. -/
inductive ScalarType : Type where
  | bool
  | uint8
  | uint16
  | uint32
  | uint64
  deriving DecidableEq, Repr

/-- The four unsigned word widths allowed in P1. -/
inductive WordWidth : Type where
  | w8
  | w16
  | w32
  | w64
  deriving DecidableEq, Repr

/-- Bit width of an unsigned word type. -/
def WordWidth.bits : WordWidth → Nat
  | .w8 => 8
  | .w16 => 16
  | .w32 => 32
  | .w64 => 64

@[simp] theorem WordWidth.bits_w8 : WordWidth.w8.bits = 8 := rfl
@[simp] theorem WordWidth.bits_w16 : WordWidth.w16.bits = 16 := rfl
@[simp] theorem WordWidth.bits_w32 : WordWidth.w32.bits = 32 := rfl
@[simp] theorem WordWidth.bits_w64 : WordWidth.w64.bits = 64 := rfl

theorem WordWidth.bits_pos (w : WordWidth) : 0 < w.bits := by
  cases w <;> decide

/-- The canonical scalar type corresponding to an unsigned width. -/
def WordWidth.toScalarType : WordWidth → ScalarType
  | .w8 => .uint8
  | .w16 => .uint16
  | .w32 => .uint32
  | .w64 => .uint64

/-- The unsigned width behind a scalar type, if there is one. -/
def ScalarType.toWordWidth? : ScalarType → Option WordWidth
  | .bool => none
  | .uint8 => some .w8
  | .uint16 => some .w16
  | .uint32 => some .w32
  | .uint64 => some .w64

/-- Logical width used by expression semantics: `bool` is a one-bit logical
value, unsigned types use their declared width. -/
def ScalarType.logicalBits : ScalarType → Nat
  | .bool => 1
  | .uint8 => 8
  | .uint16 => 16
  | .uint32 => 32
  | .uint64 => 64

/-- Object storage width (bytes are represented as bits).  P1 uses an 8-bit
object for `bool`; word widths use their natural width. -/
def ScalarType.objectBits : ScalarType → Nat
  | .bool => 8
  | .uint8 => 8
  | .uint16 => 16
  | .uint32 => 32
  | .uint64 => 64

theorem ScalarType.objectBits_bool : ScalarType.bool.objectBits = 8 := rfl

/-- Runtime value carrier of each scalar type. -/
def ScalarType.Carrier : ScalarType → Type
  | .bool => Bool
  | .uint8 => BitVec 8
  | .uint16 => BitVec 16
  | .uint32 => BitVec 32
  | .uint64 => BitVec 64

/-- A `WordWidth`-indexed unsigned value. -/
abbrev Word (w : WordWidth) : Type := BitVec w.bits

/-- The zero value of an unsigned width (used for `{}` array initialization). -/
def WordWidth.zero (w : WordWidth) : Word w := BitVec.ofNat w.bits 0

@[simp] theorem WordWidth.zero_toNat (w : WordWidth) : (w.zero).toNat = 0 := rfl

/-- A fixed-size one-dimensional unsigned array type. -/
structure ArrayType where
  element : WordWidth
  length : Nat
  deriving Repr, DecidableEq

/-- P1 arrays have a positive compile-time length. -/
def ArrayType.Valid (a : ArrayType) : Prop := 0 < a.length

/-- Runtime carrier of an array: a total map over the fixed index set. -/
abbrev ArrayType.Carrier (a : ArrayType) : Type := Fin a.length → Word a.element

/-- The `{}` zero initializer of an array. -/
def ArrayType.zero (a : ArrayType) : a.Carrier := fun _ => a.element.zero

/-- Field types of simple P1 structs: scalar or one-dimensional unsigned array. -/
inductive FieldType : Type where
  | scalar (type : ScalarType)
  | array (arrayType : ArrayType)
  deriving Repr, DecidableEq

/-- Value carrier of a struct field type. -/
def FieldType.Carrier : FieldType → Type
  | .scalar t => t.Carrier
  | .array a => a.Carrier

/-- Scalar fields may be `bool` or unsigned; array fields must have a positive
length and unsigned elements (which `ArrayType` enforces by construction). -/
def FieldType.Valid : FieldType → Prop
  | .scalar _ => True
  | .array a => a.Valid

/-- The resolved field default.  Scalar defaults are explicit constants; array
defaults are `{}` (all elements zero). -/
def FieldType.hasDefault : FieldType → Prop
  | .scalar _ => True
  | .array a => a.Valid

/-- A named struct field.  The default is already resolved to a value of the
field's carrier type, so every valid struct definition is total on defaults. -/
structure FieldDef where
  name : String
  type : FieldType
  default : type.Carrier

/-- A simple P1 struct definition.  It has at least one field when it is valid
(see `StructDef.Valid`); nested structs and pointer fields are impossible by the
`FieldType` grammar. -/
structure StructDef where
  name : String
  fields : List FieldDef

/-- Value carrier of a struct: a dependent map from field indices to their
typed values.  This makes value copies field-wise and layout-independent. -/
abbrev StructValue (s : StructDef) : Type :=
  (i : Fin s.fields.length) → (s.fields.get i).type.Carrier

/-- Default initialization of a struct: every field takes its required default
member initializer value. -/
def StructDef.default (s : StructDef) : StructValue s :=
  fun i => (s.fields.get i).default

/-- Field names in declaration order. -/
def StructDef.fieldNames (s : StructDef) : List String :=
  s.fields.map FieldDef.name

/-- Structural validity rule for a simple struct: non-empty, unique field names,
and every field type valid (positive array lengths). -/
def StructDef.Valid (s : StructDef) : Prop :=
  s.fields ≠ [] ∧ s.fieldNames.Nodup ∧ ∀ f ∈ s.fields, f.type.Valid

/-- Look a field up by name (used by future member-access semantics). -/
def StructDef.findField? (s : StructDef) (name : String) : Option FieldDef :=
  s.fields.find? (fun f => f.name == name)

/-- A list of struct definitions forming the current verification unit's type
environment.  Name lookup is used by the JSON-to-Lean binding layer later. -/
abbrev StructEnv := List StructDef

def StructEnv.lookupStruct? (env : StructEnv) (name : String) : Option StructDef :=
  env.find? (fun s => s.name == name)

/-- Canonical P1 type syntax.  Pointer types occur only as function parameters;
`void` only as a return type and call result. -/
inductive P1Type : Type where
  | scalar (type : ScalarType)
  | array (arrayType : ArrayType)
  | struct (name : String)
  | pointer (pointee : WordWidth) (isConst : Bool)
  | void
  deriving Repr, DecidableEq

theorem P1Type.scalar_injective {a b : ScalarType} :
    P1Type.scalar a = P1Type.scalar b → a = b := by
  intro h
  injection h

theorem P1Type.array_injective {a b : ArrayType} :
    P1Type.array a = P1Type.array b → a = b := by
  intro h
  injection h

/-- Value types allowed for by-value parameters/returns after resolving struct
names: scalar or simple struct. -/
def P1Type.ValidValue : P1Type → Prop
  | .scalar _ => True
  | .struct _ => True
  | _ => False

/-- Local object types: scalar, simple struct, or unsigned array. -/
def P1Type.ValidLocal : P1Type → Prop
  | .scalar _ => True
  | .struct _ => True
  | .array a => a.Valid
  | _ => False

/-- Parameter types: scalar, simple struct by value, or pointer to unsigned. -/
def P1Type.ValidParam : P1Type → Prop
  | .scalar _ => True
  | .struct _ => True
  | .pointer _ _ => True
  | _ => False

/-- Return types: `void`, scalar, or simple struct by value. -/
def P1Type.ValidReturn : P1Type → Prop
  | .void => True
  | .scalar _ => True
  | .struct _ => True
  | _ => False

/-- Field types: scalar (including `bool`) or unsigned array. -/
def P1Type.ValidField : P1Type → Prop
  | .scalar _ => True
  | .array a => a.Valid
  | _ => False

end NexusLift.P1
