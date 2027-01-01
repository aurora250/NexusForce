import NexusLift.P1.Runtime

/-!
# NexusLift P1 expression and lvalue execution (call-free fragment)

This module defines an executable evaluator for the P1 expressions that have no
function calls: literals, names/constants, struct members, array and pointer
indexing, unary/binary operations, casts and conditionals, with short-circuit
`&&`/`||` and explicit UB outcomes.  P1 call placement permits calls only in a
complete local initializer RHS, a complete assignment RHS or a standalone
expression statement; those top-level calls are handled by the relational
statement semantics in `StmtExec.lean`.

The evaluator returns `Option (Outcome ...)`: `none` is a static/typing
mismatch or a construct outside this fragment, while `some .ub` is a modeled
runtime UB (out-of-bounds access, null/wrong-access region access, division by
zero, invalid shift count, ...).  It never fabricates a value for an invalid
AST.
-/

namespace NexusLift.P1

/-- Evaluation context for call-free expressions and lvalues.  It carries the
program for constants/struct defaults and the current function contract for
pointer access declarations. -/
structure ExprCtx where
  program : Program
  contract : Contract

/-! ## Monadic outcome helpers -/

def bindR (o : Option (Outcome RValue))
    (f : RValue → Option (Outcome RValue)) : Option (Outcome RValue) :=
  match o with
  | none => none
  | some .ub => some .ub
  | some .diverge => some .diverge
  | some (.ok v) => f v

def mapScalarR (o : Option (Outcome ScalarValue)) : Option (Outcome RValue) :=
  match o with
  | none => none
  | some (.ok v) => some (.ok (.scalar v))
  | some .ub => some .ub
  | some .diverge => some .diverge

/-- Evaluate a scalar name/constant binding. -/
def evalName? (ctx : ExprCtx) (state : RuntimeState) : NameBinding → P1Type →
    Option (Outcome RValue)
  | .localVar id, ty | .parameter id, ty =>
      match state.getLocal? id with
      | some b => if b.value.hasType ty then some (.ok b.value) else none
      | none => none
  | .constant qualifiedName, ty =>
      match ctx.program.findConstant? qualifiedName with
      | some c =>
          if c.isConstexpr && ty = .scalar c.type then
            match c.value.evalScalar? c.type with
            | some v => some (.ok (.scalar v))
            | none => none
          else none
      | none => none

