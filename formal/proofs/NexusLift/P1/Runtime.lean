import NexusLift.P1.Semantics
import NexusLift.P1.Memory
import NexusLift.P1.Contract
import NexusLift.P1.Ast

/-!
# NexusLift P1 runtime values, locals and external regions

This module contains the executable runtime data structures used by the P1
execution semantics:

* dynamic `RValue` objects for scalars, fixed arrays and simple structs, with
  default-member initialization and P1 implicit unsigned assignment conversion;
* `RuntimeState`, separating the local-object store (keyed by AST declaration
  id) from the external memory map (one region per pointer parameter, keyed by
  parameter name);
* the runtime entry binding that checks by-value arguments, contract region
  element types/lengths/null policy and pointer constness.  Contract structural
  obligations (`regionsComplete`, alias completeness and read-only alias rules)
  are a separate entry precondition; a binding failure is a precondition/static
  mismatch, never a runtime UB outcome;
* runtime lookup of the contract loop measure by loop id.

Divergence is not defined here.  The executable loop termination interface and
the relational statement semantics live in `StmtExec.lean`.
-/

namespace NexusLift.P1

/-- Named function contracts for a Program closure. -/
abbrev ContractEnv := String → Option Contract

/-! ## Program and function queries -/

def Program.findFunction? (p : Program) (qualifiedName : String) : Option Function :=
  p.functions.find? (fun f => f.qualifiedName == qualifiedName)

def Program.findStruct? (p : Program) (name : String) : Option StructDef :=
  p.structs.find? (fun s => s.name == name)

def Program.findConstant? (p : Program) (qualifiedName : String) : Option ConstantDef :=
  p.constants.find? (fun c => c.qualifiedName == qualifiedName)

def Parameter.isPointer (p : Parameter) : Bool :=
  match p.type with
  | .pointer _ _ => true
  | _ => false

def Function.hasPointerParameters (f : Function) : Bool :=
  f.parameters.any Parameter.isPointer

def Function.pointerParams (f : Function) : List Parameter :=
  f.parameters.filter Parameter.isPointer

def Function.byValueParams (f : Function) : List Parameter :=
  f.parameters.filter (fun p => !p.isPointer)

def Function.pointerParamNames (f : Function) : List String :=
  (Function.pointerParams f).map Parameter.name

def Function.paramNames (f : Function) : List String :=
  f.parameters.map Parameter.name

/-! ## Scalar helpers -/

/-- Convert a typed scalar carrier into the dynamic scalar representation. -/
def ScalarType.toScalarValue : (t : ScalarType) → t.Carrier → ScalarValue
  | .bool, b => .bool b
  | .uint8, x => .word .w8 x
  | .uint16, x => .word .w16 x
  | .uint32, x => .word .w32 x
  | .uint64, x => .word .w64 x

def ScalarValue.toNat? : ScalarValue → Option Nat
  | .bool _ => none
  | .word _ x => some x.toNat

/-- P1 array/pointer indices are unsigned scalar values. -/
def ScalarValue.toIndex? : ScalarValue → Option Nat
  | .bool _ => none
  | .word _ x => some x.toNat

def ScalarValue.toBool? : ScalarValue → Option Bool
  | .bool b => some b
  | .word _ _ => none

