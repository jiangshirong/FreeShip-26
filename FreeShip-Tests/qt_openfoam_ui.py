"""Use the working application's OpenFOAM action on a non-input desktop."""
import argparse
import csv
import hashlib
import json
import math
import os
import re
import struct
from pathlib import Path
from shutil import copy2
import traceback

import qt_migration as migration
from qt_hydrostatics import verify_report_runtime


def check_propulsion(report, workflow, case, acceptance):
    """Independently align the native disk and hull loads and check the exported values."""
    record = json.loads((case / "run.json").read_text(encoding="utf-8"))
    if record["state"] != "completed":
        report.case("propulsion-native-loads", status="not_run", reason="The solver did not complete.")
        return
    summary = record["propulsion"]

    def native(relative):
        text = (case / relative).read_text(encoding="ascii")
        return [tuple(map(float, line.replace("(", " ").replace(")", " ").split()))
                for line in text.splitlines() if line.strip() and not line.lstrip().startswith("#")]

    disk = native(summary["source"])
    hull = {row[0]: row for row in native(record["results"]["force_source"])}
    with (case / summary["csv"]).open(newline="", encoding="ascii") as stream:
        reader = csv.reader(stream)
        next(reader)
        rows = [tuple(map(float, row)) for row in reader]

    def same(value, expected):
        return math.isclose(value, expected, abs_tol=1e-7, rel_tol=2e-6)

    aligned = len(disk) == len(rows) >= 4
    for source, row in zip(disk, rows):
        force = hull.get(row[0])
        if not force:
            aligned = False
            break
        resistance = -force[1] - force[4]
        expected = (source[0], source[10], resistance, source[10] - resistance, source[13], source[2])
        aligned &= len(row) == len(expected) and all(same(a, b) for a, b in zip(row, expected))
    report.case("propulsion-native-loads", aligned and all(row[1] > 0 for row in rows))

    conditions = dict(acceptance["propeller_disk"])
    if "propeller_rpm_range" in acceptance:
        conditions["rpm"] = check_rpm_search(report, case, record, acceptance, rows, native, same)
    report.case("propulsion-parameters-persisted", record["conditions"]["propeller_disk"] == conditions)
    n = conditions["rpm"] / 60
    diameter = conditions["diameter_m"]
    scale = 998.2 * n * n * diameter**4
    report.case("propulsion-disk-force-finite-and-nontrivial", len(rows) >= 4 and all(
        0.5 * src[6] * scale < row[1] < 1.5 * src[6] * scale for src, row in zip(disk, rows)),
        observed={"nominal_thrust_range_N": [min(src[6] for src in disk) * scale, max(src[6] for src in disk) * scale]})
    if "curve" in conditions:
        check_open_water(report, workflow, case, summary, conditions, disk, acceptance, same)

    tail_start = math.nextafter(rows[-1][0] * 0.75, 0)
    tail = [row for row in rows if row[0] >= tail_start]
    def average(column):
        return math.fsum((a[column] + b[column]) * (b[0] - a[0]) / 2 for a, b in zip(tail, tail[1:])) / (tail[-1][0] - tail[0][0])

    if len(tail) >= 4:
        thrust, resistance = average(1), average(2)
        peak = max(abs(row[3]) for row in tail)
        balance = ("balanced" if min(thrust, resistance) > 0 and peak <= 0.05 * max(thrust, resistance)
                   else "unbalanced")
        if "curve" in conditions and any(outside_curve(conditions["curve"], src) for src in disk if src[0] >= tail_start):
            balance = "curve_out_of_range"
        report.case("propulsion-balance-recomputed", summary["balance"] == balance and
                    same(summary["mean_thrust_N"], thrust) and same(summary["mean_resistance_N"], resistance) and
                    same(summary["mean_net_N"], thrust - resistance) and same(summary["peak_net_N"], peak),
                    observed=summary)
    else:
        report.case("propulsion-balance-recomputed", summary["balance"] == "insufficient")

    if "expected_balance" in acceptance:
        report.case("propulsion-expected-balance", summary["balance"] == acceptance["expected_balance"],
                    observed=summary["balance"])

    original = workflow / "benchmark-propulsion.csv"
    reopened = workflow / "benchmark-propulsion-reopened.csv"
    report.case("propulsion-export-matches-after-reopen", original.is_file() and reopened.is_file() and
                original.read_bytes() == reopened.read_bytes())


