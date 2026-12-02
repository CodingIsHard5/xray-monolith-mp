# Erratum to READING-sv1d.md (36701b2f5): the evaluator probe missed the planner's re-check loop

Written 2026-12-02, found during the state_mgr paper read. The closed reading is not edited.

**What was wrong.** 1d's `t_eval` and `t_eval_rep` probes sit in `CProblemSolver::evaluate_condition`
(`problem_solver_inline.h:213-217`). That path runs only during a search. On every planner update, `actual()`
(`problem_solver_inline.h:76-95`) first re-calls `evaluate()` on every condition cached from the last solve (line 91).
That loop has no probe.

**What it changes in 1d.**
- "t_eval 0.047" is the evaluator time **inside searches only**. Evaluator time in the re-check loop is unmeasured.
  It is part of the roughly 2.0 ms/s per player of t_brain that 1d left unexplained.
- "Repeated evaluations: 0" holds within a search. It says nothing about the repeat that the code makes by
  construction: when the re-check fails, the search clears the cache and evaluates the same evaluators again in the
  same update.
- **The verdict "Think evaluator caching: CLOSED" rested on an incomplete probe. It should read NOT MEASURED.** The
  Overseer ruled it closed on my reading, so reopening it is the Overseer's call.

**What it does not change.** The other 1d verdicts, the 1e reading (the overlay timed whole Lua functions; it did not
use this probe), and the `t_lua_act` slot.

**The fix, if ordered.** One more probe at line 91, with the same context gate and the same "seen in this Think"
key, in the 1f measurement build. 1f is not built yet.
