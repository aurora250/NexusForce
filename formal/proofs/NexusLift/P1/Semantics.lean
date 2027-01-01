import NexusLift.P1.Types
import NexusLift.P1.Safety
import NexusLift.P1.Word
import NexusLift.P1.Ast

/-!
# NexusLift P1 pure scalar expression evaluator (stage-1 fragment)

This module defines a partial, executable semantic evaluator for the pure
scalar expression fragment of P1:

* literals and scalar names;
* explicit scalar casts (`static_cast` between allowed scalars);
* unary logical not and unsigned `~`/`-`/`+` on wide unsigned values;
* binary unsigned arithmetic, bitwise operations, comparisons, shifts and
  short-circuit `&&`/`||`;
* conditional expressions with a `bool` condition and a scalar result.

The evaluator follows C++20 unsigned/bool value semantics for the operations it
models.  Unsigned wrap-around is handled by `BitVec`; division/modulo by zero
and out-of-range shift counts return `.ub`; no fixed fuel or bounded unrolling
is used.

The evaluator is intentionally partial: `none` means the expression is outside
the modeled pure-scalar fragment (or its canonical type annotations are not
consistent with the operation).  It never fabricates a value or UB for an
unmodeled construct.  Short-circuit operators and conditionals do not evaluate
the unselected operand/branch, so an unselected branch may still contain a
construct outside this fragment.

Important stage-1 limits:

* narrow unsigned (`uint8`/`uint16`) arithmetic/comparison and unary numeric
  operators are outside the fragment because C++ promotes them to `int`
  (signed) and P1 rejects such operations without an explicit cast;
* array/struct member/index reads, pointer indexing and function calls are not
  evaluated here (memory/statement/call semantics are later work);
* this is not a P1 eligibility/type checker.  It checks the types it needs to
  produce a value, but the trusted front end remains responsible for the full
  P1 type/signed-promotion/eligibility rules and for binding the AST.
-/

namespace NexusLift.P1

/-- Runtime scalar environment used by the pure evaluator.  Bindings use the
same ids/qualified names as `NameBinding`. -/
structure ScalarEnv where
  locals : String → Option ScalarValue
  parameters : String → Option ScalarValue
  constants : String → Option ScalarValue

def ScalarEnv.empty : ScalarEnv :=
  { locals := fun _ => none
    parameters := fun _ => none
    constants := fun _ => none }

def ScalarEnv.lookup (env : ScalarEnv) : NameBinding → Option ScalarValue
  | .localVar id => env.locals id
  | .parameter id => env.parameters id
  | .constant qualifiedName => env.constants qualifiedName

/-- Value of a canonical literal at a requested scalar type.  A literal that
does not fit its canonical type is rejected (`none`); it is an ill-formed
literal, not a UB outcome. -/
def Literal.evalScalar? (ty : ScalarType) : Literal → Option ScalarValue
  | .boolean b => if ty = .bool then some (.bool b) else none
  | .integer v =>
      match ty.toWordWidth? with
      | some w =>
          if v < 2 ^ w.bits then some (.word w (BitVec.ofNat w.bits v)) else none
      | none => none

/-- The wider of two unsigned widths. -/
def WordWidth.join (a b : WordWidth) : WordWidth :=
  if a.bits ≤ b.bits then b else a

/-- Only `uint32`/`uint64` remain wide unsigned after C++ integral promotion;
P1 rejects arithmetic on promoted `uint8`/`uint16` unless they were explicitly
cast.  The scalar evaluator therefore treats `uint8`/`uint16` numeric
operations as outside its modeled fragment. -/
def WordWidth.isWide : WordWidth → Bool
  | .w32 => true
  | .w64 => true
  | .w8 => false
  | .w16 => false

/-- A scalar environment outcome is either absent (not modeled), UB, divergent,
or a normal scalar.  This small helper sequences the optional outcome without
collapsing `ub` and `diverge`. -/
def bindScalar (o : Option (Outcome ScalarValue))
    (f : ScalarValue → Option (Outcome ScalarValue)) : Option (Outcome ScalarValue) :=
  match o with
  | none => none
  | some .ub => some .ub
  | some .diverge => some .diverge
  | some (.ok v) => f v

/-- Lift a word outcome into the scalar evaluator's result. -/
def liftWordOutcome (w : WordWidth) : Outcome (Word w) → Option (Outcome ScalarValue)
  | .ok a => some (.ok (.word w a))
  | .ub => some .ub
  | .diverge => some .diverge

/-- Evaluate a scalar name expression: the binding must exist, the expression
must be scalar and the stored value must have the annotated type. -/
def evalScalarName? (env : ScalarEnv) : NameBinding → P1Type → Option (Outcome ScalarValue)
  | binding, .scalar t =>
      match env.lookup binding with
      | some v => if v.type = t then some (.ok v) else none
      | none => none
  | _, _ => none

