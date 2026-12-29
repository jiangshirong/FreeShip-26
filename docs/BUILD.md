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

### Maintaining the two macOS disk images

Keep shared macOS code, translations, tests and [packaging tools](../.github/scripts/) on `main`. When importing a new Windows or Linux source snapshot, review changes against `main` so the import preserves the Apple build targets, updater, OpenFOAM integration and CI. The native build compiles the checked-in sources directly. Applying the old updater patch again would duplicate these changes.

1. **Start from the release.** Fetch the release tags and history. Create a temporary branch named `build/macos-vX.Y.Z-YYYYMMDD` from the matching release tag. For a tag predating this workflow, include the reviewed macOS integration from `main` and check the complete diff against the release. The branch version must match `$windowsReleaseVersion` in `FreeShip-Qt/build.ps1`. Use a clean checkout. Run `python3 -B .github/scripts/macos_candidate.py verify-source` before building.
2. **Check OpenFOAM inputs.** The [lock file](../.github/scripts/foam14-inputs.json) identifies the Actions run and SHA-256 of both `runtime.tar.gz` and `source.tar.gz` for each CPU. If either artifact has expired or the solver has changed, dispatch [FS26 native OpenFOAM 14](../.github/workflows/fs26-foam14.yml) on the temporary branch. It extracts the pinned arm64 libraries on a case-sensitive volume and builds the Intel tools from source. Review the upstream revision and archive, download both artifacts, compare the inner file hashes with the job logs, then commit the reviewed run IDs and hashes together. Keep verified copies outside Actions. Its artifacts expire after 30 days.
3. **Build and verify.** Dispatch [FS26 macOS DMG](../.github/workflows/fs26-macos.yml) on that branch. Both workflows are manual and have read-only repository permissions. Each native runner verifies the tag ancestry and checked-out commit, records a file inventory, builds the application and tests the copied DMG. Review both verification reports, including the export icons, actual OpenFOAM solve, update checks and isolated upgrade. Record the build commit, run URL, toolchains, SHA-256 and any remaining manual checks. The candidates use ad hoc signing and have no Apple notarization.
4. **Publish and archive.** Publish approved DMGs to the intended Release and update channel separately. Check the public download hashes and signed manifests for both CPUs. Preserve the exact build commit, source inventories, solver inputs, binaries, checksums and verification reports. Keep signing credentials outside Git and Actions.
5. **Retire the branch.** Merge reusable changes into `main` and preserve the actual shipped commit in its ancestry. A squash alone can lose the source reference embedded in the DMG. Verify with `git merge-base --is-ancestor <shipped-commit> origin/main` after fetching. Check that no jobs, open pull requests, download URLs or update feeds need the temporary branch. Confirm the remote tip still matches the reviewed commit, delete only that branch with an explicit lease, then recheck the source links, downloads and feeds. Future builds start from the next release and need no historical build branches.
