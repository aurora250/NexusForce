import NexusLift.P1.Types

/-!
# NexusLift P1 canonical AST core

This module defines the Lean representation of the P1 expression and statement
AST used by the trusted source semantics.  The node kinds mirror the canonical
AST schema (`tools/NexusLift/profiles/canonical-ast.schema.json`):

* expressions: literal, name, member, array/pointer index, unary, binary, cast,
  call and conditional;
* lvalues: name, member, array index and pointer index;
* statements: block, variable declaration, assignment, increment/decrement,
  if/else, for/while/do-while, break, continue, return and expression statement;
* functions, constants, simple struct definitions and the program root.

Each expression/statement carries a source span or is wrapped in a structure
that does.  Some canonical metadata that is not yet needed by the semantic
foundation (for example full function/struct qualification metadata and the JSON
AST hash binding) is represented only minimally here; the trusted front-end
encoder and the contract-to-AST binding are later-stage work.  In particular,
this module does not define a `canonical.ast.lean` generator or import any
untrusted generated model.
-/

namespace NexusLift.P1

/-- Literal payload.  A canonical integer literal is non-negative; `boolean` is
used for `true`/`false`. -/
inductive Literal : Type where
  | boolean (value : Bool)
  | integer (value : Nat)
  deriving Repr, DecidableEq

/-- P1 unary operators: logical not, bitwise complement, unsigned negation and
unary plus. -/
inductive UnaryOp : Type where
  | logicalNot
  | bitNot
  | neg
  | pos
  deriving Repr, DecidableEq

/-- P1 binary operators.  Signed promotion rules are enforced by the front end;
this AST records the canonical operator selected by the trusted encoder. -/
inductive BinaryOp : Type where
  | add
  | sub
  | mul
  | div
  | rem
  | shiftLeft
  | shiftRight
  | lt
  | le
  | gt
  | ge
  | eq
  | ne
  | bitAnd
  | bitOr
  | bitXor
  | logicalAnd
  | logicalOr
  deriving Repr, DecidableEq

/-- The binding form of a `name` expression or lvalue. -/
inductive NameBinding : Type where
  /-- A local variable declaration id. -/
  | localVar (id : String)
  /-- A function parameter id. -/
  | parameter (id : String)
  /-- A namespace-scope constant qualified name. -/
  | constant (qualifiedName : String)
  deriving Repr, DecidableEq

/-- P1 expression AST.  The `type` fields are the canonical result types
recorded by the trusted front end and are used by the future type-directed
semantics; the current pure scalar evaluator checks them defensively. -/
inductive Expr : Type where
  | literal (type : ScalarType) (value : Literal) (span : SourceSpan)
  | name (binding : NameBinding) (type : P1Type) (span : SourceSpan)
  | member (base : Expr) (field : String) (type : FieldType) (span : SourceSpan)
  | indexArray (base : Expr) (index : Expr) (type : WordWidth) (span : SourceSpan)
  | indexPointer (pointerParameter : String) (index : Expr) (type : WordWidth)
      (span : SourceSpan)
  | unary (op : UnaryOp) (operand : Expr) (type : ScalarType) (span : SourceSpan)
  | binary (op : BinaryOp) (left : Expr) (right : Expr) (type : ScalarType)
      (span : SourceSpan)
  | cast (targetType : ScalarType) (operand : Expr) (type : ScalarType)
      (span : SourceSpan)
  | call (callee : String) (arguments : List Expr) (type : P1Type) (span : SourceSpan)
  | conditional (condition : Expr) (thenExpr : Expr) (elseExpr : Expr)
      (type : ScalarType) (span : SourceSpan)

/-- P1 lvalue expressions (the assignment subset of `Expr`). -/
inductive LValue : Type where
  | name (binding : NameBinding) (type : P1Type) (span : SourceSpan)
  | member (base : Expr) (field : String) (type : FieldType) (span : SourceSpan)
  | indexArray (base : Expr) (index : Expr) (type : WordWidth) (span : SourceSpan)
  | indexPointer (pointerParameter : String) (index : Expr) (type : WordWidth)
      (span : SourceSpan)