/-- Evaluate a unary scalar operation once its operand value is known. -/
def evalUnaryStrict (op : UnaryOp) (ty : ScalarType) (v : ScalarValue) :
    Option (Outcome ScalarValue) :=
  match op with
  | .logicalNot =>
      if ty = .bool then
        match v with
        | .bool b => some (.ok (.bool (!b)))
        | _ => none
      else
        none
  | .bitNot =>
      match v, ty with
      | .word w a, t =>
          if t = w.toScalarType then
            if w.isWide then some (.ok (.word w (wordNot w a))) else none
          else
            none
      | _, _ => none
  | .neg =>
      match v, ty with
      | .word w a, t =>
          if t = w.toScalarType then
            if w.isWide then some (.ok (.word w (wordNeg w a))) else none
          else
            none
      | _, _ => none
  | .pos =>
      match v, ty with
      | .word w a, t =>
          if t = w.toScalarType then
            if w.isWide then some (.ok (.word w a)) else none
          else
            none
      | _, _ => none

/-- Evaluate an unsigned arithmetic/bitwise binary operation once both operand
values are known.  The annotated result type must be the C++ common unsigned
type (the wider of the two wide operand widths). -/
def evalBinaryArith (op : BinaryOp) (ty : ScalarType) (a b : ScalarValue) :
    Option (Outcome ScalarValue) :=
  match ty.toWordWidth?, a, b with
  | some rw, .word wa x, .word wb y =>
      if wa.isWide && wb.isWide then
        if WordWidth.join wa wb = rw then
          let xr := wordCast rw x
          let yr := wordCast rw y
          match op with
          | .add => some (.ok (.word rw (wordAdd rw xr yr)))
          | .sub => some (.ok (.word rw (wordSub rw xr yr)))
          | .mul => some (.ok (.word rw (wordMul rw xr yr)))
          | .div => liftWordOutcome rw (wordUdiv? rw xr yr)
          | .rem => liftWordOutcome rw (wordUmod? rw xr yr)
          | .bitAnd => some (.ok (.word rw (xr &&& yr)))
          | .bitOr => some (.ok (.word rw (xr ||| yr)))
          | .bitXor => some (.ok (.word rw (xr ^^^ yr)))
          | _ => none
        else
          none
      else
        none
  | _, _, _ => none

/-- Evaluate one in-range shift at a known wide width. -/
def evalShiftAt (op : BinaryOp) (rw : WordWidth) (x : Word rw) (count : Nat) :
    Option (Outcome ScalarValue) :=
  if rw.isWide then
    match op with
    | .shiftLeft => liftWordOutcome rw (wordShl? rw x count)
    | .shiftRight => liftWordOutcome rw (wordShr? rw x count)
    | _ => none
  else
    none

/-- Evaluate a shift.  The result type must equal the left (wide unsigned)
operand type; the right operand is an unsigned count.  A count outside
`[0, width)` yields UB via `wordShl?`/`wordShr?`. -/
def evalShift (op : BinaryOp) (ty : ScalarType) (a b : ScalarValue) :
    Option (Outcome ScalarValue) :=
  match ty.toWordWidth?, a, b with
  | some .w32, .word .w32 x, .word _ y => evalShiftAt op .w32 x y.toNat
  | some .w64, .word .w64 x, .word _ y => evalShiftAt op .w64 x y.toNat
  | _, _, _ => none

/-- Evaluate an unsigned comparison/equality.  Comparisons of wide unsigned
operands use the wider common type; `bool` equality/inequality is also given
its C++ value semantics.  Relational comparison of bool and narrow unsigned
operands is outside this fragment (C++ signed-promotion eligibility is checked
by the front end). -/
def evalCompare (op : BinaryOp) (ty : ScalarType) (a b : ScalarValue) :
    Option (Outcome ScalarValue) :=
  if ty = .bool then
    match a, b with
    | .bool x, .bool y =>
        match op with
        | .eq => some (.ok (.bool (decide (x = y))))
        | .ne => some (.ok (.bool (decide (x ≠ y))))
        | _ => none
    | .word wa x, .word wb y =>
        if wa.isWide && wb.isWide then
          let rw := WordWidth.join wa wb
          let xr := wordCast rw x
          let yr := wordCast rw y
          match op with
          | .lt => some (.ok (.bool (decide (xr < yr))))
          | .le => some (.ok (.bool (decide (xr ≤ yr))))
          | .gt => some (.ok (.bool (decide (xr > yr))))
          | .ge => some (.ok (.bool (decide (xr ≥ yr))))
          | .eq => some (.ok (.bool (decide (xr = yr))))
          | .ne => some (.ok (.bool (decide (xr ≠ yr))))
          | _ => none
        else
          none
    | _, _ => none
  else
    none

