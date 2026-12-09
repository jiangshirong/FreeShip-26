<a name="fs26-top"></a>

<p align="center"><a href="README.md">English</a> · <strong>简体中文</strong> · <a href="README.ru.md">Русский</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/cover.webp" width="540" alt="FreeShip 26 — 开源船体设计与分析软件"></p>

<p align="center"><strong><a href="#fs26-install">下载与安装</a></strong> · <a href="https://github.com/jiangshirong/FreeShip-26/releases/latest">最新发布</a></p>

<p align="center"><a href="#fs26-appearance"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/views.png" width="16"/> <strong>软件界面</strong></a>   ·   <a href="#fs26-new"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/features.png" width="16"/> <strong>新增功能</strong></a>   ·   <a href="#fs26-fixes"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" width="16"/> <strong>旧版修复</strong></a>   ·   <a href="#fs26-install"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/download.png" width="16"/> <strong>各系统安装</strong></a>   ·   <a href="#fs26-credits"><img alt="" src="FreeShip-Qt/docs/assets/readme/contents/credits.png" width="16"/> <strong>致谢</strong></a></p>

<details>
<summary>展开文字版</summary>

<!-- readme-text:begin -->

# <img src="FreeShip-Qt/docs/assets/readme/contents/logo.png" alt="" width="20"> FreeShip 26

[English](README.md) · **简体中文** · [Русский](README.ru.md)

**开源船体设计与分析软件**

用控制网编辑船体曲面，计算静水力与稳性，并从同一份船模生成图纸和制作文件。FreeShip 26 延续 FREE!ship Plus 的建模方式和 FBM 格式，采用 C++ 与 Qt 6。

