# FreeShip 26 v0.1.31 build inputs

Windows x64 and Linux x86_64 use version 0.1.31. The Linux Flatpak uses stable revision 25. The Linux-only updater was rebuilt separately to read the new index at `/freeship/flatpak/stable/x86_64/latest-v2.json`. The original index is reserved for migration instructions. The Flatpak application ID, branch and repository URL are unchanged.

The Linux signing key fingerprint is `D56A E076 73C4 4434 3B68 DD02 81A3 649E 0A0C 39CF`. The public key is embedded in the bundle. OpenFOAM 14 is an optional component. Windows uses FoamWin 14 and Linux uses the amd64 OpenFOAM 14 package. The Windows OpenFOAM helper sources and build scripts are in [FreeShip-Qt/openfoam](FreeShip-Qt/openfoam).

The Apple Silicon and Intel downloads are unchanged from v0.1.28. See the [macOS build inputs](RELEASE-v0.1.28-BUILD.md).
