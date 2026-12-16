<a name="fs26-top"></a>

<p align="center"><strong>English</strong> · <a href="README.zh-CN.md">简体中文</a> · <a href="README.ru.md">Русский</a></p>

<h1 align="center"><img src="FreeShip-Qt/docs/assets/readme/contents/logo.png" width="30" alt=""> FreeShip 26</h1>

<p align="center"><strong>Open-source hull design and analysis software</strong></p>

<p align="center">
<a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Windows-x64-Setup.exe"><img src="FreeShip-Qt/docs/assets/readme/contents/windows.png" width="16" alt=""> <strong>Windows x64</strong></a> &nbsp; · &nbsp;
<a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Linux-x86_64.flatpak"><img src="FreeShip-Qt/docs/assets/readme/contents/linux.png" width="16" alt=""> <strong>Linux Flatpak</strong></a> &nbsp; · &nbsp;
<a href="#fs26-install"><img src="FreeShip-Qt/docs/assets/readme/contents/mac.png" width="16" alt=""> <strong>macOS</strong></a>
</p>

<p align="center"><a href="#fs26-appearance"><img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="16">&nbsp;<strong>Interface</strong></a> · <a href="#fs26-new"><img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="16">&nbsp;<strong>New features</strong></a> · <a href="#fs26-fixes"><img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="16">&nbsp;<strong>Bug fixes</strong></a> · <a href="#fs26-install"><img src="FreeShip-Qt/docs/assets/readme/contents/download.png" alt="" width="16">&nbsp;<strong>Installation</strong></a> · <a href="docs/BUILD.md"><img src="FreeShip-Qt/docs/assets/readme/contents/files.png" alt="" width="16">&nbsp;<strong>Build from source</strong></a> · <a href="#fs26-credits"><img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="16">&nbsp;<strong>Credits</strong></a></p>

<a name="fs26-appearance"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="20"> What it looks like

FreeShip 26 uses C++ and Qt 6 and retains the modelling workflow of FREE!ship Plus. Edit the control net in three orthographic views and inspect the hull shape in perspective.

<a href="FreeShip-Qt/docs/assets/readme/raw/main-window.png"><img src="FreeShip-Qt/docs/assets/readme/raw/main-window.png" alt="The four-view workspace. Check the lines in orthographic views and inspect the overall hull in perspective." width="100%"></a>

| Lines plan | Plate development |
| --- | --- |
| <a href="FreeShip-Qt/docs/assets/readme/raw/linesplan.png"><img src="FreeShip-Qt/docs/assets/readme/raw/linesplan.png" alt="Lines plan. Profile, body plan and half-breadth plan on one sheet." width="420"></a> | <a href="FreeShip-Qt/docs/assets/readme/raw/plates.png"><img src="FreeShip-Qt/docs/assets/readme/raw/plates.png" alt="Plate development. Arrange flattened plates on a 2D canvas and inspect their outlines." width="420"></a> |
| View the sheer plan, body plan and half-breadth plan on one sheet. | Arrange the developed plates on a 2D canvas and check their outlines. |

<a name="fs26-new"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="20"> What is new in FreeShip 26

### <img src="FreeShip-Qt/docs/assets/readme/contents/tabs.png" alt="" width="20"> Multiple models and live comparison

Switch between hull models in tabs within one window, and filter recent projects by folder. Compare the original and updated sections and subdivision curves as you drag a control point. Select an FBM file directly as a reference for a hull or transverse-section comparison.

<a href="FreeShip-Qt/docs/assets/readme/en/document-tabs.png"><img src="FreeShip-Qt/docs/assets/readme/en/document-tabs.png" alt="Switching between open hull models in one window." width="750"></a>

*Switching between open hull models in one window.*

<a href="FreeShip-Qt/docs/assets/readme/en/station-comparison.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-comparison.png" alt="Transverse-section comparison. The reference and current hull sections are shown together." width="800"></a>

*Transverse-section comparison. The reference and current hull sections are shown together.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/cube.png" alt="" width="20"> Equipment library

Place a diesel engine, outboard motor, helm console or seat from the library in your model. You can also import OBJ or STL models, enter the manufacturer, model, weight and centre of gravity, and save them to your local library for use in other projects.

| Equipment list | Marine seat properties and 3D preview |
| --- | --- |
| <a href="FreeShip-Qt/docs/assets/readme/en/equipment-picker.png"><img src="FreeShip-Qt/docs/assets/readme/en/equipment-picker.png" alt="Equipment list" width="420"></a> | <a href="FreeShip-Qt/docs/assets/readme/en/equipment-seat.png"><img src="FreeShip-Qt/docs/assets/readme/en/equipment-seat.png" alt="Marine seat properties and 3D preview" width="420"></a> |

