<a name="fs26-top"></a>

<p align="center"><strong>English</strong> · <a href="README.zh-CN.md">简体中文</a> · <a href="README.ru.md">Русский</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/cover.webp" width="540" alt="FreeShip 26 — Open-source hull design and analysis software"></p>

<p align="center"><strong><a href="#fs26-install">Download and install</a></strong> · <a href="https://github.com/jiangshirong/FreeShip-26/releases/latest">Latest release</a></p>

<p align="center"><a href="#fs26-appearance"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/views.png" width="16"/> <strong>Interface</strong></a>   ·   <a href="#fs26-new"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/features.png" width="16"/> <strong>New features</strong></a>   ·   <a href="#fs26-fixes"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" width="16"/> <strong>Bug fixes</strong></a>   ·   <a href="#fs26-install"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/download.png" width="16"/> <strong>Installation</strong></a>   ·   <a href="#fs26-credits"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/credits.png" width="16"/> <strong>Credits</strong></a></p>

<details>
<summary>Read the text edition</summary>

<!-- readme-text:begin -->

# <img src="FreeShip-Qt/docs/assets/readme/contents/logo.png" alt="" width="20"> FreeShip 26

**English** · [简体中文](README.zh-CN.md) · [Русский](README.ru.md)

**Open-source hull design and analysis software**

Edit hull surfaces through a control mesh, calculate hydrostatics and stability, and produce drawings and fabrication files from the same model. FreeShip 26 carries forward the FREE!ship Plus modelling workflow and FBM format in C++ and Qt 6.

