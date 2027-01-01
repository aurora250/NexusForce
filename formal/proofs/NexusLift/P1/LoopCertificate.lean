import NexusLift.P1.StmtExec

/-!
# NexusLift loop certificate interface (M3-1)

This module defines the generic source-side loop certificate interface used by
later model/validity proofs.  A certificate contains:

* a state invariant that is preserved across the real semantic `LoopBackedge`;
* a `ContractLoopTerminationObligation` for the guarded loop, with the actual
  `LoopBackedge` relation and the contract loop measure.

The certificate is an interface, not an assertion that the invariant is
reachable or that the loop terminates.  Initial reachability, condition
totality and the existence of a finite `ExecLoop` derivation are separate
obligations; `Source.LoopTotal` and `LoopCertificate.complete` are the source
totality targets and are not proved in M3-1.  Static loop-contract completeness
and the call-graph rank certificate are taken from `EntryWellFormed`/
`ProgramStaticWF` in source entry targets; this module does not reprove them.
The independent gate/source-completeness proof must discharge invariant
reachability, condition totality and finite source loop coverage.
-/

namespace NexusLift.P1.Source

/-- Source loop totality target: every state satisfying the given invariant has
some finite `ExecLoop` derivation.  This is a target, not a theorem proved for
arbitrary P1 loops in M3-1. -/
def LoopTotal (ctx : ExecContext) (condition : Option Expr) (body : Block)
    (step : Option Stmt) (preTest : Bool) (invariant : RuntimeState → Prop) : Prop :=
  ∀ s, invariant s → ∃ o : Outcome StateControl, ExecLoop ctx condition body step preTest s o

end NexusLift.P1.Source

namespace NexusLift.P1.Translation

/-- A source loop certificate for a fixed loop and guard.  The guard is an
explicit parameter (for a pre-test loop it is normally "the condition evaluates
to true"; post-test loops may choose the appropriate guard for their backedge
relation).  Repeated use of the certificate requires the separate reachability
proof that the invariant holds at each loop head. -/
structure LoopCertificate (ctx : ExecContext) (loopId : String)
    (condition : Option Expr) (body : Block) (step : Option Stmt) (preTest : Bool)
    (loopGuard : RuntimeState → Prop) where
  invariant : RuntimeState → Prop
  invariantPreserved : ∀ s s', invariant s →
    LoopBackedge ctx condition body step preTest s s' → invariant s'
  termination : ContractLoopTerminationObligation ctx loopId
    (fun s => invariant s ∧ loopGuard s)
    (fun s s' => LoopBackedge ctx condition body step preTest s s')

namespace LoopCertificate

/-- Turn a certificate into the generic `LoopTermination` object for its guarded
actual backedge. -/
def toLoopTermination (cert : LoopCertificate ctx loopId condition body step preTest loopGuard) :
    LoopTermination RuntimeState :=
  contractLoopTermination ctx loopId
    (fun s => cert.invariant s ∧ loopGuard s)
    (fun s s' => LoopBackedge ctx condition body step preTest s s')

/-- The certificate's termination part validates the guarded `LoopTermination`. -/
theorem toLoopTermination_valid
    (cert : LoopCertificate ctx loopId condition body step preTest loopGuard) :
    cert.toLoopTermination.Valid :=
  contractLoopTermination_valid ctx loopId
    (fun s => cert.invariant s ∧ loopGuard s)
    (fun s s' => LoopBackedge ctx condition body step preTest s s')
    cert.termination

/-- The reverse guarded backedge relation is well-founded. -/
theorem toLoopTermination_wellFounded
    (cert : LoopCertificate ctx loopId condition body step preTest loopGuard) :
    WellFounded (fun a b => cert.toLoopTermination.Step b a) :=
  LoopTermination.wellFounded_of_valid cert.toLoopTermination
    (toLoopTermination_valid cert)

/-- Source totality target for the certificate's invariant. -/
def complete (cert : LoopCertificate ctx loopId condition body step preTest loopGuard) : Prop :=
  Source.LoopTotal ctx condition body step preTest cert.invariant

end LoopCertificate

end NexusLift.P1.Translation
