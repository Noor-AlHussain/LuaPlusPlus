# Security policy

Lua++ is an experimental beta, so only the latest release is looked at.

## What counts as a security problem

`lppdb check` and `lua++ emit` read a source file and never run it. A file
that makes either of them crash, hang, run out of memory, or print text that
changes your terminal (control or bidirectional characters that are not
escaped) is a security bug.

Running a program (`lua++ run`, `lua++ eval`, `lppdb interp`) runs its code
with your privileges, like any script interpreter. A program that does
something harmful when you run it is not a vulnerability in Lua++: do not run
code you do not trust.

## Reporting

Email **noorhack.dev@gmail.com** with the file (or the smallest part of it that
shows the problem), the output of `lua++ version`, and your OS. Please do not
open a public issue for it.

You will get an answer, but there is no fixed response time and there is no
bug bounty.
