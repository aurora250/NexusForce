import NexusLift.P1.ExprExec
import NexusLift.P1.StaticWF

/-!
# NexusLift P1 relational execution semantics

This module defines the stage-1 P1 execution semantics as a finite big-step
relation:

* statements (`ExecStmt`) with block sequencing, local declarations, assignments,
  increment/decrement, if/else, for/while/do-while, break/continue/return and
  call expression statements;
* function calls (`ExecCall`) with the P1 restrictions: the callee must be in the
  program closure, must have no pointer parameters and must not already be on the
  active call stack; arguments are call-free by-value expressions, and the callee
  return is converted to its declared return type.  The active call stack makes
  recursive and mutually recursive call chains underivable for executed calls;
  a global static acyclicity check remains a front-end/gate obligation;
* entry execution (`ExecEntry`) binds an entry function and its contract to a
  `RuntimeState` and executes the function body.

The relation derives only finite `ok` and explicit `ub` results.  It does not
derive `diverge`, and a missing finite derivation is NEVER interpreted as a
proof of divergence.  Contract loop measures are connected in two ways: loop
entry rules require the measured loop contract to be defined in the runtime
state, and a separate `LoopMeasureObligation` over the semantic backedge
relation is used with the `Safety`/`Acc` well-foundedness theorem.  Termination
is thus an explicit contract obligation, not an assumption hidden in the
relational semantics.  Global loop completeness / measure scope for every AST
loop, and a static call-graph acyclicity check, are recorded as stage-1 gaps;
the per-loop/per-call obligations are checked when control reaches the loop/call.
-/

namespace NexusLift.P1

/-- Control result of a statement.  `return` carries the optional value (none
for a void return). -/
inductive Control : Type where
  | normal
  | break
  | continue
  | return (value : Option RValue)

/-- A runtime state together with a control result. -/
abbrev StateControl := RuntimeState × Control

/-- Finite outcome predicate: `ok` and explicit `ub` are finite; `diverge` is
not.  Used to keep the inductive semantics from deriving divergence through a
helper that happens to return an `Outcome`. -/
def Outcome.Finite {α : Type u} : Outcome α → Prop
  | .ok _ => True
  | .ub => True
  | .diverge => False

theorem Outcome.finite_ok {α : Type u} (v : α) : (Outcome.ok v : Outcome α).Finite :=
  trivial

theorem Outcome.finite_ub {α : Type u} : (Outcome.ub : Outcome α).Finite :=
  trivial

/-- Execution context: the program closure, contract map, current function and
current contract, plus the active call stack used to reject recursion. -/
structure ExecContext where
  program : Program
  contracts : ContractEnv
  function : Function
  contract : Contract
  activeFunctions : List String

def ExecContext.exprCtx (ctx : ExecContext) : ExprCtx :=
  { program := ctx.program, contract := ctx.contract }

/-- Context for a callee: the callee's function/contract and an extended active
call stack. -/
def callContext (ctx : ExecContext) (f : Function) (c : Contract) : ExecContext :=
  { program := ctx.program
    contracts := ctx.contracts
    function := f
    contract := c
    activeFunctions := f.qualifiedName :: ctx.activeFunctions }

/-- Context for entry execution. -/
def entryContext (program : Program) (contracts : ContractEnv)
    (entry : Function) (c : Contract) : ExecContext :=
  { program := program
    contracts := contracts
    function := entry
    contract := c
    activeFunctions := [entry.qualifiedName] }

def ForInit.toStmt : ForInit → Stmt
  | .varDecl s => .varDecl s
  | .assign s => .assign s
  | .incDec s => .incDec s

def ForStep.toStmt : ForStep → Stmt
  | .assign s => .assign s
  | .incDec s => .incDec s

/-- Evaluate a loop guard; a missing condition means "always true". -/
def evalLoopCondition? (ctx : ExprCtx) (state : RuntimeState) :
    Option Expr → Option (Outcome Bool)
  | none => some (.ok true)
  | some e => evalCondition? ctx state e

/-- Contract loop measure is defined for this runtime state and loop id. -/
def LoopMeasureDefined (ctx : ExecContext) (state : RuntimeState) (loopId : String) :
    Prop :=
  ∃ n, ctx.contract.loopMeasure? state loopId = some n

/-! ## Helpers for expressions, assignments and calls -/

