#pragma once

// Mutation twins: `make mutation` rebuilds tools/test_protocol.cpp once per COOP_MUTANT_IS(n) in the
// rule headers with -DCOOP_MUTANT=n, which disables that one rule; the tests must then fail. Normal
// builds leave COOP_MUTANT at 0, so every twin is a constant-false branch.
#ifndef COOP_MUTANT
#define COOP_MUTANT 0
#endif
#define COOP_MUTANT_IS(id) (COOP_MUTANT == (id))
