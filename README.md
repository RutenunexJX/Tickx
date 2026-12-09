# Tickx

源码仓库：[RutenunexJX/Tickx](https://github.com/RutenunexJX/Tickx)。

当前版本为 `v0.16.0`。

0.16.0 移除了桌面、命令行和 SDK 的仿真、录波导入及结果比对功能。旧工程中的绘图仍可编辑和保存，打开工程无需读取外部录波文件。

SVG 和 PNG 成对导出支持中断恢复，长时间轴及高位 tick 可定位。

0.15.16 起，选择信号后可直接新建分组。总线和枚举片段的前后复制统一放在画布右键菜单，支持落点预览和撤销。

恢复草稿后保存时会检查原工程是否已被外部修改。不同场景的导出文件名发生冲突时会保留两组图片。无法在工程刻度内表达高低电平的时钟会给出诊断。

若导出目录内已有同一场景的旧版产物，可用 `--images-only` 更新两张图片。

0.15.12 移除通用新增通道、通道／分组属性和隐藏选中信号操作，包括对应的右键与双击入口。画布可分别新增时钟、位信号和总线，也可恢复旧工程中已隐藏的项目。

0.15.11 将波形导出统一为 SVG 和 PNG，两种图片均使用编辑器当前选中的样式，覆盖全部 10 套预设。DeskGrid 鱼骨节点可打开完整 Tickx，并按节点隔离工程恢复草稿。

0.15.6 复用波形分组查询索引，降低大型分组文档的模型采用、刷新及折叠展开开销；保持显示、编辑与文件格式。

0.15.4 修复首次显示的左侧重叠，以及横向调整窗口后的左下角空缺；初始化原生边框所需的 Windows API，保持既有布局、设置和接口。

0.15.3 启用 SuiteApp SDK 1.0.1，保留 wave 协议与原生组件接口；记录 Runtime 启动失败原因，并保持应用独立运行及未保存工程保护。

0.15.2 复用粘贴与重复预览，减少标记和关系编辑的索引刷新及撤销快照开销；修复自动保存防抖，
跳过未变化工程的重复解析，并对 Windows 原子保存的短暂占用进行有限重试。
`wavewidgets.dll` 新增兼容的时序更新接口，保留编辑历史和视口，支持撤销与重做。

风格配置新增实时预览页，可直接切换预设并查看亮色、暗色效果。正常波形统一使用所选的
方形或梯形边缘；dont-care、reserved、gated、disabled、X/Z 保留各自画法。
预览不会修改当前工程，点击 OK 后应用，Cancel 放弃，应用后支持撤销和重做。

Tickx 是数字时序图编辑器。桌面、CLI 及嵌入控件共用工程模型。可绘制时钟、位信号、总线和枚举，添加阶段标记与时序关系，在多个场景间切换，并按当前样式导出 SVG 和 PNG。

桌面设置和恢复数据仍使用 `WaveWorkbench / Wave Workbench`。DeskGrid 鱼骨节点通过受管进程打开完整应用。ZeroSlack 的 Wave block 调用 [波形编辑器](docs/wave-editor-v1.md)，历史波形快照通过 [静态预览](docs/wave-preview-v1.md) 呈现。

## 通用界面与主题

工具栏、菜单、输入编辑和参数控件使用仓库内固定版本的 ElaWidgetTools；
`View > Appearance` 支持跟随系统、浅色和深色。专用波形画布、整数 tick、撤销/重做、
CLI 与 `wavewidgets` v1 契约保持不变。迁移范围、许可证与验证边界见
[Ela 迁移清单](docs/ela-migration.md)。

`View > Signal and background styles` 统一设置画布的方形或梯形边沿及圆角，
正常 Clock、Bit、Bus 遵循同一规则，Actual 正常波形也使用该工程设置。
dont-care、reserved、gated、disabled、X/Z 等特殊波形保留各自的轮廓和标记，不受此规则约束。
单信号可调整配色、线宽和填充；旧工程中的单信号边沿覆盖不再造成混合风格。
独立的轻量 Wave Preview 统一使用方形边沿。

## 构建

要求：

- Qt **6.10.2**，包含 Core、Gui、Widgets、WidgetsPrivate、Svg、Concurrent；
  测试另需 Test。Ela 使用 Qt 私有头文件，因此固定到此补丁版本。
- CMake 3.24 或更高版本。
- 支持 C++20 的编译器。
- Ninja。
当前验证环境为 Qt Creator 18.0.2、Qt 6.10.2、G++ 13.1.0、GDB 11.2、
CMake 3.30.5、Ninja 1.12.1。

在 PowerShell 中配置、构建和测试：

```powershell
$env:PATH='E:\QT6\Tools\mingw1310_64\bin;E:\QT6\Tools\Ninja;' + $env:PATH
E:\QT6\Tools\CMake_64\bin\cmake.exe -S . -B build -G Ninja `
  -DCMAKE_PREFIX_PATH=E:\QT6\6.10.2\mingw_64 `
  -DCMAKE_CXX_COMPILER=E:\QT6\Tools\mingw1310_64\bin\g++.exe `
  -DCMAKE_MAKE_PROGRAM=E:\QT6\Tools\Ninja\ninja.exe
E:\QT6\Tools\CMake_64\bin\cmake.exe --build build --parallel 4
E:\QT6\Tools\CMake_64\bin\ctest.exe --test-dir build --output-on-failure
```

分组画布基准已注册为 `wave-group-canvas-benchmark`（CTest 标签 `benchmark`），
默认执行 `small-group`，串行运行且限时 60 秒。定向调用：
`ctest --test-dir build -R '^wave-group-canvas-benchmark$' -V`。
耗时的 `large-group`、`large-flat` 场景需显式传给
`build/tests/wave-group-canvas-benchmark.exe`；补充注册不要求执行全量性能测试。
### Qt Creator

仓库提供 `Qt Creator - Debug` 和 `Qt Creator - Release` CMake presets。使用 Qt Creator
打开根目录 `CMakeLists.txt`，选择 Qt 6.10.2 Desktop Kit 和 Debug preset，即可点击 Build；
将运行目标设为 `Tickx` 后可直接 Run 或按 `F5` 调试。Qt Kit 配置、可用目标、
示例工程参数及命令行等价验证见 [docs/qt-creator.md](docs/qt-creator.md)。

启动内置演示场景：

```powershell
.\build\Tickx.exe
```

打开示例工程：

```powershell
.\build\Tickx.exe .\examples\handshake\project.wave.json
```

从工程导出 SVG 和 PNG 波形图：

```powershell
.\build\wave-generate.exe .\examples\handshake\project.wave.json `
  .\examples\handshake\exports
```

工程只有一个 Scenario 时自动使用该 Scenario；工程包含多个 Scenario 时必须追加
`--scenario=<稳定 ID 或唯一名称>`。旧版第三个位置参数形式的 Scenario ID 仍兼容。

桌面 File → Export 和 `wave-generate` 每次生成一张 SVG 矢量图和一张 PNG 位图。两者使用同一套波形绘制代码，支持编辑器的 10 套预设和单信号样式覆盖。桌面导出使用当前编辑中的工程和画布的明暗配色，命令行使用已保存的工程和运行时配色。
桌面可以导出全场景、当前选区或指定时间范围，并设置宽度、PNG DPI，以及关系、标记和注释的可见性。

跨应用文件接口：

```powershell
.\build\wave-bridge.exe describe project.wave.json workspace.json
.\build\wave-bridge.exe import-signals project.wave.json signals.json output.wave.json
.\build\wave-bridge.exe link-frame project.wave.json frame-reference.json output.wave.json
.\build\wave-bridge.exe pinloom-entry project.wave.json exports pinloom-entry.json
```

`import-signals` 与 `pinloom-entry` 在多 Scenario 工程中同样要求尾随
`--scenario=<稳定 ID 或唯一名称>`；`describe` 与 `link-frame` 仍是工程级操作，且
workspace manifest 的 Generate 命令模板会公开该选择器。

契约见 [docs/integration-contracts.md](docs/integration-contracts.md)。

统一无界面读取、校验与原子波形编辑：

```powershell
.\build\wave-cli.exe capabilities --pretty
.\build\wave-cli.exe generate .\examples\handshake\project.wave.json .\generated
.\build\wave-cli.exe bridge describe project.wave.json workspace.json
.\build\wave-cli.exe new .\drawing "--name=Handshake drawing" `
  "--duration=80 ns" --operations=.\tests\fixtures\cli-new-operations.json --pretty
.\build\wave-cli.exe inspect .\examples\handshake\project.wave.json --summary --pretty
.\build\wave-cli.exe signals .\examples\handshake\project.wave.json `
  "--match=req" --kind=bit --exact --pretty
.\build\wave-cli.exe sample .\examples\handshake\project.wave.json "--at=80 ns" `
  --lane=req "--lane=data[7:0]"
.\build\wave-cli.exe window .\examples\handshake\project.wave.json `
  "--start=70 ns" "--end=130 ns" --lane=req "--lane=data[7:0]"
.\build\wave-cli.exe edges .\examples\handshake\project.wave.json `
  "--start=70 ns" "--end=130 ns" --edge=rising --lane=req --lane=ack --pretty
.\build\wave-cli.exe markers .\examples\handshake\project.wave.json `
  "--match=request" --kind=phase "--start=70 ns" "--end=130 ns" --pretty
.\build\wave-cli.exe relations .\examples\handshake\project.wave.json `
  "--match=within" "--start=70 ns" "--end=130 ns" --lane=req --pretty
.\build\wave-cli.exe validate .\examples\handshake\project.wave.json
.\build\wave-cli.exe apply .\examples\handshake\project.wave.json `
  .\tests\fixtures\cli-operations-range.json --dry-run --pretty
.\build\wave-cli.exe apply .\examples\handshake\project.wave.json `
  .\tests\fixtures\cli-duration-truncate-operations.json --dry-run --pretty
```

`wave-cli capabilities` 无需工程即可让宿主机器读取命令、operation、选择器、时间和值域能力。
`generate` 与 `bridge` 是对同目录旧工具的兼容适配器，旧入口继续有效；兼容适配器保留
旧工具的文本输出和退出码，并在 capabilities 的 `compatibilityCommands` 中明确标记为非结构化输出。便携包的最小操作示例和
运行顺序见 [docs/cli-quick-start.md](docs/cli-quick-start.md)。
能力文档同时公开 Draft 2020-12 JSON Schema 相对引用，以及每个 operation 的必填/可选字段、幂等性、
危险性和是否修改工程；Portable install 组件会将 Schema、CLI 文档、最小 operations 示例和 handshake 工程一并安装。
其他命令对 stdout/stderr 使用版本化 JSON，可从零创建工程，也支持 operations 从 stdin 输入、
显式输出文件、原地原子替换、dry-run、源 SHA-256 并发保护和稳定 ID；可按物理时间或时钟周期
采样、按名称或 ID 精简定位信号、直接查询可作为 Relation 端点的精确边沿、在不接触内部
Event ID 的情况下定位和审计既有 Relation、按名称/类型/时间窗口定位并诊断既有 Marker、
批量写入共享步长的多信号序列、查询局部波形、
清除、复制/移动
范围、延长或安全缩短时间轴，并新增、删除、重排或修改信号及其时钟。空白尾部可直接缩短；
若会裁剪现有波形则必须显式设置 `truncate`，预演和结果逐项报告裁剪/删除数量。空工程可直接
建立 Group、Clock、
Bit、Bus 与 Enum，Group 可修改、重排和删除且删除时保留成员，Enum 声明映射也可原子替换；
既有信号可用一个 operation 复制完整属性和波形，Clock 副本使用独立时钟域；现有波形边沿之间
可建立 Relation，点或区间
Marker 可完整增删改。Scenario、Lane、Clock、Group 与 Marker 选择器接受稳定 ID 或唯一的
大小写不敏感名称，Relation 以稳定 ID 管理，成功报告统一返回规范 ID。
值断言、默认拒绝覆盖和原地写入备份用于避免或恢复错误。可嵌入 Qt/C++ 应用的同层入口由
`waveautomation` 静态库提供。完整命令、时间语法、operation 字段和退出码见
[docs/automation-cli.md](docs/automation-cli.md)。

## 当前交互

详细操作见 [交互手册](docs/interaction.md)。


## 目录与模块

```text
src/
  wavetime/      整数时间、时钟、cycle 和 snapping
  wavecore/      Project/Scenario/Lane/Segment/Event/Relation 领域模型
  waveproject/   JSON 序列化、迁移、未知字段保留和安全写入
  waveedit/      显式 command、undo/redo
  wavevalidate/  场景与关系验证、可定位诊断
  wavegenerate/  编辑器与图片导出共用的样式、波形绘制和 SVG/PNG 输出
  waveintegration/  ZeroSlack、Private Frame、Pinloom 文件与 URI 契约
  waveautomation/  可嵌入的机器可读 inspect、validate 与原子编辑 API
  cli/           wave-cli、wave-generate、wave-bridge 命令
  app/           Qt Widgets 主窗口和 QAbstractScrollArea 自绘画布
tests/           核心与应用启动自动化测试
examples/        可移动的示例工程目录
docs/            工程格式等说明
```

`wavetime`、`wavecore` 和 `waveedit` 不依赖 QtWidgets。`waveproject` 仅依赖 QtCore
进行 JSON 和文件操作。波形采样点不对应独立 QWidget；画布仅绘制可见 lane 和可见
时间范围，并以二分查找定位首个可见 segment。

## 工程格式

工程目录的建议结构为：

```text
project.wave.json
exports/
```

格式细节、整数编码、稳定 ID、迁移和未知字段规则见
[docs/project-format.md](docs/project-format.md)。

## Verification

Run the configured CTest suite for the build being released. Current contracts are covered by model,
automation, ABI, external-reload and UI tests. Historical round-by-round results are available in Git;
they are not evidence of a test run against today's checkout.

## Suite application protocol

Tickx provides `wave://project?...` resources through
`suite-app/v1`, exposes `wave.project.open`, and publishes the
`wave.waveform` Surface. The Surface uses native mode with ABI version 1,
library `wavewidgets`, and factory
`wavewidgets_create_project_editor_v1`; external application opening is
always declared as the fallback.

The adapter delegates project parsing and opening to the existing Wave model
and window APIs. The neutral Runtime does not duplicate wave-project state,
and other applications do not include Tickx private headers. When the
Runtime is missing, the standalone editor, CLI, bridge, and widget ABI remain
unchanged.

## 当前限制

- `+ CLK` / `+ BIT` / `+ BUS` 仍位于信号列表末尾；长列表滚动时常驻或粘性添加入口尚未交付。


## Scenario lifecycle and theme

Create, duplicate, rename, delete and reorder use stable Scenario identities and undoable GUI commands.
The last Scenario cannot be deleted. Current selection falls back safely after deletion; external reload
preserves identity when possible. CLI operations are documented in [automation CLI](docs/automation-cli.md).
Light/dark semantic colors follow the system palette; the reusable view also exposes explicit theme modes.


## License and public-release status

Original application code is licensed under [Apache-2.0](LICENSE); see [NOTICE](NOTICE).
Third-party code, fonts and data retain their licenses in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
[Asset provenance](docs/ASSET-PROVENANCE.md) records the known sources and unresolved permissions.
[Public-release review](docs/PUBLIC-RELEASE-REVIEW.md) lists the checks still required before publication.
