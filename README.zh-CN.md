<a name="fs26-top"></a>

<p align="center"><a href="README.md">English</a> · <strong>简体中文</strong> · <a href="README.ru.md">Русский</a></p>

<h1 align="center"><img src="FreeShip-Qt/docs/assets/readme/contents/logo.png" width="30" alt=""> FreeShip 26</h1>

<p align="center"><strong>开源船体设计与分析软件</strong></p>

<p align="center">
<a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Windows-x64-Setup.exe"><img src="FreeShip-Qt/docs/assets/readme/contents/windows.png" width="16" alt=""> <strong>Windows x64</strong></a> &nbsp; · &nbsp;
<a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Linux-x86_64.flatpak"><img src="FreeShip-Qt/docs/assets/readme/contents/linux.png" width="16" alt=""> <strong>Linux Flatpak</strong></a> &nbsp; · &nbsp;
<a href="#fs26-install"><img src="FreeShip-Qt/docs/assets/readme/contents/mac.png" width="16" alt=""> <strong>macOS</strong></a>
</p>

<p align="center"><a href="#fs26-appearance"><img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="16">&nbsp;<strong>软件界面</strong></a> · <a href="#fs26-new"><img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="16">&nbsp;<strong>新增功能</strong></a> · <a href="#fs26-fixes"><img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="16">&nbsp;<strong>旧版修复</strong></a> · <a href="#fs26-install"><img src="FreeShip-Qt/docs/assets/readme/contents/download.png" alt="" width="16">&nbsp;<strong>各系统安装</strong></a> · <a href="docs/BUILD.md"><img src="FreeShip-Qt/docs/assets/readme/contents/files.png" alt="" width="16">&nbsp;<strong>从源码编译</strong></a> · <a href="#fs26-credits"><img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="16">&nbsp;<strong>致谢</strong></a></p>

<a name="fs26-appearance"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="20"> 看起来长什么样

FreeShip 26 采用 C++ 和 Qt 6，延续了 FREE!ship Plus 的建模方式。你可以在三个正交视图中编辑控制网，在透视图中检查船体外形。

<a href="FreeShip-Qt/docs/assets/readme/raw/main-window.png"><img src="FreeShip-Qt/docs/assets/readme/raw/main-window.png" alt="主窗口四视图。用正交视图检查线型，用透视视图观察整体船形。" width="100%"></a>

| 型线图 | 板材展开 |
| --- | --- |
| <a href="FreeShip-Qt/docs/assets/readme/raw/linesplan.png"><img src="FreeShip-Qt/docs/assets/readme/raw/linesplan.png" alt="型线图。将纵剖线、横剖线和半宽水线排在同一张图上。" width="420"></a> | <a href="FreeShip-Qt/docs/assets/readme/raw/plates.png"><img src="FreeShip-Qt/docs/assets/readme/raw/plates.png" alt="板材展开。在二维画布上摆放板片，查看展开后的形状。" width="420"></a> |
| 在一张图纸上查看纵剖图、横剖图和半宽水线图。 | 在二维画布上排列展开的板片，检查板片轮廓。 |

<a name="fs26-new"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="20"> 相比旧版的新增功能

### <img src="FreeShip-Qt/docs/assets/readme/contents/tabs.png" alt="" width="20"> 多船模与实时对照

在一个窗口里用标签页切换多个船模，也可按目录筛选最近打开的项目。拖动控制点时，可对照修改前后的剖线和细分曲线。比较船模或横剖面时，可直接选一个 FBM 文件作为参考。

<a href="FreeShip-Qt/docs/assets/readme/en/document-tabs.png"><img src="FreeShip-Qt/docs/assets/readme/en/document-tabs.png" alt="在同一窗口切换已打开的船模。" width="750"></a>

*在同一窗口切换已打开的船模。*

<a href="FreeShip-Qt/docs/assets/readme/en/station-comparison.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-comparison.png" alt="横剖面对照。图中同时显示参考剖线与当前船模剖线。" width="800"></a>

*横剖面对照。图中同时显示参考剖线与当前船模剖线。*

### <img src="FreeShip-Qt/docs/assets/readme/contents/cube.png" alt="" width="20"> 设备库

从设备库中选择柴油机、舷外机、驾驶台或座椅，放入船模。也可以导入 OBJ 或 STL 模型，填写制造商、型号、重量和重心，存入本机设备库供其他工程复用。