/-- Finish a call body outcome: validate the return statement/fallthrough
against the callee return type.  `none` is a static mismatch (invalid return
shape or value conversion); missing-return on a non-void callee is explicit UB. -/
def finishCall? (returnType : P1Type) : Outcome StateControl →
    Option (Outcome (Option RValue))
  | .ok (_, .normal) =>
      if returnType = .void then some (.ok none) else some .ub
  | .ok (_, .break) => none
  | .ok (_, .continue) => none
  | .ok (_, .return none) =>
      if returnType = .void then some (.ok none) else none
  | .ok (_, .return (some v)) =>
      if returnType = .void then none
      else
        match RValue.coerceAssign? returnType v with
        | some v' => some (.ok (some v'))
        | none => none
  | .ub => some .ub
  | .diverge => some .diverge

/-- Evaluate call arguments in the caller state and bind them into a fresh
callee state.  P1 call arguments are call-free by-value expressions. -/
private def bindCallArguments (callerCtx : ExprCtx) (callerState : RuntimeState) :
    List Parameter → List Expr → RuntimeState → Option (Outcome RuntimeState)
  | [], [], calleeState => some (.ok calleeState)
  | p :: ps, arg :: args, calleeState =>
      match evalExpr? callerCtx callerState arg with
      | none => none
      | some .ub => some .ub
      | some .diverge => some .diverge
      | some (.ok value) =>
          match RValue.coerceAssign? p.type value with
          | some v =>
              let binding : LocalBinding :=
                { type := p.type, value := v, isConst := p.isConst, isParameter := true }
              bindCallArguments callerCtx callerState ps args
                (calleeState.addLocal? p.id p.name binding)
          | none => none
  | _, _, _ => none

/-- Prepare a callee state from the caller state and argument expressions.  The
callee must have no pointer parameters and an exact argument count. -/
def prepareCall? (callerCtx : ExprCtx) (callee : Function) (args : List Expr)
    (callerState : RuntimeState) : Option (Outcome RuntimeState) :=
  if callee.hasPointerParameters then none
  else if args.length = callee.parameters.length then
    bindCallArguments callerCtx callerState callee.parameters args RuntimeState.empty
  else none

/-- Lift a finite state outcome into a statement outcome. -/
def liftStateOutcome? : Option (Outcome RuntimeState) →
    Option (Outcome StateControl)
  | none => none
  | some .ub => some .ub
  | some .diverge => some .diverge
  | some (.ok s) => some (.ok (s, .normal))

/-- Map an assignment operator to its binary operation. -/
def AssignOp.toBinaryOp? : AssignOp → Option BinaryOp
  | .assign => none
  | .addAssign => some .add
  | .subAssign => some .sub
  | .mulAssign => some .mul
  | .divAssign => some .div
  | .modAssign => some .rem
  | .shlAssign => some .shiftLeft
  | .shrAssign => some .shiftRight
  | .andAssign => some .bitAnd
  | .orAssign => some .bitOr
  | .xorAssign => some .bitXor

/-- Evaluate one compound-assignment operation.  The result is the operation's
converted value before assignment back to the target; `writeLValue?` performs
the final target-type conversion.  Arithmetic/bitwise operations use the P1
common unsigned width; shifts use the promoted left type. -/
def compoundRValue? (op : AssignOp) (old rhs : RValue) : Option (Outcome RValue) :=
  match op.toBinaryOp? with
  | none => none
  | some bin =>
      match old.toScalar?, rhs.toScalar? with
      | some a, some b =>
          match bin with
          | .shiftLeft | .shiftRight =>
              match a with
              | .word w _ => mapScalarR (evalBinaryStrict bin w.toScalarType a b)
              | .bool _ => none
          | _ =>
              match a, b with
              | .word wa _, .word wb _ =>
                  mapScalarR (evalBinaryStrict bin (wa.join wb).toScalarType a b)
              | _, _ => none
      | _, _ => none

/-- Perform a simple or compound assignment with a known RHS value. -/
def assignWithValue? (ctx : ExprCtx) (state : RuntimeState) (target : LValue)
    (op : AssignOp) (rhs : RValue) : Option (Outcome RuntimeState) :=
  match op with
  | .assign => writeLValue? ctx state target rhs
  | _ =>
      match readLValue? ctx state target with
      | none => none
      | some .ub => some .ub
      | some .diverge => some .diverge
      | some (.ok old) =>
          match compoundRValue? op old rhs with
          | none => none
          | some .ub => some .ub
          | some .diverge => some .diverge
          | some (.ok newValue) => writeLValue? ctx state target newValue