### <img src="FreeShip-Qt/docs/assets/readme/contents/template.png" alt="" width="20"> Platforms

Set the start and end of a platform by coordinate or frame number, then specify its elevation. A platform can span the full beam, follow the port or starboard side, or be positioned freely. As you drag it, the plate is trimmed to the hull in real time. Enter the plate thickness and material density to update the weight and centre of gravity.

<a href="FreeShip-Qt/docs/assets/readme/en/platform-starboard.png"><img src="FreeShip-Qt/docs/assets/readme/en/platform-starboard.png" alt="Position settings and 3D preview of a starboard platform" width="850"></a>

*The starboard platform spans frames 10 to 20. It is 1.5 m wide and sits at an elevation of 2 m.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/table.png" alt="" width="20"> Loading conditions and results tables

Save multiple loading conditions in one FBM file. Enter fixed weights and tank filling levels, then compare draught, trim and righting arms (GZ). Export hydrostatic and performance results to Excel, including selected cells only, or paste weight items from a spreadsheet into a loading condition.

<a href="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png"><img src="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png" alt="Loading conditions workspace. The full-load case shows its tanks and the fixed weights shared by all cases." width="850"></a>

*Loading conditions workspace. The full-load case shows its tanks and the fixed weights shared by all cases.*

### <img src="FreeShip-Qt/docs/assets/readme/contents/flow.png" alt="" width="20"> OpenFOAM integration

Open **Calculations → OpenFOAM** to set up a simulation for the current hull. Generate and inspect the mesh, then simulate heave and pitch in calm water or regular waves. You can also use an actuator disk model to study the balance between propeller thrust and hull resistance.

After a run, play back the flow field, sample along a line or across a plane, and compare water levels, longitudinal forces and pitching moments across cases. To view saved results directly, choose **Menu → Open OpenFOAM Case**.

| Flow speed in a transverse section (m/s) | Water volume fraction in a transverse section |
| --- | --- |
| <a href="FreeShip-Qt/docs/assets/readme/en/foam-section-speed.png"><img src="FreeShip-Qt/docs/assets/readme/en/foam-section-speed.png" alt="Flow speed in a transverse section (m/s)" width="420"></a> | <a href="FreeShip-Qt/docs/assets/readme/en/foam-section-water-fraction.png"><img src="FreeShip-Qt/docs/assets/readme/en/foam-section-water-fraction.png" alt="Water volume fraction in a transverse section" width="420"></a> |

*The white area marks the hull section. In the image on the right, red represents water and blue represents air.*

<a href="FreeShip-Qt/docs/assets/readme/en/foam-hull-pressure.png"><img src="FreeShip-Qt/docs/assets/readme/en/foam-hull-pressure.png" alt="Pressure distribution on the hull (Pa)" width="850"></a>

*Pressure distribution on the hull (Pa).*

### <img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> OBJ import modes

Preserve the source mesh, import it as a control mesh, or fit an editable hull surface. For surface fitting, you can set the maximum permitted sampled deviation. Assign groups from the source file in the layer tree before importing.

<a href="FreeShip-Qt/docs/assets/readme/en/obj-import.png"><img src="FreeShip-Qt/docs/assets/readme/en/obj-import.png" alt="OBJ import dialog. Hull surface fitting lets you adjust the maximum permitted sampled deviation." width="800"></a>

*OBJ import dialog. Hull surface fitting lets you adjust the maximum permitted sampled deviation.*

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

### <img src="FreeShip-Qt/docs/assets/readme/contents/recover.png" alt="" width="20"> Crash recovery and background calculations

Recover recorded changes from a recovery copy after an unexpected exit. Calculation tasks can run in the background and be cancelled. External solvers use a separate directory for each task. The interface supports 22 languages. Set a first and second language to switch between them with a keyboard shortcut.

<a name="fs26-fixes"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="20"> Bugs fixed from the original FreeShip