/-- Initializer forms for local declarations and struct fields.  `zero` is the
required `{}` initializer for arrays; `default` is the required default member
initializer of a simple struct; `expression` is a scalar/struct copy
initializer. -/
inductive Initializer : Type where
  | expression (expr : Expr)
  | zero
  | default

/-- A local variable declaration. -/
structure LocalDecl where
  id : String
  name : String
  type : P1Type
  isConst : Bool
  isConstexpr : Bool
  initializer : Initializer
  attributes : List String
  span : SourceSpan

/-- Assignment operators accepted by P1. -/
inductive AssignOp : Type where
  | assign
  | addAssign
  | subAssign
  | mulAssign
  | divAssign
  | modAssign
  | shlAssign
  | shrAssign
  | andAssign
  | orAssign
  | xorAssign
  deriving Repr, DecidableEq

/-- Increment/decrement operator. -/
inductive IncDecOp : Type where
  | increment
  | decrement
  deriving Repr, DecidableEq

/-- Variable declaration statement payload. -/
structure VarDeclStmt where
  declarations : List LocalDecl
  span : SourceSpan

/-- Assignment statement payload. -/
structure AssignStmt where
  target : LValue
  op : AssignOp
  value : Expr
  span : SourceSpan

/-- Increment/decrement statement payload. -/
structure IncDecStmt where
  target : LValue
  op : IncDecOp
  span : SourceSpan

/-- `for` init clauses use the same declaration/assignment/inc-dec shapes as
standalone statements, but are represented separately so the AST remains
well-founded. -/
inductive ForInit : Type where
  | varDecl (stmt : VarDeclStmt)
  | assign (stmt : AssignStmt)
  | incDec (stmt : IncDecStmt)

/-- `for` step clauses are assignments or increment/decrement operations. -/
inductive ForStep : Type where
  | assign (stmt : AssignStmt)
  | incDec (stmt : IncDecStmt)

/-
P1 statement AST.  `Block` is mutually recursive only through statement
bodies; `break`, `continue` and `return` are explicit so the future semantics
can model control flow without labels/goto.
-/
mutual
  inductive Stmt : Type where
    | block (block : Block)
    | varDecl (stmt : VarDeclStmt)
    | assign (stmt : AssignStmt)
    | incDec (stmt : IncDecStmt)
    | ifStmt (condition : Expr) (thenBlock : Block) (elseBlock : Option Block)
        (span : SourceSpan)
    | forStmt (init : Option ForInit) (condition : Option Expr) (step : Option ForStep)
        (body : Block) (loopId : String) (span : SourceSpan)
    | whileStmt (condition : Expr) (body : Block) (loopId : String) (span : SourceSpan)
    | doWhileStmt (body : Block) (condition : Expr) (loopId : String) (span : SourceSpan)
    | breakStmt (span : SourceSpan)
    | continueStmt (span : SourceSpan)
    | returnStmt (value : Option Expr) (span : SourceSpan)
    | exprStmt (expr : Expr) (span : SourceSpan)

  structure Block where
    statements : List Stmt
    span : SourceSpan
end

/-- A function parameter declaration.  P1 only admits by-value scalar/simple
struct parameters and pointer-to-unsigned parameters; pointer parameters are
leaf-function boundaries and are described by the sidecar contract. -/
structure Parameter where
  id : String
  name : String
  type : P1Type
  isConst : Bool
  attributes : List String
  span : SourceSpan

/-- A fully defined P1 function. -/
structure Function where
  qualifiedName : String
  name : String
  namespaceParts : List String
  returnType : P1Type
  parameters : List Parameter
  isNoexcept : Bool
  specifiers : List String
  attributes : List String
  body : Block
  span : SourceSpan

/-- A namespace-scope `constexpr` scalar constant. -/
structure ConstantDef where
  name : String
  qualifiedName : String
  namespaceParts : List String
  type : ScalarType
  value : Literal
  isConstexpr : Bool
  span : SourceSpan

/-- The root of a P1 program closure.  `structs` currently stores semantic
struct definitions; full qualified-name/span metadata for struct declarations
is deferred to the trusted front-end encoding stage. -/
structure Program where
  entryFunction : String
  functions : List Function
  structs : List StructDef
  constants : List ConstantDef

end NexusLift.P1
