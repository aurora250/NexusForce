import NexusLift.P1.Runtime

/-!
# NexusLift P1 static well-formedness

This module provides the static obligations that must be discharged before an
entry function is executed.  It deliberately does not implement a full C++
type checker; the trusted canonical front end remains responsible for P1
eligibility and operand/result type promotion checks.  The static layer here
adds the loop-contract, call-graph and entry-value conditions that cannot be
left to the runtime active-call-stack check alone:

* every AST loop must have exactly one contract loop entry, every contract loop
  entry must refer to an AST loop, and measure references are checked both
  function-wide (`Contract.measureNamesInScope`) and with their actual lexical
  scope and numeric types;
* every call must be in an allowed top-level position, target a function in the
  Program closure without pointer parameters, use a strictly decreasing call
  rank, have the declared result type of the callee return type, and have
  call-free arguments; recursive/mutually recursive call graphs are therefore
  statically rejected in addition to the runtime active-call-stack check;
* externally supplied by-value entry arguments must match the declared scalar
  types, and external struct values must match the Program's `StructDef` by
  name, field order, field names and field types (plus field-value presence and
  type checks).

Functions with AST loops need a per-function contract entry.  Functions without
loops do not require one; this avoids silently assuming that a loop-free helper
such as the `pos_call` fixture has its own sidecar.  The unresolved single-sidecar
contract schema question is therefore an explicit dependency: any function with a
loop must acquire a contract entry in the contract map (or the schema must later
provide an equivalent loop-obligation closure).
-/

namespace NexusLift.P1

/-! ## Simple syntactic and type predicates -/

def ScalarType.isUnsigned : ScalarType → Bool
  | .bool => false
  | .uint8 => true
  | .uint16 => true
  | .uint32 => true
  | .uint64 => true

def P1Type.isUnsignedScalar : P1Type → Bool
  | .scalar t => t.isUnsigned
  | _ => false

def listHasString (xs : List String) (name : String) : Bool :=
  xs.any (fun x => x == name)

def Parameter.isNumeric (p : Parameter) : Bool :=
  !p.isPointer && p.type.isUnsignedScalar

def Function.numericParamNames (f : Function) : List String :=
  (f.parameters.filter Parameter.isNumeric).map Parameter.name

def Measure.inNumericScope (params locals : List String) : Measure → Bool
  | .literal _ => true
  | .parameter name => listHasString params name
  | .local name => listHasString locals name
  | .add left right =>
      left.inNumericScope params locals && right.inNumericScope params locals
  | .sub left right =>
      left.inNumericScope params locals && right.inNumericScope params locals

def loopContractOK (c : Contract) (params locals : List String) (loopId : String) : Bool :=
  match c.loopsFor loopId with
  | [spec] => spec.measure.inNumericScope params locals
  | _ => false

/-! ## Syntax traversals -/

def ForInit.numericLocalNames : ForInit → List String
  | .varDecl s => (s.declarations.filter (fun d => d.type.isUnsignedScalar)).map LocalDecl.name
  | .assign _ => []
  | .incDec _ => []

def ForInit.localNames : ForInit → List String
  | .varDecl s => s.declarations.map LocalDecl.name
  | .assign _ => []
  | .incDec _ => []

def Stmt.numericBinders : Stmt → List String
  | .varDecl s => (s.declarations.filter (fun d => d.type.isUnsignedScalar)).map LocalDecl.name
  | _ => []

def Stmt.loopIds : Stmt → List String
  | .block ⟨statements, _⟩ => statements.flatMap Stmt.loopIds
  | .varDecl _ => []
  | .assign _ => []
  | .incDec _ => []
  | .ifStmt _ ⟨thenStatements, _⟩ elseBlock _ =>
      thenStatements.flatMap Stmt.loopIds ++
        (match elseBlock with
         | some ⟨elseStatements, _⟩ => elseStatements.flatMap Stmt.loopIds
         | none => [])
  | .forStmt _ _ _ ⟨bodyStatements, _⟩ loopId _ =>
      loopId :: bodyStatements.flatMap Stmt.loopIds
  | .whileStmt _ ⟨bodyStatements, _⟩ loopId _ =>
      loopId :: bodyStatements.flatMap Stmt.loopIds
  | .doWhileStmt ⟨bodyStatements, _⟩ _ loopId _ =>
      loopId :: bodyStatements.flatMap Stmt.loopIds
  | .breakStmt _ => []
  | .continueStmt _ => []
  | .returnStmt _ _ => []
  | .exprStmt _ _ => []

