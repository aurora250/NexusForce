import Lake
open Lake DSL

package nexusforce_formal

require mathlib from git "https://github.com/leanprover-community/mathlib4.git" @ "v4.37.1"

@[default_target]
lean_lib NexusForce

/-- Trusted NexusLift P1 semantics.
    This library is intentionally not part of
    the default target and is not imported by `NexusForce`. -/
lean_lib NexusForceProofs where
  srcDir := "proofs"
  roots := #[`NexusLift]
  globs := #[`NexusLift, `NexusLift.+]