| 设备库列表 | 船用座椅的属性与三维预览 |
| --- | --- |
| <a href="FreeShip-Qt/docs/assets/readme/en/equipment-picker.png"><img src="FreeShip-Qt/docs/assets/readme/en/equipment-picker.png" alt="设备库列表" width="420"></a> | <a href="FreeShip-Qt/docs/assets/readme/en/equipment-seat.png"><img src="FreeShip-Qt/docs/assets/readme/en/equipment-seat.png" alt="船用座椅的属性与三维预览" width="420"></a> |

### <img src="FreeShip-Qt/docs/assets/readme/contents/template.png" alt="" width="20"> 平台

用坐标或肋位指定平台的起点和终点，再设置标高。平台可以横跨船宽、贴合左舷或右舷，也可以自由布置。拖动平台时，板面随船壳轮廓实时裁切。指定板厚和材料密度后，重量和重心随之更新。

<a href="FreeShip-Qt/docs/assets/readme/en/platform-starboard.png"><img src="FreeShip-Qt/docs/assets/readme/en/platform-starboard.png" alt="右舷平台的定位参数与三维预览" width="850"></a>

*右舷平台从第 10 肋位延伸到第 20 肋位，宽 1.5 m，标高 2 m。*

### <img src="FreeShip-Qt/docs/assets/readme/contents/table.png" alt="" width="20"> 装载工况与结果表

在同一份 FBM 中保存多套装载工况，填写固定重量和液舱装载率，比较吃水、纵倾和复原力臂（GZ）。静水力与性能结果可以导出为 Excel，也可只导出选中的单元格，并把工作表里的重量项目粘贴到装载工况。

<a href="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png"><img src="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png" alt="装载工况工作区。选中满载工况后，可查看该工况的液舱数据和共用的固定重量。" width="850"></a>

*装载工况工作区。选中满载工况后，可查看该工况的液舱数据和共用的固定重量。*

### <img src="FreeShip-Qt/docs/assets/readme/contents/flow.png" alt="" width="20"> OpenFOAM 联调

从「计算 → OpenFOAM」打开当前船模的仿真工作区。你可以先生成并检查网格，再模拟船体在静水或规则波中的升沉与纵倾，或用桨盘模型分析推进力与船体阻力的平衡。

计算完成后，可回放流场、沿测线或切面采样，并对比不同工况下的水位、纵向力和纵倾力矩。通过「菜单 → 打开 OpenFOAM 算例」，还可以直接查看已保存的结果。

| 横切面上的流速（m/s） | 横切面上的水相体积分数 |
| --- | --- |
| <a href="FreeShip-Qt/docs/assets/readme/en/foam-section-speed.png"><img src="FreeShip-Qt/docs/assets/readme/en/foam-section-speed.png" alt="横切面上的流速（m/s）" width="420"></a> | <a href="FreeShip-Qt/docs/assets/readme/en/foam-section-water-fraction.png"><img src="FreeShip-Qt/docs/assets/readme/en/foam-section-water-fraction.png" alt="横切面上的水相体积分数" width="420"></a> |

*白色区域是船体截面。右图中，红色表示水，蓝色表示空气。*

<a href="FreeShip-Qt/docs/assets/readme/en/foam-hull-pressure.png"><img src="FreeShip-Qt/docs/assets/readme/en/foam-hull-pressure.png" alt="船体表面压力分布（Pa）" width="850"></a>

*船体表面压力分布（Pa）。*

### <img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> 可选的 OBJ 导入方式

可保留原网格、将其作为控制网格导入，或拟合为可编辑的船体曲面。拟合时可设置最大允许采样偏差。导入前可在图层树里分配原文件中的组。

<a href="FreeShip-Qt/docs/assets/readme/en/obj-import.png"><img src="FreeShip-Qt/docs/assets/readme/en/obj-import.png" alt="OBJ 导入窗口。选择拟合船体曲面后，可调整最大允许采样偏差。" width="800"></a>

*OBJ 导入窗口。选择拟合船体曲面后，可调整最大允许采样偏差。*

### <img src="FreeShip-Qt/docs/assets/readme/contents/template.png" alt="" width="20"> 造模样板与插接模架

从横剖站按外板厚度向内扣厚，生成可制作的样板轮廓。插接模架还能输出带槽口的横板和中心纵板。可按比例输出带对位标记的 A4 拼页 PDF，也可把每个站位分别导出为 DXF。

<a href="FreeShip-Qt/docs/assets/readme/en/station-template.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-template.png" alt="扣除 6 mm 外板厚度的造模样板预览。" width="760"></a>

*扣除 6 mm 外板厚度的造模样板预览。*