def outside_curve(points, native_row):
    return any(value < points[0][0] or value > points[-1][0] for value in native_row[2:4])


def check_open_water(report, workflow, case, summary, conditions, disk, acceptance, same):
    points = conditions["curve"]

    def interpolated(advance, column):
        if advance <= points[0][0]:
            return points[0][column]
        for a, b in zip(points, points[1:]):
            if advance <= b[0]:
                return a[column] + (b[column] - a[column]) * (advance - a[0]) / (b[0] - a[0])
        return points[-1][column]

    native_matches = all(same(row[column + 5], interpolated(row[3], column))
                         for row in disk for column in (1, 2))
    if not acceptance.get("expect_curve_outside", False):
        native_matches &= max(row[6] for row in disk) - min(row[6] for row in disk) > 1e-6
    report.case("openwater-native-coefficients-match-corrected-advance", native_matches,
                observed={name: [min(row[i] for row in disk), max(row[i] for row in disk)]
                          for name, i in (("J", 2), ("J_corrected", 3), ("KT", 6), ("KQ", 7))})
    with (case / summary["coefficients_csv"]).open(newline="", encoding="ascii") as stream:
        exported = list(csv.DictReader(stream))
    outside = [row for row in disk if outside_curve(points, row)]
    tail_start = math.nextafter(disk[-1][0] * 0.75, 0)
    outside_tail = sum(row[0] >= tail_start for row in outside)
    report.case("openwater-sample-flags-and-coefficient-csv", len(exported) == len(disk) and all(
        all(same(float(row[name]), native[i]) for name, i in (("time_s", 0), ("advance_ratio", 2),
            ("corrected_advance_ratio", 3), ("kt", 6), ("kq", 7))) and
        int(row["outside_curve"]) == outside_curve(points, native) for row, native in zip(exported, disk))
        and summary["outside_curve_samples"] == len(outside)
        and summary["outside_curve_window_samples"] == outside_tail
        and bool(outside_tail) == acceptance.get("expect_curve_outside", False))
    charts = {
        "coefficients": (("推力系数 KT", 6), ("转矩系数 KQ", 7)),
        "advance": (("进速比 J", 2), ("修正进速比", 3)),
    }
    exports_match = True
    for chart, series in charts.items():
        original = workflow / f"benchmark-propeller-{chart}.csv"
        reopened = workflow / f"benchmark-propeller-{chart}-reopened.csv"
        if not original.is_file() or not reopened.is_file():
            exports_match = False
            continue
        with original.open(encoding="utf-8", newline="") as stream:
            chart_rows = list(csv.DictReader(stream))
        exports_match &= original.read_bytes() == reopened.read_bytes()
        for name, column in series:
            values = [row for row in chart_rows if row["series"] == name]
            exports_match &= len(values) == len(disk) and all(
                same(float(row["time_s"]), native[0]) and same(float(row["value"]), native[column])
                for row, native in zip(values, disk))
    report.case("openwater-ui-exports-match-native-and-reopen", exports_match)


