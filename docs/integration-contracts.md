# Tickx 跨应用接口

文件与进程接口使用显式 JSON、CLI 参数和 URI；嵌入控件使用版本化 `wavewidgets` C ABI。
任何命令都不读取 ZeroSlack、Private Frame
Workbench 或 Pinloom 的内部数据库。

## 嵌入绘图接口

ZeroSlack 的 Wave block 通过 `wavewidgets_create_wave_editor_v1` 创建可编辑子控件，并用配套接口交换工程、视图状态与撤销历史。SuiteApp 的 `wave.waveform` 表面通过 `wavewidgets_create_project_editor_v1` 打开磁盘绘图工程。DeskGrid 通过本地会话启动完整的 Tickx 进程。

### 嵌入静态波形视图

宿主可将已保存的 `wave-preview/v1` 数据传给静态视图。

```cpp
QWidget* view = nullptr;
wavewidgets_create_waveform_view_v1(parent, &view, error, errorCapacity);
wavewidgets_set_waveform_preview_v1(
    view, payload.constData(), payload.size(), error, errorCapacity);
```

视图契约为 `wave-workbench.waveform-view/v1`。宿主应先探测
`wavewidgets.capabilities` 中的 `wave-preview/v1`，并使用严格递增的 generation 做全量替换。
静态视图显示宿主提交的数据，选中带定位信息的通道后可向宿主发送导航请求。
完整字段、限制、错误保持语义和主题/密度接口见
[wave-preview-v1.md](wave-preview-v1.md)。

### 导出工作区描述

```powershell
wave-bridge describe project.wave.json workspace.json
```

`workspace.json` 包含 Project/Scenario 稳定 ID、整数 `durationTick`、signal 定义和可调用
命令模板。所有 `wave-bridge` 命令的输出必须与输入工程及输入清单指向不同的文件。
路径冲突时返回 2，保留原文件。接入方可在指定 workspace 调用：

```powershell
wave-generate project.wave.json <workspace> --scenario=<稳定 ID 或唯一名称>
```

工程只有一个 Scenario 时可省略 `--scenario`；工程包含多个 Scenario 时必须明确选择。
manifest 中的 Generate 命令模板包含该选择器占位，不再暗示数组首项。生成物是单向
派生产物，不回写场景事实源。

### 导入信号清单

```powershell
wave-bridge import-signals project.wave.json signals.json output.wave.json `
  --scenario=<稳定 ID 或唯一名称>
```

输入格式：

```json
{
  "schemaVersion": 1,
  "sourceProjectId": "zeroslack-project-stable-id",
  "signals": [
    {
      "stableId": "rtl-signal-stable-id",
      "name": "ready",
      "kind": "bit",
      "width": 1,
      "signed": false,
      "clockDomainId": "clock-main"
    }
  ]
}
```

已有稳定 ID 不重复创建。若已有 lane 的 kind/width 冲突，则保留 Tickx 中的定义并
输出诊断。多 Scenario 工程必须显式选择；单 Scenario 工程可省略。选择失败发生在读取
`signals.json` 和写出工程之前。命令始终写到显式输出工程，不覆盖输入文件。
新增 Clock 必须引用唯一存在的时钟域，Group 不允许指定时钟域，其他信号可省略时钟域。
新增信号违反这些约束时，整批导入返回 2，报告 `lane-clock-domain-invalid` 和信号 ID，
保留已有输出。工程中原有的时钟域错误可另行修复。

所有场景共用工程的来源记录。按 `zeroslack-signal-list` 和 `sourceProjectId` 区分来源，
重复导入保留已有记录的路径、哈希、摘要与扩展字段。重新导入原来源的信号可补回缺失的来源记录。
空清单或仅命中其他来源的已有信号时，来源记录保持不变。

## Private Frame Workbench

```powershell
wave-bridge link-frame project.wave.json frame-reference.json output.wave.json
```

输入格式：

```json
{
  "schemaVersion": 1,
  "frameProjectId": "frame-project-id",
  "frameId": "frame-id",
  "sampleId": "sample-id",
  "encodedBytes": "35A7",
  "contentHash": "sha256:...",
  "summary": "WRITE payload 0x35, CRC 0xA7",
  "sourcePath": "relative/or/absolute/reference.json",
  "scenarioId": "scenario-id",
  "laneId": "transaction-lane-id",
  "segmentId": "transaction-segment-id"
}
```

后三个目标字段可全部省略；若提供则必须同时提供。目标必须是 Transaction lane 中的
Segment。目标失效时，资源仍以
`frameProjectId/frameId/sampleId`、encoded bytes、hash 和 summary 保留，并输出
unresolved 诊断。三个 ID 均不含 `/` 时沿用原键。含 `/` 时，新键使用 `frame:` 前缀和三个
按组件百分号编码、以冒号分隔的 ID。旧链接按保存的三个 ID 匹配，更新时保留原键及引用。

## Pinloom

```powershell
wave-bridge pinloom-entry project.wave.json exports pinloom-entry.json `
  --scenario=<稳定 ID 或唯一名称>
```