/-- Convert a scalar value to a word of exactly `w`, rejecting a different
width.  This is the runtime type check before an element write; implicit
unsigned assignment conversion is performed separately by `RValue.coerceAssign?`. -/
def ScalarValue.toWordOf? (w : WordWidth) : ScalarValue → Option (Word w)
  | .word w' x => if w' = w then some (wordCast (src := w') w x) else none
  | .bool _ => none

/-! ## Runtime values -/

/-- A runtime value.  Struct values carry their definition and a field map; only
fields declared by the definition are ever constructed, but runtime checks still
test presence and type before use. -/
inductive RValue : Type where
  | void
  | scalar (value : ScalarValue)
  | array (type : ArrayType) (value : type.Carrier)
  | struct (definition : StructDef) (fields : String → Option RValue)

def RValue.type : RValue → P1Type
  | .void => .void
  | .scalar v => .scalar v.type
  | .array a _ => .array a
  | .struct s _ => .struct s.name

def RValue.toScalar? : RValue → Option ScalarValue
  | .scalar v => some v
  | _ => none

def RValue.toNat? : RValue → Option Nat
  | .scalar v => v.toNat?
  | _ => none

/-- Extract a word of the given width from a runtime scalar. -/
def RValue.asWordOf? (w : WordWidth) : RValue → Option (Word w)
  | .scalar v => v.toWordOf? w
  | _ => none

/-- A boolean field type check.  It mirrors `FieldType.Valid` without requiring
the contract/AST binding layer. -/
def FieldType.isValidBool : FieldType → Bool
  | .scalar _ => true
  | .array a => decide (0 < a.length)

def FieldType.accepts : FieldType → RValue → Bool
  | .scalar t, .scalar v => decide (v.type = t)
  | .array a, .array a' _ => decide (a = a') && decide (0 < a.length)
  | _, _ => false

def StructDef.isValidBool (s : StructDef) : Bool :=
  !s.fields.isEmpty && s.fields.all (fun f => f.type.isValidBool)

def StructDef.checkFields (s : StructDef) (fields : String → Option RValue) : Bool :=
  s.fields.all (fun f =>
    match fields f.name with
    | some v => f.type.accepts v
    | none => false)

/-- Runtime type check for a value against a P1 type. -/
def RValue.hasType : RValue → P1Type → Bool
  | .void, .void => true
  | .scalar v, .scalar t => decide (v.type = t)
  | .array a _, .array a' => decide (a = a') && decide (0 < a.length)
  | .struct s fields, .struct name =>
      decide (s.name = name) && s.isValidBool && s.checkFields fields
  | _, _ => false

/-- P1 implicit assignment conversion.  Unsigned-to-unsigned conversion and
truncation are accepted; bool/unsigned conversion is not implicit (the front end
must have inserted an explicit cast), and whole-array assignment is rejected. -/
def RValue.coerceAssign? (target : P1Type) (rv : RValue) : Option RValue :=
  match target, rv with
  | .scalar t, .scalar s =>
      match t, s with
      | .bool, .bool _ => some rv
      | .uint8, .word _ _ => some (.scalar (s.cast .uint8))
      | .uint16, .word _ _ => some (.scalar (s.cast .uint16))
      | .uint32, .word _ _ => some (.scalar (s.cast .uint32))
      | .uint64, .word _ _ => some (.scalar (s.cast .uint64))
      | _, _ => none
  | .struct name, .struct _ _ =>
      if rv.hasType (.struct name) then some rv else none
  | _, _ => none

/-- Convert a field default carrier to a runtime value. -/
def FieldType.toRValue : (t : FieldType) → t.Carrier → RValue
  | .scalar t, v => .scalar (t.toScalarValue v)
  | .array a, v => .array a v

/-- Build a struct value with its default member initializers. -/
def StructDef.toRValue (s : StructDef) : RValue :=
  .struct s (fun name =>
    match s.findField? name with
    | some f => some (f.type.toRValue f.default)
    | none => none)

/-- Default value for an array or struct type.  Scalar defaults are never used:
P1 scalar locals require an explicit initializer. -/
def P1Type.defaultRValue? (prog : Program) : P1Type → Option RValue
  | .array a => if 0 < a.length then some (.array a a.zero) else none
  | .struct name => (prog.findStruct? name).map StructDef.toRValue
  | _ => none

/-! ## Struct/array primitives used by expression execution -/