**[Download and install](#fs26-install)** · [Latest release](https://github.com/jiangshirong/FreeShip-26/releases/latest)

[<img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="16"> **Interface**](#fs26-appearance) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="16"> **New features**](#fs26-new) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="16"> **Bug fixes**](#fs26-fixes) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/download.png" alt="" width="16"> **Installation**](#fs26-install) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="16"> **Credits**](#fs26-credits)

## <img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="20"> What it looks like

<a href="FreeShip-Qt/docs/assets/readme/raw/main-window.png"><img src="FreeShip-Qt/docs/assets/readme/raw/main-window.png" alt="The four-view workspace. Check the lines in orthographic views and inspect the overall hull in perspective." width="900"></a>

*The four-view workspace. Check the lines in orthographic views and inspect the overall hull in perspective.*

<a href="FreeShip-Qt/docs/assets/readme/raw/linesplan.png"><img src="FreeShip-Qt/docs/assets/readme/raw/linesplan.png" alt="Lines plan. Profile, body plan and half-breadth plan on one sheet." width="700"></a>

*Lines plan. Profile, body plan and half-breadth plan on one sheet.*

<a href="FreeShip-Qt/docs/assets/readme/raw/plates.png"><img src="FreeShip-Qt/docs/assets/readme/raw/plates.png" alt="Plate development. Arrange flattened plates on a 2D canvas and inspect their outlines." width="700"></a>

*Plate development. Arrange flattened plates on a 2D canvas and inspect their outlines.*

## <img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="20"> What is new in FreeShip 26

### <img src="FreeShip-Qt/docs/assets/readme/contents/tabs.png" alt="" width="20"> Multiple models and live comparison

Switch between hull models in tabs within one window, and filter recent projects by folder. Compare the original and updated sections and subdivision curves as you drag a control point. Select an FBM file directly as a reference for a hull or transverse-section comparison.

<a href="FreeShip-Qt/docs/assets/readme/en/document-tabs.png"><img src="FreeShip-Qt/docs/assets/readme/en/document-tabs.png" alt="Switching between open hull models in one window." width="750"></a>

*Switching between open hull models in one window.*

<a href="FreeShip-Qt/docs/assets/readme/en/station-comparison.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-comparison.png" alt="Transverse-section comparison. The reference and current hull sections are shown together." width="800"></a>

*Transverse-section comparison. The reference and current hull sections are shown together.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/table.png" alt="" width="20"> Loading conditions and results tables

Save multiple loading conditions in one FBM file. Enter fixed weights and tank filling levels, then compare draught, trim and righting arms (GZ). Export hydrostatic and performance results to Excel, including selected cells only, or paste weight items from a spreadsheet into a loading condition.

<a href="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png"><img src="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png" alt="Loading conditions workspace. The full-load case shows its tanks and the fixed weights shared by all cases." width="850"></a>

*Loading conditions workspace. The full-load case shows its tanks and the fixed weights shared by all cases.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/template.png" alt="" width="20"> Station templates and slotted mould frames

Offset station contours inward by the shell thickness to produce templates for fabrication. Generate slotted transverse frames and a longitudinal centre frame. Export a scale PDF tiled on A4 sheets with alignment marks, or export individual stations as DXF files.

<a href="FreeShip-Qt/docs/assets/readme/en/station-template.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-template.png" alt="Station template preview with a 6 mm shell-thickness allowance." width="760"></a>

*Station template preview with a 6 mm shell-thickness allowance.*

<a href="FreeShip-Qt/docs/assets/readme/en/station-assembly-guide.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-assembly-guide.png" alt="A4 assembly guide. Align the sheets using the page numbers and registration marks." width="700"></a>

*A4 assembly guide. Align the sheets using the page numbers and registration marks.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/cube.png" alt="" width="20"> Hull shells for 3D printing

Set the finished hull length and wall thickness to generate an open-top STL shell. The software preserves the outer hull surface, builds an inner wall and joins them at the sheer. Open the exported STL in a slicer to inspect it.

<a href="FreeShip-Qt/docs/assets/readme/en/print-hull-stl.png"><img src="FreeShip-Qt/docs/assets/readme/en/print-hull-stl.png" alt="Exported STL shell. The finished hull in this example is 250 mm long." width="720"></a>

*Exported STL shell. The finished hull in this example is 250 mm long.*

<a href="FreeShip-Qt/docs/assets/readme/en/print-hull-cross-section.png"><img src="FreeShip-Qt/docs/assets/readme/en/print-hull-cross-section.png" alt="Cross-section of the same STL showing the outer wall, inner wall and sheer edge." width="720"></a>

*Cross-section of the same STL showing the outer wall, inner wall and sheer edge.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> OBJ import modes

Preserve the source mesh, import it as a control mesh, or fit an editable hull surface. For surface fitting, you can set the maximum permitted sampled deviation. Assign groups from the source file in the layer tree before importing.

<a href="FreeShip-Qt/docs/assets/readme/en/obj-import.png"><img src="FreeShip-Qt/docs/assets/readme/en/obj-import.png" alt="OBJ import dialog. Hull surface fitting lets you adjust the maximum permitted sampled deviation." width="800"></a>

*OBJ import dialog. Hull surface fitting lets you adjust the maximum permitted sampled deviation.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/recover.png" alt="" width="20"> Crash recovery and background calculations

Recover recorded changes from a recovery copy after an unexpected exit. Calculation tasks can run in the background and be cancelled. External solvers use a separate directory for each task. The interface supports 22 languages. Set a first and second language to switch between them with a keyboard shortcut.

### <img src="FreeShip-Qt/docs/assets/readme/contents/flow.png" alt="" width="20"> OpenFOAM integration in progress

In the Windows development build, open **Heavy Tools → OpenFOAM** to submit a case, inspect the mesh, flow snapshots and load curves, and compare two cases. Resistance results are still being checked against the mesh and benchmark tests.

<a href="FreeShip-Qt/docs/assets/readme/en/openfoam-case-comparison.png"><img src="FreeShip-Qt/docs/assets/readme/en/openfoam-case-comparison.png" alt="Windows development build. OpenFOAM longitudinal-force curves and time-window statistics for two cases." width="800"></a>

*Windows development build. OpenFOAM longitudinal-force curves and time-window statistics for two cases.*

## <img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="20"> Bugs fixed from the original FreeShip

The original version refers to FREE!ship Plus in Lazarus at [commit 1de17e99](https://github.com/markmal/freeship-plus-in-lazarus/tree/1de17e99fb2b1cc559cdf27c5cafb595a627a641). The 23 entries below cover the project’s upstream issue catalog and describe each fix and its possible impact.

[Full upstream issue catalog](FreeShip-Qt/docs/upstream-fixes/catalog.md)

### <img src="FreeShip-Qt/docs/assets/readme/contents/files.png" alt="" width="20"> Project files, images and undo

#### A failed save could leave an incomplete project file

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — The program now writes the complete project to a temporary file before replacing the original.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A write or replacement failure could leave the original path without a complete project.

[Record 01](FreeShip-Qt/docs/upstream-fixes/catalog.md#u01)

#### Opening an unreadable file could discard the current work

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed the model being cleared before the file to be opened was validated.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Opening a corrupt, truncated or missing project could discard unsaved changes to the current model.

[Record 02](FreeShip-Qt/docs/upstream-fixes/catalog.md#u02)

#### Stalled file I/O could hang the application

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed file read and write loops continuing when no further progress was possible.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — The application could wait indefinitely if a file read or write stopped making progress.

[Record 03](FreeShip-Qt/docs/upstream-fixes/catalog.md#u03)

#### A corrupt FBM file could load with incorrect geometry

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Added checks for FBM record lengths, counts and geometry indices.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Opening a corrupt file could interrupt the application or attach faces to the wrong control points.

[Record 04](FreeShip-Qt/docs/upstream-fixes/catalog.md#u04)

#### A failed rebuild could prevent further refreshes

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — The older Lazarus branch fixed a busy flag that stayed set after a rebuild error. The Qt version publishes a candidate model after its geometry rebuild succeeds.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A single failed geometry rebuild could cause later rebuilds or draws to be skipped.

[Record 08](FreeShip-Qt/docs/upstream-fixes/catalog.md#u08)

#### Loading could notify listeners before the model was ready

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — The older Lazarus branch fixed a loading flag being written to a local variable of the same name. The Qt version handles loading through a separate document workflow.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Listeners could be notified before the model finished loading and receive geometry that was still being prepared.

[Record 09](FreeShip-Qt/docs/upstream-fixes/catalog.md#u09)

#### Cancelling an operation could erase redo history

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed redo history being discarded before a new operation was confirmed.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — After Undo, opening and then cancelling the Lackenby transformation could still prevent the old action from being redone.

[Record 10](FreeShip-Qt/docs/upstream-fixes/catalog.md#u10)

#### Importing a JPEG background image could fail

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed access to an object that had already been released while loading a JPEG background image.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Importing a JPEG could raise an error and interrupt the operation.

[Record 14](FreeShip-Qt/docs/upstream-fixes/catalog.md#u14)

#### Some legacy FBM models would not open

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Added support for confirmed historical calculation parameter layouts and a prompt to re-enter invalid parameters.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Some older sample FBM models shipped with the application could not open.

[Record 17](FreeShip-Qt/docs/upstream-fixes/catalog.md#u17) · [Upstream issue #111](https://github.com/markmal/freeship-plus-in-lazarus/issues/111)

### <img src="FreeShip-Qt/docs/assets/readme/contents/hydro.png" alt="" width="20"> Units, hydrostatics and stability

#### Incorrect density and displacement mass conversions

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected the imperial density conversion and the displacement mass conversion used by some resistance methods.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — The old version converted 1.025 t/m³ to an imperial density about 1.60% too high and could convert displacement mass as if it were a volume, affecting subsequent calculations.

[Record 05](FreeShip-Qt/docs/upstream-fixes/catalog.md#u05)

#### Section positions could shift when switching units

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed section locations retaining their old numeric values when the hull was converted between metric and imperial units.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A station at 10 m could move to 10 ft, so subsequent cuts could be taken at the wrong location.

[Record 06](FreeShip-Qt/docs/upstream-fixes/catalog.md#u06)

#### The largest immersed transverse section depended on hull position

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed the search for the largest immersed transverse section so it does not depend on the coordinate origin or which stations are displayed.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — With the hull far from the origin or the stations hidden, the old version could select the wrong section and misreport its area and related form coefficients.

[Record 07](FreeShip-Qt/docs/upstream-fixes/catalog.md#u07)

#### The hydrostatic draught table could repeat its last entry

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed a duplicate calculation at the final draught in a hydrostatic table.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A run from 1 m to 2 m in 0.5 m steps, for example, could list two rows for 2 m.

[Record 12](FreeShip-Qt/docs/upstream-fixes/catalog.md#u12)

#### Hydrostatic calculations wrote a file implicitly

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Stopped hydrostatic calculations from writing a fixed-name supplementary table to the working directory.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A calculation could fail in a read-only directory or overwrite an existing file with the same name.

[Record 15](FreeShip-Qt/docs/upstream-fixes/catalog.md#u15)

#### Generating a report could deform the hull or ignore settings

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected automatic baseline alignment, which previously moved only unlocked points. The fixes also cover water temperature persistence, zero viscosity at 30 °C and persistence of the windage reference position.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Generating a report could change the hull shape. Calculations could use zero viscosity or parameters that differed from those entered by the user.

[Record 18](FreeShip-Qt/docs/upstream-fixes/catalog.md#u18)

#### Incorrect integration for moonpools and multiple hulls

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected the subtraction of section holes, summation of disjoint contours and integration of second moments of area.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Hulls with moonpools and multihulls could have incorrect waterplane areas, second moments of area and metacentric properties.

[Record 19](FreeShip-Qt/docs/upstream-fixes/catalog.md#u19)

#### Points that missed the target displacement could enter the GZ curve

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed the fixed-displacement stability calculation so that points that did not reach the target displacement are flagged and excluded from the curve.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Including those points could affect estimates of the angle of vanishing stability and the weather criterion.

[Record 23](https://github.com/markmal/freeship-plus-in-lazarus/blob/1de17e99fb2b1cc559cdf27c5cafb595a627a641/Units/FreeHydrostaticCalc.inc#L1214-L1246) · [Reproduction notes](FreeShip-Qt/docs/upstream-fixes/catalog.md#u23)

### <img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> External solvers, plate development and export

#### An external solver failure could leave the application waiting or reading results

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Added timeouts, failure reporting and separate task directories for external solvers.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — The application could wait indefinitely or read results after a failure and pick up output from an earlier run.

[Record 11](FreeShip-Qt/docs/upstream-fixes/catalog.md#u11)

#### STL export could add unwanted mirrored faces

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed the exporter ignoring layer symmetry settings.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — An asymmetric part or an already complete hull could gain mirrored faces, so the exported geometry could differ from the design.

[Record 13](FreeShip-Qt/docs/upstream-fixes/catalog.md#u13)

#### Incorrect plate development error and candidate scoring

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected the triangle area formula and the scoring method that added length and area errors directly.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A flat plate could show a false error, and changing units or scale could make the same plate select a different development.

[Record 16](FreeShip-Qt/docs/upstream-fixes/catalog.md#u16)

#### Incorrect XML and reference positions in Archimedes HLL export

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected XML escaping, draught mark coordinates and conversion to metric units in HLL export.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Receiving software could reject the file or read incorrect dimensions and reference positions.

[Record 20](FreeShip-Qt/docs/upstream-fixes/catalog.md#u20)

#### PAM export used the inverse feet-to-metres conversion

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected the reciprocal unit conversion factor used when exporting an imperial hull model to PAM.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — 1 ft could be exported as about 3.28 m instead of 0.3048 m, substantially distorting the coordinates.

[Record 21](FreeShip-Qt/docs/upstream-fixes/catalog.md#u21)

#### Inconsistent machinery inertia units in acceleration and braking calculations

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Aligned the RVRSSHIP interface with the verified solver's moment-of-inertia units.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A value entered under the t·m² label was read as kg·m² by the solver, so the inertia could be 1,000 times smaller than intended and affect acceleration and braking results.

[Record 22](FreeShip-Qt/docs/upstream-fixes/catalog.md#u22)

## <img src="FreeShip-Qt/docs/assets/readme/contents/download.png" alt="" width="20"> Installation

### <img src="FreeShip-Qt/docs/assets/readme/contents/windows.png" alt="" width="20"> Windows

Windows 10/11 · x64

[**Download the Windows installer**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Windows-x64-Setup.exe)

1. Double-click the downloaded `.exe` and choose the installer language and installation folder.
2. After installation, open FreeShip 26 from the Start menu.

### <img src="FreeShip-Qt/docs/assets/readme/contents/linux.png" alt="" width="20"> Linux

Flatpak · x86_64

[**Download the Linux Flatpak**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Linux-x86_64.flatpak) · [Linux installation guide](FreeShip-Qt/docs/linux-install.md)

### <img src="FreeShip-Qt/docs/assets/readme/contents/mac.png" alt="" width="20"> macOS

macOS 15 or later

[**Download for Apple Silicon**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-arm64.dmg) · [**Download for Intel**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-x86_64.dmg)

1. Check **Chip** or **Processor** in **About This Mac** to choose the correct download.
2. Open the `.dmg`, drag FreeShip 26 to **Applications**, then open it from there.

> <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> Apple has yet to notarize these packages. If macOS blocks the first launch, verify that the file came from the project’s release page and follow Apple’s instructions. [Apple support instructions](https://support.apple.com/en-us/102445)

## <img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="20"> Credits

### Upstream projects

Thanks to Martijn van Engeland for creating FREE!ship, Timoshenko Victor F. for developing FREE!ship Plus, and Mark Malakanov for porting it to FPC/Lazarus. Thanks also to Tom for the scalable icons, Sönke J. Peters for improvements and bug fixes, and Greg Green for the ShipCAD geometry reference.

<a href="FreeShip-Qt/docs/assets/readme/en/about.png"><img src="FreeShip-Qt/docs/assets/readme/en/about.png" alt="Credits in the English About window." width="800"></a>

*Credits in the English About window.*

---

FreeShip 26 is released under the GPLv3 or later. Bundled external calculation tools have their own distribution terms.

[License](COPYING) · [Attribution and sources](NOTICE.md) · [External calculation tools](FreeShip-Qt/docs/CALCULATION-TOOLS.md) · [Back to top](#fs26-top)

<!-- readme-text:end -->

</details>

<a name="fs26-appearance"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/appearance.webp" width="540" alt="What it looks like"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/interface-1.webp" width="540" alt="The four-view workspace. Check the lines in orthographic views and inspect the overall hull in perspective."></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/raw/main-window.png" title="The four-view workspace. Check the lines in orthographic views and inspect the overall hull in perspective.">Open the full-size screenshot</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/interface-2.webp" width="540" alt="Lines plan. Profile, body plan and half-breadth plan on one sheet."></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/raw/linesplan.png" title="Lines plan. Profile, body plan and half-breadth plan on one sheet.">Open the full-size screenshot</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/interface-3.webp" width="540" alt="Plate development. Arrange flattened plates on a 2D canvas and inspect their outlines."></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/raw/plates.png" title="Plate development. Arrange flattened plates on a 2D canvas and inspect their outlines.">Open the full-size screenshot</a></p>

<a name="fs26-new"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/new.webp" width="540" alt="What is new in FreeShip 26"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/feature-01.webp" width="540" alt="Multiple models and live comparison"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/document-tabs.png" title="Switching between open hull models in one window.">Open the full-size screenshot 1</a> · <a href="FreeShip-Qt/docs/assets/readme/en/station-comparison.png" title="Transverse-section comparison. The reference and current hull sections are shown together.">Open the full-size screenshot 2</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/feature-02.webp" width="540" alt="Loading conditions and results tables"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png" title="Loading conditions workspace. The full-load case shows its tanks and the fixed weights shared by all cases.">Open the full-size screenshot</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/feature-03.webp" width="540" alt="Station templates and slotted mould frames"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/station-template.png" title="Station template preview with a 6 mm shell-thickness allowance.">Open the full-size screenshot 1</a> · <a href="FreeShip-Qt/docs/assets/readme/en/station-assembly-guide.png" title="A4 assembly guide. Align the sheets using the page numbers and registration marks.">Open the full-size screenshot 2</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/feature-04.webp" width="540" alt="Hull shells for 3D printing"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/print-hull-stl.png" title="Exported STL shell. The finished hull in this example is 250 mm long.">Open the full-size screenshot 1</a> · <a href="FreeShip-Qt/docs/assets/readme/en/print-hull-cross-section.png" title="Cross-section of the same STL showing the outer wall, inner wall and sheer edge.">Open the full-size screenshot 2</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/feature-05.webp" width="540" alt="OBJ import modes"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/obj-import.png" title="OBJ import dialog. Hull surface fitting lets you adjust the maximum permitted sampled deviation.">Open the full-size screenshot</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/feature-06.webp" width="540" alt="Crash recovery and background calculations"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/feature-07.webp" width="540" alt="OpenFOAM integration in progress"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/openfoam-case-comparison.png" title="Windows development build. OpenFOAM longitudinal-force curves and time-window statistics for two cases.">Open the full-size screenshot</a></p>

<a name="fs26-fixes"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fixes.webp" width="540" alt="Bugs fixed from the original FreeShip"></p>

<p align="center"><a href="https://github.com/markmal/freeship-plus-in-lazarus/tree/1de17e99fb2b1cc559cdf27c5cafb595a627a641">commit 1de17e99</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md">Full upstream issue catalog</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-1-1.webp" width="540" alt="A failed save could leave an incomplete project file; Opening an unreadable file could discard the current work"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u01">Record 01</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u02">Record 02</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-1-2.webp" width="540" alt="Stalled file I/O could hang the application; A corrupt FBM file could load with incorrect geometry"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u03">Record 03</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u04">Record 04</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-1-3.webp" width="540" alt="A failed rebuild could prevent further refreshes; Loading could notify listeners before the model was ready"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u08">Record 08</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u09">Record 09</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-1-4.webp" width="540" alt="Cancelling an operation could erase redo history; Importing a JPEG background image could fail"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u10">Record 10</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u14">Record 14</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-1-5.webp" width="540" alt="Some legacy FBM models would not open"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u17">Record 17</a> · <a href="https://github.com/markmal/freeship-plus-in-lazarus/issues/111">Upstream issue #111</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-2-1.webp" width="540" alt="Incorrect density and displacement mass conversions; Section positions could shift when switching units"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u05">Record 05</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u06">Record 06</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-2-2.webp" width="540" alt="The largest immersed transverse section depended on hull position; The hydrostatic draught table could repeat its last entry"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u07">Record 07</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u12">Record 12</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-2-3.webp" width="540" alt="Hydrostatic calculations wrote a file implicitly; Generating a report could deform the hull or ignore settings"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u15">Record 15</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u18">Record 18</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-2-4.webp" width="540" alt="Incorrect integration for moonpools and multiple hulls; Points that missed the target displacement could enter the GZ curve"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u19">Record 19</a> · <a href="https://github.com/markmal/freeship-plus-in-lazarus/blob/1de17e99fb2b1cc559cdf27c5cafb595a627a641/Units/FreeHydrostaticCalc.inc#L1214-L1246">Record 23</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u23">Reproduction notes</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-3-1.webp" width="540" alt="An external solver failure could leave the application waiting or reading results; STL export could add unwanted mirrored faces"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u11">Record 11</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u13">Record 13</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-3-2.webp" width="540" alt="Incorrect plate development error and candidate scoring; Incorrect XML and reference positions in Archimedes HLL export"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u16">Record 16</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u20">Record 20</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/fix-3-3.webp" width="540" alt="PAM export used the inverse feet-to-metres conversion; Inconsistent machinery inertia units in acceleration and braking calculations"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u21">Record 21</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u22">Record 22</a></p>

<a name="fs26-install"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/install.webp" width="540" alt="Installation"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/windows.webp" width="540" alt="Windows"></p>

<p align="center"><a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Windows-x64-Setup.exe"><strong>Download the Windows installer</strong></a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/linux.webp" width="540" alt="Linux"></p>

<p align="center"><a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Linux-x86_64.flatpak"><strong>Download the Linux Flatpak</strong></a> · <a href="FreeShip-Qt/docs/linux-install.md">Linux installation guide</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/macos.webp" width="540" alt="macOS"></p>

<p align="center"><a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-arm64.dmg"><strong>Download for Apple Silicon</strong></a> · <a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-x86_64.dmg"><strong>Download for Intel</strong></a> · <a href="https://support.apple.com/en-us/102445">Apple support instructions</a></p>

<a name="fs26-credits"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/en/credits.webp" width="540" alt="Credits"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/about.png" title="Credits in the English About window.">Open the full-size screenshot</a> · <a href="COPYING">License</a> · <a href="NOTICE.md">Attribution and sources</a> · <a href="FreeShip-Qt/docs/CALCULATION-TOOLS.md">External calculation tools</a> · <a href="#fs26-top">Back to top</a></p>