/-- Call-free P1 expression evaluator.  Calls are intentionally left to the
statement relation so that P1 call-position policy stays visible there. -/
def evalExpr? (ctx : ExprCtx) (state : RuntimeState) : Expr → Option (Outcome RValue)
  | .literal ty value _ =>
      match value.evalScalar? ty with
      | some v => some (.ok (.scalar v))
      | none => none
  | .name binding ty _ => evalName? ctx state binding ty
  | .member base field fieldType _ =>
      bindR (evalExpr? ctx state base) (fun baseValue =>
        match baseValue with
        | .struct s _ =>
            match s.findField? field with
            | some f =>
                if f.type = fieldType then
                  match baseValue.getField? field with
                  | some v => some (.ok v)
                  | none => none
                else none
            | none => none
        | _ => none)
  | .indexArray base index ty _ =>
      bindR (evalExpr? ctx state base) (fun baseValue =>
        match baseValue with
        | .array a arr =>
            if ty = a.element then
              bindR (evalExpr? ctx state index) (fun indexValue =>
                match indexValue.toScalar? with
                | some s =>
                    match s.toIndex? with
                    | some i =>
                        if h : i < a.length then
                          some (.ok (.scalar (.word a.element (arr ⟨i, h⟩))))
                        else some .ub
                    | none => none
                | none => none)
            else none
        | _ => none)
  | .indexPointer pointerParameter index ty _ =>
      match ctx.contract.findRegion? pointerParameter, state.getRegion? pointerParameter with
      | some spec, some region =>
          if spec.elementType = ty && region.width = ty then
            bindR (evalExpr? ctx state index) (fun indexValue =>
              match indexValue.toScalar? with
              | some s =>
                  match s.toIndex? with
                  | some i =>
                      match region.read spec.access i with
                      | .ok value => some (.ok (.scalar (.word region.width value)))
                      | .ub => some .ub
                      | .diverge => some .diverge
                  | none => none
              | none => none)
          else none
      | _, _ => none
  | .unary op operand ty _ =>
      bindR (evalExpr? ctx state operand) (fun v =>
        match v.toScalar? with
        | some s => mapScalarR (evalUnaryStrict op ty s)
        | none => none)
  | .binary op left right ty _ =>
      match op with
      | .logicalAnd =>
          if ty = .bool then
            bindR (evalExpr? ctx state left) (fun lv =>
              match lv.toScalar? with
              | some (.bool false) => some (.ok (.scalar (.bool false)))
              | some (.bool true) =>
                  bindR (evalExpr? ctx state right) (fun rv =>
                    match rv.toScalar? with
                    | some (.bool b) => some (.ok (.scalar (.bool b)))
                    | _ => none)
              | _ => none)
          else none
      | .logicalOr =>
          if ty = .bool then
            bindR (evalExpr? ctx state left) (fun lv =>
              match lv.toScalar? with
              | some (.bool true) => some (.ok (.scalar (.bool true)))
              | some (.bool false) =>
                  bindR (evalExpr? ctx state right) (fun rv =>
                    match rv.toScalar? with
                    | some (.bool b) => some (.ok (.scalar (.bool b)))
                    | _ => none)
              | _ => none)
          else none
      | _ =>
          bindR (evalExpr? ctx state left) (fun lv =>
            match lv.toScalar? with
            | some a =>
                bindR (evalExpr? ctx state right) (fun rv =>
                  match rv.toScalar? with
                  | some b => mapScalarR (evalBinaryStrict op ty a b)
                  | none => none)
            | none => none)
  | .cast targetType operand ty _ =>
      if ty = targetType then
        bindR (evalExpr? ctx state operand) (fun v =>
          match v.toScalar? with
          | some s => some (.ok (.scalar (s.cast targetType)))
          | none => none)
      else none
  | .call _ _ _ _ => none
  | .conditional condition thenExpr elseExpr ty _ =>
      bindR (evalExpr? ctx state condition) (fun cv =>
        match cv.toScalar? with
        | some (.bool true) =>
            bindR (evalExpr? ctx state thenExpr) (fun tv =>
              match tv.toScalar? with
              | some s =>
                  match coerceConditional ty s with
                  | some v => some (.ok (.scalar v))
                  | none => none
              | none => none)
        | some (.bool false) =>
            bindR (evalExpr? ctx state elseExpr) (fun ev =>
              match ev.toScalar? with
              | some s =>
                  match coerceConditional ty s with
                  | some v => some (.ok (.scalar v))
                  | none => none
              | none => none)
        | _ => none)

/-- Evaluate a condition to a Boolean outcome. -/
def evalCondition? (ctx : ExprCtx) (state : RuntimeState) (e : Expr) :
    Option (Outcome Bool) :=
  match evalExpr? ctx state e with
  | none => none
  | some (.ok v) =>
      match v.toScalar? with
      | some (.bool b) => some (.ok b)
      | _ => none
  | some .ub => some .ub
  | some .diverge => some .diverge

/-- Evaluate an index expression to a natural number. -/
def evalIndexNat? (ctx : ExprCtx) (state : RuntimeState) (e : Expr) :
    Option (Outcome Nat) :=
  match evalExpr? ctx state e with
  | none => none
  | some (.ok v) =>
      match v.toScalar? with
      | some s =>
          match s.toIndex? with
          | some n => some (.ok n)
          | none => none
      | none => none
  | some .ub => some .ub
  | some .diverge => some .diverge

/-! ## Lvalue helpers -/

def NameBinding.asLocalId? : NameBinding → Option String
  | .localVar id => some id
  | .parameter id => some id
  | .constant _ => none

def Expr.asLocalNameId? : Expr → Option String
  | .name binding _ _ => binding.asLocalId?
  | _ => none

def LValue.toExpr : LValue → Expr
  | .name b t sp => .name b t sp
  | .member base field t sp => .member base field t sp
  | .indexArray base index t sp => .indexArray base index t sp
  | .indexPointer p index t sp => .indexPointer p index t sp

def FieldType.toP1Type : FieldType → P1Type
  | .scalar t => .scalar t
  | .array a => .array a

