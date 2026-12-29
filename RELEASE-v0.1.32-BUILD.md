# FreeShip 26 v0.1.32 build inputs

Windows x64 and Linux x86_64 use the sources and language catalogs at [v0.1.32](https://github.com/jiangshirong/FreeShip-26/tree/v0.1.32).

The refreshed v0.1.32 DMGs for Apple Silicon and Intel require macOS 15 or later. They include the in-app updater and a native serial OpenFOAM 14 runtime. See the [exact build sources](https://github.com/jiangshirong/FreeShip-26/tree/50248fb9bca7ce431f2187eb6ca43e6cb6c06427), [dual-architecture build](https://github.com/jiangshirong/FreeShip-26/actions/runs/52468513979) and [current macOS build instructions](docs/BUILD.md#maintaining-the-two-macos-disk-images).

The Linux update origin uses the stable branch and the v2 application update index. Systems running v0.1.30 or earlier need to install a current Flatpak manually once to import the current signing key.