/-- Execute an assignment whose RHS is call-free. -/
def assignPure? (ctx : ExprCtx) (state : RuntimeState) (target : LValue)
    (op : AssignOp) (valueExpr : Expr) : Option (Outcome RuntimeState) :=
  match evalExpr? ctx state valueExpr with
  | none => none
  | some .ub => some .ub
  | some .diverge => some .diverge
  | some (.ok rhs) => assignWithValue? ctx state target op rhs

/-- Finish a call RHS for an assignment. -/
def finishAssignCall? (ctx : ExprCtx) (state : RuntimeState) (target : LValue)
    (op : AssignOp) : Outcome (Option RValue) → Option (Outcome StateControl)
  | .ub => some .ub
  | .diverge => some .diverge
  | .ok none => none
  | .ok (some rhs) =>
      match assignWithValue? ctx state target op rhs with
      | none => none
      | some .ub => some .ub
      | some .diverge => some .diverge
      | some (.ok state1) => some (.ok (state1, .normal))

/-- Apply increment/decrement to a scalar old value.  Only wide unsigned targets
are modeled (the P1 signed-promotion rule rejects narrow increments). -/
def incDecValue? (op : IncDecOp) (old : RValue) : Option (Outcome RValue) :=
  match old.toScalar? with
  | none => none
  | some s =>
      match s with
      | .bool _ => none
      | .word w _ =>
          let one : ScalarValue := .word w (BitVec.ofNat w.bits 1)
          let bin : BinaryOp := if op = .increment then .add else .sub
          mapScalarR (evalBinaryStrict bin w.toScalarType s one)

/-- Execute a call-free increment/decrement statement. -/
def execIncDec? (ctx : ExprCtx) (state : RuntimeState) (target : LValue)
    (op : IncDecOp) : Option (Outcome RuntimeState) :=
  match readLValue? ctx state target with
  | none => none
  | some .ub => some .ub
  | some .diverge => some .diverge
  | some (.ok old) =>
      match incDecValue? op old with
      | none => none
      | some .ub => some .ub
      | some .diverge => some .diverge
      | some (.ok newValue) => writeLValue? ctx state target newValue

