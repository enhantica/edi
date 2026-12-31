# Template for an ADR

For every new ADR and every one that is rewritten. An older ADR keeps its form until then. Write one when later changes
must follow a decision; a page that explains code is no ADR.

1. Take the next free number, from 0170 on, and copy the block below into `NNNN-short-title.md`.
2. Fill it in. The example shows a rewritten ADR; a new one has no "(removed)" and no "Old sections".
3. Add its row to [`index.md`](index.md) (the mark under Impl follows *Built*) and its line to the navigation in
   `mkdocs.yml`.
4. Run `python3 tools/checks/adrs.py --write`. It puts the ADR on the page [`by-task.md`](by-task.md) and counts the
   missing or wrong header fields: "header 0170: 1" is one of them.

```markdown
# 0170. One reader per file format

- **Status:** Accepted
- **Built:** yes
- **Date:** 2027-01-10
- **Decided by:** the owner
- **Kind:** rule
- **Read when:** you add a file format, or read one in a second place
- **Theme:** files and formats
- **Also under:** none
- **Binds:** `src/io`
- **Check:** `tools/checks/readers.py`
- **Replaces:** none

## Rule

1. Each file format has one reader, and every surface calls it.
2. (removed)
3. A reader refuses a word it does not know and names the line.

## Why

Two readers of one format disagreed on empty cells, and a saved file opened differently.

| Rejected | Because |
|---|---|
| A reader per surface | The same file gives two results |

## Old sections

- §2: rule 1
- §3: 0171 rule 4
```

## The header

One line each, in this order.

| Field | What it says |
|---|---|
| Status | *Proposed*, *Accepted*, *Replaced by NNNN* or *Retired*. Only *Accepted* binds |
| Built | *yes*, *partly* and what is missing, or *no* |
| Date, Decided by | when, and who |
| Kind | *rule*, or *reference*: an ADR with a table that the code is checked against |
| Read when | the changes it binds, in the words of a task, at most 25 words |
| Theme, Also under | one theme of `by-task.md`, spelled as there with a small first letter (Python keeps its capital), and a second one or *none* |
| Binds | the folders it holds for |
| Check | the script or test that enforces it |
| Replaces | the ADRs it replaces, or *none* |

*Binds* and *Check* may say *pending*. An ADR that is accepted and not built replaces nothing yet: new code follows the
older one, and the first line under the header says so: "Until built: 0147 rule 3".

## The text

- **Rule:** numbered sentences that bind. The first one stands on the page by task, so it must say the whole decision.
- **Why:** at most 150 words, a table of rejected options with one line each, and the sources of any physics.
- **Old sections:** only in a rewritten ADR: each section the old text had, and the rule it became.
- **Size:** at most 1,200 words, or 2,000 for a reference. If the rules do not fit, split the ADR. Never shorten a rule to
  make it fit.
- **Elsewhere:** a design goes to a page under `docs/dev/`, measurements to `annex/NNNN.md` (first line "Not a rule"),
  commands to the page that explains them, counts and versions to the file that holds them. git keeps the history.

## Changing a rule

- Edit the rule in place, in the pull request that changes the code. Add no "Amended" paragraph and no dated heading.
- A rule keeps its number for good, because code cites it as `ADR-0170 rule 3`. A removed rule leaves "2. (removed)", and a
  new one takes the next free number.
- A decision that is reversed is a new ADR; the old one becomes *Replaced by NNNN*.
- A merged ADR keeps the number of its main part. The other file stays and says in a few lines where each rule went.
- A rule that another repository owns is given in one sentence of our own, with what we add to it, and without its
  ADR number: that repository is private.
