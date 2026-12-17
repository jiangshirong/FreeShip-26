param(
    [switch]$Deploy,
    [string]$BuildDir,
    [string]$DeployDir,
    [string]$WorkspaceRoot,
    [string]$TestRoot
)
$ErrorActionPreference = 'Stop'
$windowsReleaseVersion = '0.1.31'
$qtSourceRoot = [IO.Path]::GetFullPath($PSScriptRoot)
if (!$WorkspaceRoot) { $WorkspaceRoot = Split-Path $qtSourceRoot -Parent }
$WorkspaceRoot = [IO.Path]::GetFullPath($WorkspaceRoot)
if (!$BuildDir) { $BuildDir = Join-Path $qtSourceRoot 'build\qt' }
$BuildDir = [IO.Path]::GetFullPath($BuildDir)

function Get-Sha256([string]$Path) {
    $hasher = [Security.Cryptography.SHA256]::Create()
    $stream = [IO.File]::OpenRead($Path)
    try { return ([BitConverter]::ToString($hasher.ComputeHash($stream))).Replace('-', '').ToLowerInvariant() }
    finally { $stream.Dispose(); $hasher.Dispose() }
}
function Get-SourceHashes {
    $hashes = [ordered]@{}
    $files = @(Get-ChildItem -LiteralPath (Join-Path $qtSourceRoot 'src'), (Join-Path $qtSourceRoot 'bridge'), (Join-Path $qtSourceRoot 'third_party') -File -Recurse |
        Where-Object { ($_.Extension -in @('.h', '.cpp', '.pas', '.inc', '.py', '.json', '.cmake', '.rc', '.ico', '.gif', '.clip') -or $_.Name -eq 'CMakeLists.txt') -and $_.FullName -notmatch '[\\/]__pycache__[\\/]' })
    $files += Get-Item -LiteralPath (Join-Path $qtSourceRoot 'CMakeLists.txt'), (Join-Path $qtSourceRoot 'build.ps1'), (Join-Path $qtSourceRoot 'package-runtime.ps1'), (Join-Path $qtSourceRoot 'tools/package_runtime.py')
    $files += Get-Item -LiteralPath (Join-Path $qtSourceRoot 'tools/build_updater.py'), (Join-Path $qtSourceRoot 'tools/updates/Updater.cs'), (Join-Path $qtSourceRoot 'tools/updates/channel.json')
    $files += Get-Item -LiteralPath (Join-Path $qtSourceRoot 'tools/encoding_detector/encoding-model.qt')
    $files += Get-Item -LiteralPath (Join-Path $qtSourceRoot 'openfoam/fs26PropellerReaction.C'), (Join-Path $qtSourceRoot 'openfoam/build_reaction.py')
    $files += Get-Item -LiteralPath (Join-Path $qtSourceRoot 'openfoam/background_preview.inc'), (Join-Path $qtSourceRoot 'openfoam/build_block_mesh.py')
    foreach ($file in ($files | Sort-Object FullName)) {
        $relative = $file.FullName.Substring($qtSourceRoot.Length + 1).Replace('\', '/')
        $hashes[$relative] = Get-Sha256 $file.FullName
    }
    return $hashes
}
function Get-TestHashes {
    $hashes = [ordered]@{}
    foreach ($name in @('qt/linesplan_tests.cpp', 'qt/migration_tests.cpp', 'qt/session_tests.cpp', 'qt/editing_tests.cpp', 'qt/overlay_tests.cpp', 'qt/background_tests.cpp', 'qt/display_tests.cpp', 'qt/auxiliary_tests.cpp','qt/exchange_tests.cpp','qt/fbm_codec_tests.cpp','qt/face_tools_probe.cpp','qt/project_edit_probe.cpp','qt/document_create_probe.cpp','qt/definition_edit_probe.cpp','qt/auxiliary_edit_probe.cpp','qt/background_edit_probe.cpp','qt/analysis_edit_probe.cpp','qt/flowline_probe.cpp','qt/model_ui_tests.cpp','qt/camera_lighting_tests.cpp','qt/shading_tests.cpp','qt/added_mass_probe.cpp','qt/calculation_tools_probe.cpp','qt/grid_preview_tests.cpp','qt/recovery_tests.cpp','qt/save_protection_tests.cpp','qt/dialog_layout_tests.cpp','qt/preview_image_tests.cpp','qt/underwater_tests.cpp','qt/calculation_chart_tests.cpp')) {
        $hashes[$name] = Get-Sha256 (Join-Path $testsAlias $name)
    }
    $hashes['qt/mold_tooling_tests.cpp'] = Get-Sha256 (Join-Path $testsAlias 'qt/mold_tooling_tests.cpp')
    $hashes['qt/native_subdivision_tests.cpp'] = Get-Sha256 (Join-Path $testsAlias 'qt/native_subdivision_tests.cpp')
    $hashes['qt/ui_language_tests.cpp'] = Get-Sha256 (Join-Path $testsAlias 'qt/ui_language_tests.cpp')
    $hashes['qt/lines_labels_tests.cpp'] = Get-Sha256 (Join-Path $testsAlias 'qt/lines_labels_tests.cpp')
    $hashes['qt/window_chrome_probe.h'] = Get-Sha256 (Join-Path $testsAlias 'qt/window_chrome_probe.h')
    $hashes['qt/winding_contours_cases.h'] = Get-Sha256 (Join-Path $testsAlias 'qt/winding_contours_cases.h')
    foreach ($name in @('qt/station_deviation_cases.h','qt/station_reference_cases.h')) {
        $hashes[$name] = Get-Sha256 (Join-Path $testsAlias $name)
    }
    $hashes['qt/software_scene_cases.h'] = Get-Sha256 (Join-Path $testsAlias 'qt/software_scene_cases.h')
    $hashes['qt/ui_copy_probe.h'] = Get-Sha256 (Join-Path $testsAlias 'qt/ui_copy_probe.h')
    $hashes['qt/math_notation_tests.cpp'] = Get-Sha256 (Join-Path $testsAlias 'qt/math_notation_tests.cpp')
    $hashes['qt/report_message_probe.h'] = Get-Sha256 (Join-Path $testsAlias 'qt/report_message_probe.h')
    $hashes['qt/ui_motion_tests.cpp'] = Get-Sha256 (Join-Path $testsAlias 'qt/ui_motion_tests.cpp')
    return $hashes
}

function Get-BuildAlias([string]$Target, [string]$Label) {
    $resolvedTarget = [IO.Path]::GetFullPath($Target).TrimEnd('\')
    if (!(Test-Path -LiteralPath $resolvedTarget -PathType Container)) {
        throw "Missing $Label directory: $resolvedTarget"
    }
    $hasher = [Security.Cryptography.SHA256]::Create()
    try {
        $hash = ([BitConverter]::ToString($hasher.ComputeHash([Text.Encoding]::UTF8.GetBytes($resolvedTarget.ToLowerInvariant())))).Replace('-', '').Substring(0, 12)
    } finally { $hasher.Dispose() }
    $alias = Join-Path $env:TEMP "FreeShip26Qt-$Label-$hash"
    if (!(Test-Path -LiteralPath $alias)) {
        New-Item -ItemType Junction -Path $alias -Target $resolvedTarget | Out-Null
    }
    $actual = Get-Item -LiteralPath $alias
    if ($actual.LinkType -ne 'Junction' -or @($actual.Target).Count -ne 1 -or
        [IO.Path]::GetFullPath([string]$actual.Target).TrimEnd('\') -ne $resolvedTarget) {
        throw "Build alias has an unexpected target: $alias"
    }
    return $alias
}

$storageGuard = Join-Path $WorkspaceRoot 'FreeShip-Tests\development_storage.py'
$guardBuild = Test-Path -LiteralPath $storageGuard -PathType Leaf
if ($guardBuild) {
    $guardPython = (Get-Command python -CommandType Application | Select-Object -First 1).Source
    & $guardPython -B $storageGuard --check $BuildDir
    if ($LASTEXITCODE) { throw 'Build storage check failed' }
}
New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null
$sourceAlias = Get-BuildAlias $qtSourceRoot 'source'
$buildAlias = Get-BuildAlias $BuildDir 'build'
$toolsAlias = Get-BuildAlias (Join-Path $WorkspaceRoot 'FreeShip-QtPilot\.tools') 'tools'
if (!$TestRoot) { $TestRoot = Join-Path $WorkspaceRoot 'FreeShip-Tests' }
$testsAlias = Get-BuildAlias $TestRoot 'tests'
$qtPrefix = Join-Path $toolsAlias 'Qt\6.8.3\mingw_64'
$compilerBin = Join-Path $env:LOCALAPPDATA 'FreeShip26QtTools\mingw1310_64\bin'
$pythonBin = Join-Path $toolsAlias 'python\Scripts'
$cmake = Join-Path $pythonBin 'cmake.exe'
if (!(Test-Path -LiteralPath "$compilerBin\g++.exe")) { throw 'MinGW 13.1 is not installed in the existing toolchain directory.' }
$savedPath = $env:PATH
$sourcesBefore = Get-SourceHashes
$testsBefore = Get-TestHashes
try {
    $env:PATH = "$compilerBin;$qtPrefix\bin;$pythonBin;$savedPath"
    $cmakeCommand = $cmake
    $cmakePrefix = @()
    if ($guardBuild) {
        $cmakeCommand = $guardPython
        $cmakePrefix = @('-B', $storageGuard, '--build-dir', $BuildDir, $cmake)
    }
    & $cmakeCommand @cmakePrefix -S $sourceAlias -B $buildAlias -G Ninja '-DCMAKE_BUILD_TYPE=Release' "-DCMAKE_PREFIX_PATH=$qtPrefix" "-DCMAKE_CXX_COMPILER=$compilerBin\g++.exe" "-DPILOT_TEST_SOURCE=$testsAlias/qt/linesplan_tests.cpp" "-DMIGRATION_TEST_SOURCE=$testsAlias/qt/migration_tests.cpp" "-DSESSION_TEST_SOURCE=$testsAlias/qt/session_tests.cpp" "-DEDITING_TEST_SOURCE=$testsAlias/qt/editing_tests.cpp" "-DDIALOG_LAYOUT_TEST_SOURCE=$testsAlias/qt/dialog_layout_tests.cpp" "-DOVERLAY_TEST_SOURCE=$testsAlias/qt/overlay_tests.cpp" "-DBACKGROUND_TEST_SOURCE=$testsAlias/qt/background_tests.cpp" "-DDISPLAY_TEST_SOURCE=$testsAlias/qt/display_tests.cpp" "-DAUXILIARY_TEST_SOURCE=$testsAlias/qt/auxiliary_tests.cpp" "-DEXCHANGE_TEST_SOURCE=$testsAlias/qt/exchange_tests.cpp" "-DDOCUMENT_CODEC_TEST_SOURCE=$testsAlias/qt/fbm_codec_tests.cpp" "-DNATIVE_GEOMETRY_TEST_SOURCE=$testsAlias/qt/native_geometry_tests.cpp" "-DNATIVE_SUBDIVISION_TEST_SOURCE=$testsAlias/qt/native_subdivision_tests.cpp" "-DNATIVE_SECTIONS_TEST_SOURCE=$testsAlias/qt/native_sections_tests.cpp" "-DLACKENBY_PROBE_SOURCE=$testsAlias/qt/lackenby_probe.cpp" "-DFACE_TOOLS_PROBE_SOURCE=$testsAlias/qt/face_tools_probe.cpp" "-DPROJECT_EDIT_PROBE_SOURCE=$testsAlias/qt/project_edit_probe.cpp" "-DDOCUMENT_CREATE_PROBE_SOURCE=$testsAlias/qt/document_create_probe.cpp" "-DDEFINITION_EDIT_PROBE_SOURCE=$testsAlias/qt/definition_edit_probe.cpp" "-DAUXILIARY_EDIT_PROBE_SOURCE=$testsAlias/qt/auxiliary_edit_probe.cpp" "-DBACKGROUND_EDIT_PROBE_SOURCE=$testsAlias/qt/background_edit_probe.cpp" "-DANALYSIS_EDIT_PROBE_SOURCE=$testsAlias/qt/analysis_edit_probe.cpp" "-DFLOWLINE_PROBE_SOURCE=$testsAlias/qt/flowline_probe.cpp" "-DMODEL_UI_TEST_SOURCE=$testsAlias/qt/model_ui_tests.cpp" "-DCAMERA_LIGHTING_TEST_SOURCE=$testsAlias/qt/camera_lighting_tests.cpp" "-DSHADING_TEST_SOURCE=$testsAlias/qt/shading_tests.cpp"
    if ($LASTEXITCODE) { throw 'CMake configure failed' }
    & $cmakeCommand @cmakePrefix --build $buildAlias --parallel 4
    if ($LASTEXITCODE) { throw 'C++ compilation failed' }
    $sources = Get-SourceHashes
    $testSources = Get-TestHashes
    if (($sourcesBefore | ConvertTo-Json -Compress) -ne ($sources | ConvertTo-Json -Compress) -or
        ($testsBefore | ConvertTo-Json -Compress) -ne ($testSources | ConvertTo-Json -Compress)) {
        throw 'Source changed during compilation; rebuild before using or deploying these binaries.'
    }
    if ($Deploy) {
        if (!$DeployDir) { $DeployDir = Join-Path $qtSourceRoot 'dist' }
        $DeployDir = [IO.Path]::GetFullPath($DeployDir)
        if ($guardBuild) {
            & $guardPython -B $storageGuard --check $DeployDir
            if ($LASTEXITCODE) { throw 'Deployment storage check failed' }
        }
        New-Item -ItemType Directory -Force -Path $DeployDir | Out-Null
        foreach ($name in @('FreeShipQt.exe', 'FreeShipNativeLinesplan.exe', 'FreeShipGeometryExport.exe', 'FreeShipDocumentService.exe', 'qt_document_codec_tests.exe', 'native_face_tools_probe.exe', 'native_project_edit_probe.exe', 'native_document_create_probe.exe', 'native_definition_edit_probe.exe', 'native_auxiliary_edit_probe.exe', 'native_background_edit_probe.exe', 'native_analysis_edit_probe.exe', 'native_flowline_probe.exe', 'qt_lines_tests.exe', 'qt_migration_tests.exe', 'qt_session_tests.exe', 'qt_editing_tests.exe', 'qt_overlay_tests.exe', 'qt_background_tests.exe', 'qt_display_tests.exe', 'qt_auxiliary_tests.exe','qt_exchange_tests.exe','qt_model_ui_tests.exe','qt_camera_lighting_tests.exe','qt_shading_tests.exe','qt_added_mass_probe.exe','qt_calculation_tools_probe.exe','qt_grid_preview_tests.exe','qt_recovery_tests.exe','qt_save_protection_tests.exe','qt_dialog_layout_tests.exe','qt_preview_image_tests.exe','qt_underwater_tests.exe','qt_calculation_chart_tests.exe','qt_math_notation_tests.exe')) {
            Copy-Item -LiteralPath (Join-Path $BuildDir $name) -Destination $DeployDir
        }
        Copy-Item -LiteralPath (Join-Path $BuildDir 'native_subdivision_tests.exe') -Destination $DeployDir
        Copy-Item -LiteralPath (Join-Path $BuildDir 'FreeShipUpdater.exe') -Destination $DeployDir
        Copy-Item -LiteralPath (Join-Path $BuildDir 'qt_ui_language_tests.exe') -Destination $DeployDir
        Copy-Item -LiteralPath (Join-Path $BuildDir 'qt_ui_motion_tests.exe') -Destination $DeployDir
        Copy-Item -LiteralPath (Join-Path $BuildDir 'qt_lines_labels_tests.exe') -Destination $DeployDir
        Copy-Item -LiteralPath (Join-Path $qtSourceRoot 'src/app/languages') -Destination $DeployDir -Recurse -Force
        $reaction = Join-Path $BuildDir 'openfoam/fs26PropellerReaction.dll'
        $blockMesh = Join-Path $BuildDir 'openfoam/fs26BlockMesh.exe'
        if (Test-Path -LiteralPath $blockMesh -PathType Leaf) {
            $foamDir = Join-Path $DeployDir 'openfoam'
            New-Item -ItemType Directory -Path $foamDir -Force | Out-Null
            Copy-Item -LiteralPath $blockMesh -Destination $foamDir
            foreach ($name in @('COPYING', 'README.md', 'background_preview.inc', 'build_block_mesh.py', 'build_reaction.py')) {
                Copy-Item -LiteralPath (Join-Path $qtSourceRoot "openfoam/$name") -Destination $foamDir
            }
        }
        if (Test-Path -LiteralPath $reaction -PathType Leaf) {
            $foamDir = Join-Path $DeployDir 'openfoam'
            New-Item -ItemType Directory -Path $foamDir -Force | Out-Null
            Copy-Item -LiteralPath $reaction -Destination $foamDir
            foreach ($name in @('COPYING', 'README.md', 'fs26PropellerReaction.C', 'build_reaction.py')) {
                Copy-Item -LiteralPath (Join-Path $qtSourceRoot "openfoam/$name") -Destination $foamDir
            }
        }
        $mathLicense=Join-Path $DeployDir 'licenses/JKQTMathText'
        New-Item -ItemType Directory -Path $mathLicense -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $qtSourceRoot 'third_party/jkqtmathtext/LICENSE'), (Join-Path $qtSourceRoot 'third_party/jkqtmathtext/UPSTREAM.json'), (Join-Path $qtSourceRoot 'third_party/jkqtmathtext/PATCHES.md') -Destination $mathLicense
        $manifoldLicense=Join-Path $DeployDir 'licenses/Manifold'
        New-Item -ItemType Directory -Path $manifoldLicense -Force | Out-Null
        foreach($notice in 'LICENSE','DEPENDENCY-NOTICES.txt','origin.json'){
            Copy-Item -LiteralPath (Join-Path $qtSourceRoot "third_party/manifold/$notice") -Destination $manifoldLicense
        }
        & "$qtPrefix\bin\windeployqt.exe" --release --no-translations --no-opengl-sw --compiler-runtime "$DeployDir\FreeShipQt.exe"
        if ($LASTEXITCODE) { throw 'Qt runtime deployment failed' }
        Copy-Item -LiteralPath "$qtPrefix\plugins\platforms\qoffscreen.dll" -Destination "$DeployDir\platforms"
        $binaries = [ordered]@{}
        foreach ($file in (Get-ChildItem -LiteralPath $DeployDir -File -Recurse | Where-Object { $_.Name -ne 'build-manifest.json' } | Sort-Object FullName)) {
            $relative = $file.FullName.Substring($DeployDir.Length + 1).Replace('\', '/')
            $binaries[$relative] = Get-Sha256 $file.FullName
        }
        $manifest = [ordered]@{
            release_version = $windowsReleaseVersion
            source_root = $qtSourceRoot
            build_dir = $BuildDir
            configuration = 'Release'
            created_utc = [DateTime]::UtcNow.ToString('o')
            source_sha256 = $sources
            test_source_sha256 = $testSources
            binaries_sha256 = $binaries
        }
        $json = $manifest | ConvertTo-Json -Depth 6
        [IO.File]::WriteAllText((Join-Path $DeployDir 'build-manifest.json'), $json, [Text.UTF8Encoding]::new($false))
    }
} finally { $env:PATH = $savedPath }