/-- Add an already-evaluated RHS value to a local declaration. -/
def declareLocalValue? (state : RuntimeState) (d : LocalDecl) (v : RValue) :
    Option RuntimeState :=
  match d.initializer with
  | .expression _ =>
      match RValue.coerceAssign? d.type v with
      | some v' =>
          some (state.addLocal? d.id d.name
            { type := d.type, value := v', isConst := d.isConst, isParameter := false })
      | none => none
  | _ => none

/-- Finish a call used as a local initializer. -/
def finishDeclCall? (state : RuntimeState) (d : LocalDecl) :
    Outcome (Option RValue) → Option (Outcome RuntimeState)
  | .ub => some .ub
  | .diverge => some .diverge
  | .ok none => none
  | .ok (some v) =>
      match declareLocalValue? state d v with
      | some s => some (.ok s)
      | none => none

/-- Finish a standalone call expression statement: both void and value-returning
calls are evaluated and their result discarded. -/
def finishExprStmtCall? (state : RuntimeState) :
    Outcome (Option RValue) → Option (Outcome StateControl)
  | .ok _ => some (.ok (state, .normal))
  | .ub => some .ub
  | .diverge => some .diverge

-- ---------------------------------------------------------------------------
-- Mutual finite relational semantics
-- ---------------------------------------------------------------------------

mutual
  /-- Statement execution relation.  Only finite `ok`/`ub` derivations are
  possible; the relation has no rule whose conclusion is `diverge`. -/
  inductive ExecStmt :
      ExecContext → RuntimeState → Stmt → Outcome StateControl → Prop where
    | block {s b o} (h : ExecSeq ctx s b.statements o) :
        ExecStmt ctx s (.block b) o
    | varDecl {s d o} (h : ExecDecls ctx s d.declarations o) :
        ExecStmt ctx s (.varDecl d) o
    | assignPure {s target op value stmtSpan out}
        (h : liftStateOutcome? (assignPure? ctx.exprCtx s target op value) = some out)
        (hfin : out.Finite) :
        ExecStmt ctx s (.assign ⟨target, op, value, stmtSpan⟩) out
    | assignCall {s target op callee args callTy callSpan stmtSpan callOutcome out}
        (hcall : ExecCall ctx callee args s callOutcome)
        (hfinish : finishAssignCall? ctx.exprCtx s target op callOutcome = some out)
        (hfin : out.Finite) :
        ExecStmt ctx s (.assign ⟨target, op, .call callee args callTy callSpan, stmtSpan⟩) out
    | incDec {s target op stmtSpan out}
        (h : liftStateOutcome? (execIncDec? ctx.exprCtx s target op) = some out)
        (hfin : out.Finite) :
        ExecStmt ctx s (.incDec ⟨target, op, stmtSpan⟩) out
    | ifTrue {s condition thenBlock elseBlock span o}
        (hcond : evalCondition? ctx.exprCtx s condition = some (.ok true))
        (hthen : ExecSeq ctx s thenBlock.statements o) :
        ExecStmt ctx s (.ifStmt condition thenBlock elseBlock span) o
    | ifFalseSome {s condition thenBlock elseBlock span o}
        (hcond : evalCondition? ctx.exprCtx s condition = some (.ok false))
        (helse : ExecSeq ctx s elseBlock.statements o) :
        ExecStmt ctx s (.ifStmt condition thenBlock (some elseBlock) span) o
    | ifFalseNone {s condition thenBlock span}
        (hcond : evalCondition? ctx.exprCtx s condition = some (.ok false)) :
        ExecStmt ctx s (.ifStmt condition thenBlock none span) (.ok (s, .normal))
    | ifUB {s condition thenBlock elseBlock span}
        (hcond : evalCondition? ctx.exprCtx s condition = some .ub) :
        ExecStmt ctx s (.ifStmt condition thenBlock elseBlock span) .ub
    | forNone {s condition step body loopId span o}
        (hmeasure : LoopMeasureDefined ctx s loopId)
        (hloop : ExecLoop ctx condition body (step.map ForStep.toStmt) true s o) :
        ExecStmt ctx s (.forStmt none condition step body loopId span) o
    | forSome {s init condition step body loopId span s1 o}
        (hinit : ExecStmt ctx s init.toStmt (.ok (s1, .normal)))
        (hmeasure : LoopMeasureDefined ctx s1 loopId)
        (hloop : ExecLoop ctx condition body (step.map ForStep.toStmt) true s1 o) :
        ExecStmt ctx s (.forStmt (some init) condition step body loopId span) o
    | forSomeUB {s init condition step body loopId span}
        (hinit : ExecStmt ctx s init.toStmt .ub) :
        ExecStmt ctx s (.forStmt (some init) condition step body loopId span) .ub
    | while {s condition body loopId span o}
        (hmeasure : LoopMeasureDefined ctx s loopId)
        (hloop : ExecLoop ctx (some condition) body none true s o) :
        ExecStmt ctx s (.whileStmt condition body loopId span) o
    | doWhile {s body condition loopId span o}
        (hmeasure : LoopMeasureDefined ctx s loopId)
        (hloop : ExecLoop ctx (some condition) body none false s o) :
        ExecStmt ctx s (.doWhileStmt body condition loopId span) o
    | breakStmt {s span} :
        ExecStmt ctx s (.breakStmt span) (.ok (s, .break))
    | continueStmt {s span} :
        ExecStmt ctx s (.continueStmt span) (.ok (s, .continue))
    | returnVoid {s span}
        (hret : ctx.function.returnType = .void) :
        ExecStmt ctx s (.returnStmt none span) (.ok (s, .return none))
    | returnValueOk {s e span v v'}
        (heval : evalExpr? ctx.exprCtx s e = some (.ok v))
        (hret : RValue.coerceAssign? ctx.function.returnType v = some v') :
        ExecStmt ctx s (.returnStmt (some e) span) (.ok (s, .return (some v')))
    | returnValueUB {s e span}
        (heval : evalExpr? ctx.exprCtx s e = some .ub) :
        ExecStmt ctx s (.returnStmt (some e) span) .ub
    | exprStmtCall {s callee args callTy callSpan stmtSpan callOutcome out}
        (hcall : ExecCall ctx callee args s callOutcome)
        (hfinish : finishExprStmtCall? s callOutcome = some out)
        (hfin : out.Finite) :
        ExecStmt ctx s (.exprStmt (.call callee args callTy callSpan) stmtSpan) out

  /-- Sequential statement-list execution, with control propagation. -/
  inductive ExecSeq :
      ExecContext → RuntimeState → List Stmt → Outcome StateControl → Prop where
    | nil {s} : ExecSeq ctx s [] (.ok (s, .normal))
    | consNormal {s stmt rest s1 o}
        (hstmt : ExecStmt ctx s stmt (.ok (s1, .normal)))
        (hrest : ExecSeq ctx s1 rest o) :
        ExecSeq ctx s (stmt :: rest) o
    | consBreak {s stmt rest s1}
        (hstmt : ExecStmt ctx s stmt (.ok (s1, .break))) :
        ExecSeq ctx s (stmt :: rest) (.ok (s1, .break))
    | consContinue {s stmt rest s1}
        (hstmt : ExecStmt ctx s stmt (.ok (s1, .continue))) :
        ExecSeq ctx s (stmt :: rest) (.ok (s1, .continue))
    | consReturn {s stmt rest s1 v}
        (hstmt : ExecStmt ctx s stmt (.ok (s1, .return v))) :
        ExecSeq ctx s (stmt :: rest) (.ok (s1, .return v))
    | consUB {s stmt rest}
        (hstmt : ExecStmt ctx s stmt .ub) :
        ExecSeq ctx s (stmt :: rest) .ub

  /-- Execute an optional for-step statement. -/
  inductive ExecOptionalStep :
      ExecContext → Option Stmt → RuntimeState → Outcome StateControl → Prop where
    | none {s} : ExecOptionalStep ctx none s (.ok (s, .normal))
    | some {s stmt o} (h : ExecStmt ctx s stmt o) :
        ExecOptionalStep ctx (some stmt) s o

  /-- Execute one local declaration, including a top-level call initializer. -/
  inductive ExecDecl :
      ExecContext → RuntimeState → LocalDecl → Outcome RuntimeState → Prop where
    | pure {s d out}
        (h : declareLocalPure? ctx.exprCtx s d = some out)
        (hfin : out.Finite) :
        ExecDecl ctx s d out
    | call {s d callee args callTy callSpan callOutcome out}
        (hinit : d.initializer = .expression (.call callee args callTy callSpan))
        (hcall : ExecCall ctx callee args s callOutcome)
        (hfinish : finishDeclCall? s d callOutcome = some out)
        (hfin : out.Finite) :
        ExecDecl ctx s d out

  /-- Execute a list of local declarations in order. -/
  inductive ExecDecls :
      ExecContext → RuntimeState → List LocalDecl → Outcome StateControl → Prop where
    | nil {s} : ExecDecls ctx s [] (.ok (s, .normal))
    | cons {s d rest s1 o}
        (hd : ExecDecl ctx s d (.ok s1))
        (hrest : ExecDecls ctx s1 rest o) :
        ExecDecls ctx s (d :: rest) o
    | consUB {s d rest}
        (hd : ExecDecl ctx s d .ub) :
        ExecDecls ctx s (d :: rest) .ub

  /-- Loop iteration semantics.  `preTest = true` is a for/while loop; `false`
  is a do-while loop.  A for/while loop has an optional condition and an
  optional step; a do-while has no step and a mandatory condition in the caller.
  The relation is finite: an infinite iteration sequence has no derivation. -/
  inductive ExecLoop :
      ExecContext → Option Expr → Block → Option Stmt → Bool → RuntimeState →
        Outcome StateControl → Prop where
    | preExit {s}
        (hcond : evalLoopCondition? ctx.exprCtx s condition = some (.ok false)) :
        ExecLoop ctx condition body step true s (.ok (s, .normal))
    | preCondUB {s}
        (hcond : evalLoopCondition? ctx.exprCtx s condition = some .ub) :
        ExecLoop ctx condition body step true s .ub
    | preBodyNormalStep {s s1 s2 o}
        (hcond : evalLoopCondition? ctx.exprCtx s condition = some (.ok true))
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .normal)))
        (hstep : ExecOptionalStep ctx step s1 (.ok (s2, .normal)))
        (hnext : ExecLoop ctx condition body step true s2 o) :
        ExecLoop ctx condition body step true s o
    | preBodyContinueStep {s s1 s2 o}
        (hcond : evalLoopCondition? ctx.exprCtx s condition = some (.ok true))
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .continue)))
        (hstep : ExecOptionalStep ctx step s1 (.ok (s2, .normal)))
        (hnext : ExecLoop ctx condition body step true s2 o) :
        ExecLoop ctx condition body step true s o
    | preBodyNormalStepUB {s s1}
        (hcond : evalLoopCondition? ctx.exprCtx s condition = some (.ok true))
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .normal)))
        (hstep : ExecOptionalStep ctx step s1 .ub) :
        ExecLoop ctx condition body step true s .ub
    | preBodyContinueStepUB {s s1}
        (hcond : evalLoopCondition? ctx.exprCtx s condition = some (.ok true))
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .continue)))
        (hstep : ExecOptionalStep ctx step s1 .ub) :
        ExecLoop ctx condition body step true s .ub
    | preBodyBreak {s s1}
        (hcond : evalLoopCondition? ctx.exprCtx s condition = some (.ok true))
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .break))) :
        ExecLoop ctx condition body step true s (.ok (s1, .normal))
    | preBodyReturn {s s1 v}
        (hcond : evalLoopCondition? ctx.exprCtx s condition = some (.ok true))
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .return v))) :
        ExecLoop ctx condition body step true s (.ok (s1, .return v))
    | preBodyUB {s}
        (hcond : evalLoopCondition? ctx.exprCtx s condition = some (.ok true))
        (hbody : ExecSeq ctx s body.statements .ub) :
        ExecLoop ctx condition body step true s .ub
    | postBodyNormalCondFalse {s s1}
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .normal)))
        (hcond : evalLoopCondition? ctx.exprCtx s1 condition = some (.ok false)) :
        ExecLoop ctx condition body none false s (.ok (s1, .normal))
    | postBodyContinueCondFalse {s s1}
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .continue)))
        (hcond : evalLoopCondition? ctx.exprCtx s1 condition = some (.ok false)) :
        ExecLoop ctx condition body none false s (.ok (s1, .normal))
    | postBodyNormalCondTrue {s s1 o}
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .normal)))
        (hcond : evalLoopCondition? ctx.exprCtx s1 condition = some (.ok true))
        (hnext : ExecLoop ctx condition body none false s1 o) :
        ExecLoop ctx condition body none false s o
    | postBodyContinueCondTrue {s s1 o}
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .continue)))
        (hcond : evalLoopCondition? ctx.exprCtx s1 condition = some (.ok true))
        (hnext : ExecLoop ctx condition body none false s1 o) :
        ExecLoop ctx condition body none false s o
    | postBodyNormalCondUB {s s1}
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .normal)))
        (hcond : evalLoopCondition? ctx.exprCtx s1 condition = some .ub) :
        ExecLoop ctx condition body none false s .ub
    | postBodyContinueCondUB {s s1}
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .continue)))
        (hcond : evalLoopCondition? ctx.exprCtx s1 condition = some .ub) :
        ExecLoop ctx condition body none false s .ub
    | postBodyBreak {s s1}
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .break))) :
        ExecLoop ctx condition body none false s (.ok (s1, .normal))
    | postBodyReturn {s s1 v}
        (hbody : ExecSeq ctx s body.statements (.ok (s1, .return v))) :
        ExecLoop ctx condition body none false s (.ok (s1, .return v))
    | postBodyUB {s}
        (hbody : ExecSeq ctx s body.statements .ub) :
        ExecLoop ctx condition body none false s .ub

  /-- Function call relation.  The callee body runs in a context with the
  callee contract and an extended active call stack.  A callee with pointer
  parameters, an unknown callee or a callee already on the active stack has no
  derivation (static call-policy failure). -/
  inductive ExecCall :
      ExecContext → String → List Expr → RuntimeState → Outcome (Option RValue) → Prop where
    | argUB {s f c}
        (hfn : ctx.program.findFunction? callee = some f)
        (hct : ctx.contracts f.qualifiedName = some c)
        (hnoPtr : f.hasPointerParameters = false)
        (hnotActive : f.qualifiedName ∉ ctx.activeFunctions)
        (hprep : prepareCall? ctx.exprCtx f args s = some .ub) :
        ExecCall ctx callee args s .ub
    | run {s f c s0 bodyOutcome out}
        (hfn : ctx.program.findFunction? callee = some f)
        (hct : ctx.contracts f.qualifiedName = some c)
        (hnoPtr : f.hasPointerParameters = false)
        (hnotActive : f.qualifiedName ∉ ctx.activeFunctions)
        (hprep : prepareCall? ctx.exprCtx f args s = some (.ok s0))
        (hbody : ExecStmt (callContext ctx f c) s0 (.block f.body) bodyOutcome)
        (hfinish : finishCall? f.returnType bodyOutcome = some out)
        (hfin : out.Finite) :
        ExecCall ctx callee args s out
