import NexusLift.P1.StmtExec

/-!
# M3-2 trusted reference fixture: loop-free, call-free flag/return function

This module defines a small trusted reference AST fixture used by the M3-2
reference-model and translation-validity proof.  It is a synthetic fixture, not
a copy of a frontend-generated canonical AST; the future C++/frontend lift is
still the integration boundary described in `ReferenceModel`.

Source-level intent:

```cpp
namespace nl_fixture {
    unsigned int ref_flag(bool flag, const unsigned int* p) noexcept {
        if (flag) {
            return 1U;
        }
    }
}
```
with a read-only region `p` of length 1.  The false branch has no return, so
the entry has an explicit UB outcome via `finishCall?`.  The body has no loop
and no call.  The pointer region is not accessed; it exercises entry binding,
the final region map and the read-only frame obligation.
-/

namespace NexusLift.P1.Reference

def refFlagSpan : SourceSpan :=
  { file := "reference/ref_flag.cpp", beginLine := 1, beginColumn := 1,
    endLine := 7, endColumn := 1 }

def refFlagParam : Parameter :=
  { id := "ref.flag", name := "flag", type := .scalar .bool, isConst := false,
    attributes := [], span := refFlagSpan }

def refPointerParam : Parameter :=
  { id := "ref.p", name := "p", type := .pointer .w32 true, isConst := false,
    attributes := [], span := refFlagSpan }

def refCondition : Expr :=
  .name (.parameter "ref.flag") (.scalar .bool) refFlagSpan

def refReturnExpr : Expr :=
  .literal .uint32 (.integer 1) refFlagSpan

def refThenBlock : Block :=
  ⟨[.returnStmt (some refReturnExpr) refFlagSpan], refFlagSpan⟩

def refIfStmt : Stmt :=
  .ifStmt refCondition refThenBlock none refFlagSpan

def refFlagBody : Block :=
  ⟨[refIfStmt], refFlagSpan⟩

def refFlagFunction : Function :=
  { qualifiedName := "nl_fixture::ref_flag", name := "ref_flag",
    namespaceParts := ["nl_fixture"], returnType := .scalar .uint32,
    parameters := [refFlagParam, refPointerParam], isNoexcept := true,
    specifiers := [], attributes := [], body := refFlagBody, span := refFlagSpan }

def refFlagProgram : Program :=
  { entryFunction := "nl_fixture::ref_flag", functions := [refFlagFunction],
    structs := [], constants := [] }

def refRegionSpec : RegionSpec :=
  { pointerParameter := "p", elementType := .w32, access := .read,
    length := .constant 1, nullWhenLengthZero := true, alignment := .natural }

def refFlagContract : Contract :=
  { regions := [refRegionSpec], aliasing := [], loops := [] }

def refFlagContracts : ContractEnv :=
  fun q => if q = "nl_fixture::ref_flag" then some refFlagContract else none

def refFlagCtx : ExecContext :=
  { program := refFlagProgram, contracts := refFlagContracts,
    function := refFlagFunction, contract := refFlagContract,
    activeFunctions := [refFlagFunction.qualifiedName] }

end NexusLift.P1.Reference