/-- Read one declared field.  The field must exist and its runtime value must
have the declared field type. -/
def RValue.getField? (rv : RValue) (field : String) : Option RValue :=
  match rv with
  | .struct s fields =>
      match s.findField? field with
      | some f =>
          match fields field with
          | some v => if f.type.accepts v then some v else none
          | none => none
      | none => none
  | _ => none

/-- Replace one declared field. -/
def RValue.setField? (rv : RValue) (field : String) (value : RValue) : Option RValue :=
  match rv with
  | .struct s fields =>
      match s.findField? field with
      | some f =>
          if f.type.accepts value then
            some (.struct s (fun n => if n = field then some value else fields n))
          else none
      | none => none
  | _ => none

/-- Read an array element, returning `none` outside the array. -/
def ArrayType.getElement? (a : ArrayType) (arr : a.Carrier) (index : Nat) :
    Option (Word a.element) :=
  if h : index < a.length then some (arr ⟨index, h⟩) else none

/-- Replace an array element, returning `none` outside the array. -/
def ArrayType.setElement? (a : ArrayType) (arr : a.Carrier) (index : Nat)
    (value : Word a.element) : Option (a.Carrier) :=
  if index < a.length then
    some (fun j => if j.val = index then value else arr j)
  else none

/-! ## Runtime state -/

/-- One local object or by-value parameter binding.  `isParameter` distinguishes
contract measure `parameter` references from `local` references. -/
structure LocalBinding where
  type : P1Type
  value : RValue
  isConst : Bool
  isParameter : Bool

/-- Runtime state of one external pointer region. -/
structure RegionValue where
  width : WordWidth
  state : RegionState width

structure RuntimeState where
  /-- Local objects and by-value parameters keyed by AST id. -/
  locals : String → Option LocalBinding
  /-- Name-to-id index used to evaluate contract measures by source name. -/
  localNames : String → Option String
  /-- External pointer regions keyed by pointer parameter name. -/
  regions : String → Option RegionValue

def RuntimeState.empty : RuntimeState :=
  { locals := fun _ => none, localNames := fun _ => none, regions := fun _ => none }

def RuntimeState.getLocal? (s : RuntimeState) (id : String) : Option LocalBinding :=
  s.locals id

def RuntimeState.setLocal? (s : RuntimeState) (id : String)
    (binding : LocalBinding) : RuntimeState :=
  { s with locals := fun n => if n = id then some binding else s.locals n }

def RuntimeState.addLocal? (s : RuntimeState) (id name : String)
    (binding : LocalBinding) : RuntimeState :=
  { s with
    locals := fun n => if n = id then some binding else s.locals n
    localNames := fun n => if n = name then some id else s.localNames n }

def RuntimeState.getLocalByName? (s : RuntimeState) (name : String) :
    Option LocalBinding :=
  match s.localNames name with
  | some id => s.locals id
  | none => none

def RuntimeState.getRegion? (s : RuntimeState) (name : String) : Option RegionValue :=
  s.regions name

def RuntimeState.setRegion? (s : RuntimeState) (name : String)
    (region : RegionValue) : RuntimeState :=
  { s with regions := fun n => if n = name then some region else s.regions n }

/-- Measure environment extracted from a runtime state.  Names resolve through
the AST name index; only parameter bindings populate `parameters` and only local
bindings populate `locals`.  Missing names yield `none`.  Block-exit removal is
not modelled; P1 scope legality is a front-end obligation. -/
def RuntimeState.measureEnv (s : RuntimeState) : MeasureEnv :=
  { parameters := fun name =>
      match s.getLocalByName? name with
      | some b => if b.isParameter then b.value.toNat? else none
      | none => none
    locals := fun name =>
      match s.getLocalByName? name with
      | some b => if b.isParameter then none else b.value.toNat?
      | none => none }

/-- Evaluate a contract length parameter: it must be a by-value `uint64`
parameter currently bound in the runtime state. -/
def RuntimeState.parameterUInt64? (s : RuntimeState) (name : String) : Option Nat :=
  match s.getLocalByName? name with
  | some b =>
      if b.isParameter && b.type = .scalar .uint64 then b.value.toNat? else none
  | none => none