end

/-! ## Entry execution -/

/-- Entry execution relation.  The entry function must satisfy the static
`EntryWellFormed` precondition (entry identity/contract, region and alias
structure, Program-wide loop and call-graph/entry-argument checks), then bind
its runtime arguments through `bindEntry?` (which validates pointer-region
length/null/access and by-value argument availability), and then execute its
body.  A missing return on a non-void entry is explicit UB via `finishCall?`.
The static call-graph rank check here coexists with the runtime active-call-stack
check used by `ExecCall`. -/
inductive ExecEntry (program : Program) (contracts : ContractEnv)
    (entry : Function) (entryContract : Contract) (inputs : EntryInputs) :
    Outcome (Option RValue) → Prop where
  | run {state bodyOutcome out}
      (hWF : EntryWellFormed program contracts entry entryContract inputs)
      (hbind : bindEntry? entryContract entry inputs = some state)
      (hbody : ExecStmt (entryContext program contracts entry entryContract) state
        (.block entry.body) bodyOutcome)
      (hfinish : finishCall? entry.returnType bodyOutcome = some out)
      (hfin : out.Finite) :
      ExecEntry program contracts entry entryContract inputs out

/-! ## Loop backedges and contract measure obligations -/

/-- One effective loop backedge: a loop guard/body iteration that continues to
the next loop head.  For a for/while loop `preTest = true`; the body's `normal`
and `continue` outcomes both execute the optional for-step.  For a do-while loop
`preTest = false`; its step is none and the guard is evaluated after the body.
This is the semantic relation to which the contract loop measure obligation is
attached. -/
inductive LoopBackedge (ctx : ExecContext) (condition : Option Expr)
    (body : Block) :
    Option Stmt → Bool → RuntimeState → RuntimeState → Prop where
  | preNormal {s s1 s2}
      (hcond : evalLoopCondition? ctx.exprCtx s condition = some (.ok true))
      (hbody : ExecSeq ctx s body.statements (.ok (s1, .normal)))
      (hstep : ExecOptionalStep ctx step s1 (.ok (s2, .normal))) :
      LoopBackedge ctx condition body step true s s2
  | preContinue {s s1 s2}
      (hcond : evalLoopCondition? ctx.exprCtx s condition = some (.ok true))
      (hbody : ExecSeq ctx s body.statements (.ok (s1, .continue)))
      (hstep : ExecOptionalStep ctx step s1 (.ok (s2, .normal))) :
      LoopBackedge ctx condition body step true s s2
  | postNormal {s s1}
      (hbody : ExecSeq ctx s body.statements (.ok (s1, .normal)))
      (hcond : evalLoopCondition? ctx.exprCtx s1 condition = some (.ok true)) :
      LoopBackedge ctx condition body none false s s1
  | postContinue {s s1}
      (hbody : ExecSeq ctx s body.statements (.ok (s1, .continue)))
      (hcond : evalLoopCondition? ctx.exprCtx s1 condition = some (.ok true)) :
      LoopBackedge ctx condition body none false s s1

