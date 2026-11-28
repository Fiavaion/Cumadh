# Security policy

## Supported versions

Cumadh is pre-release. Only the current `main` branch receives fixes.

## Reporting a vulnerability

Please report it privately, not in a public issue:

1. Open the repository's **Security** tab on GitHub.
2. Choose **Report a vulnerability**.
3. Describe the problem, how to reproduce it, and the file that triggers it if there is one.

You should get a reply within two weeks. Please give us a reasonable time to fix the problem
before you publish details.

## What counts

Cumadh is a desktop application that opens files from other people, so the reports of most
interest are those where a crafted file (a `.cumadh` project, an OBJ, FBX, PLY or STL mesh,
an image or a stamp) makes Cumadh run code, write outside the folders it should, or corrupt
other files. Problems in the installer and in crash recovery also count.

A crash or hang on a malformed file is a bug worth fixing, but unless it can be turned into
one of the above it can go in a normal public issue.