<a href="FreeShip-Qt/docs/assets/readme/en/station-assembly-guide.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-assembly-guide.png" alt="样板 A4 拼接示意。按页码和标记对齐。" width="700"></a>

*样板 A4 拼接示意。按页码和标记对齐。*

### <img src="FreeShip-Qt/docs/assets/readme/contents/cube.png" alt="" width="20"> 3D 打印船壳

指定成品船长与壁厚，生成敞口船壳 STL。软件保留船壳外表面，向内生成内壁并连接舷缘，导出后可交给切片软件检查。

<a href="FreeShip-Qt/docs/assets/readme/en/print-hull-stl.png"><img src="FreeShip-Qt/docs/assets/readme/en/print-hull-stl.png" alt="导出的 STL。示例成品船长 250 mm。" width="720"></a>

*导出的 STL。示例成品船长 250 mm。*

<a href="FreeShip-Qt/docs/assets/readme/en/print-hull-cross-section.png"><img src="FreeShip-Qt/docs/assets/readme/en/print-hull-cross-section.png" alt="同一 STL 的横截面，可查看外壁、内壁和舷缘。" width="720"></a>

*同一 STL 的横截面，可查看外壁、内壁和舷缘。*

### <img src="FreeShip-Qt/docs/assets/readme/contents/recover.png" alt="" width="20"> 异常恢复与后台计算

异常退出后可从恢复副本找回已记录的改动。计算任务可在后台运行和取消，外部求解器按任务使用独立目录。界面提供 22 种语言，可设定第一语言和第二语言并用快捷键切换。

<a name="fs26-fixes"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="20"> 修复了旧版 FS 的哪些 Bug