/-- Contract loop-measure obligation on the semantic backedge relation: the
measure is defined at both endpoints and strictly decreases on every backedge.
The measure is evaluated from the contract loop entry and the runtime state.
This is an explicit obligation; it is not assumed by the relational semantics. -/
def LoopMeasureObligation (ctx : ExecContext) (loopId : String)
    (condition : Option Expr) (body : Block) (step : Option Stmt)
    (preTest : Bool) : Prop :=
  ∀ s s', LoopBackedge ctx condition body step preTest s s' →
    ∃ m n, ctx.contract.loopMeasure? s loopId = some m ∧
      ctx.contract.loopMeasure? s' loopId = some n ∧ n < m

/-- A measure-decreasing loop backedge obligation restricted to a state
invariant.  The invariant is an explicit precondition, not an assumption hidden
in the measure; callers must prove that reachable loop states satisfy it. -/
def LoopMeasureObligationOn (ctx : ExecContext) (loopId : String)
    (invariant : RuntimeState → Prop) (condition : Option Expr) (body : Block)
    (step : Option Stmt) (preTest : Bool) : Prop :=
  ∀ s s', invariant s → LoopBackedge ctx condition body step preTest s s' →
    ∃ m n, ctx.contract.loopMeasure? s loopId = some m ∧
      ctx.contract.loopMeasure? s' loopId = some n ∧ n < m

