# Tickx 工程格式

当前 schema 版本：`1`

## 目录

```text
<project-root>/
  project.wave.json
  exports/
```

`project.wave.json` 保存绘图模型，`exports/` 存放导出的图片。

## 整数编码

所有可能超过 JavaScript 安全整数范围的值均编码为十进制字符串：

```json
{
  "timebase": {
    "picosecondsPerTick": "1"
  },
  "durationTick": "220000",
  "startTick": "80000"
}
```

加载器兼容绝对值不超过 `2^53 - 1` 的旧式 JSON number，但拒绝非整数或不能安全表示的
number。单位换算必须能够整除当前 timebase，否则返回错误，不执行取整。

## 根对象

主要字段：

- `schemaVersion`：整数，当前为 1。
- `projectId`：稳定 ID。
- `name`：显示名称。
- `timebase.picosecondsPerTick`：每个 tick 对应的皮秒数。
- `clockDomains`：clock domain 数组。
- `scenarios`：场景数组。
- `linkedResources`：跨应用文件或稳定 ID 引用。
- `exportSettings`：导出设置对象。

未知字段在加载时按 JSON 值保留，并在再次保存时恢复。已知字段始终由当前模型覆盖，
避免扩展字段伪造核心状态。

## ClockDomain

```json
{
  "id": "clock-main",
  "name": "clk",
  "periodTick": "10000",
  "phaseTick": "0",
  "dutyNumerator": "1",
  "dutyDenominator": "2",
  "activeEdge": "rising",
  "resetRelation": "reset_n == 0"
}
```

duty cycle 使用有理数而非浮点数。分子必须大于 0 且小于分母。

## Scenario

```json
{
  "id": "scenario-handshake",
  "name": "Request / acknowledge",
  "durationTick": "220000",
  "lanes": [],
  "events": [],
  "relations": [],
  "markers": []
}
```

关系通过稳定 ID 连接。数组顺序仅用于默认显示，不作为语义主键。
CLI 选择 Scenario 时先精确匹配稳定 ID，再按大小写不敏感的完整名称匹配。工程仅含一个
Scenario 时可省略选择器；包含多个 Scenario 时必须显式提供选择器。空选择器、不存在的目标、
重名或重复稳定 ID 均拒绝，数组首项不能作为隐式语义默认值。

桌面端在多 Scenario 工程中显示 `Waveform` 选择器，但不会通过旋转或重排 `scenarios`
数组表达当前选择。选择属于编辑器会话状态，不序列化、不标记工程为已修改；单 Scenario
工程不显示该控件。URI 的 `scenario` 参数必须唯一精确匹配稳定 ID，缺失或重复均拒绝。
波形切换分别保留选择与视口上下文；Undo/Redo 仍是工程级时间序历史，并在需要时自动显示
命令所属 Scenario，以兼容会影响多个 Scenario 的工程级 ClockDomain 修改。

对于具有正式文件路径的工程，桌面端可在本地编辑器设置中记住最后活动波形。偏好键由规范化
工程路径和 Project 稳定 ID 派生，值只保存唯一、非空的 Scenario 稳定 ID；因此数组重排不会
改变恢复目标，不同路径或不同 Project ID 不共享选择。目标缺失、空 ID 或重复 ID 时偏好失效并
回到数组第一项，不以名称或首个 ID 命中猜测。Save As 成功后为新路径记录当前目标；URI 等显式
初始选择优先于本地偏好。上述设置不是 schema 字段，不参与序列化、内容哈希、Undo 或 autosave。

同一设置空间还可为每个唯一 Scenario 保存安全恢复位置，键额外包含 Scenario 稳定 ID，值为
一条唯一、可见、非 Group Lane 的稳定 ID、整数 tick，以及可选的整数 `visibleSpanTick`。
该跨度表示当前视口可见的语义时间宽度，不是像素宽度或滚动条位置；读取时在最终窗口布局后以
恢复 tick 为中心重建尺度。读取同时重新验证 Scenario/Lane 身份；Lane 隐藏、删除或重复时不按
名称或数组位置替代，只恢复 tick 与有效跨度。越界 tick 钳到 `[0, durationTick]`，跨度钳到
`[1, durationTick]`；旧设置缺少跨度时沿用默认视图，非法跨度只被忽略。恢复不会重建 Beat、
Segment、显式范围、标题删除状态或草稿；同一会话内已有的完整画布上下文优先。正常关闭、波形
切换、New/Open 前、保存和显式 URI 定位会立即更新位置。对于已有正式路径的工程，选择、定位、
缩放及水平视图变化还会在最后一次变化 400 ms 后去抖更新，因此异常退出不要求先执行 Save 或
正常关闭；连续变化只提交最终状态。Untitled 工程和仍在就地补齐参数的快速新增 Lane 不建立
持久位置身份。显式 lane/tick 保留有效尺度并改用显式 tick 作为中心。该偏好仍不属于 schema、
工程哈希、Undo 或 autosave，也不改变 Saved 状态。