/-- Read an lvalue.  Constant lvalues are rejected (they are not assignable);
reads of local/parameter/member/index lvalues use the call-free expression
evaluator. -/
def readLValue? (ctx : ExprCtx) (state : RuntimeState) (lv : LValue) :
    Option (Outcome RValue) :=
  match lv with
  | .name b _ _ =>
      match b with
      | .constant _ => none
      | _ => evalExpr? ctx state lv.toExpr
  | _ => evalExpr? ctx state lv.toExpr

/-- Write a whole local object (scalar or struct; arrays are not assignable as a
whole).  The binding type must match the lvalue's annotated target type. -/
def writeLocalValue? (state : RuntimeState) (id : String) (targetType : P1Type)
    (rhs : RValue) : Option (Outcome RuntimeState) :=
  match state.getLocal? id with
  | none => none
  | some b =>
      if b.isConst then none
      else if b.type = targetType then
        match RValue.coerceAssign? targetType rhs with
        | some v => some (.ok (state.setLocal? id { b with value := v }))
        | none => none
      else none

/-- Update one array element, including P1 implicit unsigned assignment
conversion on the element and out-of-bounds UB. -/
def updateArrayElement? (elemTy : WordWidth) (index : Nat) (rhs : RValue)
    (value : RValue) : Option (Outcome RValue) :=
  match value with
  | .array a arr =>
      if elemTy = a.element then
        match RValue.coerceAssign? (.scalar a.element.toScalarType) rhs with
        | some coerced =>
            match coerced.asWordOf? a.element with
            | some word =>
                if index < a.length then
                  some (.ok (.array a (fun j => if j.val = index then word else arr j)))
                else some .ub
            | none => none
        | none => none
      else none
  | _ => none

/-- Update an array object at an index expression, preserving index-expression
UB. -/
def updateArrayWithIndex? (ctx : ExprCtx) (state : RuntimeState)
    (elemTy : WordWidth) (indexExpr : Expr) (rhs : RValue) (arrayValue : RValue) :
    Option (Outcome RValue) :=
  match evalIndexNat? ctx state indexExpr with
  | none => none
  | some .ub => some .ub
  | some .diverge => some .diverge
  | some (.ok index) => updateArrayElement? elemTy index rhs arrayValue

/-- Replace one scalar field of a local struct.  Array-valued fields cannot be
assigned as a whole. -/
def writeStructField? (state : RuntimeState) (id : String) (field : String)
    (fieldType : FieldType) (rhs : RValue) : Option (Outcome RuntimeState) :=
  match state.getLocal? id with
  | none => none
  | some b =>
      if b.isConst then none
      else
        match b.type, b.value with
        | .struct name, .struct s _ =>
            if s.name = name then
              match s.findField? field with
              | some f =>
                  if f.type = fieldType then
                    match fieldType with
                    | .array _ => none
                    | .scalar _ =>
                        match RValue.coerceAssign? fieldType.toP1Type rhs with
                        | some v =>
                            match RValue.setField? b.value field v with
                            | some newValue =>
                                some (.ok (state.setLocal? id { b with value := newValue }))
                            | none => none
                        | none => none
                  else none
              | none => none
            else none
        | _, _ => none

/-- Update an element of a local array variable. -/
def writeLocalArrayElement? (ctx : ExprCtx) (state : RuntimeState) (id : String)
    (elemTy : WordWidth) (indexExpr : Expr) (rhs : RValue) :
    Option (Outcome RuntimeState) :=
  match state.getLocal? id with
  | none => none
  | some b =>
      if b.isConst then none
      else
        match b.type with
        | .array _ =>
            match updateArrayWithIndex? ctx state elemTy indexExpr rhs b.value with
            | none => none
            | some .ub => some .ub
            | some .diverge => some .diverge
            | some (.ok newValue) =>
                if newValue.hasType b.type then
                  some (.ok (state.setLocal? id { b with value := newValue }))
                else none
        | _ => none