这里的旧版指 FREE!ship Plus in Lazarus 的固定提交 [1de17e99](https://github.com/markmal/freeship-plus-in-lazarus/tree/1de17e99fb2b1cc559cdf27c5cafb595a627a641)。下列 23 条涵盖项目《上游问题》记录，每条给出具体问题和可能影响。

[完整修复记录](FreeShip-Qt/docs/upstream-fixes/catalog.md)

<details>
<summary><img src="FreeShip-Qt/docs/assets/readme/contents/files.png" alt="" width="20"> <strong>工程文件、图像与撤销</strong> · 9 项修复</summary>

#### 保存失败后原文件可能不完整 &nbsp;·&nbsp; [记录&nbsp;01](FreeShip-Qt/docs/upstream-fixes/catalog.md#u01)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了先移走正式文件、再写新文件的问题，改为完整写入临时文件后再替换。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 如果写入或替换失败，原文件名下可能没有完整工程。

#### 打不开新文件时丢掉当前工作 &nbsp;·&nbsp; [记录&nbsp;02](FreeShip-Qt/docs/upstream-fixes/catalog.md#u02)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了验证新文件前就清空当前模型的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 打开损坏、截断或不存在的工程时，可能丢掉当前尚未保存的改动。

#### 读写无法继续时卡住 &nbsp;·&nbsp; [记录&nbsp;03](FreeShip-Qt/docs/upstream-fixes/catalog.md#u03)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了文件读写没有进展时循环仍继续的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 文件读取途中被截断或写入无法前进时，程序可能一直等待。

#### 损坏文件可能被读成错连的模型 &nbsp;·&nbsp; [记录&nbsp;04](FreeShip-Qt/docs/upstream-fixes/catalog.md#u04)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了对 FBM 内部长度、数量和几何索引检查不完整的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 打开损坏文件时，程序可能中断，也可能把面连到错误的控制点上。

#### 重建失败后无法继续刷新 &nbsp;·&nbsp; [记录&nbsp;08](FreeShip-Qt/docs/upstream-fixes/catalog.md#u08)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 旧 Lazarus 分支修复了重建异常时忙碌状态未复位的问题，Qt 版在候选模型重建成功后才发布。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 一次几何重建失败就可能让后续重建或绘制被跳过。

#### 加载时提前通知中间状态 &nbsp;·&nbsp; [记录&nbsp;09](FreeShip-Qt/docs/upstream-fixes/catalog.md#u09)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 旧 Lazarus 分支修复了加载状态写入同名局部变量的问题，Qt 版采用独立的文档加载流程。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 模型尚未读完时，程序就可能通知监听器，暴露尚未准备好的几何状态。

#### 取消操作仍可能丢失重做 &nbsp;·&nbsp; [记录&nbsp;10](FreeShip-Qt/docs/upstream-fixes/catalog.md#u10)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了新操作确认前就截断重做历史的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 撤销后打开 Lackenby 船型变换，即使取消，也可能无法重做原来的操作。

#### 导入 JPEG 背景图时异常 &nbsp;·&nbsp; [记录&nbsp;14](FreeShip-Qt/docs/upstream-fixes/catalog.md#u14)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了加载 JPEG 背景图时访问已释放对象的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 导入图片时可能报错并中断操作。

#### 部分旧 FBM 船模无法打开 &nbsp;·&nbsp; [记录&nbsp;17](FreeShip-Qt/docs/upstream-fixes/catalog.md#u17)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了只按一种布局读取历史计算参数的问题，已确认的布局可读取，无效参数会提示重填。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 部分随附的旧 FBM 船模可能无法打开。 · [上游 Issue #111](https://github.com/markmal/freeship-plus-in-lazarus/issues/111)

</details>

<details>
<summary><img src="FreeShip-Qt/docs/assets/readme/contents/hydro.png" alt="" width="20"> <strong>单位、静水力与稳性</strong> · 8 项修复</summary>

#### 密度和排水质量换算错误 &nbsp;·&nbsp; [记录&nbsp;05](FreeShip-Qt/docs/upstream-fixes/catalog.md#u05)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了英制密度及部分阻力方法的排水质量换算问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 旧版把 1.025 t/m³ 的密度换算得偏高约 1.60%，还可能把排水质量按体积换算，影响后续计算。

#### 切换单位后剖面跑位 &nbsp;·&nbsp; [记录&nbsp;06](FreeShip-Qt/docs/upstream-fixes/catalog.md#u06)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了公英制切换时船体已换算、剖切位置仍用旧数值的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 原来位于 10 m 的横剖站可能变成 10 ft，导致后续剖切取到另一位置。

#### 最大横剖面受模型摆放位置影响 &nbsp;·&nbsp; [记录&nbsp;07](FreeShip-Qt/docs/upstream-fixes/catalog.md#u07)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了最大水下横剖面的搜索依赖坐标原点和已显示站线的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 船体远离原点或未显示站线时，可能取错剖面，使横剖面积和相关船型系数失真。

#### 吃水表重复终点 &nbsp;·&nbsp; [记录&nbsp;12](FreeShip-Qt/docs/upstream-fixes/catalog.md#u12)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了静水力吃水表重复计算终点的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 例如，从 1 m 到 2 m 按 0.5 m 步长计算时，结果表可能列出两行 2 m。

#### 静水力计算会隐式写文件 &nbsp;·&nbsp; [记录&nbsp;15](FreeShip-Qt/docs/upstream-fixes/catalog.md#u15)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了静水力计算在工作目录写入固定名称附表的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 计算在只读目录中可能失败，已有同名文件也可能被覆盖。

#### 生成报告可能改动船形，部分设置也会失效 &nbsp;·&nbsp; [记录&nbsp;18](FreeShip-Qt/docs/upstream-fixes/catalog.md#u18)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了报告自动对齐基线只移动未锁定点的问题，并处理了水温未保存、30 °C 返回零黏度和风面积参考位置未写回的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 生成报告可能改变船形，计算也可能使用零黏度或与用户输入不同的参数。

#### 月池和多个浮体的面积积分错误 &nbsp;·&nbsp; [记录&nbsp;19](FreeShip-Qt/docs/upstream-fixes/catalog.md#u19)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了截面孔洞扣除、分离轮廓求和和惯性矩积分的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 带月池的船体或多体船可能得到错误的水线面积、惯性矩和稳心指标。

#### 未达到目标排水量的点被写入 GZ 曲线 &nbsp;·&nbsp; [记录&nbsp;23](https://github.com/markmal/freeship-plus-in-lazarus/blob/1de17e99fb2b1cc559cdf27c5cafb595a627a641/Units/FreeHydrostaticCalc.inc#L1214-L1246)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了固定排水量稳性计算将未达到目标排水量的结果纳入曲线的问题，失败点会被标记。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 这些点可能影响复原力臂消失角和气象衡准的估算。 · [本次复现记录](FreeShip-Qt/docs/upstream-fixes/catalog.md#u23)

</details>

<details>
<summary><img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> <strong>外部求解、展开与文件导出</strong> · 6 项修复</summary>

#### 外部计算失败后继续等待或读结果 &nbsp;·&nbsp; [记录&nbsp;11](FreeShip-Qt/docs/upstream-fixes/catalog.md#u11)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了外部求解器缺少超时、失败反馈和任务隔离的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 程序可能一直等待，或在失败后进入结果读取流程，混用上一次的输出。

#### STL 多出镜像面 &nbsp;·&nbsp; [记录&nbsp;13](FreeShip-Qt/docs/upstream-fixes/catalog.md#u13)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了 STL 导出不检查图层对称设置的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 非对称部件或已经建好的完整船体可能多出镜像面，导致导出几何与设计不一致。

#### 板材展开误差与方案评分不准确 &nbsp;·&nbsp; [记录&nbsp;16](FreeShip-Qt/docs/upstream-fixes/catalog.md#u16)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了展开的三角形面积公式，以及把长度误差与面积误差直接相加的评分方式。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 平板可能显示虚假误差，同一板片也可能因换单位或缩尺而选出不同的展开方案。

#### Archimedes HLL 导出的 XML 和参考位置有误 &nbsp;·&nbsp; [记录&nbsp;20](FreeShip-Qt/docs/upstream-fixes/catalog.md#u20)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了 HLL 导出的 XML 转义、吃水标志坐标和米制换算问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 接收软件可能拒绝文件，或读到错误的尺度与参考位置。

#### PAM 导出把英尺换成米的方向写反 &nbsp;·&nbsp; [记录&nbsp;21](FreeShip-Qt/docs/upstream-fixes/catalog.md#u21)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了英制船模导出 PAM 时使用了倒数换算系数的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 1 ft 可能被写成约 3.28 m，正确值是 0.3048 m，因此导出的坐标可能严重失真。

#### 加速与制动计算的主机惯性矩单位前后不一致 &nbsp;·&nbsp; [记录&nbsp;22](FreeShip-Qt/docs/upstream-fixes/catalog.md#u22)

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了 RVRSSHIP 界面和已核定求解器的惯性矩单位冲突。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 按 t·m² 标签填写时，求解器会按 kg·m² 读取，收到的惯性矩可能比预期小 1000 倍，进而影响加速和制动结果。

</details>

<a name="fs26-install"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/download.png" alt="" width="20"> 各系统如何安装

### <img src="FreeShip-Qt/docs/assets/readme/contents/windows.png" alt="" width="20"> Windows

Windows 10/11 · x64

[**下载 Windows 安装程序**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Windows-x64-Setup.exe)

1. 双击下载的 `.exe`，选择安装器语言和安装位置。
2. 完成安装后，从开始菜单打开 FreeShip 26。

### <img src="FreeShip-Qt/docs/assets/readme/contents/linux.png" alt="" width="20"> Linux

Flatpak · x86_64

[**下载 Linux Flatpak**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Linux-x86_64.flatpak) · [Linux 安装教程](FreeShip-Qt/docs/linux-install.md)

### <img src="FreeShip-Qt/docs/assets/readme/contents/mac.png" alt="" width="20"> macOS

macOS 15 或更高版本

[**下载 Apple Silicon 版**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-arm64.dmg) · [**下载 Intel 版**](https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-x86_64.dmg)

1. 在菜单栏的「关于本机」中查看「芯片」或「处理器」，选择对应的安装包。
2. 打开 `.dmg`，将 FreeShip 26 拖入「应用程序」，再从「应用程序」打开。

> <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> 这两个包尚未经过 Apple 公证。如果首次打开被拦截，请核对文件来自项目发布页，再参考 Apple 的说明。 [Apple 官方说明](https://support.apple.com/zh-cn/102445)

<a name="fs26-credits"></a>

## <img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="20"> 致谢

感谢 Martijn van Engeland 创建 FREE!ship，Timoshenko Victor F. 开发 FREE!ship Plus，Mark Malakanov 将项目移植到 FPC/Lazarus。感谢 Tom 绘制可缩放图标、Sönke J. Peters 改进功能并修复问题，以及 Greg Green 的 ShipCAD 提供几何实现参考。

<a href="FreeShip-Qt/docs/assets/readme/en/about.png"><img src="FreeShip-Qt/docs/assets/readme/en/about.png" alt="FreeShip 26 英文「关于」窗口中的贡献名单。" width="800"></a>

*FreeShip 26 英文「关于」窗口中的贡献名单。*

---

FreeShip 26 以 GPLv3 或更高版本发布。随附的外部计算工具各有分发条件。

[最新发布](https://github.com/jiangshirong/FreeShip-26/releases/latest) · [许可证](COPYING) · [署名与来源](NOTICE.md) · [外部计算工具](FreeShip-Qt/docs/CALCULATION-TOOLS.md) · [回到顶部](#fs26-top)
