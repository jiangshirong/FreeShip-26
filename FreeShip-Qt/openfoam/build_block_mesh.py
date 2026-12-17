"""Build blockMesh with live boundary-face output for the pinned FoamWin runtime."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from build_reaction import prepare_headers


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "runtime", "compiler", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    library = args.runtime.resolve() / "platforms/linuxmingw-w64GccDPInt32Opt/lib"
    compiler = args.compiler.resolve()
    destination = args.output.resolve()
    modules = ("OpenFOAM", "OSspecific", "finiteVolume", "meshTools", "polyTopoChange",
               "triSurface", "surfMesh", "fileFormats", "mesh/blockMesh", "blockMeshApp")
    with TemporaryDirectory(prefix="fs26-block-mesh-") as temporary:
        work = Path(temporary)
        headers, remap = prepare_headers(args.source, modules, work / "include")
        shutil.copy2(Path(__file__).with_name("background_preview.inc"), work)
        native_files = []
        for module, name in (("blockMeshApp", "blockMesh.C"), ("mesh/blockMesh", "blockMesh.C"),
                             ("mesh/blockMesh", "blockMeshCreate.C")):
            source = headers[module][name]
            if name == "blockMeshCreate.C":
                for before, after in (
                    (b'#include "blockMesh.H"', b'#include "blockMesh.H"\n#include "background_preview.inc"'),
                    (b"    faceList patchFaces(nFaces);",
                     b"    static BackgroundPreview preview;\n"
                     b"    const pointField* previewPoints = preview ? &points() : nullptr;\n"
                     b"    faceList patchFaces(nFaces);"),
                    (b"                    // else the face has collapsed to an edge or point",
                     b"                    // else the face has collapsed to an edge or point\n"
                     b"                    if (previewPoints && nUnique >= 3)\n"
                     b"                        preview.append(*previewPoints, quadFace, nUnique);"),
                ):
                    if source.count(before) != 1:
                        raise ValueError("unexpected FoamWin blockMesh source")
                    source = source.replace(before, after)
            path = work / (module.replace("/", "-") + "-" + name)
            path.write_bytes(remap(source))
            native_files.append(path)
        output = work / "fs26BlockMesh.exe"
        env = dict(os.environ, PATH=str(compiler.parent) + os.pathsep + os.environ["PATH"])
        subprocess.run([str(compiler), "-std=gnu++17", "-O2", "-DWM_DP", "-DWM_LABEL_SIZE=32",
                        "-DNoRepository", "-DWIN32", "-DWIN64", "-D_WIN32_WINNT=0x0601", "-DNOMINMAX",
                        *[f"-iquote{work/'include'/module}" for module in modules],
                        *map(str, native_files), f"-L{library}", f"-L{library/'dummy'}",
                        "-lblockMesh", "-lmeshTools", "-lpolyTopoChange", "-lfiniteVolume",
                        "-lOpenFOAM", "-lPstream", "-o", str(output)], cwd=work, env=env, check=True)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(output, destination)


if __name__ == "__main__":
    main()