/-- Update an element of an array-valued field of a local struct. -/
def writeStructArrayElement? (ctx : ExprCtx) (state : RuntimeState) (id : String)
    (field : String) (fieldType : FieldType) (elemTy : WordWidth) (indexExpr : Expr)
    (rhs : RValue) : Option (Outcome RuntimeState) :=
  match state.getLocal? id with
  | none => none
  | some b =>
      if b.isConst then none
      else
        match b.type, b.value with
        | .struct name, .struct s _ =>
            if s.name = name then
              match s.findField? field with
              | some f =>
                  if f.type = fieldType then
                    match fieldType with
                    | .scalar _ => none
                    | .array a =>
                        if elemTy = a.element then
                          match b.value.getField? field with
                          | some fieldValue =>
                              match updateArrayWithIndex? ctx state elemTy indexExpr rhs fieldValue with
                              | none => none
                              | some .ub => some .ub
                              | some .diverge => some .diverge
                              | some (.ok newFieldValue) =>
                                  match RValue.setField? b.value field newFieldValue with
                                  | some newValue =>
                                      some (.ok (state.setLocal? id { b with value := newValue }))
                                  | none => none
                          | none => none
                        else none
                  else none
              | none => none
            else none
        | _, _ => none

/-- Write one element of an external pointer region. -/
def writePointerElement? (ctx : ExprCtx) (state : RuntimeState) (pointer : String)
    (indexExpr : Expr) (elementTy : WordWidth) (rhs : RValue) :
    Option (Outcome RuntimeState) :=
  match ctx.contract.findRegion? pointer, state.getRegion? pointer with
  | some spec, some region =>
      if spec.elementType = elementTy && region.width = elementTy then
        match RValue.coerceAssign? (.scalar elementTy.toScalarType) rhs with
        | none => none
        | some coerced =>
            match evalIndexNat? ctx state indexExpr with
            | none => none
            | some .ub => some .ub
            | some .diverge => some .diverge
            | some (.ok index) =>
                match RValue.toScalar? coerced with
                | none => none
                | some scalar =>
                    match region.write spec.access index scalar with
                    | none => none
                    | some .ub => some .ub
                    | some .diverge => some .diverge
                    | some (.ok newRegion) =>
                        some (.ok (state.setRegion? pointer newRegion))
      else none
  | _, _ => none

/-- Write an lvalue.  P1 assignment targets are roots that are local objects or
pointer regions; this function accepts the simple P1 shapes (a local, a member
of a local struct, an array element of a local array or struct-array member, and
a pointer-region element) and rejects non-P1 shapes rather than guessing. -/
def writeLValue? (ctx : ExprCtx) (state : RuntimeState) (lv : LValue)
    (rhs : RValue) : Option (Outcome RuntimeState) :=
  match lv with
  | .name binding ty _ =>
      match binding.asLocalId? with
      | some id => writeLocalValue? state id ty rhs
      | none => none
  | .member base field fieldType _ =>
      match base.asLocalNameId? with
      | some id => writeStructField? state id field fieldType rhs
      | none => none
  | .indexArray base index elemTy _ =>
      match base with
      | .name binding _ _ =>
          match binding.asLocalId? with
          | some id => writeLocalArrayElement? ctx state id elemTy index rhs
          | none => none
      | .member base2 field fieldType _ =>
          match base2.asLocalNameId? with
          | some id =>
              writeStructArrayElement? ctx state id field fieldType elemTy index rhs
          | none => none
      | _ => none
  | .indexPointer pointer index ty _ =>
      writePointerElement? ctx state pointer index ty rhs

/-- Initialize one local declaration from a call-free initializer. -/
def declareLocalPure? (ctx : ExprCtx) (state : RuntimeState) (d : LocalDecl) :
    Option (Outcome RuntimeState) :=
  match d.initializer with
  | .expression e =>
      match evalExpr? ctx state e with
      | none => none
      | some .ub => some .ub
      | some .diverge => some .diverge
      | some (.ok v) =>
          match RValue.coerceAssign? d.type v with
          | some v' =>
              some (.ok (state.addLocal? d.id d.name
                { type := d.type, value := v', isConst := d.isConst, isParameter := false }))
          | none => none
  | .zero =>
      match d.type with
      | .array a =>
          if 0 < a.length then
            some (.ok (state.addLocal? d.id d.name
              { type := d.type, value := .array a a.zero, isConst := d.isConst, isParameter := false }))
          else none
      | _ => none
  | .default =>
      match d.type with
      | .struct name =>
          match ctx.program.findStruct? name with
          | some s =>
              some (.ok (state.addLocal? d.id d.name
                { type := d.type, value := StructDef.toRValue s, isConst := d.isConst, isParameter := false }))
          | none => none
      | _ => none

end NexusLift.P1
