# P1 canonical AST to `NexusLift.P1.Ast` mapping and provenance recommendations

Status: stage-1 interface note for the stage-2 trusted encoder.  This note does
not implement a C++ encoder and does not modify `NexusLift.P1.Ast`.  The current
Lean AST already carries every field used by the execution semantics in
`Runtime.lean`, `ExprExec.lean`, `StmtExec.lean` and `LoopExec.lean`; the gaps
below are metadata/provenance gaps for the trusted generated encoding layer.

## 1. Document-to-program boundary

The canonical AST JSON document (schema `1.0.0`) has a semantic `ast` object plus
outer binding/provenance metadata.  The Lean semantic root is only
`NexusLift.P1.Program`:

| canonical AST document field | Lean source representation |
|---|---|
| `ast.entry_function` | `Program.entryFunction` |
| `ast.functions` | `Program.functions` |
| `ast.structs` | `Program.structs` |
| `ast.constants` | `Program.constants` |
| `schema_version`, `status`, `profile`, `tool`, `source`, `contract`, `diagnostics`, `integrity` | not in `Program`; keep in a trusted wrapper/provenance record and validate before constructing `Program` |

Recommended shape for the future `canonical.ast.lean` encoding:

* keep `Program` semantic-only;
* have the trusted encoder validate `status = accepted`, absent error
  diagnostics, the profile/source/contract bindings and the canonical integrity
  hash before producing a `Program`;
* retain outer metadata in a separate wrapper (proposed fields in §4) that is
  also available to the gate/translation-validity layer.

## 2. Node mapping

The JSON `kind` tags map to the corresponding Lean constructors.  Source spans
map to `SourceSpan` (`file`, one-based begin/end line/column).

| canonical node | Lean AST node | essential fields |
|---|---|---|
| `function` | `Function` | `qualified_name -> qualifiedName`, `name -> name`, `namespace -> namespaceParts`, `return_type -> returnType`, `parameters`, `is_noexcept -> isNoexcept`, `specifiers`, `attributes`, `body`, `span` |
| `parameter` | `Parameter` | `id`, `name`, `type`, `is_const -> isConst`, `attributes`, `span` |
| `struct_def` | `StructDef` | `name`, `fields`; **missing in Lean AST:** `qualified_name`, `namespace`, `span` |
| `field` | `FieldDef` | `name`, `type`, `default_initializer -> default` (resolved carrier value); **missing in Lean AST:** `span` |
| `constant_def` | `ConstantDef` | `name`, `qualified_name -> qualifiedName`, `namespace -> namespaceParts`, `type`, `value` (resolved `Literal`), `is_constexpr -> isConstexpr`, `span` |
| `block` | `Stmt.block` / `Block` | `statements`, `span` |
| `var_decl` | `Stmt.varDecl` / `VarDeclStmt` | `declarations`, `span` |
| `assign` | `Stmt.assign` / `AssignStmt` | `target` (lvalue shape), `op`, `value`, `span` |
| `inc_dec` | `Stmt.incDec` / `IncDecStmt` | `target`, `op`, `span` |
| `if` | `Stmt.ifStmt` | `condition`, `then`, `else`, `span` |
| `for` | `Stmt.forStmt` | `init`, `condition`, `step`, `body`, `loop_id -> loopId`, `span` |
| `while` | `Stmt.whileStmt` | `condition`, `body`, `loop_id -> loopId`, `span` |
| `do_while` | `Stmt.doWhileStmt` | `body`, `condition`, `loop_id -> loopId`, `span` |
| `break`/`continue`/`return`/`expr_stmt` | corresponding `Stmt` constructors | `span`, optional `value`/`expr` |
| `local_decl` | `LocalDecl` | `id`, `name`, `type`, `is_const -> isConst`, `is_constexpr -> isConstexpr`, `initializer`, `attributes`, `span` |
| `expr_initializer` / `zero_initializer` / `default_initializer` | `Initializer.expression` / `.zero` / `.default` | expression payload is retained |
| `zero_initializer`/`constant_initializer` on a struct field | resolved `FieldDef.default` | encoder resolves field defaults to the carrier value |
| `literal` | `Expr.literal` | `type`, `value`, `span` |
| `name` | `Expr.name` | `binding` (`local`/`parameter` id, `constant` qualified name), `type`, `span` |
| `member` | `Expr.member` | `base`, `field`, `type`, `span` |
| `index_array` | `Expr.indexArray` | `base`, `index`, `type`, `span` |
| `index_pointer` | `Expr.indexPointer` | `pointer_parameter` (**parameter name**, not id), `index`, `type`, `span` |
| `unary`/`binary`/`cast`/`call`/`conditional` | corresponding `Expr` constructors | `op`, operands, `target_type`, `callee`/`arguments`, `type`, `span` |
| `name`/`member`/`index_array`/`index_pointer` lvalues | corresponding `LValue` constructors | same fields as the expression forms |