def check_rpm_search(report, case, record, acceptance, final_rows, native, same):
    search = record["propeller_rpm_search"]
    trials = search["trials"]
    selected = search["selected_rpm"]
    expected = acceptance["expected_rpm_trials"]
    report.case("propulsion-search-bracket-and-selection",
                record["conditions"]["propeller_rpm_range"] == acceptance["propeller_rpm_range"]
                and [point["rpm"] for point in trials] == expected
                and selected == acceptance["expected_rpm"]
                and search["outcome"] == acceptance["expected_search_outcome"], observed=search)
    stages = record["completed_stages"]
    report.case("propulsion-search-mesh-once", all(stages.count(stage) == 1 for stage in
                ("background_mesh", "hull_mesh", "initial_fields", "propeller_rpm_search")))
    selected_trial = next(point for point in trials if point["rpm"] == selected)
    valid = True
    for point in trials:
        disk = native(point["source"])
        hull = {row[0]: row for row in native(point["force_source"])}
        loaded = [(row[0], row[10], -hull[row[0]][1] - hull[row[0]][4]) for row in disk]
        window = [row for row in loaded if row[0] >= math.nextafter(final_rows[-1][0] * 0.75, 0)]
        duration = window[-1][0] - window[0][0]
        thrust, resistance = [math.fsum((a[i] + b[i]) * (b[0] - a[0]) / 2
                                      for a, b in zip(window, window[1:])) / duration for i in (1, 2)]
        peak = max(abs(t - r) for _, t, r in window)
        balance = ("balanced" if min(thrust, resistance) > 0 and peak <= 0.05 * max(thrust, resistance)
                   else "unbalanced")
        if "curve" in acceptance["propeller_disk"]:
            points = acceptance["propeller_disk"]["curve"]
            if any(outside_curve(points, row) for row in disk if row[0] >= window[0][0]):
                balance = "curve_out_of_range"
            valid &= (case / point["coefficients_csv"]).is_file()
        valid &= (len(window) >= 4 and same(point["mean_net_N"], thrust - resistance)
                  and same(point["peak_net_N"], peak) and point["balance"] == balance
                  and (case / point["log"]).read_text(encoding="ascii").strip().endswith("End"))
    report.case("propulsion-search-native-trial-loads", valid)
    dictionary = (case / "constant/fvModels").read_text(encoding="ascii")
    speed = re.search(r"^\s*n\s+([^;]+);", dictionary, re.MULTILINE)
    report.case("propulsion-search-publishes-selected-trial",
                (case / selected_trial["csv"]).read_bytes() == (case / record["propulsion"]["csv"]).read_bytes()
                and (case / selected_trial["source"]).read_bytes() == (case / record["propulsion"]["source"]).read_bytes()
                and speed is not None and same(float(speed[1]) * 60, selected))
    return selected


def check_incidence_loads(report, workflow, case, acceptance):
    """Compare the displayed/exported time series to native OpenFOAM vectors."""
    record = json.loads((case / "run.json").read_text(encoding="utf-8"))
    if record["state"] != "completed":
        report.case("incidence-load-vectors", status="not_run", reason="The solver did not complete.")
        return
    angle = acceptance.get("incidence_deg", 0)
    geometry_dir = case / "cfd_geometry"
    geometry = json.loads((geometry_dir / "geometry_manifest.json").read_text(encoding="utf-8"))
    transformed = (geometry_dir / "hull.stl").read_bytes()
    report.case("incidence-geometry-provenance",
                record["conditions"].get("incidence_deg") == angle
                and geometry.get("rotation_about_z_deg", 0) == angle
                and geometry["artifact"]["sha256"] == hashlib.sha256(transformed).hexdigest()
                and (case / "constant/geometry/hull.stl").read_bytes() == transformed)

    native_path = case / record["results"]["force_source"]
    native = [tuple(map(float, line.replace("(", " ").replace(")", " ").split()))
              for line in native_path.read_text(encoding="utf-8").splitlines()
              if line.strip() and not line.lstrip().startswith("#")]
    report.data["incidence_loads"] = {"angle_deg": angle}
    for name, unit, columns, sign in (("force", "N", (1, 4), -1), ("lateral-lift", "N", (2, 5), 1),
                                       ("yaw-moment", "N·m", (9, 12), 1)):
        expected = [(row[0], sign * (row[columns[0]] + row[columns[1]])) for row in native]
        def matches(path):
            if not path.is_file():
                return False
            with path.open(encoding="utf-8", newline="") as stream:
                data = list(csv.DictReader(stream))
            return len(data) == len(expected) and all(
                entry["unit"] == unit and float(entry["time_s"]) == time
                and math.isclose(float(entry["value"]), value, rel_tol=1e-12, abs_tol=1e-10)
                for entry, (time, value) in zip(data, expected))

        report.case(f"incidence-{name}-matches-openfoam", matches(workflow / f"benchmark-{name}.csv"))
        if name != "force":
            report.case(f"incidence-{name}-reopen-matches-openfoam",
                        matches(workflow / f"benchmark-{name}-reopened.csv"))
        start = acceptance["window_start_s"]
        area = 0.0
        for (t0, v0), (t1, v1) in zip(expected, expected[1:]):
            if t1 <= start:
                continue
            lower = max(t0, start)
            at_lower = v0 + (v1 - v0) * (lower - t0) / (t1 - t0)
            area += 0.5 * (at_lower + v1) * (t1 - lower)
        report.data["incidence_loads"][name] = {"samples": len(expected), "last": expected[-1][1],
                                                "window_mean": area / (expected[-1][0] - start)}




