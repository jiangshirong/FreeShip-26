# FreeShip 26 v0.1.28: macOS build candidate

The base source snapshot matches the installed Windows development build, not the GitHub Latest release.
The verified files and a fingerprint of the Windows work binary are in FS26-BUILD-SNAPSHOT.json.
Platform-only edits are applied to an isolated build copy and reported with pre- and post-edit hashes.
The repository's public Windows and Linux distribution state is not changed by these builds.

Two DMGs are built and tested on native Apple Silicon and Intel runners (macOS 15, Qt 6.8.3).
They use the production per-architecture HTTPS update URLs under updates.freeship26.work.
The public feeds are read-only in CI. Replacement, rollback and restart are verified with a loopback fixture;
that does not deploy a public upgrade. The maker's Developer ID and Apple notarization are not used.
