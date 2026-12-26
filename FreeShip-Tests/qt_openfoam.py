"""Run the production FS26 OpenFOAM backend from an isolated model session."""
from __future__ import annotations

import argparse
from collections import Counter
import csv
import hashlib
import json
import math
import os
from pathlib import Path
from shutil import copyfile
import subprocess
import traceback

from private_desktop import require_private_desktop


ROOT = Path(__file__).resolve().parent
STAGES = ["geometry_export", "case_setup", "surface_check", "background_mesh",
          "hull_mesh", "mesh_check", "extended_mesh_check", "initial_fields",
          "mesh_preview", "solve", "force_extraction", "flow_fields", "line_sampling"]


def load(path: Path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def digest(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def check_runtime(runtime: Path):
    manifest = load(runtime / "openfoam-test-runtime.json")
    for relative, expected in manifest["source_sha256"].items():
        if digest(ROOT.parent / relative) != expected:
            raise RuntimeError(f"Stale OpenFOAM test build: {relative}")
    for relative, expected in manifest["binaries_sha256"].items():
        if digest(runtime / relative) != expected:
            raise RuntimeError(f"Unexpected OpenFOAM test binary or resource: {relative}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--runtime", type=Path)
    parser.add_argument("--model", type=Path)
    args = parser.parse_args()
    args.output.mkdir()
    cases = []
    report = {
        "scope": "Production ModelSession starts Qt background workers using native serial FoamWin 14.",
        "limitations": ["Transient smoke run. Hydrodynamic convergence and desktop UI are outside this suite."],
        "cases": cases,
    }

    def check(name, passed, **details):
        cases.append({"id": name, "status": "pass" if passed else "fail", **details})

    installation = os.environ.get("FREESHIP_TEST_OPENFOAM")
    if os.name != "nt" or not installation or not args.runtime or not args.model:
        cases.append({"id": "environment", "status": "not_run",
                      "reason": "Windows, FREESHIP_TEST_OPENFOAM, --runtime and a closed hull --model are required."})
    else:
        try:
            report["desktop"] = require_private_desktop()
            check_runtime(args.runtime)
            box = ROOT / "fixtures/parity-models/box.fbm"
            model_hash, box_hash = digest(args.model), digest(box)
            work = args.output / "cases"
            work.mkdir()
            env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
            with (args.output / "session.log").open("wb") as log:
                result = subprocess.run(
                    [args.runtime / "qt_openfoam_tests.exe", Path(installation).resolve(),
                     args.model, box, work],
                    env=env, stdout=log, stderr=subprocess.STDOUT, cwd=work,
                    creationflags=subprocess.CREATE_NO_WINDOW, timeout=240,
                )
            probe = load(work / "probe.json")
            report["probe"] = probe
            folders = {key: Path(probe[key]) for key in ("first", "repeat", "failed", "cancelled") if key in probe}
            outcomes = {key: load(folder / "run.json") for key, folder in folders.items()}
            report["runs"] = outcomes
            check("source-models-preserved", digest(args.model) == model_hash and digest(box) == box_hash)
            check("probe-completed", result.returncode == 0, probe_error=probe.get("probe_error"))
            if result.returncode == 0:
                check("invalid-mode-and-physical-settings-rejected", probe.get("invalid_requests_checked") == 8)
                for key in ("first", "repeat"):
                    data = outcomes[key]
                    folder = folders[key]
                    observed = data.get("completed_stages", [])
                    check(f"{key}-pipeline-completed", data["state"] == "completed" and observed == STAGES)
                    geometry = load(folder / "cfd_geometry/geometry_manifest.json")
                    stl = digest(folder / "constant/geometry/hull.stl")
                    check(f"{key}-retained-snapshot",
                          data["model"]["document_id"] == probe["initial_document_id"] != probe["later_document_id"]
                          and geometry["snapshot_fbm_sha256"] == data["model"]["snapshot_fbm_sha256"]
                          == digest(folder / "model/snapshot.fbm")
                          and geometry["checks"]["passed"] and geometry["artifact"]["sha256"] == stl)
                    check(f"{key}-mesh-and-solver-logs",
                          data["mesh"]["standard_passed"] and data["mesh"]["cells"] > 0
                          and (folder / data["mesh"]["extended_log"]).is_file()
                          and (folder / "logs/solve.log").read_text().strip().endswith("End"))
                    fields=data.get("flow_fields",{})
                    check(f"{key}-real-flow-fields", fields.get("time_s")==0.5 and
                          len(fields.get("frames",[]))>1 and
                          set(fields.get("surfaces",{}))=={"hull","freeSurface","longitudinal","waterline","transverse"} and
                          all((folder / path).is_file() and b"CELL_DATA" in (folder / path).read_bytes()
                              for path in fields["surfaces"].values()))
                    preview = data.get("mesh_preview", {}).get("surfaces", {})
                    check(f"{key}-mesh-probe-and-profile-artifacts",
                          all((folder / preview[name]).is_file() for name in ("hull", "concaveCells")) and
                          (folder / "postProcessing/waterProbes/0/height.dat").stat().st_size > 150 and
                          (folder / data.get("line_profile", "missing-profile")).is_file())
                    with (folder / "results/forces.csv").open(newline="", encoding="ascii") as file:
                        rows = list(csv.DictReader(file))
                    check(f"{key}-force-series", [float(row["time_s"]) for row in rows] == [i/40 for i in range(21)]
                          and all(math.isfinite(float(row["streamwise_force_N"]))
                                  and math.isclose(float(row["streamwise_force_N"]),
                                                   -float(row["pressure_fx_N"]) - float(row["viscous_fx_N"]),
                                                   rel_tol=1e-12, abs_tol=1e-9) for row in rows))
                names = [f"constant/polyMesh/{name}" for name in ("points", "faces", "owner", "neighbour", "boundary")]
                names.append("results/forces.csv")
                names.extend(outcomes["first"]["flow_fields"]["surfaces"].values())
                check("clean-runs-match", len(set(folders.values())) == len(folders) and
                      all(digest(folders["first"] / name) == digest(folders["repeat"] / name) for name in names))
                bad = outcomes["failed"]
                check("open-hull-stops-at-preflight", bad["state"] == "failed" and bad["stage"] == "geometry_export"
                      and bad["geometry"]["checks"]["boundary_edges"] > 0
                      and (folders["failed"] / bad["geometry"]["manifest"]).is_file()
                      and not (folders["failed"] / "logs/solve.log").exists())
                stopped = outcomes["cancelled"]
                check("live-solver-cancelled", stopped["state"] == "cancelled" and stopped["stage"] == "solve"
                      and probe["observed_cancelled_pid"] > 0 and "worker_pid" not in stopped
                      and (folders["cancelled"] / "logs/solve.log").is_file()
                      and not (folders["cancelled"] / "results/forces.csv").exists())
                if all(case["status"] == "pass" for case in cases):
                    # Retain this small regression baseline locally. The
                    # unified archive manages the larger run directories.
                    baseline = args.output / "baseline"
                    baseline.mkdir()
                    for relative in ("run.json", "results/forces.csv", "cfd_geometry/geometry_manifest.json",
                                     "logs/mesh_check.log", "logs/extended_mesh_check.log"):
                        source = folders["first"] / relative
                        copyfile(source, baseline / source.name)
                    report["local_baseline"] = str(baseline)
        except Exception:
            cases.append({"id": "execution", "status": "error", "reason": traceback.format_exc()})

    counts = Counter(case["status"] for case in cases)
    report["counts"] = {state: counts[state] for state in ("pass", "fail", "review", "not_run", "error")}
    report["status"] = next((state for state in ("error", "fail", "review", "not_run") if counts[state]), "pass")
    (args.output / "report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    return {"pass": 0, "fail": 1, "not_run": 2, "review": 2, "error": 3}[report["status"]]


if __name__ == "__main__":
    raise SystemExit(main())