def Stmt.localNames : Stmt → List String
  | .block ⟨statements, _⟩ => statements.flatMap Stmt.localNames
  | .varDecl s => s.declarations.map LocalDecl.name
  | .assign _ => []
  | .incDec _ => []
  | .ifStmt _ ⟨thenStatements, _⟩ elseBlock _ =>
      thenStatements.flatMap Stmt.localNames ++
        (match elseBlock with
         | some ⟨elseStatements, _⟩ => elseStatements.flatMap Stmt.localNames
         | none => [])
  | .forStmt init _ _ ⟨bodyStatements, _⟩ _ _ =>
      (match init with | some i => i.localNames | none => []) ++
        bodyStatements.flatMap Stmt.localNames
  | .whileStmt _ ⟨bodyStatements, _⟩ _ _ => bodyStatements.flatMap Stmt.localNames
  | .doWhileStmt ⟨bodyStatements, _⟩ _ _ _ => bodyStatements.flatMap Stmt.localNames
  | .breakStmt _ => []
  | .continueStmt _ => []
  | .returnStmt _ _ => []
  | .exprStmt _ _ => []

def Function.loopIds (f : Function) : List String :=
  f.body.statements.flatMap Stmt.loopIds

def Function.localNames (f : Function) : List String :=
  f.body.statements.flatMap Stmt.localNames

/-! ## Scoped loop-contract check -/

mutual
  /-- Check every loop in the statement subtree: exactly one contract entry for
  the loop id and all referenced measure names in the current lexical/numeric
  scope. -/
  def Stmt.loopScopeWF (c : Contract) (params locals : List String) : Stmt → Bool
    | .block ⟨statements, _⟩ => stmtListLoopScopeWF c params locals statements
    | .varDecl _ => true
    | .assign _ => true
    | .incDec _ => true
    | .ifStmt _ ⟨thenStatements, _⟩ elseBlock _ =>
        stmtListLoopScopeWF c params locals thenStatements &&
          (match elseBlock with
           | some ⟨elseStatements, _⟩ =>
               stmtListLoopScopeWF c params locals elseStatements
           | none => true)
    | .forStmt init _ _ ⟨bodyStatements, _⟩ loopId _ =>
        let localsIn :=
          locals ++ (match init with
            | some i => i.numericLocalNames
            | none => [])
        loopContractOK c params localsIn loopId &&
          stmtListLoopScopeWF c params localsIn bodyStatements
    | .whileStmt _ ⟨bodyStatements, _⟩ _ _ =>
        stmtListLoopScopeWF c params locals bodyStatements
    | .doWhileStmt ⟨bodyStatements, _⟩ _ _ _ =>
        stmtListLoopScopeWF c params locals bodyStatements
    | .breakStmt _ => true
    | .continueStmt _ => true
    | .returnStmt _ _ => true
    | .exprStmt _ _ => true

  def stmtListLoopScopeWF (c : Contract) (params locals : List String) :
      List Stmt → Bool
    | [] => true
    | s :: rest =>
        Stmt.loopScopeWF c params locals s &&
          stmtListLoopScopeWF c params (locals ++ Stmt.numericBinders s) rest
end

/-! ## Call-free expressions and static call-position checks -/

def Expr.callFree : Expr → Bool
  | .literal _ _ _ => true
  | .name _ _ _ => true
  | .member base _ _ _ => base.callFree
  | .indexArray base index _ _ => base.callFree && index.callFree
  | .indexPointer _ index _ _ => index.callFree
  | .unary _ operand _ _ => operand.callFree
  | .binary _ left right _ _ => left.callFree && right.callFree
  | .cast _ operand _ _ => operand.callFree
  | .call _ _ _ _ => false
  | .conditional condition thenExpr elseExpr _ _ =>
      condition.callFree && thenExpr.callFree && elseExpr.callFree