def buoyancy_from_surface(stl, waterline, water_density, air_density):
    """Integrate phase volumes and X moments on either side of a plane."""
    data = stl.read_bytes()
    facets = list(struct.iter_unpack("<12fH", memoryview(data)[84:]))
    mass = moment = 0.0
    for side, density in ((-1, water_density), (1, air_density)):
        volumes, moments = [], []
        for facet in facets:
            triangle = [(facet[i], facet[i+1], facet[i+2]-waterline) for i in (3, 6, 9)]
            clipped = []
            for a, b in zip(triangle, triangle[1:] + triangle[:1]):
                inside, next_inside = side*a[2] >= 0, side*b[2] >= 0
                if inside:
                    clipped.append(a)
                if inside != next_inside:
                    t = a[2] / (a[2]-b[2])
                    clipped.append((a[0]+t*(b[0]-a[0]), a[1]+t*(b[1]-a[1]), 0.0))
            for b, c in zip(clipped[1:], clipped[2:]):
                a = clipped[0]
                nz_area = ((b[0]-a[0])*(c[1]-a[1]) - (b[1]-a[1])*(c[0]-a[0])) / 2
                sum_z = a[2]+b[2]+c[2]
                sum_x = a[0]+b[0]+c[0]
                diagonal = a[0]*a[2]+b[0]*b[2]+c[0]*c[2]
                # Integrate div((0, 0, z)) and div((0, 0, x*z)).
                # On the flat cap z is zero, so it has no flux.
                volumes.append(nz_area*sum_z/3)
                moments.append(nz_area*(sum_x*sum_z+diagonal)/12)
        mass += density*math.fsum(volumes)
        moment += density*math.fsum(moments)
    return mass, moment/mass


def vtk_points(path):
    _, points = path.read_text(encoding="ascii").split("\nPOINTS ", 1)
    declaration, payload = points.split("\n", 1)
    count = int(declaration.split()[0])
    values = list(map(float, payload.split("\nPOLYGONS ", 1)[0].split()))
    if len(values) != 3*count:
        raise ValueError(f"Invalid VTK point count in {path}")
    return list(zip(values[::3], values[1::3], values[2::3]))


def openfoam_mesh_list(data, value_type, width):
    """Read a native list from FoamWin, whose binary fields are LSB DP/Int32."""
    count = re.search(rb"(\d+)\s*\(", data)
    if not count:
        raise ValueError("Missing OpenFOAM list size.")
    size = int(count[1])
    if b"format      binary;" in data or re.search(rb"\bformat\s+binary;", data):
        return struct.unpack_from(f"<{size*width}{value_type}", data, count.end())
    end = data.index(b")", count.end()) if width == 1 else data.index(b"\n)", count.end())
    payload = data[count.end():end].replace(b"(", b" ").replace(b")", b" ")
    values = tuple(map(int if value_type == "i" else float, payload.split()))
    if len(values) != size*width:
        raise ValueError("Invalid OpenFOAM list length.")
    return values


