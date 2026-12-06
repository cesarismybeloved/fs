# Security Policy

## Supported versions

Only the latest release on the default branch receives security fixes.

## Reporting a vulnerability

Please do not open a public issue for a security problem.

Report it privately through GitHub's private vulnerability reporting for this
repository (the "Security" tab, then "Report a vulnerability"). Include:

- the `fs` version (`fs --help` does not print it; use the commit hash or release tag),
- the platform (Termux/Android version, or Linux distribution and kernel),
- the command you ran and what you expected,
- a minimal reproduction if you have one.

You should receive an acknowledgement within a reasonable time. If the report is
accepted, a fix will be prepared and released, and the report will be credited
unless you ask otherwise.

## Scope notes

`fs` is read-only. It stats paths, reads `/proc/self/mountinfo`, and queries
the user and group databases. It never writes to the inspected filesystem and
does not request elevated privileges. Reports about information disclosure
through its output (for example, mount or account details revealed to an
unprivileged user) are in scope; the output is meant to reflect only what the
running process can already see.
