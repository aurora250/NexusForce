import NexusLift.P1.Canon.CtAddEntry

/-!
# `ct_add` data-path evaluation lemmas

These are proved expression-evaluation facts for the trusted primitives used by
the reference `ct_add` body:

* reads of `lhs[i]` and `rhs[i]` under reachable region readiness;
* casts and 64-bit additions used by the sum initializer;
* the complete `lhs[i] + rhs[i] + carry` expression;
* the derived sum-local read, `uint32` cast and `>> 32` shift evaluations;
* the execution of the sum local declaration;
* the loop-index evaluation used by the result write.

They are the data-path ingredients used by the completed ready-invariant body
progress, result/carry statement progress, loop totality, entry/UB/final-region
and `Translation.Valid` proofs in the later `CtAdd*` modules.  The trusted
canonical target stack is under `NexusLift.P1.Canon`; the actual lifter-generated
model for the loop-bearing fixture remains a later tool-integration gap.
-/

namespace NexusLift.P1.Canon

open NexusLift.P1

set_option maxHeartbeats 2000000

theorem RegionValue.read_read_ok (rv : RegionValue) (i : Nat)
    (hidx : i < rv.state.length) (hnull : rv.state.isNull = false) :
    rv.read .read i = .ok (rv.state.data ⟨i, hidx⟩) := by
  unfold RegionValue.read
  exact RegionState.read_ok_of_lt rv.state .read i (by rfl) hnull hidx

theorem evalExpr?_indexPointer_read (ctx : ExprCtx) (s : RuntimeState)
    (pointer : String) (indexExpr : Expr) (ty : WordWidth) (sp : SourceSpan)
    (spec : RegionSpec) (region : RegionValue) (iw : Word .w64)
    (hspec : ctx.contract.findRegion? pointer = some spec)
    (hreg : s.getRegion? pointer = some region)
    (hspecType : spec.elementType = ty)
    (hwidth : region.width = ty)
    (haccess : spec.access = .read)
    (hind : evalExpr? ctx s indexExpr = some (.ok (.scalar (.word .w64 iw))))
    (hidx : iw.toNat < region.state.length)
    (hnull : region.state.isNull = false) :
    evalExpr? ctx s (.indexPointer pointer indexExpr ty sp) =
      some (.ok (.scalar (.word region.width
        (region.state.data ⟨iw.toNat, hidx⟩)))) := by
  simp [evalExpr?, hspec, hreg, hspecType, hwidth, haccess, bindR,
    hind]
  change (match region.read .read iw.toNat with
      | Outcome.ok value =>
          some (Outcome.ok (RValue.scalar (ScalarValue.word region.width value)))
      | Outcome.ub => some Outcome.ub
      | Outcome.diverge => some Outcome.diverge) =
    some (Outcome.ok (RValue.scalar (ScalarValue.word region.width
      (region.state.data ⟨iw.toNat, hidx⟩))))
  rw [RegionValue.read_read_ok region iw.toNat hidx hnull]


theorem evalExpr?_cast_scalar (ctx : ExprCtx) (s : RuntimeState)
    (targetType ty : ScalarType) (operand : Expr) (sp : SourceSpan) (v : ScalarValue)
    (hty : ty = targetType)
    (hv : evalExpr? ctx s operand = some (.ok (.scalar v))) :
    evalExpr? ctx s (.cast targetType operand ty sp) =
      some (.ok (.scalar (v.cast targetType))) := by
  simp [evalExpr?, hty, hv, bindR, RValue.toScalar?]