def check_moving_disk(report, case, record, acceptance, time, heave, pitch):
    """Compare the native disk-point zone against the rigid transform of the hull."""
    geometry = case / "constant/polyMesh"
    zones = (geometry / "pointZones").read_bytes()
    entry = zones.split(b"fs26DiskPoints", 1)[-1].split(b"pointLabels", 1)[-1]
    # Binary format is declared in the file header, outside the zone entry.
    header = zones.split(b"}", 1)[0]
    indices = openfoam_mesh_list(header + b"}\n" + entry, "i", 1)
    initial = openfoam_mesh_list((geometry / "points").read_bytes(), "d", 3)
    moving_file = case / f"{time:g}/polyMesh/points"
    moved = openfoam_mesh_list(moving_file.read_bytes(), "d", 3)
    cx, cy, cz = acceptance["centre_of_mass_m"]
    disk_x, disk_y, disk_z = acceptance["propeller_disk"]["centre_m"]
    dictionary = (case / "constant/fvModels").read_text(encoding="ascii")
    centre = re.search(r"\bcentre\s*\(([^)]+)\)", dictionary)
    model_centre = tuple(map(float, centre[1].split())) if centre else ()
    mesh_motion = (case / "constant/dynamicMeshDict").read_text(encoding="ascii")
    solve = (case / "logs/solve.log").read_text(encoding="utf-8", errors="replace")
    reaction = re.search(r"FS26 propeller reaction: centre \(([^)]+)\) force \(([^)]+)\)"
                         r" disk moment \(([^)]+)\) case moment \(([^)]+)\)", solve)
    if reaction:
        centre, force, local, actual = [tuple(map(float, field.split())) for field in reaction.groups()]
        x, y, z = centre
        fx, fy, fz = force
        expected = tuple(a+b for a, b in zip(local, (y*fz-z*fy, z*fx-x*fz, x*fy-y*fx)))
        report.case("moving-propeller-reaction-moment-about-case-origin",
            math.dist(expected, actual) < 0.002 and abs(fx) > 1,
            observed={"centre_m": centre, "force_N": force, "disk_moment_N_m": local,
                      "case_moment_N_m": actual, "recomputed_moment_N_m": expected})
    else:
        report.case("moving-propeller-reaction-moment-about-case-origin", False)
    report.case("moving-propeller-attached-native-model", len(model_centre) == 3 and
        all(math.isclose(x, y, abs_tol=1e-10) for x, y in zip(model_centre, (disk_x-cx, disk_y-cy, disk_z-cz)))
        and "rigidBodyPropellerDisk" in dictionary and "type fs26PropellerReaction;" in mesh_motion
        and "Loading FS26 propeller reaction about the case origin" in solve
        and not record["conditions"].get("propeller_rpm_range"))
    radians = math.radians(pitch)
    sin, cos = math.sin(radians), math.cos(radians)
    errors, displacements = [], []
    for index in indices:
        x, y, z = initial[3*index:3*index+3]
        dx, dz = x-cx, z-cz
        expected = (cx+cos*dx-sin*dz, y, cz+heave+sin*dx+cos*dz)
        actual = moved[3*index:3*index+3]
        errors.append(math.dist(expected, actual))
        displacements.append(math.dist((x,y,z), actual))
    maximum_error = max(errors, default=math.inf)
    displacement = max(displacements, default=0)
    report.case("moving-propeller-zone-follows-hull", len(set(indices)) == len(indices) > 0
        and displacement > 2e-5 and maximum_error < 2e-5, observed={
            "points": len(indices), "max_error_m": maximum_error, "max_displacement_m": displacement})


