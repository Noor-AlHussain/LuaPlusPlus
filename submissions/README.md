# Submissions

A program that breaks Lua++ can be sent as an issue with the *Divergence* template or, if you prefer, as a pull request into this folder. The challenge, and the divergences that are already known, are in [`CHALLENGE.md`](../CHALLENGE.md).

## What to send

One program per file, in a folder named after your GitHub handle:

    submissions/<your-handle>/<short-name>.lpp

- Under 50 lines. Nothing that depends on the clock, random numbers, the file system or the network.
- On the first lines, a comment saying which backend you think is right and why.
- In the pull request, the output of `scripts/diverge.sh submissions/<your-handle>/<short-name>.lpp`.

## What happens next

If the two backends disagree, the program moves to `tests/golden/cases/` once the bug is fixed, with `-- found by <your-handle>` on its first line, and the bug gets an entry in [`HALL_OF_BUGS.md`](../HALL_OF_BUGS.md) under the name you choose. A program that shows a divergence that is already known stays here, with a link to its entry in [`KNOWN_LIMITATIONS.md`](../KNOWN_LIMITATIONS.md).

A crash or a hang in `lppdb check` or `lua++ emit` is a security problem. Report it as [`SECURITY.md`](../SECURITY.md) says, not here.