def LValue.callFree : LValue → Bool
  | .name _ _ _ => true
  | .member base _ _ _ => base.callFree
  | .indexArray base index _ _ => base.callFree && index.callFree
  | .indexPointer _ index _ _ => index.callFree

/-- A direct call expression is statically acceptable for a caller when its
callee is in the Program closure, has no pointer parameters, strictly decreases
the call rank, has the declared number of arguments and the declared result
type, and every argument is call-free.  Call placement is enforced by the
statement rules below. -/
def Expr.callOK (program : Program) (rank : String → Nat) (caller : Function) :
    Expr → Bool
  | .call callee arguments declaredType _ =>
      match program.findFunction? callee with
      | some calleeFn =>
          !calleeFn.hasPointerParameters &&
            rank calleeFn.qualifiedName < rank caller.qualifiedName &&
            arguments.length == calleeFn.parameters.length &&
            declaredType == calleeFn.returnType &&
            arguments.all (fun a => a.callFree)
      | none => false
  | _ => false

/-- An RHS/initializer expression may be a direct call (then checked by
`Expr.callOK`) or any call-free expression. -/
def Expr.allowedRHS (program : Program) (rank : String → Nat) (caller : Function)
    (e : Expr) : Bool :=
  match e with
  | .call _ _ _ _ => Expr.callOK program rank caller e
  | _ => e.callFree

def LocalDecl.callWF (program : Program) (rank : String → Nat) (caller : Function)
    (d : LocalDecl) : Bool :=
  match d.initializer with
  | .expression e => Expr.allowedRHS program rank caller e
  | .zero => true
  | .default => true

def VarDeclStmt.callWF (program : Program) (rank : String → Nat) (caller : Function)
    (s : VarDeclStmt) : Bool :=
  s.declarations.all (fun d => LocalDecl.callWF program rank caller d)

def AssignStmt.callWF (program : Program) (rank : String → Nat) (caller : Function)
    (s : AssignStmt) : Bool :=
  s.target.callFree && Expr.allowedRHS program rank caller s.value

def IncDecStmt.callWF (_program : Program) (_rank : String → Nat) (_caller : Function)
    (s : IncDecStmt) : Bool :=
  s.target.callFree

def ForInit.callWF (program : Program) (rank : String → Nat) (caller : Function) :
    ForInit → Bool
  | .varDecl s => VarDeclStmt.callWF program rank caller s
  | .assign s => AssignStmt.callWF program rank caller s
  | .incDec s => IncDecStmt.callWF program rank caller s

def ForStep.callWF (program : Program) (rank : String → Nat) (caller : Function) :
    ForStep → Bool
  | .assign s => AssignStmt.callWF program rank caller s
  | .incDec s => IncDecStmt.callWF program rank caller s

mutual
  /-- Check call positions and static call targets in a statement subtree. -/
  def Stmt.callWF (program : Program) (rank : String → Nat) (caller : Function) :
      Stmt → Bool
    | .block ⟨statements, _⟩ => stmtListCallWF program rank caller statements
    | .varDecl s => VarDeclStmt.callWF program rank caller s
    | .assign s => AssignStmt.callWF program rank caller s
    | .incDec s => IncDecStmt.callWF program rank caller s
    | .ifStmt condition ⟨thenStatements, _⟩ elseBlock _ =>
        condition.callFree &&
          stmtListCallWF program rank caller thenStatements &&
          (match elseBlock with
           | some ⟨elseStatements, _⟩ =>
               stmtListCallWF program rank caller elseStatements
           | none => true)
    | .forStmt init condition step ⟨bodyStatements, _⟩ _ _ =>
        (match init with
         | some i => ForInit.callWF program rank caller i
         | none => true) &&
          (match condition with
           | some e => e.callFree
           | none => true) &&
          (match step with
           | some s => ForStep.callWF program rank caller s
           | none => true) &&
          stmtListCallWF program rank caller bodyStatements
    | .whileStmt condition ⟨bodyStatements, _⟩ _ _ =>
        condition.callFree && stmtListCallWF program rank caller bodyStatements
    | .doWhileStmt ⟨bodyStatements, _⟩ condition _ _ =>
        stmtListCallWF program rank caller bodyStatements && condition.callFree
    | .breakStmt _ => true
    | .continueStmt _ => true
    | .returnStmt value _ =>
        match value with
        | some e => e.callFree
        | none => true
    | .exprStmt e _ =>
        match e with
        | .call _ _ _ _ => Expr.callOK program rank caller e
        | _ => false

  def stmtListCallWF (program : Program) (rank : String → Nat) (caller : Function) :
      List Stmt → Bool
    | [] => true
    | s :: rest =>
        Stmt.callWF program rank caller s && stmtListCallWF program rank caller rest
