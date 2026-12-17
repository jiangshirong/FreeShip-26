# FreeShip 26 moving-disk reaction restraint

`fs26PropellerReaction` is a GPL-3.0-or-later OpenFOAM run-time selection module.
FreeShipQt starts the separately installed FoamWin solver. The solver loads this
library from the generated case. The library uses the force on the disk and
the moment about the disk centre from `rigidBodyPropellerDisk`. It adds the
moment arm about the case origin before the rigid-body integrator transforms
the spatial force to the body frame.

Build for the matching 64-bit FoamWin 14 serial runtime identified by
`14-cf21a6baebd5`. Use the
[source archive for the matching FoamWin revision](https://github.com/dhanninacs/foamWin/archive/cf21a6baebd583b2de39c7795b090d145a804afd.tar.gz)
and MinGW-w64 GCC 13 with the installed runtime DLLs. The source archive is
read directly to preserve case-sensitive OpenFOAM header names on Windows.

```powershell
python openfoam/build_reaction.py --source <FoamWin-source.tar.gz> --runtime <OpenFOAM-14> --compiler <g++.exe> --output <BuildDir>/openfoam/fs26PropellerReaction.dll
```

`build.ps1 -Deploy` copies the library, license, and corresponding source
from this build into the `openfoam` directory of the runtime. The moving-disk
solver requires both the library and the matching FoamWin runtime.

The OpenFOAM license is included in [COPYING](COPYING). The upstream types
are declared in the FoamWin source archive above.

## Background mesh preview

Use the same archive, runtime and compiler to build the optional `fs26BlockMesh.exe`.

```powershell
python openfoam/build_block_mesh.py --source <FoamWin-source.tar.gz> --runtime <OpenFOAM-14> --compiler <g++.exe> --output <BuildDir>/openfoam/fs26BlockMesh.exe
```

The builder uses the pinned upstream application and emits completed boundary
faces directly from their construction loop. With the FS26 view visible, the
process waits briefly at selected batches for the canvas to paint. With the view
hidden, the first missed acknowledgement disables further waits. The upstream
polyMesh write remains in the same application. The regular FoamWin application
is used when the optional executable is absent or its runtime build differs.
