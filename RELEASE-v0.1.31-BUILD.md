# FreeShip 26 v0.1.31 build inputs

Windows x64 and Linux x86_64 share version 0.1.31. Both support installing OpenFOAM 14 on demand. Windows uses FoamWin 14. Linux uses the amd64 OpenFOAM 14 package.

- Windows was built from the product sources at [3fd81dd](https://github.com/jiangshirong/FreeShip-26/commit/3fd81ddea1b745903ba7a556e2992fb0cdacff49). The Windows helper sources and build scripts are in [FreeShip-Qt/openfoam](FreeShip-Qt/openfoam).
- Linux stable revision 25 adds support for case paths containing spaces and non-ASCII characters. It uses the sources in this archive. The application ID, stable branch and repository URL are unchanged.
- Linux revision 24 and later read `/freeship/flatpak/stable/x86_64/latest-v2.json`. The original index is reserved for the one-time signing key migration. The Flatpak includes public key `D56A E076 73C4 4434 3B68 DD02 81A3 649E 0A0C 39CF`.
- The Apple Silicon and Intel downloads are unchanged from v0.1.28. See the [macOS build inputs](RELEASE-v0.1.28-BUILD.md).
