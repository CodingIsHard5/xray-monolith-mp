# Erratum beside nanfix_reread.txt (2026-11-29)

`nanfix_reread.txt` (c0d5affd...) says FAIL R1OUT: 78.2 % of entity-updates start with different bones, held item
or IK shift with the lever than on the stock path. That check had no stock-against-stock control.

`r2_reread.txt` (same save, same stimulus, same witness lines) has the control: two stock runs differ from each
other in start state in 75.2 % of entity-updates and in outputs in 38.3 %.

So the 78.2 % cannot be put on the lever. The FAIL stays on the record as read; what it shows is weakened to:
"lever and stock differ about as much as two stock runs do". NaN 0 and the fallback share 0.23 % are not affected
(they are counts inside one run). `R1-FIELD-TABLE-2026-11-29.md` is a code reading and stands as that; the
measured share no longer supports it.