/-- Evaluate the contract measure of a loop in a runtime state. -/
def Contract.loopMeasure? (c : Contract) (s : RuntimeState) (loopId : String) :
    Option Nat :=
  match (c.loopsFor loopId).head? with
  | some spec => spec.measure.eval? s.measureEnv
  | none => none

def RegionValue.read (rv : RegionValue) (mode : AccessMode) (index : Nat) :
    Outcome (Word rv.width) :=
  rv.state.read mode index

/-- Write a scalar value into a region after runtime type checking.  Implicit
unsigned assignment conversion is the caller's responsibility (`coerceAssign?`
before this call). -/
def RegionValue.write (rv : RegionValue) (mode : AccessMode) (index : Nat)
    (scalar : ScalarValue) : Option (Outcome RegionValue) :=
  match scalar.toWordOf? rv.width with
  | some value =>
      match rv.state.write mode index value with
      | .ok state => some (.ok { width := rv.width, state := state })
      | .ub => some .ub
      | .diverge => some .diverge
  | none => none

/-! ## Entry binding -/

/-- Runtime entry arguments.  By-value arguments are keyed by parameter id;
pointer regions are keyed by pointer parameter name and already carry their
runtime length, nullness and element data. -/
structure EntryInputs where
  values : String → Option RValue
  regions : String → Option RegionValue

/-- Contract structural obligations that are checked separately from the
executable runtime binding.  Loop completeness and measure scope are checked
per loop when the loop is entered; this precondition covers region completeness,
alias completeness and the read-only `may_alias` rule. -/
def EntryStructuralPrecondition (fn : Function) (c : Contract) : Prop :=
  c.regionsComplete fn.pointerParamNames ∧
    c.aliasComplete fn.pointerParamNames ∧
    c.aliasPairsWellFormed

private def bindByValueParams (inputs : EntryInputs) :
    List Parameter → RuntimeState → Option RuntimeState
  | [], state => some state
  | p :: rest, state =>
      match inputs.values p.id with
      | none => none
      | some value =>
          if value.hasType p.type then
            let binding : LocalBinding :=
              { type := p.type, value := value, isConst := p.isConst, isParameter := true }
            bindByValueParams inputs rest (state.addLocal? p.id p.name binding)
          else none

private def bindPointerRegions (c : Contract) (inputs : EntryInputs) :
    List Parameter → RuntimeState → Option RuntimeState
  | [], state => some state
  | p :: rest, state =>
      match p.type with
      | .pointer elementType isConst =>
          match c.findRegion? p.name, inputs.regions p.name with
          | some spec, some region =>
              if spec.elementType = elementType && region.width = elementType &&
                  spec.alignment = .natural &&
                  (!isConst || spec.access = .read) then
                match spec.length.eval? (fun name => state.parameterUInt64? name) with
                | some length =>
                    if region.state.length = length &&
                        (!region.state.isNull ||
                          (region.state.length = 0 && spec.nullWhenLengthZero)) then
                      bindPointerRegions c inputs rest (state.setRegion? p.name region)
                    else none
                | none => none
              else none
          | _, _ => none
      | _ => none

/-- Runtime entry binding.  It checks all by-value arguments and every declared
pointer region against the function's contract.  `none` means a precondition or
static binding mismatch (missing argument, wrong argument type, wrong length,
null/length policy violation, pointer/access mismatch); it is never a runtime UB
result. -/
def bindEntry? (c : Contract) (fn : Function) (inputs : EntryInputs) :
    Option RuntimeState :=
  match bindByValueParams inputs fn.byValueParams RuntimeState.empty with
  | some state => bindPointerRegions c inputs fn.pointerParams state
  | none => none

/-! ## Entry-binding locality -/