theorem evalExpr?_binary_add_uint64 (ctx : ExprCtx) (s : RuntimeState)
    (left right : Expr) (sp : SourceSpan)
    (wa wb : WordWidth) (a : Word wa) (b : Word wb)
    (hwa : wa.isWide = true) (hwb : wb.isWide = true)
    (hjoin : WordWidth.join wa wb = .w64)
    (hl : evalExpr? ctx s left = some (.ok (.scalar (.word wa a))))
    (hr : evalExpr? ctx s right = some (.ok (.scalar (.word wb b)))) :
    evalExpr? ctx s (.binary .add left right .uint64 sp) =
      some (.ok (.scalar (.word .w64
        (wordAdd .w64 (wordCast .w64 a) (wordCast .w64 b))))) := by
  simp [evalExpr?, hl, hr, bindR, mapScalarR, evalBinaryStrict, evalBinaryArith,
    RValue.toScalar?, ScalarType.toWordWidth?, hwa, hwb, hjoin]


theorem evalExpr?_ctAddWordLocal (ctx : ExprCtx) (s : RuntimeState)
    (id : String) (iw : Word .w64) (span : SourceSpan)
    (hi : s.locals id = some (ctAddIBinding iw)) :
    evalExpr? ctx s (Expr.name (.localVar id) (.scalar .uint64) span) =
      some (.ok (.scalar (.word .w64 iw))) := by
  simp [evalExpr?, evalName?, RuntimeState.getLocal?, hi, ctAddIBinding,
    RValue.hasType, WordWidth.toScalarType]

theorem evalExpr?_ctAddCondIName (ctx : ExprCtx) (s : RuntimeState)
    (iw : Word .w64) (hi : s.locals "l1" = some (ctAddIBinding iw)) :
    evalExpr? ctx s ctAddCondIName = some (.ok (.scalar (.word .w64 iw))) := by
  simpa [ctAddCondIName] using
    evalExpr?_ctAddWordLocal ctx s "l1" iw ctAddCondINameSpan hi

theorem evalExpr?_ctAddLhsIndex (ctx : ExprCtx) (s : RuntimeState)
    (iw : Word .w64) (hi : s.locals "l1" = some (ctAddIBinding iw)) :
    evalExpr? ctx s ctAddLhsIndex = some (.ok (.scalar (.word .w64 iw))) := by
  simpa [ctAddLhsIndex] using
    evalExpr?_ctAddWordLocal ctx s "l1" iw ctAddLhsIndexSpan hi

theorem evalExpr?_ctAddRhsIndex (ctx : ExprCtx) (s : RuntimeState)
    (iw : Word .w64) (hi : s.locals "l1" = some (ctAddIBinding iw)) :
    evalExpr? ctx s ctAddRhsIndex = some (.ok (.scalar (.word .w64 iw))) := by
  simpa [ctAddRhsIndex] using
    evalExpr?_ctAddWordLocal ctx s "l1" iw ctAddRhsIndexSpan hi

theorem evalExpr?_ctAddResultIndex (ctx : ExprCtx) (s : RuntimeState)
    (iw : Word .w64) (hi : s.locals "l1" = some (ctAddIBinding iw)) :
    evalExpr? ctx s ctAddResultIndex = some (.ok (.scalar (.word .w64 iw))) := by
  simpa [ctAddResultIndex] using
    evalExpr?_ctAddWordLocal ctx s "l1" iw ctAddResultIndexSpan hi

theorem evalExpr?_ctAddSumCarryName (ctx : ExprCtx) (s : RuntimeState)
    (car : Word .w64) (hcarry : s.locals "l0" = some (ctAddIBinding car)) :
    evalExpr? ctx s ctAddSumCarryName = some (.ok (.scalar (.word .w64 car))) := by
  simpa [ctAddSumCarryName] using
    evalExpr?_ctAddWordLocal ctx s "l0" car ctAddSumCarryNameSpan hcarry

theorem evalExpr?_ctAddReturnCarryName (ctx : ExprCtx) (s : RuntimeState)
    (car : Word .w64) (hcarry : s.locals "l0" = some (ctAddIBinding car)) :
    evalExpr? ctx s ctAddReturnCarryName = some (.ok (.scalar (.word .w64 car))) := by
  simpa [ctAddReturnCarryName] using
    evalExpr?_ctAddWordLocal ctx s "l0" car ctAddReturnCarryNameSpan hcarry

