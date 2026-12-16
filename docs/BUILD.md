# Build FreeShip 26

For ready-to-use packages, see [Download and install](../README.md#fs26-install).

## Before you start

Run the commands from the repository root. Keep `FreeShip-Qt` and `FreeShip-Tests` side by side. CMake reads sources from both directories. To reproduce an older build, check out its tag and consult the build notes in that revision.

Use CMake 3.24 or newer, Ninja, Python 3, a C++17 compiler and Qt 6.8 or newer with Widgets, OpenGL, Print Support and Network. The examples use Qt 6.8.3. Adjust Qt paths for your installation.

## Windows x64

Use PowerShell with the Qt MinGW 13.1 toolchain on PATH.

```powershell
cmake -S FreeShip-Qt -B build/windows -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="C:/Qt/6.8.3/mingw_64"
cmake --build build/windows --target FreeShipQt FreeShipDocumentService FreeShipNativeLinesplan FreeShipGeometryExport
```

The binaries are in `build/windows`. A distributable installation also needs the Qt libraries, plugins, language catalogs and runtime data. See the [Windows packaging script](../FreeShip-Qt/build-installer.ps1).

## Linux x86_64

Install the Qt development packages and iconv development headers for your distribution. If you installed Qt separately, pass its prefix with `-DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.3/gcc_64`.

```sh
cmake -S FreeShip-Qt -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux --target FreeShipQt FreeShipDocumentService FreeShipNativeLinesplan FreeShipGeometryExport
```

For a Flatpak build, use a separate build directory and configure with `-DFS26_FLATPAK=ON`. The [stable bundle script](../FreeShip-Qt/tools/flatpak/build-stable-bundle.sh) also requires a verified base repository, a base commit, version and revision settings, and signing credentials. The older `tools/flatpak/build.sh` downloads a pinned test release.

## macOS

For a native development build on Apple Silicon, install the Xcode command line tools and Qt for macOS. Run these commands in an arm64 shell with native Python.

```sh
export CMAKE_PREFIX_PATH="$HOME/Qt/6.8.3/macos"
python3 FreeShip-Qt/tools/macos/build_native.py
```

The [development script](../FreeShip-Qt/tools/macos/build_native.py) targets macOS 15 and writes to `FreeShip-Qt/build/macos-arm64-native`. It requires the bridge themes and locale data under `FreeShip-Qt/runtime-data/bridge` or `FreeShip-Qt/dist/bridge`.

For Intel and Apple Silicon disk images, follow the [dual-architecture build workflow](https://github.com/jiangshirong/FreeShip-26/blob/38bc4c9d2f3d56566d011f0043739a29abb2ca40/.github/workflows/fs26-macos-028.yml) for the [macOS release source](https://github.com/jiangshirong/FreeShip-26/tree/38bc4c9d2f3d56566d011f0043739a29abb2ca40). It stages the platform patches before compiling on each native architecture, then packages and verifies the DMGs.
