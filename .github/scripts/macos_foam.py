# SPDX-License-Identifier: GPL-3.0-or-later
"""Relocate the serial macfoam build and exercise it from the copied DMG."""

import json
import math
import os
import re
import shutil
import subprocess
import tarfile
from pathlib import Path

from macos_candidate import ROOT, digest, dump, require, run

REVISION = "827474245687c51af1ed01866845862b7e4b43a0"
PLATFORM = Path("platforms/darwin64ClangDPInt32Opt")
TOOLS = ("blockMesh", "snappyHexMesh", "checkMesh", "surfaceCheck",
         "setWaves", "foamRun", "foamPostProcess", "foamToVTK")


# Foundation ships two distinct particle frameworks. A default macOS volume
# folds case, so the newer pair needs unambiguous install names before extraction.
LIBRARY_NAMES = {
    "libLagrangian.dylib": "libFS26Lagrangian.dylib",
    "libLagrangianFunctionObjects.dylib": "libFS26LagrangianFunctionObjects.dylib",
}


def install_runtime(resources, inputs, arch):
    locks = json.loads((ROOT / ".github/scripts/foam14-inputs.json").read_bytes())
    hashes = locks[arch]["sha256"]
    require(set(hashes) == {"runtime.tar.gz", "source.tar.gz"}, f"Incomplete solver lock for {arch}")
    for name, expected in hashes.items():
        require(digest(inputs / name) == expected, f"{arch} solver input mismatch: {name}")
    runtime = resources / "OpenFOAM-14"
    runtime.mkdir()
    library_paths = {}
    installed_names = set()
    with tarfile.open(inputs / "runtime.tar.gz") as tar:
        # Exclude link-time objects and static libraries.
        for member in tar:
            path = Path(member.name)
            if path.name.startswith("._"):
                continue
            if path.is_relative_to(PLATFORM / "lib") and path.suffix == ".dylib":
                target = path.with_name(LIBRARY_NAMES.get(path.name, path.name))
                require(member.isfile() and target.name.casefold() not in installed_names,
                        f"Invalid or duplicate solver library: {path}")
                installed_names.add(target.name.casefold())
                library_paths[path.name] = runtime / target
                member = member.replace(name=target.as_posix())
            if (path == Path("COPYING") or path.is_relative_to("etc")
                    or path.parent == PLATFORM / "bin" and path.name in TOOLS
                    or path.is_relative_to(PLATFORM / "lib") and path.suffix == ".dylib"):
                tar.extract(member, runtime, filter="data")
    platform = runtime / PLATFORM
    programs = [platform / "bin" / tool for tool in TOOLS]
    libraries = sorted(library_paths.values())
    require({"liblagrangian.dylib", "libLagrangian.dylib"} <= library_paths.keys(),
            "Missing case-distinct OpenFOAM libraries")
    require(all(tool.is_file() and os.access(tool, os.X_OK) for tool in programs), "Missing OpenFOAM tools")
    for library in ("libOpenFOAM", "libincompressibleVoFSolver", "libincompressibleFluidSolver",
                    "libwaves", "libsampling", "libforces", "dummy/libPstream"):
        require((platform / "lib" / (library + ".dylib")).is_file(), f"Missing {library}")
    for binary in programs + libraries:
        if binary.is_symlink():
            continue
        args = []
        links = run("otool", "-L", binary, capture=True)
        names = re.findall(r"^\s+(.+?) \(compatibility version ", links, re.M)
        if binary.suffix == ".dylib":
            args.extend(["-id", "@loader_path/" + binary.name])
            names = names[1:]
        for old in names:
            if old.startswith(("/usr/lib/", "/System/Library/")):
                continue
            # The serial build links dummy Pstream and the dummy decomposition
            # providers. Every other non-system import must resolve inside this build.
            dest = library_paths.get(Path(old).name)
            require(dest and dest.is_file(), f"Unresolved {old} in {binary}")
            relative = os.path.relpath(dest, binary.parent)
            args.extend(["-change", old, "@loader_path/" + relative])
        if args:
            run("install_name_tool", *args, binary)
    sources = resources / "licenses/OpenFOAM-14"
    sources.mkdir()
    shutil.copyfile(inputs / "source.tar.gz", sources / "OpenFOAM-14.tar.gz")
    shutil.copyfile(runtime / "COPYING", sources / "COPYING")
    if "archive" in locks[arch]:
        shutil.copyfile(ROOT / ".github/workflows/fs26-foam14.yml", sources / "runtime-preparation.yml")
    else:
        shutil.copyfile(ROOT / ".github/scripts/build_foam14.sh", sources / "build_foam14.sh")
    (sources / "SOURCE.txt").write_text(
        f"OpenFOAM Foundation 14, macfoam Darwin port\nhttps://github.com/macfoam/OpenFOAM-14/tree/{REVISION}\n"
        "Serial, double precision, 32-bit labels. Source and packaging instructions are in this directory.\n"
        "FreeShip relocates the native dependencies and signs the packaged binaries.\n",
        encoding="utf-8")
    dump(runtime / "build.json", {"architecture": arch, "commit": REVISION, **locks[arch]})


