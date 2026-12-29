// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QDir>
#include <QFileInfo>
#include <QProcessEnvironment>

namespace fs::foam14 {
#ifdef Q_OS_MACOS
inline constexpr auto options = "darwin64ClangDPInt32Opt";
inline constexpr auto suffix = "";
inline constexpr auto distribution = "OpenFOAM Foundation 14 (macfoam)";
inline constexpr auto library = "libfs26PropellerReaction.dylib";
#elif defined(Q_OS_LINUX)
inline constexpr auto options = "linux64GccDPInt32Opt";
inline constexpr auto suffix = "";
inline constexpr auto distribution = "OpenFOAM Foundation 14";
inline constexpr auto folder = "OpenFOAM-14-linux-amd64";
inline constexpr auto library = "libfs26PropellerReaction.so";
#else
inline constexpr auto options = "linuxmingw-w64GccDPInt32Opt";
inline constexpr auto suffix = ".exe";
inline constexpr auto distribution = "FoamWin, Foundation 14";
inline constexpr auto folder = "FoamWin-14";
inline constexpr auto library = "fs26PropellerReaction.dll";
#endif
inline QString platform() { return QStringLiteral("platforms/") + options; }
inline QDir project(const QString& path) {
    QDir dir(path);
    if (dir.exists("OpenFOAM-14/etc/configDict")) dir.cd("OpenFOAM-14");
    return dir;
}
inline bool available(const QString& path) {
    if (path.isEmpty() || !QDir::isAbsolutePath(path)) return false;
    const auto root = project(path);
    if (!QFileInfo(root.filePath("etc/configDict")).isFile()) return false;
    const auto bin = platform() + "/bin/";
    for (const auto* tool : {"surfaceCheck","blockMesh","snappyHexMesh","checkMesh","setWaves","foamRun","foamPostProcess","foamToVTK"}) {
        const QFileInfo info(root.filePath(bin + tool + suffix));
        if (!info.isFile() || !info.isExecutable()) return false;
    }
    return true;
}
inline QProcessEnvironment environment(const QString& root, const QString& path) {
    const auto bin = root + '/' + platform() + "/bin";
    const auto lib = root + '/' + platform() + "/lib";
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("WM_PROJECT", "OpenFOAM");
    env.insert("WM_PROJECT_VERSION", "14");
    env.insert("WM_PROJECT_DIR", root);
    env.insert("WM_OPTIONS", options);
    env.insert("WM_MPLIB", "dummy");
    env.insert("FOAM_ETC", root + "/etc");
    env.insert("FOAM_APPBIN", bin);
    env.insert("FOAM_LIBBIN", lib);
    env.insert("FOAM_MPI", "dummy");
    env.insert("FOAM_RUN", path);
    env.remove("FOAM_MPIEXEC");
#ifdef Q_OS_MACOS
    env.insert("PATH", bin + ':' + env.value("PATH"));
    // macfoam resolves dynamically selected solvers and function objects here.
    env.insert("FOAM_DYLD_LIBRARY_PATH", lib + ':' + lib + "/dummy");
    env.remove("DYLD_LIBRARY_PATH");
#elif defined(Q_OS_LINUX)
    env.insert("PATH", bin + ':' + env.value("PATH"));
    const auto previous = env.value("LD_LIBRARY_PATH");
    env.insert("LD_LIBRARY_PATH", lib + "/dummy:" + lib + (previous.isEmpty() ? QString() : ':' + previous));
#else
    env.insert("PATH", bin + ';' + lib + "/dummy;" + lib + ';' + env.value("PATH"));
#endif
    return env;
}
}