def check_hull_motion(report, workflow, case, acceptance):
    """Check native motion, the exported curves, and the constrained axes."""
    record = json.loads((case / "run.json").read_text(encoding="utf-8"))
    if record["state"] != "completed":
        report.case("hull-motion-native-state", status="not_run", reason="The solver did not complete.")
        return
    motion = record["motion"]
    native = [tuple(map(float, line.replace("(", " ").replace(")", " ").split()))
              for line in (case / motion["source"]).read_text(encoding="utf-8").splitlines()
              if line.strip() and not line.lstrip().startswith("#")]
    cx, cy, cz = acceptance["centre_of_mass_m"]
    report.case("hull-motion-four-axes-locked", len(native) > 1 and all(
        len(row) == 13 and all(map(math.isfinite, row))
        and math.isclose(row[1], cx, abs_tol=1e-8) and math.isclose(row[2], cy, abs_tol=1e-8)
        and all(abs(row[index]) <= 1e-8 for index in (4, 6, 7, 8, 10, 12)) for row in native))
    expected = [(row[0], row[3] - cz, row[5], row[9]) for row in native]
    with (case / motion["csv"]).open(encoding="utf-8", newline="") as stream:
        values = [(float(row["time_s"]), float(row["heave_m"]), float(row["pitch_deg"]),
                   float(row["heave_velocity_m_s"])) for row in csv.DictReader(stream)]
    report.case("hull-motion-native-state", len(expected) == motion["samples"] and values == expected
                and all(a[0] < b[0] for a, b in zip(expected, expected[1:]))
                and math.isclose(expected[-1][0], acceptance["duration_s"], abs_tol=1e-6))
    report.case("hull-motion-parameters-persisted", record["conditions"]["speed_m_per_s"] == acceptance["speed_m_per_s"]
                and record["conditions"]["hull_motion"] == {name: acceptance[name]
                    for name in ("mass_kg", "centre_of_mass_m", "pitch_inertia_kg_m2")})
    for name, unit, index in (("heave", "m", 1), ("pitch", "°", 2)):
        for suffix in ("", "-reopened"):
            path = workflow / f"benchmark-{name}{suffix}.csv"
            if path.is_file():
                with path.open(encoding="utf-8", newline="") as stream:
                    rows = list(csv.DictReader(stream))
            else:
                rows = []
            report.case(f"hull-motion-{name}{suffix}-matches-native", len(rows) == len(expected) and all(
                entry["unit"] == unit and float(entry["time_s"]) == row[0] and float(entry["value"]) == row[index]
                for entry, row in zip(rows, expected)))
    report.data["hull_motion"] = {"samples": len(native), "final_heave_m": expected[-1][1],
                                  "final_pitch_deg": expected[-1][2]}
    conditions = record["conditions"]
    buoyancy, cbx = buoyancy_from_surface(case / "cfd_geometry/hull.stl", conditions["waterline_z_m"],
                                         conditions["water_density_kg_per_m3"], conditions["air_density_kg_per_m3"])
    report.data["hull_motion"].update(hydrostatic_mass_kg=buoyancy, hydrostatic_centre_of_buoyancy_x_m=cbx)
    frames = record["flow_fields"]["frames"]
    first, last = frames[0], frames[-1]
    a, b = [next(row for row in expected if math.isclose(row[0], frame["time_s"], abs_tol=1e-10))
            for frame in (first, last)]
    before, after = [vtk_points(case / frame["surfaces"]["hull"]) for frame in (first, last)]
    # Positive pitch moves a point forward of the centre of mass upwards.
    angle = math.radians(b[2] - a[2])
    sin, cos = math.sin(angle), math.cos(angle)
    displacements = []
    for (x0, y0, z0), (x1, y1, z1) in zip(before, after):
        x, z = x0-cx, z0-cz-a[1]
        xc, zc = cx+cos*x-sin*z, cz+b[1]+sin*x+cos*z
        displacements.append(math.dist((x1, y1, z1), (xc, y0, zc)))
    error = max(displacements, default=math.inf)
    report.data["hull_motion"]["vtk_rigid_motion_max_error_m"] = error
    report.case("hull-motion-vtk-follows-native-state", len(before) == len(after) and error <= 2e-5)
    if acceptance["solver"] == "propellerDiskMotion":
        check_moving_disk(report, case, record, acceptance, *b[:3])
    baseline = workflow.parent / "baseline" / "motion"
    baseline.mkdir(parents=True)
    for relative in ("run.json", motion["source"], motion["csv"], "results/forces.csv"):
        copy2(case / relative, baseline / Path(relative).name)
    if "motion_direction" in acceptance:
        direction = acceptance["motion_direction"]
        report.case("hull-motion-response-direction", all(
            value * direction[name] > 0 for name, value in zip(("heave", "pitch"), expected[-1][1:3])))
    if "motion_tolerance" in acceptance:
        tolerance = acceptance["motion_tolerance"]
        report.case("hull-motion-equilibrium-drift", all(
            abs(heave) <= tolerance["heave_m"] and abs(pitch) <= tolerance["pitch_deg"]
            for _, heave, pitch, _ in expected))