输出包含 Project/Scenario 稳定 ID、工程路径、导出文件清单、字节数及
`pinloom://archive?...` URI。`pinloom-entry` 写入归档条目并输出 URI，由调用方决定何时打开。
产物列表排除本次写出的归档条目。URI 的 `manifest`、`projectId` 和 `scenarioId` 按字面值编码，
接收方只需解码一次，文件名中的空格和字面量 `%20` 对应不同路径。
多 Scenario 工程必须显式选择场景，单 Scenario 工程可省略选择器。成功输出包含场景名称与稳定 ID。

## Tickx URI

```text
waveworkbench://open?project=<path>&scenario=<stable-id>&lane=<stable-id>&tick=<integer>
```

`project` 必填。`scenario`、`lane`、`tick` 可选；`tick` 是工程整数 tick。`scenario`
若提供，必须唯一精确匹配稳定 ID；桌面端直接选中该波形，不重排工程中的 Scenario 数组。
显式 `scenario` 优先于桌面端为该工程记住的最后波形，并成为本次会话的新选择；因此同一 URI
在不同用户设置下仍打开相同目标。未提供 `scenario` 时，桌面端可恢复该正式工程最后一次唯一
稳定 ID 选择；记忆缺失、目标已删除或身份重复时回到第一项，不影响 URI 校验或工程内容。
正式工程还可按 Scenario 记住最后安全 lane/tick 和可见 tick 跨度；未提供 `lane`/`tick` 时，
普通打开恢复唯一可见非 Group Lane、整数光标位置和与像素无关的时间细节尺度，但不恢复 Beat、
Segment 或时间范围。URI 中有效的显式 `lane`/`tick` 在该恢复之后应用，确定性覆盖本地位置，
保留有效尺度并以显式 tick 重新锚定；若目标是已折叠 Group 的成员，桌面端先展开该 Group，
随后成为普通打开的新安全位置。已记住的 Lane 隐藏、删除
或身份重复时只恢复时间和尺度，不猜测相似名称；缺失或非法跨度不影响 URI 或工程打开。
已有正式路径的工程在选择、定位、缩放或水平视图连续变化停止 400 ms 后更新安全位置，因此
调用方不需要触发 Save 或正常关闭才能获得异常退出恢复；生命周期边界仍同步写入。连续调用只
保留最终 lane/tick/跨度，Untitled 工程和未提交快速新增 Lane 不产生持久身份。加载
`<project>.autosave` 时按 `<project>` 的正式路径查找该位置，使恢复数据和最后安全视图同时
生效，但仍不恢复范围、Segment 或可被 Delete 直接修改的目标。
独立窗口仅清理自己持有的草稿。多个窗口同时编辑同一工程或未命名文档时，
其余草稿使用带唯一后缀的同目录文件。重开时优先恢复最近更新且未被其他窗口占用的有效草稿。
等价的命令行形式为

```powershell
Tickx --uri="<waveworkbench URI>"
```

未知 action、缺失 project、非法 tick、不存在或重复的 scenario ID 会明确失败，不回退到
其他工程或显示名称匹配。多 Scenario 工程打开后在工具栏显示当前 `Waveform`；单 Scenario
工程不显示选择器。打开后可用 `Ctrl+PageUp` / `Ctrl+PageDown` 前后切换；该导航不改变
URI、工程数组或 Saved 状态。