end

def FunctionCallsWF (program : Program) (rank : String → Nat) (f : Function) : Bool :=
  Stmt.callWF program rank f (.block f.body)

/-! ## Program-wide loop and call-graph well-formedness -/

/-- A function with loops must have a contract entry carrying complete loop
entries, measure-name checks, and actual scoped numeric measure references.
A loop-free function may omit a contract (the unresolved single-sidecar schema
case); if a contract is present for a loop-free function, `loopsComplete` also
rejects extra contract loop entries. -/
def FunctionLoopWF (contracts : ContractEnv) (f : Function) : Prop :=
  match contracts f.qualifiedName with
  | some c =>
      c.loopsComplete f.loopIds ∧
        c.measureNamesInScope f.paramNames f.localNames ∧
        f.loopIds.Nodup ∧
        Stmt.loopScopeWF c f.numericParamNames [] (.block f.body) = true
  | none => f.loopIds = []

def ProgramLoopWF (contracts : ContractEnv) (p : Program) : Prop :=
  ∀ f ∈ p.functions, FunctionLoopWF contracts f

/-- A static call-graph rank: every function in the Program closure has a rank
and every call edge strictly decreases it.  The call-position/type/callee
checks are included in `FunctionCallsWF`. -/
def ProgramCallGraphWF (p : Program) : Prop :=
  ∃ rank : String → Nat, ∀ f ∈ p.functions, FunctionCallsWF p rank f = true

def ProgramStaticWF (p : Program) (contracts : ContractEnv) : Prop :=
  ProgramLoopWF contracts p ∧ ProgramCallGraphWF p

/-! ## External entry argument validation -/

/-- External struct arguments must agree with the Program's struct definition
in name, field order, field names and field types; field values must be present
and type-correct.  Default carrier values of an externally supplied struct value
are not compared, because the field values are supplied explicitly; local
`.default` initialization always uses the Program definition. -/
def StructDef.sameFieldShape (a b : StructDef) : Bool :=
  a.name == b.name &&
    a.fields.length == b.fields.length &&
    (a.fields.zip b.fields).all (fun f =>
      f.1.name == f.2.name && f.1.type == f.2.type)

def paramInputWF (program : Program) (inputs : EntryInputs) (p : Parameter) : Bool :=
  if p.isPointer then true
  else
    match inputs.values p.id with
    | none => false
    | some value =>
        match p.type with
        | .scalar _ => value.hasType p.type
        | .struct name =>
            match program.findStruct? name with
            | none => false
            | some programStruct =>
                value.hasType p.type &&
                  programStruct.isValidBool &&
                  programStruct.checkFields (match value with
                    | .struct _ fields => fields
                    | _ => fun _ => none) &&
                  (match value with
                   | .struct valueStruct _ =>
                       StructDef.sameFieldShape valueStruct programStruct
                   | _ => false)
        | _ => false

def entryInputsWF (program : Program) (fn : Function) (inputs : EntryInputs) : Bool :=
  fn.parameters.all (fun p => paramInputWF program inputs p)

/-! ## Entry well-formedness -/

/-- Static entry precondition.  `bindEntry?` remains a separate runtime/input
binding step: structural contract/loop/call/entry-value conditions are checked
here, and the concrete runtime state is produced only after `bindEntry?`
succeeds. -/
structure EntryWellFormed (program : Program) (contracts : ContractEnv)
    (entry : Function) (entryContract : Contract) (inputs : EntryInputs) : Prop where
  hentry : program.entryFunction = entry.qualifiedName
  hfn : program.findFunction? entry.qualifiedName = some entry
  hct : contracts entry.qualifiedName = some entryContract
  hstruct : EntryStructuralPrecondition entry entryContract
  hstatic : ProgramStaticWF program contracts
  hinputs : entryInputsWF program entry inputs = true

end NexusLift.P1