**[下载与安装](#fs26-install)** · [最新发布](https://github.com/jiangshirong/FreeShip-26/releases/latest)

[<img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="16"> **软件界面**](#fs26-appearance) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="16"> **新增功能**](#fs26-new) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="16"> **旧版修复**](#fs26-fixes) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/download.png" alt="" width="16"> **各系统安装**](#fs26-install) &nbsp; · &nbsp; [<img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="16"> **致谢**](#fs26-credits)

## <img src="FreeShip-Qt/docs/assets/readme/contents/views.png" alt="" width="20"> 看起来长什么样

<a href="FreeShip-Qt/docs/assets/readme/raw/main-window.png"><img src="FreeShip-Qt/docs/assets/readme/raw/main-window.png" alt="主窗口四视图。用正交视图检查线型，用透视视图观察整体船形。" width="900"></a>

*主窗口四视图。用正交视图检查线型，用透视视图观察整体船形。*

<a href="FreeShip-Qt/docs/assets/readme/raw/linesplan.png"><img src="FreeShip-Qt/docs/assets/readme/raw/linesplan.png" alt="型线图。将纵剖线、横剖线和半宽水线排在同一张图上。" width="700"></a>

*型线图。将纵剖线、横剖线和半宽水线排在同一张图上。*

<a href="FreeShip-Qt/docs/assets/readme/raw/plates.png"><img src="FreeShip-Qt/docs/assets/readme/raw/plates.png" alt="板材展开。在二维画布上摆放板片，查看展开后的形状。" width="700"></a>

*板材展开。在二维画布上摆放板片，查看展开后的形状。*

## <img src="FreeShip-Qt/docs/assets/readme/contents/features.png" alt="" width="20"> 相比旧版的新增功能

### <img src="FreeShip-Qt/docs/assets/readme/contents/tabs.png" alt="" width="20"> 多船模与实时对照

在一个窗口里用标签页切换多个船模，也可按目录筛选最近打开的项目。拖动控制点时，可对照修改前后的剖线和细分曲线。比较船模或横剖面时，可直接选一个 FBM 文件作为参考。

<a href="FreeShip-Qt/docs/assets/readme/en/document-tabs.png"><img src="FreeShip-Qt/docs/assets/readme/en/document-tabs.png" alt="在同一窗口切换已打开的船模。" width="750"></a>

*在同一窗口切换已打开的船模。*

<a href="FreeShip-Qt/docs/assets/readme/en/station-comparison.png"><img src="FreeShip-Qt/docs/assets/readme/en/station-comparison.png" alt="横剖面对照。图中同时显示参考剖线与当前船模剖线。" width="800"></a>

*横剖面对照。图中同时显示参考剖线与当前船模剖线。*

### <img src="FreeShip-Qt/docs/assets/readme/contents/table.png" alt="" width="20"> 装载工况与结果表

在同一份 FBM 中保存多套装载工况，填写固定重量和液舱装载率，比较吃水、纵倾和复原力臂（GZ）。静水力与性能结果可以导出为 Excel，也可只导出选中的单元格，并把工作表里的重量项目粘贴到装载工况。

<a href="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png"><img src="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png" alt="装载工况工作区。选中满载工况后，可查看该工况的液舱数据和共用的固定重量。" width="850"></a>

*装载工况工作区。选中满载工况后，可查看该工况的液舱数据和共用的固定重量。*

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

### <img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> 可选的 OBJ 导入方式

可保留原网格、将其作为控制网格导入，或拟合为可编辑的船体曲面。拟合时可设置最大允许采样偏差。导入前可在图层树里分配原文件中的组。

<a href="FreeShip-Qt/docs/assets/readme/en/obj-import.png"><img src="FreeShip-Qt/docs/assets/readme/en/obj-import.png" alt="OBJ 导入窗口。选择拟合船体曲面后，可调整最大允许采样偏差。" width="800"></a>

*OBJ 导入窗口。选择拟合船体曲面后，可调整最大允许采样偏差。*

### <img src="FreeShip-Qt/docs/assets/readme/contents/recover.png" alt="" width="20"> 异常恢复与后台计算

异常退出后可从恢复副本找回已记录的改动。计算任务可在后台运行和取消，外部求解器按任务使用独立目录。界面提供 22 种语言，可设定第一语言和第二语言并用快捷键切换。

### <img src="FreeShip-Qt/docs/assets/readme/contents/flow.png" alt="" width="20"> OpenFOAM 联调

Windows 工作版可从「重工具 → OpenFOAM」提交算例，查看网格、流场时间帧和载荷曲线，并对比两组工况。这一入口目前仅见于 Windows 工作版，阻力结果仍在结合网格和基准试验复核。

<a href="FreeShip-Qt/docs/assets/readme/en/openfoam-case-comparison.png"><img src="FreeShip-Qt/docs/assets/readme/en/openfoam-case-comparison.png" alt="Windows 工作版 · OpenFOAM 的两组纵向力曲线与时间窗统计。" width="800"></a>

*Windows 工作版 · OpenFOAM 的两组纵向力曲线与时间窗统计。*

## <img src="FreeShip-Qt/docs/assets/readme/contents/fixes.png" alt="" width="20"> 修复了旧版 FS 的哪些 Bug

这里的旧版指 FREE!ship Plus in Lazarus 的固定提交 [1de17e99](https://github.com/markmal/freeship-plus-in-lazarus/tree/1de17e99fb2b1cc559cdf27c5cafb595a627a641)。下列 23 条涵盖项目《上游问题》记录，每条给出具体问题和可能影响。

[完整修复记录](FreeShip-Qt/docs/upstream-fixes/catalog.md)

### <img src="FreeShip-Qt/docs/assets/readme/contents/files.png" alt="" width="20"> 工程文件、图像与撤销

#### 保存失败后原文件可能不完整

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了先移走正式文件、再写新文件的问题，改为完整写入临时文件后再替换。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 如果写入或替换失败，原文件名下可能没有完整工程。

[记录 01](FreeShip-Qt/docs/upstream-fixes/catalog.md#u01)

#### 打不开新文件时丢掉当前工作

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了验证新文件前就清空当前模型的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 打开损坏、截断或不存在的工程时，可能丢掉当前尚未保存的改动。

[记录 02](FreeShip-Qt/docs/upstream-fixes/catalog.md#u02)

#### 读写无法继续时卡住

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了文件读写没有进展时循环仍继续的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 文件读取途中被截断或写入无法前进时，程序可能一直等待。

[记录 03](FreeShip-Qt/docs/upstream-fixes/catalog.md#u03)

#### 损坏文件可能被读成错连的模型

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了对 FBM 内部长度、数量和几何索引检查不完整的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 打开损坏文件时，程序可能中断，也可能把面连到错误的控制点上。

[记录 04](FreeShip-Qt/docs/upstream-fixes/catalog.md#u04)

#### 重建失败后无法继续刷新

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 旧 Lazarus 分支修复了重建异常时忙碌状态未复位的问题，Qt 版在候选模型重建成功后才发布。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 一次几何重建失败就可能让后续重建或绘制被跳过。

[记录 08](FreeShip-Qt/docs/upstream-fixes/catalog.md#u08)

#### 加载时提前通知中间状态

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 旧 Lazarus 分支修复了加载状态写入同名局部变量的问题，Qt 版采用独立的文档加载流程。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 模型尚未读完时，程序就可能通知监听器，暴露尚未准备好的几何状态。

[记录 09](FreeShip-Qt/docs/upstream-fixes/catalog.md#u09)

#### 取消操作仍可能丢失重做

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了新操作确认前就截断重做历史的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 撤销后打开 Lackenby 船型变换，即使取消，也可能无法重做原来的操作。

[记录 10](FreeShip-Qt/docs/upstream-fixes/catalog.md#u10)

#### 导入 JPEG 背景图时异常

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了加载 JPEG 背景图时访问已释放对象的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 导入图片时可能报错并中断操作。

[记录 14](FreeShip-Qt/docs/upstream-fixes/catalog.md#u14)

#### 部分旧 FBM 船模无法打开

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了只按一种布局读取历史计算参数的问题，已确认的布局可读取，无效参数会提示重填。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 部分随附的旧 FBM 船模可能无法打开。

[记录 17](FreeShip-Qt/docs/upstream-fixes/catalog.md#u17) · [上游 Issue #111](https://github.com/markmal/freeship-plus-in-lazarus/issues/111)

### <img src="FreeShip-Qt/docs/assets/readme/contents/hydro.png" alt="" width="20"> 单位、静水力与稳性

#### 密度和排水质量换算错误

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了英制密度及部分阻力方法的排水质量换算问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 旧版把 1.025 t/m³ 的密度换算得偏高约 1.60%，还可能把排水质量按体积换算，影响后续计算。

[记录 05](FreeShip-Qt/docs/upstream-fixes/catalog.md#u05)

#### 切换单位后剖面跑位

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了公英制切换时船体已换算、剖切位置仍用旧数值的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 原来位于 10 m 的横剖站可能变成 10 ft，导致后续剖切取到另一位置。

[记录 06](FreeShip-Qt/docs/upstream-fixes/catalog.md#u06)

#### 最大横剖面受模型摆放位置影响

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了最大水下横剖面的搜索依赖坐标原点和已显示站线的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 船体远离原点或未显示站线时，可能取错剖面，使横剖面积和相关船型系数失真。

[记录 07](FreeShip-Qt/docs/upstream-fixes/catalog.md#u07)

#### 吃水表重复终点

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了静水力吃水表重复计算终点的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 例如，从 1 m 到 2 m 按 0.5 m 步长计算时，结果表可能列出两行 2 m。

[记录 12](FreeShip-Qt/docs/upstream-fixes/catalog.md#u12)

#### 静水力计算会隐式写文件

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了静水力计算在工作目录写入固定名称附表的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 计算在只读目录中可能失败，已有同名文件也可能被覆盖。

[记录 15](FreeShip-Qt/docs/upstream-fixes/catalog.md#u15)

#### 生成报告可能改动船形，部分设置也会失效

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了报告自动对齐基线只移动未锁定点的问题，并处理了水温未保存、30 °C 返回零黏度和风面积参考位置未写回的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 生成报告可能改变船形，计算也可能使用零黏度或与用户输入不同的参数。

[记录 18](FreeShip-Qt/docs/upstream-fixes/catalog.md#u18)

#### 月池和多个浮体的面积积分错误

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了截面孔洞扣除、分离轮廓求和和惯性矩积分的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 带月池的船体或多体船可能得到错误的水线面积、惯性矩和稳心指标。

[记录 19](FreeShip-Qt/docs/upstream-fixes/catalog.md#u19)

#### 未达到目标排水量的点被写入 GZ 曲线

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了固定排水量稳性计算将未达到目标排水量的结果纳入曲线的问题，失败点会被标记。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 这些点可能影响复原力臂消失角和气象衡准的估算。

[记录 23](https://github.com/markmal/freeship-plus-in-lazarus/blob/1de17e99fb2b1cc559cdf27c5cafb595a627a641/Units/FreeHydrostaticCalc.inc#L1214-L1246) · [本次复现记录](FreeShip-Qt/docs/upstream-fixes/catalog.md#u23)

### <img src="FreeShip-Qt/docs/assets/readme/contents/import.png" alt="" width="20"> 外部求解、展开与文件导出

#### 外部计算失败后继续等待或读结果

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了外部求解器缺少超时、失败反馈和任务隔离的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 程序可能一直等待，或在失败后进入结果读取流程，混用上一次的输出。

[记录 11](FreeShip-Qt/docs/upstream-fixes/catalog.md#u11)

#### STL 多出镜像面

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了 STL 导出不检查图层对称设置的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 非对称部件或已经建好的完整船体可能多出镜像面，导致导出几何与设计不一致。

[记录 13](FreeShip-Qt/docs/upstream-fixes/catalog.md#u13)

#### 板材展开误差与方案评分不准确

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了展开的三角形面积公式，以及把长度误差与面积误差直接相加的评分方式。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 平板可能显示虚假误差，同一板片也可能因换单位或缩尺而选出不同的展开方案。

[记录 16](FreeShip-Qt/docs/upstream-fixes/catalog.md#u16)

#### Archimedes HLL 导出的 XML 和参考位置有误

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了 HLL 导出的 XML 转义、吃水标志坐标和米制换算问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 接收软件可能拒绝文件，或读到错误的尺度与参考位置。

[记录 20](FreeShip-Qt/docs/upstream-fixes/catalog.md#u20)

#### PAM 导出把英尺换成米的方向写反

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了英制船模导出 PAM 时使用了倒数换算系数的问题。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 1 ft 可能被写成约 3.28 m，正确值是 0.3048 m，因此导出的坐标可能严重失真。

[记录 21](FreeShip-Qt/docs/upstream-fixes/catalog.md#u21)

#### 加速与制动计算的主机惯性矩单位前后不一致

- <img src="FreeShip-Qt/docs/assets/readme/contents/check.png" alt="" width="16"> **修复内容** — 修复了 RVRSSHIP 界面和已核定求解器的惯性矩单位冲突。
- <img src="FreeShip-Qt/docs/assets/readme/contents/warning.png" alt="" width="16"> **旧版影响** — 按 t·m² 标签填写时，求解器会按 kg·m² 读取，收到的惯性矩可能比预期小 1000 倍，进而影响加速和制动结果。

[记录 22](FreeShip-Qt/docs/upstream-fixes/catalog.md#u22)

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

## <img src="FreeShip-Qt/docs/assets/readme/contents/credits.png" alt="" width="20"> 致谢

### 上游项目

感谢 Martijn van Engeland 创建 FREE!ship，Timoshenko Victor F. 开发 FREE!ship Plus，Mark Malakanov 将项目移植到 FPC/Lazarus。感谢 Tom 绘制可缩放图标、Sönke J. Peters 改进功能并修复问题，以及 Greg Green 的 ShipCAD 提供几何实现参考。

<a href="FreeShip-Qt/docs/assets/readme/en/about.png"><img src="FreeShip-Qt/docs/assets/readme/en/about.png" alt="FreeShip 26 英文「关于」窗口中的贡献名单。" width="800"></a>

*FreeShip 26 英文「关于」窗口中的贡献名单。*

---

FreeShip 26 以 GPLv3 或更高版本发布。随附的外部计算工具各有分发条件。

[许可证](COPYING) · [署名与来源](NOTICE.md) · [外部计算工具](FreeShip-Qt/docs/CALCULATION-TOOLS.md) · [回到顶部](#fs26-top)

<!-- readme-text:end -->

</details>

<a name="fs26-appearance"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/appearance.webp" width="540" alt="看起来长什么样"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/interface-1.webp" width="540" alt="主窗口四视图。用正交视图检查线型，用透视视图观察整体船形。"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/raw/main-window.png" title="主窗口四视图。用正交视图检查线型，用透视视图观察整体船形。">查看原尺寸截图</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/interface-2.webp" width="540" alt="型线图。将纵剖线、横剖线和半宽水线排在同一张图上。"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/raw/linesplan.png" title="型线图。将纵剖线、横剖线和半宽水线排在同一张图上。">查看原尺寸截图</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/interface-3.webp" width="540" alt="板材展开。在二维画布上摆放板片，查看展开后的形状。"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/raw/plates.png" title="板材展开。在二维画布上摆放板片，查看展开后的形状。">查看原尺寸截图</a></p>

<a name="fs26-new"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/new.webp" width="540" alt="相比旧版的新增功能"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/feature-01.webp" width="540" alt="多船模与实时对照"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/document-tabs.png" title="在同一窗口切换已打开的船模。">查看原尺寸截图 1</a> · <a href="FreeShip-Qt/docs/assets/readme/en/station-comparison.png" title="横剖面对照。图中同时显示参考剖线与当前船模剖线。">查看原尺寸截图 2</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/feature-02.webp" width="540" alt="装载工况与结果表"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/loading-conditions.png" title="装载工况工作区。选中满载工况后，可查看该工况的液舱数据和共用的固定重量。">查看原尺寸截图</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/feature-03.webp" width="540" alt="造模样板与插接模架"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/station-template.png" title="扣除 6 mm 外板厚度的造模样板预览。">查看原尺寸截图 1</a> · <a href="FreeShip-Qt/docs/assets/readme/en/station-assembly-guide.png" title="样板 A4 拼接示意。按页码和标记对齐。">查看原尺寸截图 2</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/feature-04.webp" width="540" alt="3D 打印船壳"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/print-hull-stl.png" title="导出的 STL。示例成品船长 250 mm。">查看原尺寸截图 1</a> · <a href="FreeShip-Qt/docs/assets/readme/en/print-hull-cross-section.png" title="同一 STL 的横截面，可查看外壁、内壁和舷缘。">查看原尺寸截图 2</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/feature-05.webp" width="540" alt="可选的 OBJ 导入方式"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/obj-import.png" title="OBJ 导入窗口。选择拟合船体曲面后，可调整最大允许采样偏差。">查看原尺寸截图</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/feature-06.webp" width="540" alt="异常恢复与后台计算"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/feature-07.webp" width="540" alt="OpenFOAM 联调"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/openfoam-case-comparison.png" title="Windows 工作版 · OpenFOAM 的两组纵向力曲线与时间窗统计。">查看原尺寸截图</a></p>

<a name="fs26-fixes"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fixes.webp" width="540" alt="修复了旧版 FS 的哪些 Bug"></p>

<p align="center"><a href="https://github.com/markmal/freeship-plus-in-lazarus/tree/1de17e99fb2b1cc559cdf27c5cafb595a627a641">1de17e99</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md">完整修复记录</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-1-1.webp" width="540" alt="保存失败后原文件可能不完整; 打不开新文件时丢掉当前工作"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u01">记录 01</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u02">记录 02</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-1-2.webp" width="540" alt="读写无法继续时卡住; 损坏文件可能被读成错连的模型"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u03">记录 03</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u04">记录 04</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-1-3.webp" width="540" alt="重建失败后无法继续刷新; 加载时提前通知中间状态"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u08">记录 08</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u09">记录 09</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-1-4.webp" width="540" alt="取消操作仍可能丢失重做; 导入 JPEG 背景图时异常"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u10">记录 10</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u14">记录 14</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-1-5.webp" width="540" alt="部分旧 FBM 船模无法打开"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u17">记录 17</a> · <a href="https://github.com/markmal/freeship-plus-in-lazarus/issues/111">上游 Issue #111</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-2-1.webp" width="540" alt="密度和排水质量换算错误; 切换单位后剖面跑位"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u05">记录 05</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u06">记录 06</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-2-2.webp" width="540" alt="最大横剖面受模型摆放位置影响; 吃水表重复终点"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u07">记录 07</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u12">记录 12</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-2-3.webp" width="540" alt="静水力计算会隐式写文件; 生成报告可能改动船形，部分设置也会失效"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u15">记录 15</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u18">记录 18</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-2-4.webp" width="540" alt="月池和多个浮体的面积积分错误; 未达到目标排水量的点被写入 GZ 曲线"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u19">记录 19</a> · <a href="https://github.com/markmal/freeship-plus-in-lazarus/blob/1de17e99fb2b1cc559cdf27c5cafb595a627a641/Units/FreeHydrostaticCalc.inc#L1214-L1246">记录 23</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u23">本次复现记录</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-3-1.webp" width="540" alt="外部计算失败后继续等待或读结果; STL 多出镜像面"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u11">记录 11</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u13">记录 13</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-3-2.webp" width="540" alt="板材展开误差与方案评分不准确; Archimedes HLL 导出的 XML 和参考位置有误"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u16">记录 16</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u20">记录 20</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/fix-3-3.webp" width="540" alt="PAM 导出把英尺换成米的方向写反; 加速与制动计算的主机惯性矩单位前后不一致"></p>

<p align="center"><a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u21">记录 21</a> · <a href="FreeShip-Qt/docs/upstream-fixes/catalog.md#u22">记录 22</a></p>

<a name="fs26-install"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/install.webp" width="540" alt="各系统如何安装"></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/windows.webp" width="540" alt="Windows"></p>

<p align="center"><a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Windows-x64-Setup.exe"><strong>下载 Windows 安装程序</strong></a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/linux.webp" width="540" alt="Linux"></p>

<p align="center"><a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-Linux-x86_64.flatpak"><strong>下载 Linux Flatpak</strong></a> · <a href="FreeShip-Qt/docs/linux-install.md">Linux 安装教程</a></p>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/macos.webp" width="540" alt="macOS"></p>

<p align="center"><a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-arm64.dmg"><strong>下载 Apple Silicon 版</strong></a> · <a href="https://github.com/jiangshirong/FreeShip-26/releases/latest/download/FreeShip-26-macos-x86_64.dmg"><strong>下载 Intel 版</strong></a> · <a href="https://support.apple.com/zh-cn/102445">Apple 官方说明</a></p>

<a name="fs26-credits"></a>

<p align="center"><img src="FreeShip-Qt/docs/assets/readme/visual/zh-CN/credits.webp" width="540" alt="致谢"></p>

<p align="center"><a href="FreeShip-Qt/docs/assets/readme/en/about.png" title="FreeShip 26 英文「关于」窗口中的贡献名单。">查看原尺寸截图</a> · <a href="COPYING">许可证</a> · <a href="NOTICE.md">署名与来源</a> · <a href="FreeShip-Qt/docs/CALCULATION-TOOLS.md">外部计算工具</a> · <a href="#fs26-top">回到顶部</a></p>
