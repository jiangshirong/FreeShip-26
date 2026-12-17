"""Build the Windows FS26 restraint against the matching FoamWin 14 SDK."""
import argparse
from collections import defaultdict
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import tarfile
from tempfile import TemporaryDirectory


def prepare_headers(archive_path, modules, include_path):
    """Create a private, case-preserving include tree for the pinned SDK."""
    headers_by_module = {module: {} for module in modules}
    names = defaultdict(set)
    with tarfile.open(archive_path, "r|gz") as archive:
        for file in archive:
            path = PurePosixPath(file.name)
            parts = path.parts
            if (len(parts) < 5 or not parts[0].endswith("cf21a6baebd583b2de39c7795b090d145a804afd")
                    or parts[1] != "OpenFOAM-14"
                    or path.suffix not in (".H", ".C", ".I", ".h") or not file.isfile()):
                continue
            if parts[2:7] == ("applications", "utilities", "mesh", "generation", "blockMesh"):
                module = "blockMeshApp"
            elif parts[2] == "src":
                module = "/".join(parts[3:5]) if parts[3] in ("functionObjects", "mesh") else parts[3]
            else:
                continue
            if module not in headers_by_module or (module == "OSspecific" and "POSIX" in parts):
                continue
            headers = headers_by_module[module]
            if path.name not in headers:
                headers[path.name] = archive.extractfile(file).read()
                names[path.name.lower()].add(path.name)
    if not all(headers_by_module.values()):
        raise ValueError("archive lacks the pinned FoamWin source modules")

    # Windows filesystems fold Vector.H and vector.H to one name.
    aliases = {name.encode(): f"foam_{index}_{name}".encode()
               for variants in names.values() if len(variants) > 1
               for index, name in enumerate(sorted(variants))}
    include = re.compile(rb'(?m)^(\s*#\s*include\s*")([^"\r\n]+)(")')

    def remap(data):
        return include.sub(lambda match: match[1]+aliases.get(match[2], match[2])+match[3], data)

    for module, files in headers_by_module.items():
        directory = include_path / module
        directory.mkdir(parents=True)
        for filename, data in files.items():
            name = filename.encode()
            (directory / aliases.get(name, name).decode()).write_bytes(remap(data))
    return headers_by_module, remap


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True, help="FoamWin cf21a6baebd5 source tar.gz")
    parser.add_argument("--runtime", type=Path, required=True, help="Matching OpenFOAM-14 installation")
    parser.add_argument("--compiler", type=Path, required=True, help="64-bit MinGW-w64 g++")
    parser.add_argument("--output", type=Path, required=True, help="Destination DLL")
    args = parser.parse_args()
    platform = args.runtime.resolve() / "platforms/linuxmingw-w64GccDPInt32Opt"
    libs = ("rigidBodyPropellerDisk", "propellerDisk", "rigidBodyMeshMotion", "rigidBodyDynamics",
            "pointMeshMovers", "finiteVolume", "meshTools", "OpenFOAM")
    for name in libs:
        if not (platform / "lib" / f"lib{name}.dll").is_file():
            parser.error(f"missing OpenFOAM import {name}")

    modules = ("OpenFOAM", "OSspecific", "finiteVolume", "meshTools", "rigidBodyMotion",
               "pointMeshMovers", "fvMeshMovers", "fvModels", "parallel", "triSurface",
               "fileFormats", "functionObjects/forces")
    compiler = args.compiler.resolve()
    env = dict(os.environ, PATH=str(compiler.parent)+os.pathsep+os.environ["PATH"])
    with TemporaryDirectory(prefix="fs26-foam-reaction-") as temporary:
        work = Path(temporary)
        prepare_headers(args.source, modules, work / "include")
        source = work / "fs26PropellerReaction.C"
        output = work / "fs26PropellerReaction.dll"
        shutil.copyfile(Path(__file__).with_name(source.name), source)
        subprocess.run([str(compiler), "-shared", "-std=gnu++17", "-O2", "-DWM_DP", "-DWM_LABEL_SIZE=32",
                        "-DNoRepository", "-DWIN32", "-D_WIN32_WINNT=0x0601",
                        "-fmax-errors=8", "-Wl,--no-undefined", "-o", str(output), str(source),
                        *[f"-iquote{work/'include'/module}" for module in modules],
                        f"-L{platform/'lib'}", *[f"-l{name}" for name in libs]],
                       cwd=work, env=env, check=True)
        args.output.parent.mkdir(exist_ok=True, parents=True)
        shutil.copy2(output, args.output)


if __name__ == "__main__":
    main()