theorem evalExpr?_ctAddLhsAt (s : RuntimeState) (iw : Word .w64) (lhs : RegionValue)
    (hi : s.locals "l1" = some (ctAddIBinding iw))
    (hreg : s.getRegion? "lhs" = some lhs)
    (hwidth : lhs.width = .w32)
    (hidx : iw.toNat < lhs.state.length)
    (hnull : lhs.state.isNull = false) :
    evalExpr? ctAddCtx.exprCtx s ctAddLhsAt =
      some (.ok (.scalar (.word lhs.width (lhs.state.data ⟨iw.toNat, hidx⟩)))) := by
  have h := evalExpr?_indexPointer_read (ctx := ctAddCtx.exprCtx) (s := s)
    "lhs" ctAddLhsIndex .w32 ctAddLhsAtSpan (ctAddRegion "lhs" .read) lhs iw
    (by rfl) hreg (by rfl) hwidth (by rfl)
    (evalExpr?_ctAddLhsIndex ctAddCtx.exprCtx s iw hi) hidx hnull
  simpa [ctAddLhsAt] using h

theorem evalExpr?_ctAddRhsAt (s : RuntimeState) (iw : Word .w64) (rhs : RegionValue)
    (hi : s.locals "l1" = some (ctAddIBinding iw))
    (hreg : s.getRegion? "rhs" = some rhs)
    (hwidth : rhs.width = .w32)
    (hidx : iw.toNat < rhs.state.length)
    (hnull : rhs.state.isNull = false) :
    evalExpr? ctAddCtx.exprCtx s ctAddRhsAt =
      some (.ok (.scalar (.word rhs.width (rhs.state.data ⟨iw.toNat, hidx⟩)))) := by
  have h := evalExpr?_indexPointer_read (ctx := ctAddCtx.exprCtx) (s := s)
    "rhs" ctAddRhsIndex .w32 ctAddRhsAtSpan (ctAddRegion "rhs" .read) rhs iw
    (by rfl) hreg (by rfl) hwidth (by rfl)
    (evalExpr?_ctAddRhsIndex ctAddCtx.exprCtx s iw hi) hidx hnull
  simpa [ctAddRhsAt] using h

theorem evalExpr?_ctAddLhsCast (s : RuntimeState) (iw : Word .w64) (lhs : RegionValue)
    (hi : s.locals "l1" = some (ctAddIBinding iw))
    (hreg : s.getRegion? "lhs" = some lhs)
    (hwidth : lhs.width = .w32)
    (hidx : iw.toNat < lhs.state.length)
    (hnull : lhs.state.isNull = false) :
    evalExpr? ctAddCtx.exprCtx s ctAddLhsCast =
      some (.ok (.scalar (.word .w64
        (wordCast .w64 (lhs.state.data ⟨iw.toNat, hidx⟩))))) := by
  have h := evalExpr?_cast_scalar (ctx := ctAddCtx.exprCtx) (s := s)
    .uint64 .uint64 ctAddLhsAt ctAddLhsCastSpan (.word lhs.width (lhs.state.data ⟨iw.toNat, hidx⟩))
    (by rfl) (evalExpr?_ctAddLhsAt s iw lhs hi hreg hwidth hidx hnull)
  simpa [ctAddLhsCast, ScalarValue.cast] using h

