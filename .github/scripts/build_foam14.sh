#!/bin/bash
# Serial Foundation 14 with the macfoam Darwin port (macfoam v0.14.2).
set -eo pipefail
test "$(uname -m)" = "$1"
revision=827474245687c51af1ed01866845862b7e4b43a0
volume=/Volumes/FS26Foam
logs="$RUNNER_TEMP/foam-logs"
output="$RUNNER_TEMP/foam-output"
mkdir -p "$logs" "$output"
sw_vers
xcodebuild -version
hdiutil create -size 25g -type SPARSEBUNDLE -fs 'Case-sensitive APFS' -volname FS26Foam "$RUNNER_TEMP/foam.sparsebundle"
hdiutil attach -nobrowse "$RUNNER_TEMP/foam.sparsebundle"
cd "$volume"
git init -q OpenFOAM-14
cd OpenFOAM-14
git fetch --depth=1 -q https://github.com/macfoam/OpenFOAM-14.git "$revision"
git checkout -q --detach FETCH_HEAD
test "$(git rev-parse HEAD)" = "$revision"
git archive --prefix=OpenFOAM-14/ --format=tar.gz -o "$output/source.tar.gz" HEAD
# The upstream shell setup performs several optional environment checks.
set +e
source "$PWD/etc/bashrc" WM_MPLIB=dummy SCOTCH_TYPE=none ZOLTAN_TYPE=none ParaView_TYPE=none
set -e
test "$WM_OPTIONS" = darwin64ClangDPInt32Opt
test "$FOAM_MPI" = dummy
test "$SCOTCH_TYPE" = none
test "$ZOLTAN_TYPE" = none
mkdir -p "$FOAM_APPBIN"
export WM_NCOMPPROCS="$(sysctl -n hw.ncpu)"
export MACOSX_DEPLOYMENT_TARGET=15.0
export WM_QUIET_RULES=1
echo "Building $WM_OPTIONS for $1 with $WM_NCOMPPROCS workers"
save_failure() {
    tail -n 40 "$logs"/*.log || true
    if [ -d "$FOAM_LIBBIN" ]; then
        tar -czf "$logs/partial.tar.gz" etc COPYING "platforms/$WM_OPTIONS/bin" "platforms/$WM_OPTIONS/lib" || true
    fi
}
trap save_failure ERR
make -C wmake/src > "$logs/bootstrap.log" 2>&1
cache="$RUNNER_TEMP/foam-cache/partial.tar.gz"
if [ "$1" = x86_64 ] && [ -f "$cache" ]; then
    # This checkpoint contains the complete prefix before parallel/Allwmake.
    # Its source, compiler target and serial Pstream match this build.
    echo "bba16bc71c0930ae3a5736dbc6b5b3fff890c587799a55d100bf2ca40e3bc2a5  $cache" | shasum -a 256 -c -
    tar -xzf "$cache" "platforms/$WM_OPTIONS/lib"
    xcrun lipo "$FOAM_LIBBIN/libOpenFOAM.dylib" -verify_arch x86_64
    wmakeLnIncludeAll src > "$logs/includes.log" 2>&1
    grep -q '^parallel/Allwmake ' src/Allwmake
    awk '/^Pstream\/Allwmake / {skip=1} /^parallel\/Allwmake / {skip=0} !skip' src/Allwmake > src/Resume
    sh src/Resume > "$logs/libraries.log" 2>&1
else
    ./src/Allwmake > "$logs/libraries.log" 2>&1
fi
echo "Finished libraries"
./applications/modules/Allwmake > "$logs/modules.log" 2>&1
echo "Finished solver modules"
for tool in solvers/foamRun utilities/mesh/generation/{blockMesh,snappyHexMesh} \
    utilities/mesh/manipulation/checkMesh utilities/postProcessing/dataConversion/foamToVTK \
    utilities/postProcessing/foamPostProcess utilities/preProcessing/setWaves utilities/surface/surfaceCheck
do
    wmake -all "applications/$tool" >> "$logs/tools.log" 2>&1
done
for tool in blockMesh snappyHexMesh surfaceCheck checkMesh setWaves foamRun foamPostProcess foamToVTK
do
    "$FOAM_APPBIN/$tool" -help >> "$logs/commands.log" 2>&1
done
cp -R "$FOAM_TUTORIALS/incompressibleFluid/cavity" "$volume/cavity"
(
    cd "$volume/cavity"
    blockMesh > "$logs/mesh.log" 2>&1
    foamRun > "$logs/cavity.log" 2>&1
    test -s 10/U
)
tar -czf "$output/runtime.tar.gz" etc COPYING "platforms/$WM_OPTIONS/bin" "platforms/$WM_OPTIONS/lib"
shasum -a 256 "$output"/*.tar.gz