Type-family mapping:

* canonical scalar types -> `ScalarType` (`bool`, `uint8`, `uint16`, `uint32`, `uint64`);
* uint scalar widths -> `WordWidth`; array element types are `WordWidth`, array lengths are `Nat`;
* pointer types -> `P1Type.pointer pointee isConst` (P1 pointer top-level `is_const` must equal the contract access/const rule);
* struct types -> `P1Type.struct name`; simple struct fields are scalar or one-dimensional unsigned arrays;
* local types -> `P1Type.scalar`/`.struct`/`.array`; value/parameter/return types correspond to the canonical `param_type`/`return_type`/`expr_type` unions.

## 3. Fields the semantics depends on

The trusted encoder must preserve these exactly; the current runnable semantics
uses them directly:

* every expression's `type` annotation (scalar, struct/array field type, index
  width, call result type) and every literal's canonical scalar type;
* local/parameter declaration **ids and names**, because runtime bindings are
  keyed by id while contract measures are evaluated by source name;
* `pointer_parameter` names in `index_pointer`; contract regions use the same
  parameter-name string;
* `loop_id` values and statement spans, because contract loop measures are
  looked up by loop id;
* function `qualifiedName`, `name`, `namespaceParts`, parameter order and
  by-value/pointer kinds, and return type;
* constant qualified names, types, literal values and `isConstexpr`;
* struct names, field order/names/field types and resolved default carrier
  values;
* canonical operator enums, cast target types and the initializer kind;
* call placement shape: the current semantics handles a call in a complete
  local initializer RHS, a complete assignment RHS or a standalone expression
  statement.  The trusted encoder/gate must reject calls in conditions, indices,
  operands, return expressions or nested arguments before encoding.

## 4. Provenance recommendations

The canonical AST is explicitly non-semantic about its outer binding metadata;
for a future trusted `canonical.ast.lean`, keep it in the wrapper rather than in
`Program` (or add a parallel provenance table) and record at least:

1. `schemaVersion`, `status`, and the profile reference (`id`, `version`,
   `sha256`);
2. tool reference (`name`, `version`, `sourceCommit`);
3. source binding: translation-unit path/hash, all source-file paths/hashes and
   the normalized compile recipe (clang version, target, standard, flags,
   defines);
4. contract schema version and contract SHA-256;
5. diagnostics (severity/code/span/message) and integrity algorithm/canonicalization/hash;
6. an AST payload digest (canonical integrity digest is the natural candidate)
   plus any separate bound-contract digest used by the gate;
7. identity/linkage metadata not present in `Program`: function `qualifiedName`
   and namespace parts (already present), and the missing struct
   `qualified_name`/`namespace`/`span` plus field spans.  Stage 2 can either add
   these fields to `StructDef`/`FieldDef` and update the encoder, or keep a
   parallel provenance table keyed by struct name/field name;
8. a stabilization map for declaration ids and loop ids if the canonical encoder
   produces them deterministically, so source hashes, AST hashes and evidence
   can be bound to the same source revision.

Recommended behavioral boundary: the trusted encoder should validate the outer
metadata and call the current `Program` constructors only after all checks;
the semantic modules should not depend on source paths, hashes, tool versions or
diagnostics.  This keeps `Program` reusable for proofs and keeps provenance
auditable at the trust boundary.

## 5. Known stage-2/encoding gaps

* `StructDef` currently carries only `name` and `fields`; it lacks the canonical
  `qualified_name`, `namespace` and `span`, and `FieldDef` lacks `span`.
* The top-level canonical document metadata is not in `Program`; no
  `canonical.ast.lean` encoder or wrapper has been implemented yet.
* The current backend does not implement the canonical encoder, profile gate,
  call-graph acyclicity certificate, global loop-contract completeness check or
  source/contract hash validation; those remain stage-2/gate work.
* This note records no changed AST fields; `Ast.lean` was intentionally left
  unchanged in this milestone.