def check_regular_wave(report, workflow, case, acceptance):
    """Compare inlet elevations to the prescribed traveling wave near the open boundary."""
    record = json.loads((case / "run.json").read_text(encoding="utf-8"))
    if record["state"] != "completed":
        report.case("regular-wave-inlet-elevation", status="not_run", reason="The solver did not complete.")
        return
    wave = record["conditions"]["regular_wave"]
    requested = acceptance["regular_wave"]
    report.case("regular-wave-parameters-persisted", wave["model"] == "Stokes2" and all(
        wave[key] == requested[key] for key in ("height_m", "length_m", "direction_deg")))
    probe = case / "postProcessing/waterProbes/0/height.dat"
    lines = probe.read_text(encoding="utf-8").splitlines()
    match = next(re.fullmatch(r"# Location 2\s*:\s*\(([^)]+)\)", line) for line in lines
                 if line.startswith("# Location 2 "))
    x, y, _ = map(float, match[1].split())
    wave_number = math.tau / requested["length_m"]
    amplitude = requested["height_m"] / 2
    angle = math.radians(requested["direction_deg"])
    depth_factor = math.tanh(wave_number * wave["depth_m"])
    frequency = math.sqrt(9.81 * wave_number * depth_factor)
    harmonic = amplitude**2 * wave_number * (3 / depth_factor**2 - 1) / (4 * depth_factor)
    spatial_phase = wave_number * (-x * math.cos(angle) + y * math.sin(angle))
    samples = [tuple(map(float, line.split())) for line in lines if line.strip() and not line.startswith("#")]
    elevations = [row[6] for row in samples]
    prediction = [amplitude * math.cos(spatial_phase - frequency * row[0]) +
                  harmonic * math.cos(2 * (spatial_phase - frequency * row[0])) for row in samples]
    rms = math.sqrt(sum((value-reference)**2 for value, reference in zip(elevations, prediction)) / len(samples))
    report.data["regular_wave"] = {"inlet_probe_x_m": x, "inlet_probe_y_m": y, "samples": len(samples),
        "measured_range_m": max(elevations)-min(elevations), "inlet_rms_error_m": rms,
        "linear_period_s": math.tau / frequency}
    report.case("regular-wave-inlet-elevation", len(samples) >= 5 and all(map(math.isfinite, elevations)) and
        max(elevations)-min(elevations) >= 0.12 * requested["height_m"] and rms <= 0.2 * requested["height_m"])
    motion = (case / record["motion"]["csv"]).read_text(encoding="utf-8").splitlines()
    rows = list(csv.DictReader(motion))
    report.case("regular-wave-coupled-motion", len(rows) > 1 and
        max(abs(float(row["heave_m"])) for row in rows) > 1e-6 and
        max(abs(float(row["pitch_deg"])) for row in rows) > 1e-4)
    baseline = workflow.parent / "baseline" / "motion"
    for relative in (probe.relative_to(case), Path("constant/waveProperties"), Path("constant/fvModels")):
        copy2(case / relative, baseline / relative.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    target = parser.add_mutually_exclusive_group()
    target.add_argument("--runtime", type=Path)
    target.add_argument("--verify-deployment", type=Path)
    parser.add_argument("--model", type=Path)
    parser.add_argument("--source-snapshot", action="store_true")
    args = parser.parse_args()
    args.output.mkdir()
    report = migration.Report()
    report.data["suite"] = "qt-openfoam-ui"
    report.data["scope"] = "Production Windows dialogs and a native serial FoamWin 14 case on an isolated desktop."
    report.data["limitations"] = ["User input desktop acceptance and hydrodynamic convergence remain separate."]
    runtime = os.environ.get("FREESHIP_TEST_OPENFOAM")
    application = args.verify_deployment or args.runtime
    if os.name != "nt" or not runtime or not args.model or not application:
        report.case("environment",status="not_run",reason="Windows, FREESHIP_TEST_OPENFOAM, --runtime and --model are required.")
    else:
        try:
            report.data["runtime_verification"] = verify_report_runtime(application, source_snapshot=args.source_snapshot)
            report.data["application_sha256"] = migration.common.digest_file(application / "FreeShipQt.exe")
            open_box = Path(__file__).resolve().parent / "fixtures/parity-models/box.fbm"
            before = migration.common.digest_file(args.model)
            request = args.output / "request.json"
            acceptance_path = os.environ.get("FREESHIP_TEST_OPENFOAM_ACCEPTANCE")
            acceptance = json.loads(Path(acceptance_path).read_text(encoding="utf-8-sig")) if acceptance_path else {}
            request.write_text(json.dumps({"model":str(args.model), "runtime":runtime, "open_box":str(open_box),
                                           "analysis_samples":os.environ.get("FREESHIP_TEST_OPENFOAM_ANALYSIS", ""),
                                           "field_interval_steps":int(os.environ.get("FREESHIP_TEST_OPENFOAM_FIELD_INTERVAL_STEPS", "1")),
                                           "playback_case":os.environ.get("FREESHIP_TEST_OPENFOAM_PLAYBACK_CASE", ""),
                                           "acceptance":acceptance},
                                          ensure_ascii=False), encoding="utf-8")
            workflow = args.output / "workflow"
            timeout = max(235, min(3600, int(acceptance.get("wall_timeout_s", 0))) + 95)
            child = migration.run_child(report,"openfoam-ui",application / "FreeShipQt.exe",
                ["--verify-openfoam",request],workflow,timeout=timeout,platform="windows")
            report.data["workflow"] = child
            if acceptance.get("reject_open"):
                result = child.get("artifacts", {}).get("openfoam_result", {})
                report.case("blocked-before-meshing", result.get("stage") == "geometry_export"
                            and result.get("state") == "failed"
                            and not (Path(child["artifacts"]["case_path"]) / "constant/polyMesh").exists())
            elif acceptance.get("solver") == "incompressibleFluid" and child.get("artifacts", {}).get("case_path"):
                check_incidence_loads(report, workflow, Path(child["artifacts"]["case_path"]), acceptance)
            if acceptance.get("solver") in ("stillWaterMotion", "regularWaveMotion", "propellerDiskMotion") and child.get("artifacts", {}).get("case_path"):
                case = Path(child["artifacts"]["case_path"])
                check_hull_motion(report, workflow, case, acceptance)
                if acceptance["solver"] == "regularWaveMotion":
                    check_regular_wave(report, workflow, case, acceptance)
            if acceptance.get("solver") in ("propellerDisk", "propellerDiskMotion") and child.get("artifacts", {}).get("case_path"):
                check_propulsion(report, workflow, Path(child["artifacts"]["case_path"]), acceptance)
            report.case("model-preserved",migration.common.digest_file(args.model)==before)
            baseline = args.output / "baseline"
            baseline.mkdir(exist_ok=True)
            for image in (workflow / "views").glob("*.png"):
                copy2(image, baseline / image.name)
        except Exception:
            report.case("execution",status="error",reason=traceback.format_exc())
    report.finish()
    (args.output / "report.json").write_text(json.dumps(report.data,ensure_ascii=False,indent=2), encoding="utf-8")
    return {"pass":0,"partial":2,"fail":1,"error":3}[report.data["status"]]


if __name__ == "__main__":
    raise SystemExit(main())
