# Tickx

源码仓库：[RutenunexJX/Tickx](https://github.com/RutenunexJX/Tickx)。

当前版本为 `v0.15.17`。

0.15.17 修复边沿容差漏报额外脉冲、采样范围外的检查误通过，以及同名场景覆盖对比报告的问题。SVG 和 PNG 成对导出中断后，重试会恢复一致的文件对，并提示处理手工修改冲突。批量仿真按场景记录检查结果，长时间轴预览与高位时间戳定位也已修正。

0.15.16 将仿真运行与重跑合并为同一按钮。选择信号后可直接新建分组。总线和枚举片段的前后复制统一放在画布右键菜单，支持落点预览和撤销。

0.15.15 加快 VCD 导入、FST 按需加载和游标读值。追加信号时保留已平移或缩放的视窗，深度缩放后可准确定位波形差异。

恢复草稿后保存时会检查原工程是否已被外部修改。不同场景的导出文件名发生冲突时会保留两组图片。无法在工程刻度内表达高低电平的时钟会给出诊断。

0.15.14 加快大型工程的读写与编辑、CSV 和 VCD 导入后的信号映射、校验与比对、仿真边沿检查，以及 SVG 和 PNG 图片导出。

0.15.13 支持带 UTF-8 BOM 的 CSV 波形。生成图片时若发现同一场景留下的旧版导出文件，会提示选择新目录；显式使用 `--images-only` 可在原目录更新 SVG 和 PNG。

0.15.12 移除通用新增通道、通道／分组属性和隐藏选中信号操作，包括对应的右键与双击入口。画布可分别新增时钟、位信号和总线，也可恢复旧工程中已隐藏的项目。

0.15.11 将波形导出统一为 SVG 和 PNG，两种图片均使用编辑器当前选中的样式，覆盖全部 10 套预设。DeskGrid 鱼骨节点可打开完整 Tickx，并按节点隔离工程恢复草稿。

0.15.9 保留 trace 路径身份和完整时间范围，修复结果重开与时间区间处理。

0.15.7 修复 VCD 同行及跨行变化记录丢失，并保留末尾时间戳定义的稳定区间；保持别名、时间换算、取消及 CSV 既有语义。

0.15.6 复用波形分组查询索引，降低大型分组文档的模型采用、刷新及折叠展开开销；保持显示、编辑与文件格式。

0.15.4 修复首次显示的左侧重叠，以及横向调整窗口后的左下角空缺；初始化原生边框所需的 Windows API，保持既有布局、设置和接口。

0.15.3 启用 SuiteApp SDK 1.0.1，保留 wave 协议与原生组件接口；记录 Runtime 启动失败原因，并保持应用独立运行及未保存工程保护。

0.15.2 复用粘贴与重复预览，减少标记和关系编辑的索引刷新及撤销快照开销；修复自动保存防抖，
跳过未变化工程的重复解析，并对 Windows 原子保存的短暂占用进行有限重试。
`wavewidgets.dll` 新增兼容的时序更新接口，保留编辑历史和视口，支持撤销与重做。

风格配置新增实时预览页，可直接切换预设并查看亮色、暗色效果。正常波形统一使用所选的
方形或梯形边缘；dont-care、reserved、gated、disabled、X/Z 保留各自画法。
预览不会修改当前工程，点击 OK 后应用，Cancel 放弃，应用后支持撤销和重做。

Tickx 是 WaveWorkbench 的新名称，桌面程序为 `Tickx.exe`。设置和恢复数据继续使用原来的
`WaveWorkbench / Wave Workbench` 存储身份；工程格式、`wave-*` CLI、环境变量、URI、
协议标识，以及 `wavewidgets.dll` / `WaveWorkbenchEla.dll` 的名称和接口保持兼容。

Tickx 是用于 FPGA 数字时序设计与验证场景编排的独立桌面应用。工程中的
`Project`、`Scenario`、`Lane`、`Segment`、`Event`、`Relation` 是唯一事实源；画布、
步骤表和后续生成文件均为该模型的视图或派生产物。

当前版本已完成阶段 1 至阶段 6 及后续交互迭代。桌面端现收敛为单一波形画布，不再创建
Project、Inspector、Scenario Dock 或模式切换栏。它提供整数 tick
时间模型、clock/bit/bus/enum/transaction/event/group lane、自绘可滚动画布、光标锚定
缩放、多 lane 框选、区间绘制、时钟局部门控/禁用、时钟参数编辑与周期
事件重定时、信号与分组的创建、重命名、显示重排与事务化删除、复制/粘贴、撤销/重做、
Event/Segment 双向同步、Marker、Relation、版本化 JSON 工程安全保存与迁移、包含未命名工程的后台恢复快照，
以及使用编辑器当前样式的 SVG 和 PNG 波形图导出。VCD/FST/CSV 导入、报告生成及跨应用桥接能力保留在独立 CLI 和领域模块中；嵌入式
Simulation Result 工作区直接复用同一比较领域模块。验收证据见
[PLAN.md](PLAN.md)。

Module Manifest v4 可携带目标模块依赖闭包中的 unresolved module 实例及其参数、
端口关联。结果工具栏通过 `Stubs (selected/total)` 显式选择可支持项；默认不选择时，
runner 在调用工具链前拒绝运行。选择后只生成无行为的 input-only 被动 stub，并将选择、
生成文件和构建指纹纳入 session 与运行证据。interface、program、语法不完整及关联方式
不兼容的依赖不会被静默处理。

Tickx 提供的 Simulation Result 组件在 Actual 区域提供内部信号层级浏览器。
VCD scope 按原始组件构建实例树，支持搜索、scope 级复选和单信号复选；复选结果直接控制
Actual 波形可见集合。初次打开优先显示场景已映射的端口与 observation，其他内部信号由用户
按需加入。Verilator harness 追踪 99 层层级，并启用 struct 与下划线信号追踪；这不改变
Stimulus Scenario、Module Manifest 或 `wavewidgets` v1 C ABI。

FST 通过随应用分发的 Wellen 0.25.6 辅助程序读取。打开文件时只建立 scope、信号、位宽与
时间范围元数据；transition 优先为映射信号加载，无映射时使用最多 32 个信号的有界初始集，
其后仅在用户勾选时按最多 64 个一批加载。取消、文件
身份和 generation 检查会阻止旧批次覆盖当前 trace；`wavewidgets` 仅在辅助程序与共享库
相邻时声明 `on-demand-fst-trace/v1`，VCD/CSV 路径不依赖该辅助程序。

输出 watch lane 可直接绘制期望区间。Simulation Result 的 Compare 动作只比较具有期望区间
的输出，按完整 lane 身份过滤实际 trace，并在期望画布、实际波形和差异表中
同步标出不一致区间；单击差异会同时定位期望 lane 与实际 signal。Stimulus Scenario v5 以
`expectedSegments` 持久化该意图，且运行计划仍只消费 `segments`，期望值不会被驱动进 DUT。

Review 区域还提供轻量 trace 检查：指定时刻取值、区间稳定性，以及源边沿到目标边沿的
响应窗口。检查定义随 Stimulus Scenario v5 保存并在端口安全迁移时同步重映射；检查结果
只由当前 Actual TraceIndex 计算，场景或 trace 变化后立即失效，不写回工程或场景文件。

Simulation Result 工具栏的 `Run all (N)` 会按存储顺序串行运行当前模块的全部场景。Batch
页分别显示仿真状态、Checks 和波形比较结果，以及诊断、模型构建或缓存来源和耗时。检查和比较
在对该场景的结果波形执行相应操作前显示 `Not run`。单项仿真失败
不会阻止后续场景，Stop 会取消当前项及剩余队列。每项使用独立结果文件并共享已有构建缓存，
点击成功行可切换到该场景的 Actual 波形。批量结果是运行期派生状态，场景编辑或单独重跑后
立即失效，不进入 Stimulus Scenario 或 simulation session schema。

Module Manifest v5 为端口和内部 observation 携带稳定语义身份、声明位置及 Slang 关系
提供的 driver 位置。接入该契约的宿主可将 Actual 波形或层级树中的映射信号跳转到声明或
具体 driver，也可将源码中的信号定位到对应 Actual 行；宿主须显式连接导航请求。匹配优先使用语义身份，
仅在身份缺失时使用便携源码位置，未映射或歧义信号不会按名称猜测。共享工作区以
`result-source-navigation/v1` 声明该能力，`wavewidgets` C ABI 与 workspace contract
仍保持 v1。

Module Manifest 中的多个语义时钟候选会分别导入为独立 ClockDomain，不再因候选数大于一而
全部放弃。Simulation Result 工具栏直接显示 `Clocks (N)`，可逐个编辑周期、相位、占空比和
有效边沿；`Timing` 可在关联时钟网格与 1 tick 异步编辑之间切换。运行计划分别驱动每个时钟，
并保留任意 tick 的普通输入事件。仅修改时钟或异步刺激会复用已编译模型。

Module Manifest v3 将 packed struct、固定 unpacked array 和显式 modport interface 输入
展开为分组的可编辑 leaf lane。每个 leaf 保留 Slang selector、类型、方向和稳定 trace 名；
runner 生成 wrapper 重建原始端口，Stimulus Scenario v5 可在结构化根重命名后安全迁移既有
激励。当前 interface 范围限于无构造端口且显式指定 modport 的类型，`inout/ref`、动态数组
及宽度超过 64 bit 的 leaf 会给出明确诊断。

当前 ZeroSlack 已移除旧 Wave Preview / Wave Simulation insight 页面；其 TB 驱动的 Questa
仿真与 Tickx 组件独立。以下接口说明 Tickx 可供宿主接入的能力，不表示 ZeroSlack 当前部署了
嵌入工作区。Tickx 独立应用、CLI 与版本化 `wavewidgets` C ABI 均保留，协议中的
ZeroSlack 名称作为兼容标识继续使用。

Tickx 当前兼容 Module Manifest v1-v5；v2 可携带选中 `always` 的观察范围和内部信号
access path，v3 增加结构化输入 leaf 契约，v4 增加 unresolved dependency，v5 增加结果与
源码导航元数据。构建或运行诊断可携带源码文件、行、列，由接入的宿主决定呈现和跳转方式。

同一共享库还提供 `wave-workbench.waveform-view/v1` 轻量控件。宿主通过严格的
`wave-preview/v1` payload 提交 Symbolic Preview 或 Simulated Result；控件支持 generation
全量替换、稳定 lane/cursor 状态、源码跳转、full/compact 密度及 system/light/dark 主题，
但不解析 RTL 或启动仿真。接口见
[docs/wave-preview-v1.md](docs/wave-preview-v1.md)。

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
- Rust stable 与 Cargo（默认启用 Wellen FST reader；不需要 FST 时可配置
  `-DWAVEWORKBENCH_ENABLE_WELLEN=OFF`）。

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
时间换算、另存为及对齐回归可单独用
`ctest --test-dir build -R '^wave-trace-session-regression-test$' --output-on-failure` 运行。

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

从工程生成 HDL、Python 和图形派生产物：

```powershell
.\build\wave-generate.exe .\examples\handshake\project.wave.json `
  .\examples\handshake\exports
```

工程只有一个 Scenario 时自动使用该 Scenario；工程包含多个 Scenario 时必须追加
`--scenario=<稳定 ID 或唯一名称>`。旧版第三个位置参数形式的 Scenario ID 仍兼容。

桌面 File → Export 和 `wave-generate` 每次生成一张 SVG 矢量图和一张 PNG 位图。两者使用同一套波形绘制代码，支持编辑器的 10 套预设和单信号样式覆盖。桌面导出使用当前编辑中的工程和画布的明暗配色，命令行使用已保存的工程和运行时配色。
桌面可以导出全场景、当前选区或指定时间范围，并设置宽度、PNG DPI，以及关系、标记和注释的可见性。

无界面执行 Expected/Actual 对比：

```powershell
.\build\wave-compare.exe .\examples\handshake\project.wave.json `
  .\examples\handshake\compare --edge-tolerance-tick=5000
```

可选参数包括 X 规则、bus mask、时间窗口、relation-only 和
`--fail-on-difference`。多 Scenario 工程必须用 `--scenario=<稳定 ID 或唯一名称>` 明确
目标。边沿容差按转换方向逐个匹配，多余或缺失的脉冲仍报告差异。
命令回显场景名称、ID 和 JSON、CSV、HTML 三份报告的路径。当同名报告属于其他场景或来源无法确认时，
新报告使用带工程与场景标识摘要的文件名，原报告仍可读取。

跨应用文件接口：

```powershell
.\build\wave-bridge.exe describe project.wave.json workspace.json
.\build\wave-bridge.exe import-signals project.wave.json signals.json output.wave.json
.\build\wave-bridge.exe link-frame project.wave.json frame-reference.json output.wave.json
.\build\wave-bridge.exe pinloom-entry project.wave.json exports pinloom-entry.json
```

`import-signals` 与 `pinloom-entry` 在多 Scenario 工程中同样要求尾随
`--scenario=<稳定 ID 或唯一名称>`；`describe` 与 `link-frame` 仍是工程级操作，且
workspace manifest 的 Generate/Compare 命令模板会公开该选择器。

契约见 [docs/integration-contracts.md](docs/integration-contracts.md)。

统一无界面读取、校验与原子波形编辑：

```powershell
.\build\wave-cli.exe capabilities --pretty
.\build\wave-cli.exe generate .\examples\handshake\project.wave.json .\generated
.\build\wave-cli.exe compare .\examples\handshake\project.wave.json .\compare
.\build\wave-cli.exe bridge describe project.wave.json workspace.json
.\build\wave-cli.exe new .\stimulus "--name=Handshake stimulus" `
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
`generate`、`compare` 与 `bridge` 是对同目录旧工具的兼容适配器，旧入口继续有效；兼容适配器保留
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
  waveimport/    标准 VCD/CSV 解析、只读 trace 索引、映射和时间对齐
  wavefst/       Wellen FST 元数据与按信号 transition 加载边界
  wavecompare/   区间比较规则、first mismatch、关系比较和报告生成
  waveintegration/  ZeroSlack、Private Frame、Pinloom 文件与 URI 契约
  waveautomation/  可嵌入的机器可读 inspect、validate 与原子编辑 API
  cli/           wave-cli、wave-generate、wave-compare、wave-bridge 命令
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
traces/
generated/
exports/
```

格式细节、整数编码、稳定 ID、迁移和未知字段规则见
[docs/project-format.md](docs/project-format.md)。

## Verification

Run the configured CTest suite for the build being released. Current contracts are covered by model,
automation, ABI, external-reload and UI tests. Historical round-by-round results are available in Git;
they are not evidence of a test run against today's checkout.
Generated-driver tests compile the
emitted C++ with controlled Verilator API substitutes and do not replace a real HDL simulation run.


## Suite application protocol

Tickx provides `wave://project?...` resources through
`suite-app/v1`, exposes `wave.project.open`, and publishes the
`wave.waveform` Surface. The Surface uses native mode with ABI version 1,
library `wavewidgets`, and factory
`wavewidgets_create_simulation_workspace_v1`; external application opening is
always declared as the fallback.

The adapter delegates project parsing and opening to the existing Wave model
and window APIs. The neutral Runtime does not duplicate wave-project state,
and other applications do not include Tickx private headers. When the
Runtime is missing, the standalone editor, CLI, bridge, and widget ABI remain
unchanged.

## 当前限制

- FST 当前只加载数字 bit-vector 信号；analog/string 等 Wellen 值类型会被跳过并给出诊断。
  读取器必须与应用或 `wavewidgets` 位于同一目录，详细规模门禁与归属见
  [docs/fst-reader.md](docs/fst-reader.md)。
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