/-- A successful singleton by-value binding records exactly that parameter's
local, with the supplied runtime value and parameter binding metadata. -/
private theorem bindByValueParams_singleton (inputs : EntryInputs) (p : Parameter)
    (state state' : RuntimeState)
    (h : bindByValueParams inputs [p] state = some state') :
    ∃ value : RValue, inputs.values p.id = some value ∧
      value.hasType p.type = true ∧
      state' = state.addLocal? p.id p.name
        { type := p.type, value := value, isConst := p.isConst, isParameter := true } := by
  unfold bindByValueParams at h
  cases hv : inputs.values p.id with
  | none => simp [hv] at h
  | some value =>
      cases hty : value.hasType p.type with
      | false => simp [hv, hty] at h
      | true =>
          simp [bindByValueParams, hv, hty] at h
          exact ⟨value, by simp, hty, h.symm⟩

/-- Processing pointer parameters only updates the external-region map; the
by-value local map and the name-to-local index survive all successful
pointer-region binding steps. -/
private theorem bindPointerRegions_preserves_locals (c : Contract)
    (inputs : EntryInputs) :
    ∀ (ps : List Parameter) (state state' : RuntimeState),
      bindPointerRegions c inputs ps state = some state' →
      state'.locals = state.locals ∧ state'.localNames = state.localNames := by
  intro ps
  induction ps with
  | nil =>
      intro state state' h
      simp [bindPointerRegions] at h
      cases h
      exact ⟨rfl, rfl⟩
  | cons p rest ih =>
      intro state state' h
      unfold bindPointerRegions at h
      repeat (
        split at h
        all_goals try cases h
      )
      have hih := ih _ _ h
      simpa [RuntimeState.setRegion?] using hih

/-- If a function has exactly one by-value parameter, a successful `bindEntry?`
exposes that parameter's runtime binding in the resulting state. -/
theorem bindEntry?_locals_of_singleton_byValue (c : Contract) (fn : Function)
    (inputs : EntryInputs) (s : RuntimeState) (p : Parameter)
    (hby : fn.byValueParams = [p])
    (h : bindEntry? c fn inputs = some s) :
    ∃ value : RValue, inputs.values p.id = some value ∧
      value.hasType p.type = true ∧
      s.locals p.id = some
        { type := p.type, value := value, isConst := p.isConst, isParameter := true } ∧
      s.localNames p.name = some p.id := by
  unfold bindEntry? at h
  rw [hby] at h
  cases hbv : bindByValueParams inputs [p] RuntimeState.empty with
  | none => simp [hbv] at h
  | some state1 =>
      simp [hbv] at h
      rcases bindByValueParams_singleton inputs p RuntimeState.empty state1 hbv with
        ⟨value, hvalue, htype, hstate1⟩
      have hpres := bindPointerRegions_preserves_locals c inputs fn.pointerParams
        state1 s h
      refine ⟨value, hvalue, htype, ?_, ?_⟩
      · rw [hpres.1, hstate1]
        simp [RuntimeState.addLocal?]
      · rw [hpres.2, hstate1]
        simp [RuntimeState.addLocal?]

/-! ## Pointer-region binding extraction -/

/-- Processing pointer parameters never changes the `uint64` parameter
environment used to evaluate contract region lengths. -/
private theorem bindPointerRegions_preserves_parameterUInt64? (c : Contract)
    (inputs : EntryInputs) :
    ∀ (ps : List Parameter) (state state' : RuntimeState),
      bindPointerRegions c inputs ps state = some state' →
      ∀ name, state'.parameterUInt64? name = state.parameterUInt64? name := by
  intro ps state state' h name
  have hpres := bindPointerRegions_preserves_locals c inputs ps state state' h
  simp [RuntimeState.parameterUInt64?, RuntimeState.getLocalByName?, hpres.1, hpres.2]

/-- The successful head step of pointer-region binding, exposing the contract
region, the supplied runtime region, the binding checks and the recursive tail.
The checks are returned as their exact Bool conditions; callers may decompose
them into the individual runtime facts. -/
private theorem bindPointerRegions_cons_success (c : Contract) (inputs : EntryInputs)
    (p : Parameter) (rest : List Parameter) (state state' : RuntimeState)
    (h : bindPointerRegions c inputs (p :: rest) state = some state') :
    ∃ (elementType : WordWidth) (isConst : Bool) (spec : RegionSpec)
        (region : RegionValue),
      p.type = .pointer elementType isConst ∧
      c.findRegion? p.name = some spec ∧
      inputs.regions p.name = some region ∧
      (spec.elementType = elementType && region.width = elementType &&
        spec.alignment = .natural && (!isConst || spec.access = .read)) = true ∧
      (∃ length, spec.length.eval? (fun name => state.parameterUInt64? name) = some length ∧
        (region.state.length = length && (!region.state.isNull ||
          (region.state.length = 0 && spec.nullWhenLengthZero))) = true) ∧
      bindPointerRegions c inputs rest (state.setRegion? p.name region) = some state' := by
  unfold bindPointerRegions at h
  cases hp : p.type with
  | pointer elementType isConst =>
      cases hspec : c.findRegion? p.name with
      | none => simp [hp, hspec] at h
      | some spec =>
          cases hreg : inputs.regions p.name with
          | none => simp [hp, hspec, hreg] at h
          | some region =>
              simp only [hp, hspec, hreg] at h
              split at h
              · rename_i hchecks
                split at h
                · rename_i length hlen
                  split at h
                  · rename_i hnull
                    refine ⟨elementType, isConst, spec, region, rfl, rfl, rfl,
                      hchecks, ⟨length, hlen, hnull⟩, h⟩
                  · cases h
                · cases h
              · cases h
  | _ => simp [hp] at h

/-- A successful pointer-region bind leaves regions whose names are not in the
pointer list untouched. -/
private theorem bindPointerRegions_untouched (c : Contract) (inputs : EntryInputs) :
    ∀ (ps : List Parameter) (state state' : RuntimeState) (name : String),
      bindPointerRegions c inputs ps state = some state' →
      name ∉ ps.map Parameter.name →
      state'.getRegion? name = state.getRegion? name := by
  intro ps
  induction ps with
  | nil =>
      intro state state' name h _hnot
      simp [bindPointerRegions] at h
      cases h
      rfl
  | cons q rest ih =>
      intro state state' name h hnot
      rcases bindPointerRegions_cons_success c inputs q rest state state' h with
        ⟨_et, _ic, _spec, region, _htype, _hspec, _hreg, _hchecks, _hlen, hrest⟩
      have hnot' : name ≠ q.name ∧ name ∉ rest.map Parameter.name := by
        simpa [List.map_cons] using hnot
      have htail := ih (state.setRegion? q.name region) state' name hrest hnot'.2
      rw [htail]
      simp [RuntimeState.getRegion?, RuntimeState.setRegion?, hnot'.1]

/-- Decompose the region-check Bool into the runtime facts needed by the
strong ct_add loop invariant. -/
private theorem pointerSpecFacts_of_bool {et : WordWidth} {ic : Bool}
    {spec : RegionSpec} {region : RegionValue}
    (h : (spec.elementType = et && region.width = et &&
      spec.alignment = .natural && (!ic || spec.access = .read)) = true) :
    spec.elementType = et ∧ region.width = et ∧
      (ic = false ∨ spec.access = .read) := by
  simp at h
  rcases h with ⟨⟨helem, hwidth⟩, hacess⟩
  exact ⟨helem, hwidth, hacess⟩

/-- Decompose the length/nullity check into the runtime facts needed by the
strong ct_add loop invariant. -/
private theorem pointerLengthNull_of_bool {length : Nat} {region : RegionValue}
    {spec : RegionSpec}
    (h : (region.state.length = length && (!region.state.isNull ||
      (region.state.length = 0 && spec.nullWhenLengthZero))) = true) :
    region.state.length = length ∧
      (region.state.isNull = false ∨
        (region.state.length = 0 ∧ spec.nullWhenLengthZero = true)) := by
  simp at h
  exact h

/-- Every pointer parameter in a successful binding is present in the final
region map with its input region, width and length/nullity facts. -/
private theorem bindPointerRegions_member_facts (c : Contract) (inputs : EntryInputs) :
    ∀ (ps : List Parameter) (state state' : RuntimeState),
      bindPointerRegions c inputs ps state = some state' →
      (ps.map Parameter.name).Nodup →
      ∀ p ∈ ps, ∀ (et : WordWidth) (ic : Bool), p.type = .pointer et ic →
        ∃ spec region,
          c.findRegion? p.name = some spec ∧
          inputs.regions p.name = some region ∧
          spec.elementType = et ∧
          region.width = et ∧
          (ic = false ∨ spec.access = .read) ∧
          (∃ length,
            spec.length.eval? (fun name => state'.parameterUInt64? name) = some length ∧
            region.state.length = length ∧
            (region.state.isNull = false ∨
              (region.state.length = 0 ∧ spec.nullWhenLengthZero = true))) ∧
          state'.getRegion? p.name = some region := by
  intro ps
  induction ps with
  | nil =>
      intro state state' _h _hnd p hp
      simp at hp
  | cons q rest ih =>
      intro state state' h hnd p hp et ic htype
      rcases bindPointerRegions_cons_success c inputs q rest state state' h with
        ⟨etq, icq, specq, regionq, htypeq, hspecq, hregq, hchecksq, hlenq, hrest⟩
      rw [List.map_cons] at hnd
      rw [List.nodup_cons] at hnd
      rcases hnd with ⟨hqnot, hndrest⟩
      by_cases hpq : p = q
      · subst p
        have hetic : et = etq ∧ ic = icq := by
          have hboth : P1Type.pointer et ic = P1Type.pointer etq icq :=
            htype.symm.trans htypeq
          injection hboth with het hic
          exact ⟨het, hic⟩
        rcases hetic with ⟨het, hic⟩
        subst et
        subst ic
        have hlookup : state'.getRegion? q.name = some regionq := by
          have htail := bindPointerRegions_untouched c inputs rest
            (state.setRegion? q.name regionq) state' q.name hrest hqnot
          rw [htail]
          simp [RuntimeState.getRegion?, RuntimeState.setRegion?]
        have hparam : ∀ name, state'.parameterUInt64? name =
            state.parameterUInt64? name := by
          intro name
          have h1 : (state.setRegion? q.name regionq).parameterUInt64? name =
              state.parameterUInt64? name := by
            simp [RuntimeState.parameterUInt64?, RuntimeState.getLocalByName?,
              RuntimeState.setRegion?]
          have h2 := bindPointerRegions_preserves_parameterUInt64? c inputs rest
            (state.setRegion? q.name regionq) state' hrest name
          rw [h2, h1]
        rcases pointerSpecFacts_of_bool hchecksq with ⟨helem, hwidth, hacess⟩
        rcases hlenq with ⟨length, heval, hlencheck⟩
        rcases pointerLengthNull_of_bool hlencheck with ⟨hreglen, hnull⟩
        refine ⟨specq, regionq, hspecq, hregq, helem, hwidth, hacess, ?_, hlookup⟩
        refine ⟨length, ?_, hreglen, hnull⟩
        have hfun : (fun name => state'.parameterUInt64? name) =
            (fun name => state.parameterUInt64? name) := by
          funext name
          exact hparam name
        rw [hfun]
        exact heval
      · have hp_rest : p ∈ rest := by
          have hmem := hp
          simp at hmem
          rcases hmem with hpq' | hrestmem
          · exact (hpq hpq').elim
          · exact hrestmem
        exact ih (state.setRegion? q.name regionq) state' hrest hndrest p hp_rest et ic htype

/-- A successful `bindEntry?` exposes the pre-pointer-binding state and the
successful pointer-list binding. -/
private theorem bindEntry?_pointerRegions (c : Contract) (fn : Function)
    (inputs : EntryInputs) (s : RuntimeState)
    (h : bindEntry? c fn inputs = some s) :
    ∃ state0, bindByValueParams inputs fn.byValueParams RuntimeState.empty = some state0 ∧
      bindPointerRegions c inputs fn.pointerParams state0 = some s := by
  unfold bindEntry? at h
  cases hbv : bindByValueParams inputs fn.byValueParams RuntimeState.empty with
  | none => simp [hbv] at h
  | some state0 =>
      simp [hbv] at h
      exact ⟨state0, rfl, h⟩

/-- Public pointer-region extraction from a successful entry binding.  All facts
are stated against the final bound state, including region length/nullity and
the final `uint64` parameter environment. -/
theorem bindEntry?_pointerRegion_member (c : Contract) (fn : Function)
    (inputs : EntryInputs) (s : RuntimeState)
    (h : bindEntry? c fn inputs = some s)
    (p : Parameter) (hp : p ∈ fn.pointerParams)
    (hnd : (fn.pointerParams.map Parameter.name).Nodup)
    (et : WordWidth) (ic : Bool) (htype : p.type = .pointer et ic) :
    ∃ spec region,
      c.findRegion? p.name = some spec ∧
      inputs.regions p.name = some region ∧
      spec.elementType = et ∧
      region.width = et ∧
      (ic = false ∨ spec.access = .read) ∧
      (∃ length,
        spec.length.eval? (fun name => s.parameterUInt64? name) = some length ∧
        region.state.length = length ∧
        (region.state.isNull = false ∨
          (region.state.length = 0 ∧ spec.nullWhenLengthZero = true))) ∧
      s.getRegion? p.name = some region := by
  rcases bindEntry?_pointerRegions c fn inputs s h with ⟨state0, _hby, hptr⟩
  exact bindPointerRegions_member_facts c inputs fn.pointerParams state0 s hptr hnd
    p hp et ic htype

/-! ## State preservation and separation lemmas -/

/-- A successful region write preserves the region length (proved from the
underlying `RegionState` lemma). -/
theorem RegionValue.write_preserves_length (rv : RegionValue) (mode : AccessMode)
    (index : Nat) (scalar : ScalarValue) (rv' : RegionValue)
    (h : rv.write mode index scalar = some (.ok rv')) :
    rv'.state.length = rv.state.length := by
  unfold RegionValue.write at h
  cases hword : scalar.toWordOf? rv.width with
  | none =>
      rw [hword] at h
      cases h
  | some word =>
      rw [hword] at h
      simp only at h
      cases hwrite : rv.state.write mode index word with
      | ub =>
          simp [hwrite] at h
      | diverge =>
          simp [hwrite] at h
      | ok state =>
          simp [hwrite] at h
          cases h
          exact RegionState.write_preserves_length rv.state mode index word state hwrite

/-- Updating a local does not change the external-region map. -/
theorem RuntimeState.setLocal?_regions (s : RuntimeState) (id : String)
    (b : LocalBinding) : (s.setLocal? id b).regions = s.regions := rfl

/-- Updating an external region does not change the local-object map. -/
theorem RuntimeState.setRegion?_locals (s : RuntimeState) (name : String)
    (region : RegionValue) : (s.setRegion? name region).locals = s.locals := rfl

/-- Updating an external region does not change the local-name index. -/
theorem RuntimeState.setRegion?_localNames (s : RuntimeState) (name : String)
    (region : RegionValue) : (s.setRegion? name region).localNames = s.localNames := rfl

end NexusLift.P1