theorem evalExpr?_ctAddSumExpr1 (s : RuntimeState) (iw : Word .w64)
    (lhs rhs : RegionValue)
    (hi : s.locals "l1" = some (ctAddIBinding iw))
    (hregL : s.getRegion? "lhs" = some lhs)
    (hwidthL : lhs.width = .w32)
    (hidxL : iw.toNat < lhs.state.length)
    (hnullL : lhs.state.isNull = false)
    (hregR : s.getRegion? "rhs" = some rhs)
    (hwidthR : rhs.width = .w32)
    (hidxR : iw.toNat < rhs.state.length)
    (hnullR : rhs.state.isNull = false) :
    evalExpr? ctAddCtx.exprCtx s ctAddSumExpr1 =
      some (.ok (.scalar (.word .w64 (wordAdd .w64
        (wordCast .w64 (lhs.state.data ⟨iw.toNat, hidxL⟩))
        (wordCast .w64 (rhs.state.data ⟨iw.toNat, hidxR⟩)))))) := by
  have h := evalExpr?_binary_add_uint64 (ctx := ctAddCtx.exprCtx) (s := s)
    ctAddLhsCast ctAddRhsAt ctAddSumExpr1Span .w64 rhs.width
    (wordCast .w64 (lhs.state.data ⟨iw.toNat, hidxL⟩))
    (rhs.state.data ⟨iw.toNat, hidxR⟩)
    (by rfl) (by rw [hwidthR]; rfl) (by rw [hwidthR]; rfl)
    (evalExpr?_ctAddLhsCast s iw lhs hi hregL hwidthL hidxL hnullL)
    (evalExpr?_ctAddRhsAt s iw rhs hi hregR hwidthR hidxR hnullR)
  simpa [ctAddSumExpr1] using h

theorem evalExpr?_ctAddSumExpr (s : RuntimeState) (iw : Word .w64)
    (lhs rhs : RegionValue) (car : Word .w64)
    (hi : s.locals "l1" = some (ctAddIBinding iw))
    (hcarry : s.locals "l0" = some (ctAddIBinding car))
    (hregL : s.getRegion? "lhs" = some lhs)
    (hwidthL : lhs.width = .w32)
    (hidxL : iw.toNat < lhs.state.length)
    (hnullL : lhs.state.isNull = false)
    (hregR : s.getRegion? "rhs" = some rhs)
    (hwidthR : rhs.width = .w32)
    (hidxR : iw.toNat < rhs.state.length)
    (hnullR : rhs.state.isNull = false) :
    evalExpr? ctAddCtx.exprCtx s ctAddSumExpr =
      some (.ok (.scalar (.word .w64 (wordAdd .w64
        (wordAdd .w64
          (wordCast .w64 (lhs.state.data ⟨iw.toNat, hidxL⟩))
          (wordCast .w64 (rhs.state.data ⟨iw.toNat, hidxR⟩)))
        car)))) := by
  have h := evalExpr?_binary_add_uint64 (ctx := ctAddCtx.exprCtx) (s := s)
    ctAddSumExpr1 ctAddSumCarryName ctAddSumExprSpan .w64 .w64
    (wordAdd .w64 (wordCast .w64 (lhs.state.data ⟨iw.toNat, hidxL⟩))
      (wordCast .w64 (rhs.state.data ⟨iw.toNat, hidxR⟩)))
    car (by rfl) (by rfl) (by rfl)
    (evalExpr?_ctAddSumExpr1 s iw lhs rhs hi hregL hwidthL hidxL hnullL
      hregR hwidthR hidxR hnullR)
    (evalExpr?_ctAddSumCarryName ctAddCtx.exprCtx s car hcarry)
  simpa [ctAddSumExpr] using h

def ctAddSumBinding (sum : Word .w64) : LocalBinding :=
  { type := .scalar .uint64, value := .scalar (.word .w64 sum),
    isConst := true, isParameter := false }

theorem evalExpr?_ctAddResultSumName (ctx : ExprCtx) (s : RuntimeState) (sum : Word .w64)
    (hsum : s.locals "l2" = some (ctAddSumBinding sum)) :
    evalExpr? ctx s ctAddResultSumName = some (.ok (.scalar (.word .w64 sum))) := by
  simp [ctAddResultSumName, evalExpr?, evalName?, RuntimeState.getLocal?, hsum,
    ctAddSumBinding, RValue.hasType, WordWidth.toScalarType]