def solve_from_app(contents, sample, evidence, temp, env):
    out = temp / "foam-results"
    artifacts = evidence / "openfoam"
    artifacts.mkdir()
    request = artifacts / "request.json"
    second = temp / "second.fbm"
    shutil.copyfile(sample, second)
    before = digest(sample)
    # Leave the runtime unset. The installed app must discover its own tools.
    inputs = {"model": str(sample), "open_box": str(second),
              "acceptance": {"speed_m_per_s": 1.5, "duration_s": 0.012, "step_s": 0.002,
                             "draft_m": 2.0, "window_start_s": 0, "field_interval_steps": 2,
                             "wall_timeout_s": 600, "flow_model": "laminar"}}
    dump(request, inputs)
    try:
        with (artifacts / "application.log").open("w") as log:
            run(contents / "MacOS/FreeShipQt", "--verify-openfoam", request, out, cwd=temp,
                env={**env, "QT_QPA_PLATFORM": "cocoa"}, stdout=log, stderr=subprocess.STDOUT, timeout=720)
    finally:
        for pattern in ("report.json", "views/*.png", "benchmark-*.csv", "benchmark-*.vtk",
                        "*/*/run.json", "*/*/logs/*.log", "*/*/results/forces.csv",
                        "*/*/system/controlDict", "*/*/cfd_geometry/geometry_manifest.json"):
            for path in out.glob(pattern):
                dest = artifacts / path.relative_to(out)
                dest.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(path, dest)
    report = json.loads((out / "report.json").read_bytes())
    passed = {case["name"] for case in report["cases"] if case["status"] == "pass"}
    required = {"openfoam-menu-action", "benchmark-solve-completed", "benchmark-request-matches-result",
                "benchmark-saved-flow", "benchmark-mesh-view", "benchmark-reopen-case",
                "benchmark-vtk-export", "benchmark-csv-export", "benchmark-resistance-curve"}
    require(required <= passed, f"Missing solver checks: {required - passed}")
    case = Path(report["artifacts"]["case_path"])
    status = json.loads((case / "run.json").read_bytes())
    require(status["state"] == "completed" and digest(sample) == before, "Incomplete run or changed model")
    runtime = status["runtime"]
    require(Path(runtime["project_directory"]).samefile(contents / "Resources/OpenFOAM-14"),
            "Solver did not run from the copied application")
    require(runtime["build"] == "14-" + REVISION[:12], f"Unexpected solver build: {runtime}")
    source = case / status["results"]["force_source"]
    rows = [list(map(float, line.replace("(", " ").replace(")", " ").split()))
            for line in source.read_text().splitlines() if line.strip() and not line.lstrip().startswith("#")]
    require(len(rows) >= 6 and math.isclose(rows[-1][0], 0.012)
            and all(len(row) == 13 and all(map(math.isfinite, row)) for row in rows), "Invalid native loads")
    frames = status["flow_fields"]["frames"]
    require(len(frames) == 3 and all(math.isclose(frame["time_s"], i * 0.004)
            and (case / frame["surfaces"]["hull"]).stat().st_size > 0
            for i, frame in enumerate(frames, 1)), "Incomplete saved frames")
    shutil.copyfile(source, artifacts / "native-forces.dat")
    return {"runtime": runtime, "steps": 6, "frame_times_s": [frame["time_s"] for frame in frames],
            "samples": len(rows), "mesh": status["mesh"], "passed": sorted(passed)}