/-- The reverse of the backedge relation, restricted to states satisfying the
invariant, is well-founded when the invariant-restricted measure obligation
holds.  Invariant preservation is a separate obligation for reachability of the
loop's finite semantics. -/
theorem loopBackedge_wellFoundedOnInvariant (ctx : ExecContext) (loopId : String)
    (invariant : RuntimeState → Prop) (condition : Option Expr) (body : Block)
    (step : Option Stmt) (preTest : Bool)
    (h : LoopMeasureObligationOn ctx loopId invariant condition body step preTest) :
    WellFounded (fun a b => invariant b ∧
      LoopBackedge ctx condition body step preTest b a) := by
  apply wellFounded_reverse_of_measure_decreases
    (fun s => (ctx.contract.loopMeasure? s loopId).getD 0)
    (fun s s' => invariant s ∧ LoopBackedge ctx condition body step preTest s s')
  intro s s' hstep
  obtain ⟨m, n, hm, hn, hlt⟩ := h s s' hstep.1 hstep.2
  simpa [hm, hn] using hlt

/-- A measure-decreasing loop backedge obligation makes the reversed backedge
relation well-founded.  This uses the existing `Safety` theorem based on `Acc`;
no fuel or bounded unrolling is introduced. -/
theorem loopBackedge_wellFounded (ctx : ExecContext) (loopId : String)
    (condition : Option Expr) (body : Block) (step : Option Stmt)
    (preTest : Bool)
    (h : LoopMeasureObligation ctx loopId condition body step preTest) :
    WellFounded (fun a b => LoopBackedge ctx condition body step preTest b a) := by
  apply wellFounded_reverse_of_measure_decreases
    (fun s => (ctx.contract.loopMeasure? s loopId).getD 0)
    (LoopBackedge ctx condition body step preTest)
  intro s s' hstep
  obtain ⟨m, n, hm, hn, hlt⟩ := h s s' hstep
  simp [hm, hn]
  exact hlt

