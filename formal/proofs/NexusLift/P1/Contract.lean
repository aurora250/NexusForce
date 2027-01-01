import NexusLift.P1.Types

/-!
# NexusLift P1 contract foundation

This module represents the human-authored P1 sidecar contract in Lean:

* pointer-parameter regions with element type, access, length, null policy and
  natural alignment;
* unordered alias pairs with the `disjoint` / `may_alias` relations;
* loop measures in the restricted `literal` / `parameter` / `local` / `add` /
  `sub` language, interpreted with truncated natural-number subtraction;
* structural predicates for region completeness, alias completeness and the
  read-only/may-alias rule, and loop entry matching.

The contract is a specification: this module only defines its representation
and structural obligations.  It does not prove that the C++ pointer arguments
actually implement the contract, and it does not yet bind the contract to
canonical AST metadata, source hashes or parameter types; that binding is a
later stage.  In particular, `structuralValid` checks names and shapes, while
the parameter-kind and `uint64` length-parameter rules are left to the future
AST/contract binding layer.
-/

namespace NexusLift.P1

/-- Access declaration of one pointer-parameter region. -/
inductive AccessMode : Type where
  | read
  | write
  | readWrite
  deriving Repr, DecidableEq

def AccessMode.canRead : AccessMode → Bool
  | .read => true
  | .write => false
  | .readWrite => true

def AccessMode.canWrite : AccessMode → Bool
  | .read => false
  | .write => true
  | .readWrite => true

def AccessMode.isReadOnly : AccessMode → Prop
  | .read => True
  | .write => False
  | .readWrite => False

@[simp] theorem AccessMode.canRead_read : AccessMode.read.canRead = true := rfl
@[simp] theorem AccessMode.canWrite_read : AccessMode.read.canWrite = false := rfl
@[simp] theorem AccessMode.canRead_write : AccessMode.write.canRead = false := rfl
@[simp] theorem AccessMode.canWrite_write : AccessMode.write.canWrite = true := rfl
@[simp] theorem AccessMode.canRead_readWrite : AccessMode.readWrite.canRead = true := rfl
@[simp] theorem AccessMode.canWrite_readWrite : AccessMode.readWrite.canWrite = true := rfl

/-- Region length: one `uint64` parameter or a non-negative constant. -/
inductive LengthSpec : Type where
  | parameter (name : String)
  | constant (value : Nat)
  deriving Repr, DecidableEq

/-- Evaluate a contract length specification under a parameter environment.
Missing parameters yield `none`; the `uint64` type rule is a separate binding
obligation. -/
def LengthSpec.eval? (params : String → Option Nat) : LengthSpec → Option Nat
  | .parameter name => params name
  | .constant value => some value

@[simp] theorem LengthSpec.eval?_constant (params : String → Option Nat) (value : Nat) :
    (LengthSpec.constant value).eval? params = some value := rfl

/-- Alignment is fixed to natural alignment in P1 v1.0. -/
inductive Alignment : Type where
  | natural
  deriving Repr, DecidableEq

/-- One region entry for one pointer parameter. -/
structure RegionSpec where
  pointerParameter : String
  elementType : WordWidth
  access : AccessMode
  length : LengthSpec
  nullWhenLengthZero : Bool
  alignment : Alignment
  deriving Repr, DecidableEq

/-- Alias relation between two distinct pointer parameters. -/
inductive AliasRelation : Type where
  | disjoint
  | mayAlias
  deriving Repr, DecidableEq

/-- An unordered alias pair, stored as an ordered `left`/`right` pair. -/
structure AliasPair where
  left : String
  right : String
  relation : AliasRelation
  deriving Repr, DecidableEq

/-- The contract measure language.  No multiplication, calls, field access or
shifts are part of the P1 measure language. -/
inductive Measure : Type where
  | literal (value : Nat)
  | parameter (name : String)
  | local (name : String)
  | add (left right : Measure)
  | sub (left right : Measure)
  deriving Repr, DecidableEq

/-- Environment used to evaluate a measure: parameters and locals of the
current loop state.  Missing names produce `none`; scope/type legality is a
contract obligation. -/
structure MeasureEnv where
  parameters : String → Option Nat
  locals : String → Option Nat

/-- Evaluate a measure as a natural number.  `sub` is truncated natural
subtraction, matching the P1 profile. -/
def Measure.eval? (env : MeasureEnv) : Measure → Option Nat
  | .literal value => some value
  | .parameter name => env.parameters name
  | .local name => env.locals name
  | .add left right => do
      let l ← left.eval? env
      let r ← right.eval? env
      pure (l + r)
  | .sub left right => do
      let l ← left.eval? env
      let r ← right.eval? env
      pure (l - r)