theorem evalExpr?_ctAddShiftSumName (ctx : ExprCtx) (s : RuntimeState) (sum : Word .w64)
    (hsum : s.locals "l2" = some (ctAddSumBinding sum)) :
    evalExpr? ctx s ctAddShiftSumName = some (.ok (.scalar (.word .w64 sum))) := by
  simp [ctAddShiftSumName, evalExpr?, evalName?, RuntimeState.getLocal?, hsum,
    ctAddSumBinding, RValue.hasType, WordWidth.toScalarType]

theorem evalExpr?_ctAddShiftCountLiteral (ctx : ExprCtx) (s : RuntimeState) :
    evalExpr? ctx s ctAddShiftCountLiteral =
      some (.ok (.scalar (.word .w32 (BitVec.ofNat 32 32)))) := by
  simp [ctAddShiftCountLiteral, evalExpr?, Literal.evalScalar?, ScalarType.toWordWidth?]

theorem evalExpr?_ctAddSumCast (ctx : ExprCtx) (s : RuntimeState) (sum : Word .w64)
    (hsum : s.locals "l2" = some (ctAddSumBinding sum)) :
    evalExpr? ctx s ctAddSumCast =
      some (.ok (.scalar (.word .w32 (wordCast .w32 sum)))) := by
  have h := evalExpr?_cast_scalar (ctx := ctx) (s := s) .uint32 .uint32 ctAddResultSumName
    ctAddSumCastSpan (.word .w64 sum) (by rfl) (evalExpr?_ctAddResultSumName ctx s sum hsum)
  simpa [ctAddSumCast, ScalarValue.cast] using h

theorem evalExpr?_ctAddShiftExpr (ctx : ExprCtx) (s : RuntimeState) (sum : Word .w64)
    (hsum : s.locals "l2" = some (ctAddSumBinding sum)) :
    evalExpr? ctx s ctAddShiftExpr =
      some (.ok (.scalar (.word .w64 (sum >>> 32)))) := by
  simp [ctAddShiftExpr, evalExpr?, bindR, mapScalarR, evalBinaryStrict, evalShift,
    evalShiftAt, wordShr?, WordWidth.isWide, liftWordOutcome,
    ScalarType.toWordWidth?, RValue.toScalar?,
    evalExpr?_ctAddShiftSumName ctx s sum hsum,
    evalExpr?_ctAddShiftCountLiteral ctx s]

theorem declareLocalPure?_ctAddSumDecl (s : RuntimeState) (sum : Word .w64)
    (h : evalExpr? ctAddCtx.exprCtx s ctAddSumExpr =
      some (.ok (.scalar (.word .w64 sum)))) :
    declareLocalPure? ctAddCtx.exprCtx s ctAddSumDecl =
      some (.ok (s.addLocal? "l2" "sum" (ctAddSumBinding sum))) := by
  simp [declareLocalPure?, ctAddSumDecl, h, ctAddSumBinding, RValue.coerceAssign?,
    ScalarValue.cast]

theorem ctAddSumDeclExec (s : RuntimeState) (sum : Word .w64)
    (h : evalExpr? ctAddCtx.exprCtx s ctAddSumExpr =
      some (.ok (.scalar (.word .w64 sum)))) :
    ExecStmt ctAddCtx s ctAddSumDeclStmt
      (.ok (s.addLocal? "l2" "sum" (ctAddSumBinding sum), .normal)) := by
  apply ExecStmt.varDecl
  apply ExecDecls.cons
  · exact ExecDecl.pure (declareLocalPure?_ctAddSumDecl s sum h) trivial
  · exact ExecDecls.nil

theorem evalIndexNat?_ctAddResultIndex (ctx : ExprCtx) (s : RuntimeState)
    (iw : Word .w64) (hi : s.locals "l1" = some (ctAddIBinding iw)) :
    evalIndexNat? ctx s ctAddResultIndex = some (.ok iw.toNat) := by
  simp [evalIndexNat?, evalExpr?_ctAddResultIndex ctx s iw hi, RValue.toScalar?,
    ScalarValue.toIndex?]

end NexusLift.P1.Canon