/-- A loop-termination interface built from the semantic backedge relation and
the contract measure.  The measure defaults to 0 when the contract measure is
missing; the accompanying obligation requires definedness/positivity and
strict decrease, so a missing measure cannot silently certify termination. -/
def contractLoopTermination (ctx : ExecContext) (loopId : String)
    (guard : RuntimeState → Prop)
    (backedge : RuntimeState → RuntimeState → Prop) : LoopTermination RuntimeState :=
  { condition := guard
    backedge := backedge
    measure := fun s => (ctx.contract.loopMeasure? s loopId).getD 0 }

/-- A contract-loop termination obligation suitable for the pre-test
`LoopTermination.Valid` interface: the guard implies a positive defined measure,
and every guarded backedge has defined measures at both endpoints and strictly
decreases. -/
structure ContractLoopTerminationObligation (ctx : ExecContext) (loopId : String)
    (guard : RuntimeState → Prop) (backedge : RuntimeState → RuntimeState → Prop) :
    Prop where
  positive : ∀ s, guard s → 0 < (ctx.contract.loopMeasure? s loopId).getD 0
  decrease : ∀ s s', guard s → backedge s s' →
    (ctx.contract.loopMeasure? s' loopId).isSome ∧
      (ctx.contract.loopMeasure? s' loopId).getD 0 <
        (ctx.contract.loopMeasure? s loopId).getD 0

/-- The contract termination obligation implies `LoopTermination.Valid` for the
pre-test loop interface. -/
theorem contractLoopTermination_valid (ctx : ExecContext) (loopId : String)
    (guard : RuntimeState → Prop) (backedge : RuntimeState → RuntimeState → Prop)
    (h : ContractLoopTerminationObligation ctx loopId guard backedge) :
    (contractLoopTermination ctx loopId guard backedge).Valid := by
  refine ⟨?_, ?_⟩
  · intro s hs
    exact h.positive s hs
  · intro s s' hs
    exact (h.decrease s s' hs.1 hs.2).2


end NexusLift.P1