## Lane 与 Segment

Lane 的 `kind` 为 `clock`、`bit`、`bus`、`enum`、`transaction`、`event` 或
`group`。主要字段包括 `id`、`name`、`width`、`signed`、`radix`、`enumMap`、
`clockDomainId`、`color`、`height`、`visible`、`groupId` 和 `segments`。

当前格式和旧格式均允许省略 Lane 的 `signed`、`visible` 和 Event 的 `waveformLinked`，
默认值依次为 `false`、`true`、`false`。填写时必须使用 JSON 布尔值。字符串、数字、
对象、数组和 `null` 均会导致读取失败，错误信息会标明字段名。

`group` lane 是稳定 ID 容器，不包含 Segment 或 Event。普通 lane 的 `groupId` 必须
引用同一 Scenario 中 `kind=group` 的 lane。成员通过稳定 ID 引用分组，重命名会保留成员关系。
桌面读取工程中的显示属性，并为 `visible=false` 的信号或分组提供恢复入口。

桌面端的 Group 展开/折叠是逐 Scenario 的会话视图状态，不是 `Lane.visible` 或 schema 字段。
折叠不会进入工程 JSON、内容哈希、Undo、Saved 或 autosave；成员的 `visible` 与 `groupId`
保持不变。显式定位成员会展开其 Group；隐藏或删除 Group 会清除对应折叠状态，使仍可见的成员
立即回到画布。重新打开工程时使用展开默认值，不依赖文件之外的折叠状态。

删除普通 lane 时，同一 Scenario 中归属于该 lane 的 Event 及引用这些 Event 的 Relation
同步删除。删除 group 不删除成员，而是清空成员的 `groupId`。上述变更作为同一 command
撤销或重做。

`lanes` 数组顺序是画布、Signals/Groups 导航和图形导出的显示顺序。桌面端上移/下移
命令直接调整该数组并保留所有稳定 ID 引用；保存和重新加载不会重排。SVG 和 PNG 导出使用工程中的信号顺序。

Segment 使用半开区间 `[startTick, endTick)`：

```json
{
  "id": "segment-data-payload",
  "startTick": "80000",
  "endTick": "150000",
  "value": "0x35"
}
```

同一 lane 的 segment 不得重叠。相邻且值相同的 segment 在规范化时自动合并。bit 值为
`0`、`1`、`X`、`Z`；bus 值保留 radix 前缀及 X/Z pattern；enum 可使用
`enumMap` 中的符号。总线数值、枚举编码和条件中的数值共用同一规则。
无前缀数值按信号的 `radix` 解析，省略 `radix` 时采用十六进制。
`0b`、`0o`、`0x` 分别指定二、八、十六进制，带正负号的整数按十进制解析。
数值必须适合信号位宽，超宽值会报错。

Clock lane 不复制逐周期 segment，而是通过 `clockDomainId` 引用参数化时钟。其
`segments` 仅表示覆盖参数化时钟的局部半开区间：

- `gated`：区间内保持逻辑低电平。
- `disabled`：区间内驱动未知值 X。

无 segment 覆盖的时间仍由 ClockDomain 的 period、phase 和 duty 决定。旧工程中的空
Clock segment 数组保持原有语义，因此该能力不要求提升 schema 版本。保存时只写规范值
`gated` 和 `disabled`；加载及编辑接口同时接受 `gate`、`disable` 别名并立即规范化。

## 旧工程兼容

未知 JSON 字段随工程保存。打开、编辑、另存及导出只使用工程内的绘图数据。

## Event、Relation 与 Marker

版本 1 已为后续阶段定义以下持久化字段：

- Event：`id`、`laneId`、`timeTick`、`action`、`value`、
  `clockDomainId`、可选 `cycle`、`description`、`linkedSegmentId` 和
  `waveformLinked`。
- Relation：`id`、`sourceEventId`、`targetEventId`、`minimumDelayTick`、
  `maximumDelayTick`、`clockDomainId`、`condition`、`severity`、`description`。
- Marker：`id`、`name`、`startTick`、`endTick`、`kind`、`note`。

Cursor 工具创建的锁定点和锁定区间分别持久化为 `Point` 与 `Interval` Marker；移动和
删除通过 command 修改场景模型。唯一活动光标与 Shift 临时光标仅属于编辑器会话状态，
不会序列化到工程文件。

绘图时自动生成的事件沿用 `toggle`，`value` 记录该段起点的值。读到未知的 `action` 时，关联波形的事件按波形边沿处理，
独立事件按注释处理，原字段随工程回写。