/-- Parameter names referenced by a measure, in syntax order. -/
def Measure.parameterNames : Measure → List String
  | .literal _ => []
  | .parameter name => [name]
  | .local _ => []
  | .add left right => left.parameterNames ++ right.parameterNames
  | .sub left right => left.parameterNames ++ right.parameterNames

/-- Local names referenced by a measure, in syntax order. -/
def Measure.localNames : Measure → List String
  | .literal _ => []
  | .parameter _ => []
  | .local name => [name]
  | .add left right => left.localNames ++ right.localNames
  | .sub left right => left.localNames ++ right.localNames

/-- Every referenced measure name is in the supplied scope. -/
def Measure.InScope (parameters locals : List String) (m : Measure) : Prop :=
  (∀ name ∈ m.parameterNames, name ∈ parameters) ∧
    (∀ name ∈ m.localNames, name ∈ locals)

/-- One loop contract entry: stable loop id, source span and measure. -/
structure LoopSpec where
  loopId : String
  sourceSpan : SourceSpan
  measure : Measure
  deriving Repr, DecidableEq

/-- The semantic core of a P1 function contract.  Source/profile hashes and
function qualification metadata remain sidecar metadata for the future binding
layer, not semantic region/alias/loop facts. -/
structure Contract where
  regions : List RegionSpec
  aliasing : List AliasPair
  loops : List LoopSpec
  deriving Repr, DecidableEq

namespace Contract

/-- Regions declared for a pointer parameter. -/
def regionsFor (c : Contract) (pointer : String) : List RegionSpec :=
  c.regions.filter (fun r => r.pointerParameter == pointer)

def findRegion? (c : Contract) (pointer : String) : Option RegionSpec :=
  c.regions.find? (fun r => r.pointerParameter == pointer)

/-- Exactly one region per pointer parameter and no regions for unknown
pointers. -/
def regionsComplete (c : Contract) (pointers : List String) : Prop :=
  (∀ p ∈ pointers, (c.regionsFor p).length = 1) ∧
    (∀ r ∈ c.regions, r.pointerParameter ∈ pointers)

/-- Alias entries matching the unordered pair `{p, q}`. -/
def aliasEntries (c : Contract) (p q : String) : List AliasPair :=
  c.aliasing.filter (fun a =>
    (a.left == p && a.right == q) || (a.left == q && a.right == p))

/-- Every unordered pair of distinct pointer parameters has exactly one alias
entry. -/
def aliasComplete (c : Contract) (pointers : List String) : Prop :=
  ∀ p ∈ pointers, ∀ q ∈ pointers, p ≠ q → (c.aliasEntries p q).length = 1

/-- Loop entries matching a loop id. -/
def loopsFor (c : Contract) (loopId : String) : List LoopSpec :=
  c.loops.filter (fun l => l.loopId == loopId)

/-- Every AST loop has exactly one contract loop entry and every contract loop
entry refers to an AST loop. -/
def loopsComplete (c : Contract) (loopIds : List String) : Prop :=
  (∀ id ∈ loopIds, (c.loopsFor id).length = 1) ∧
    (∀ l ∈ c.loops, l.loopId ∈ loopIds)

/-- The alias rules for one pair: it must be left/right-distinct, both regions
must exist, and `may_alias` is allowed only between two read-only regions. -/
def AliasPair.wellFormed (a : AliasPair) (c : Contract) : Prop :=
  a.left ≠ a.right ∧
    ∃ left right : RegionSpec,
      c.findRegion? a.left = some left ∧ c.findRegion? a.right = some right ∧
        (a.relation = .mayAlias → left.access.isReadOnly ∧ right.access.isReadOnly)

def aliasPairsWellFormed (c : Contract) : Prop :=
  ∀ a ∈ c.aliasing, AliasPair.wellFormed a c

/-- All measure references of all loop entries are in the parameter/local
scope. -/
def measureNamesInScope (c : Contract) (parameters locals : List String) : Prop :=
  ∀ l ∈ c.loops, l.measure.InScope parameters locals

/-- Structural contract validity foundation.  It combines region completeness,
alias completeness and the read-only/may-alias rule, loop entry matching and
measure scope.  It deliberately does not check pointer parameter element types,
`uint64` length parameter types, source spans/hashes or sidecar-to-AST binding;
those require the later canonical AST binding and are recorded as stage-1
gaps. -/
def structuralValid (c : Contract) (pointers loopIds parameters locals : List String) : Prop :=
  c.regionsComplete pointers ∧
    c.aliasComplete pointers ∧
    c.aliasPairsWellFormed ∧
    c.loopsComplete loopIds ∧
    c.measureNamesInScope parameters locals

end Contract

end NexusLift.P1