/-- Evaluate a strict (non-short-circuit) binary operation. -/
def evalBinaryStrict (op : BinaryOp) (ty : ScalarType) (a b : ScalarValue) :
    Option (Outcome ScalarValue) :=
  match op with
  | .add | .sub | .mul | .div | .rem | .bitAnd | .bitOr | .bitXor =>
      evalBinaryArith op ty a b
  | .shiftLeft | .shiftRight => evalShift op ty a b
  | .lt | .le | .gt | .ge | .eq | .ne => evalCompare op ty a b
  | .logicalAnd | .logicalOr => none

/-- Coerce the selected conditional branch to the annotated conditional result
type.  `bool` result requires a bool branch.  A wide unsigned result accepts a
`bool` or an unsigned value no wider than the result (the usual conditional
conversion); a narrow unsigned result is outside the modeled P1 conditional
fragment because C++ promotes narrow branches to signed `int`. -/
def coerceConditional (ty : ScalarType) (v : ScalarValue) : Option ScalarValue :=
  match ty with
  | .bool =>
      match v with
      | .bool b => some (.bool b)
      | _ => none
  | .uint8 => none
  | .uint16 => none
  | .uint32 =>
      match v with
      | .bool _ => some (v.cast .uint32)
      | .word w _ => if w.bits ≤ 32 then some (v.cast .uint32) else none
  | .uint64 =>
      match v with
      | .bool _ => some (v.cast .uint64)
      | .word w _ => if w.bits ≤ 64 then some (v.cast .uint64) else none

/-- Partial pure scalar expression evaluator for the stage-1 P1 fragment.
`some (Outcome ...)` gives the modeled result; `none` means the expression is
outside the fragment (not a fabricated value or UB). -/
def evalPureScalar? (env : ScalarEnv) : Expr → Option (Outcome ScalarValue)
  | .literal ty value _ =>
      match value.evalScalar? ty with
      | some v => some (.ok v)
      | none => none
  | .name binding ty _ => evalScalarName? env binding ty
  | .member _ _ _ _ => none
  | .indexArray _ _ _ _ => none
  | .indexPointer _ _ _ _ => none
  | .unary op operand ty _ =>
      bindScalar (evalPureScalar? env operand) (fun v => evalUnaryStrict op ty v)
  | .binary op left right ty _ =>
      match op with
      | .logicalAnd =>
          if ty = .bool then
            bindScalar (evalPureScalar? env left) (fun lv =>
              match lv with
              | .bool false => some (.ok (.bool false))
              | .bool true =>
                  bindScalar (evalPureScalar? env right) (fun rv =>
                    match rv with
                    | .bool b => some (.ok (.bool b))
                    | _ => none)
              | _ => none)
          else
            none
      | .logicalOr =>
          if ty = .bool then
            bindScalar (evalPureScalar? env left) (fun lv =>
              match lv with
              | .bool true => some (.ok (.bool true))
              | .bool false =>
                  bindScalar (evalPureScalar? env right) (fun rv =>
                    match rv with
                    | .bool b => some (.ok (.bool b))
                    | _ => none)
              | _ => none)
          else
            none
      | _ =>
          bindScalar (evalPureScalar? env left) (fun lv =>
            bindScalar (evalPureScalar? env right) (fun rv =>
              evalBinaryStrict op ty lv rv))
  | .cast target operand ty _ =>
      if ty = target then
        bindScalar (evalPureScalar? env operand) (fun v => some (.ok (v.cast target)))
      else
        none
  | .call _ _ _ _ => none
  | .conditional condition thenExpr elseExpr ty _ =>
      bindScalar (evalPureScalar? env condition) (fun cv =>
        match cv with
        | .bool true =>
            bindScalar (evalPureScalar? env thenExpr) (fun v =>
              match coerceConditional ty v with
              | some v' => some (.ok v')
              | none => none)
        | .bool false =>
            bindScalar (evalPureScalar? env elseExpr) (fun v =>
              match coerceConditional ty v with
              | some v' => some (.ok v')
              | none => none)
        | _ => none)

/-- A literal that fits its canonical scalar type evaluates to the corresponding
normal scalar value. -/
theorem evalPureScalar?_literal {env : ScalarEnv} {ty : ScalarType} {value : Literal}
    {span : SourceSpan} {v : ScalarValue} (h : value.evalScalar? ty = some v) :
    evalPureScalar? env (.literal ty value span) = some (.ok v) := by
  simp [evalPureScalar?, h]

/-- A scalar name whose binding exists and has the annotated scalar type
evaluates to that value. -/
theorem evalPureScalar?_name {env : ScalarEnv} {binding : NameBinding} {t : ScalarType}
    {span : SourceSpan} {v : ScalarValue} (h : env.lookup binding = some v)
    (ht : v.type = t) :
    evalPureScalar? env (.name binding (.scalar t) span) = some (.ok v) := by
  simp [evalPureScalar?, evalScalarName?, h, ht]

end NexusLift.P1