`waveformLinked` 为 true 时，Event 与 `linkedSegmentId` 指向的 Segment 共同属于同一
Scenario 聚合；任何一侧的编辑必须通过 command 同步另一侧。

`cycle` 表示参数化 ClockDomain 上的逻辑周期索引，`timeTick` 保存该周期按当前
period、phase 和 active edge 解析后的整数时刻。修改 ClockDomain 时，引用它的 cycle
Event 与关联 Segment 边界在同一 command 中批量重定位。Clock lane 的局部覆盖只改变
信号值，不改变逻辑周期时间轴；覆盖已经影响可见边沿时，生成器按 `timeTick` 调度该
Event，避免门控导致边沿计数漂移。

### Relation condition 语义

`condition` 为空时 Relation 无条件生效。非空时使用以下确定性表达式子集：

```text
expression  := or-expression
or          := and ("||" and)*
and         := unary ("&&" unary)*
unary       := "!" unary | primary
primary     := true | false | "(" expression ")" | lane [comparison literal]
comparison  := "==" | "!=" | "===" | "!=="
```

- lane 首先按 stable ID 精确查找，未命中时按唯一 display name 精确查找。含空格、
  运算符或保留字 `true`/`false` 的显示名使用反引号包围。
- literal 可为无空格 token、单引号字符串或双引号字符串。`true` 和 `false` 作为比较值
  时分别等价于 `1` 和 `0`。
- 省略 comparison 时 lane 必须是 1-bit digital lane，语义为 `lane == 1`。
- bit、bus、enum 和 clock 按 lane width/radix/enum map 归一化后执行精确
  `0/1/X/Z` 比较；`===` 与 `==`、`!==` 与 `!=` 在此确定性子集中语义相同。
- 条件在绘图工程的 source Event 所在整数 tick 采样。
- false 表示该 Relation 对当前 source 不适用。语法错误、重复显示名、缺失 lane、Group
  引用、无采样值、非法 literal 或宽度冲突均为错误，并记录表达式字节
  偏移及可用的 lane ID。
- 所有操作数都会被解析和采样；无效引用不会因 `&&`/`||` 的短路结果而被隐藏。

该字段仍保持普通 JSON 字符串，因此 schemaVersion 不变。

## 迁移

加载流程先读取 `schemaVersion`，再按相邻版本迁移到当前版本。当前支持 schema 0 到 1：

- `id` 迁移为 `projectId`。
- `timebase.baseUnitPs` 迁移为 `timebase.picosecondsPerTick`。
- `duration/start/end` 迁移为相应 `*Tick` 字段。
- `displayName` 迁移为 `name`。
- 缺失或为空字符串的 Project、Scenario、Lane、Segment ID，根据源文件摘要、对象类型及遍历顺序补齐。已有的非空 ID 保持不变。

省略 `schemaVersion` 的工程按版本 0 读取。迁移只为允许省略的字段补默认值。
若已有的 `timebase`、场景或信号集合、波形段集合、ID 等字段类型错误，读取失败，原文件保持不变。

高于当前版本的工程会被拒绝，避免旧应用覆盖未知的新语义。

## 写入安全

保存使用 `QSaveFile`：内容先写入同目录临时文件，全部写入成功后再原子提交。禁用直接写入
回退，提交失败时保留原文件。创建工程目录时同时建立图片输出目录 `exports/`。

## 自动恢复快照

桌面端在修改后 1.5 秒启动后台快照，目标为工程文件同目录的
`<project-file>.autosave`。快照通过 `QSaveFile` 写入完整工程模型，同目录布局保留链接资源的相对路径语义。

每次调度递增 generation。后台任务完成时，只有 generation 与当前文档一致的结果才显示
为最新状态；若编辑期间已有任务运行，则任务完成后立即调度最新快照。File > Open 可载入
`.autosave`，应用将去除后缀作为原工程保存目标并把恢复内容标记为未保存状态。
显式选择的快照缺失、损坏或被其他窗口占用时，打开操作失败，当前文档保持不变。
仅在打开原工程时自动寻找可用快照。另存为和在线保存均禁止覆盖当前窗口占用的快照及其锁文件。

恢复快照只承载工程数据，安全 Lane、tick 和 `visibleSpanTick` 仍属于编辑器设置。加载
`<project-file>.autosave` 时使用去除 `.autosave` 后的正式工程路径身份，因此可同时恢复异常
退出前经 400 ms 去抖写入的最后安全视图。恢复不会重建 Beat、Segment、显式范围、快速新增
草稿或删除目标；状态栏分别确认快照数据已加载、恢复位置及 `no edit range restored`。
Untitled 恢复没有正式工程身份，不会创建 `waveforms/lastLocation` 设置。