The original version refers to FREE!ship Plus in Lazarus at [commit 1de17e99](https://github.com/markmal/freeship-plus-in-lazarus/tree/1de17e99fb2b1cc559cdf27c5cafb595a627a641). The 23 entries below cover the project’s upstream issue catalog and describe each fix and its possible impact.

[Full upstream issue catalog](FreeShip-Qt/docs/upstream-fixes/catalog.md)

<details>
<summary><img src="FreeShip-Qt/docs/assets/readme/contents/files.png" alt="" width="20"> <strong>Project files, images and undo</strong> · 9 fixes</summary>

#### A failed save could leave an incomplete project file &nbsp;·&nbsp; [Record&nbsp;01](FreeShip-Qt/docs/upstream-fixes/catalog.md#u01)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — The program now writes the complete project to a temporary file before replacing the original.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A write or replacement failure could leave the original path without a complete project.

#### Opening an unreadable file could discard the current work &nbsp;·&nbsp; [Record&nbsp;02](FreeShip-Qt/docs/upstream-fixes/catalog.md#u02)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed the model being cleared before the file to be opened was validated.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Opening a corrupt, truncated or missing project could discard unsaved changes to the current model.

#### Stalled file I/O could hang the application &nbsp;·&nbsp; [Record&nbsp;03](FreeShip-Qt/docs/upstream-fixes/catalog.md#u03)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed file read and write loops continuing when no further progress was possible.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — The application could wait indefinitely if a file read or write stopped making progress.

#### A corrupt FBM file could load with incorrect geometry &nbsp;·&nbsp; [Record&nbsp;04](FreeShip-Qt/docs/upstream-fixes/catalog.md#u04)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Added checks for FBM record lengths, counts and geometry indices.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Opening a corrupt file could interrupt the application or attach faces to the wrong control points.

#### A failed rebuild could prevent further refreshes &nbsp;·&nbsp; [Record&nbsp;08](FreeShip-Qt/docs/upstream-fixes/catalog.md#u08)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — The older Lazarus branch fixed a busy flag that stayed set after a rebuild error. The Qt version publishes a candidate model after its geometry rebuild succeeds.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A single failed geometry rebuild could cause later rebuilds or draws to be skipped.

#### Loading could notify listeners before the model was ready &nbsp;·&nbsp; [Record&nbsp;09](FreeShip-Qt/docs/upstream-fixes/catalog.md#u09)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — The older Lazarus branch fixed a loading flag being written to a local variable of the same name. The Qt version handles loading through a separate document workflow.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Listeners could be notified before the model finished loading and receive geometry that was still being prepared.

#### Cancelling an operation could erase redo history &nbsp;·&nbsp; [Record&nbsp;10](FreeShip-Qt/docs/upstream-fixes/catalog.md#u10)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed redo history being discarded before a new operation was confirmed.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — After Undo, opening and then cancelling the Lackenby transformation could still prevent the old action from being redone.

#### Importing a JPEG background image could fail &nbsp;·&nbsp; [Record&nbsp;14](FreeShip-Qt/docs/upstream-fixes/catalog.md#u14)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed access to an object that had already been released while loading a JPEG background image.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Importing a JPEG could raise an error and interrupt the operation.

#### Some legacy FBM models would not open &nbsp;·&nbsp; [Record&nbsp;17](FreeShip-Qt/docs/upstream-fixes/catalog.md#u17)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Added support for confirmed historical calculation parameter layouts and a prompt to re-enter invalid parameters.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Some older sample FBM models shipped with the application could not open. · [Upstream issue #111](https://github.com/markmal/freeship-plus-in-lazarus/issues/111)

</details>

<details>
<summary><img src="FreeShip-Qt/docs/assets/readme/contents/hydro.png" alt="" width="20"> <strong>Units, hydrostatics and stability</strong> · 8 fixes</summary>

#### Incorrect density and displacement mass conversions &nbsp;·&nbsp; [Record&nbsp;05](FreeShip-Qt/docs/upstream-fixes/catalog.md#u05)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected the imperial density conversion and the displacement mass conversion used by some resistance methods.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — The old version converted 1.025 t/m³ to an imperial density about 1.60% too high and could convert displacement mass as if it were a volume, affecting subsequent calculations.

#### Section positions could shift when switching units &nbsp;·&nbsp; [Record&nbsp;06](FreeShip-Qt/docs/upstream-fixes/catalog.md#u06)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed section locations retaining their old numeric values when the hull was converted between metric and imperial units.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A station at 10 m could move to 10 ft, so subsequent cuts could be taken at the wrong location.

#### The largest immersed transverse section depended on hull position &nbsp;·&nbsp; [Record&nbsp;07](FreeShip-Qt/docs/upstream-fixes/catalog.md#u07)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed the search for the largest immersed transverse section so it does not depend on the coordinate origin or which stations are displayed.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — With the hull far from the origin or the stations hidden, the old version could select the wrong section and misreport its area and related form coefficients.

#### The hydrostatic draught table could repeat its last entry &nbsp;·&nbsp; [Record&nbsp;12](FreeShip-Qt/docs/upstream-fixes/catalog.md#u12)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed a duplicate calculation at the final draught in a hydrostatic table.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A run from 1 m to 2 m in 0.5 m steps, for example, could list two rows for 2 m.

#### Hydrostatic calculations wrote a file implicitly &nbsp;·&nbsp; [Record&nbsp;15](FreeShip-Qt/docs/upstream-fixes/catalog.md#u15)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Stopped hydrostatic calculations from writing a fixed-name supplementary table to the working directory.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A calculation could fail in a read-only directory or overwrite an existing file with the same name.

#### Generating a report could deform the hull or ignore settings &nbsp;·&nbsp; [Record&nbsp;18](FreeShip-Qt/docs/upstream-fixes/catalog.md#u18)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected automatic baseline alignment, which previously moved only unlocked points. The fixes also cover water temperature persistence, zero viscosity at 30 °C and persistence of the windage reference position.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Generating a report could change the hull shape. Calculations could use zero viscosity or parameters that differed from those entered by the user.

#### Incorrect integration for moonpools and multiple hulls &nbsp;·&nbsp; [Record&nbsp;19](FreeShip-Qt/docs/upstream-fixes/catalog.md#u19)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected the subtraction of section holes, summation of disjoint contours and integration of second moments of area.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Hulls with moonpools and multihulls could have incorrect waterplane areas, second moments of area and metacentric properties.

#### Points that missed the target displacement could enter the GZ curve &nbsp;·&nbsp; [Record&nbsp;23](https://github.com/markmal/freeship-plus-in-lazarus/blob/1de17e99fb2b1cc559cdf27c5cafb595a627a641/Units/FreeHydrostaticCalc.inc#L1214-L1246)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed the fixed-displacement stability calculation so that points that did not reach the target displacement are flagged and excluded from the curve.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Including those points could affect estimates of the angle of vanishing stability and the weather criterion. · [Reproduction notes](FreeShip-Qt/docs/upstream-fixes/catalog.md#u23)

</details>

<details>
<summary><img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> <strong>External solvers, plate development and export</strong> · 6 fixes</summary>

#### An external solver failure could leave the application waiting or reading results &nbsp;·&nbsp; [Record&nbsp;11](FreeShip-Qt/docs/upstream-fixes/catalog.md#u11)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Added timeouts, failure reporting and separate task directories for external solvers.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — The application could wait indefinitely or read results after a failure and pick up output from an earlier run.

#### STL export could add unwanted mirrored faces &nbsp;·&nbsp; [Record&nbsp;13](FreeShip-Qt/docs/upstream-fixes/catalog.md#u13)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Fixed the exporter ignoring layer symmetry settings.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — An asymmetric part or an already complete hull could gain mirrored faces, so the exported geometry could differ from the design.

#### Incorrect plate development error and candidate scoring &nbsp;·&nbsp; [Record&nbsp;16](FreeShip-Qt/docs/upstream-fixes/catalog.md#u16)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected the triangle area formula and the scoring method that added length and area errors directly.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A flat plate could show a false error, and changing units or scale could make the same plate select a different development.

#### Incorrect XML and reference positions in Archimedes HLL export &nbsp;·&nbsp; [Record&nbsp;20](FreeShip-Qt/docs/upstream-fixes/catalog.md#u20)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected XML escaping, draught mark coordinates and conversion to metric units in HLL export.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — Receiving software could reject the file or read incorrect dimensions and reference positions.

#### PAM export used the inverse feet-to-metres conversion &nbsp;·&nbsp; [Record&nbsp;21](FreeShip-Qt/docs/upstream-fixes/catalog.md#u21)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Corrected the reciprocal unit conversion factor used when exporting an imperial hull model to PAM.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — 1 ft could be exported as about 3.28 m instead of 0.3048 m, substantially distorting the coordinates.

#### Inconsistent machinery inertia units in acceleration and braking calculations &nbsp;·&nbsp; [Record&nbsp;22](FreeShip-Qt/docs/upstream-fixes/catalog.md#u22)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **Fix** — Aligned the RVRSSHIP interface with the verified solver's moment-of-inertia units.
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **Possible impact in the original version** — A value entered under the t·m² label was read as kg·m² by the solver, so the inertia could be 1,000 times smaller than intended and affect acceleration and braking results.

</details>

<a name="fs26-install"></a>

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

<a name="fs26-credits"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="20"> Credits

Thanks to Martijn van Engeland for creating FREE!ship, Timoshenko Victor F. for developing FREE!ship Plus, and Mark Malakanov for porting it to FPC/Lazarus. Thanks also to Tom for the scalable icons, Sönke J. Peters for improvements and bug fixes, and Greg Green for the ShipCAD geometry reference.

<a href="FreeShip-Qt/docs/assets/readme/en/about.png"><img src="FreeShip-Qt/docs/assets/readme/en/about.png" alt="Credits in the English About window." width="800"></a>

*Credits in the English About window.*

---

FreeShip 26 is released under the GPLv3 or later. Bundled external calculation tools have their own distribution terms.

[Latest release](https://github.com/jiangshirong/FreeShip-26/releases/latest) · [License](COPYING) · [Attribution and sources](NOTICE.md) · [External calculation tools](FreeShip-Qt/docs/CALCULATION-TOOLS.md) · [Back to top](#fs26-top)
