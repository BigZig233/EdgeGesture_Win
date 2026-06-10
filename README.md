# EdgeGestureCore

Windows 11 精密触控板自定义手势后台程序。

项目使用原生 C++、Win32、HID Raw Input 实现，不依赖 .NET，不安装触控板过滤驱动，也不需要管理员权限。程序启动后创建隐藏消息窗口并常驻后台，通过支持注释的 JSONC 风格文件配置手势。

## 当前功能

| 触控板操作 | 默认动作 |
| --- | --- |
| 左边缘向上/向下滑动 | 增加/降低内置屏幕亮度 |
| 右边缘向上/向下滑动 | 通过 Windows 音量键增加/降低默认输出设备音量 |
| 左上角双击 | 发送 `Ctrl+F12` |
| 右上角双击 | 当前窗口为 `msedge.exe` 时发送 `Ctrl+W` |
| 三指稳定移动 | 按住鼠标左键并按三指质心移动光标 |

音量变化由 Windows 原生 `VK_VOLUME_UP`/`VK_VOLUME_DOWN` 媒体键处理，因此会显示系统自己的音量浮层。项目不创建自绘音量窗口。

左右上角区域中的单击会被直接丢弃，不再作为普通鼠标点击回放。触点抬起后仅短暂吞掉触控板延迟产生的鼠标按钮事件，鼠标移动会立即放行，因此不会出现双击后的光标卡顿。

左右边缘都使用防误触启动条件：默认累计纵向移动 3%，且纵向位移明显大于横向位移后才确认。确认时会补算从首次落点开始的全部位移，因此阈值不会造成滑动丢行程。

区域只根据一组触控开始时的落点确定，移动过程中不会从普通区域切换到边缘或角区。角区优先于边缘区。

## 系统要求

- Windows 11 x64
- Windows Precision Touchpad
- 内置屏幕提供 `WmiMonitorBrightnessMethods`，亮度手势才可用
- Windows Shell 原生音量浮层可正常工作

三指拖动启用前，需要在 Windows 设置中将原生三指轻扫设为“无”：

`设置 -> 蓝牙和设备 -> 触摸板 -> 三指手势 -> 轻扫 -> 无`

Windows Shell 的三指手势不是普通鼠标事件，低级鼠标钩子无法可靠阻止它。

## 运行

Release 文件位于：

```text
bin\Release\EdgeGestureCore.exe
bin\Release\edge-gestures.json
```

直接运行：

```powershell
.\bin\Release\EdgeGestureCore.exe
```

程序没有托盘图标或主窗口。重复启动时会提示已有实例正在运行。

当前版本没有托盘退出菜单。确认没有正在进行的三指拖动后，可以结束进程：

```powershell
Stop-Process -Name EdgeGestureCore
```

`Stop-Process` 属于强制终止，Windows 不保证程序执行清理代码。程序会在休眠、设备移除、会话结束和已处理的异常路径中主动释放注入的鼠标左键与输入抑制状态。

## 配置

程序默认读取与 EXE 同目录的 `edge-gestures.json`。修改文件后约两秒自动重载，无需重启。

配置文件支持 `// 单行注释` 和 `/* 块注释 */`。扩展名仍保留为 `.json`，但严格 JSON 工具可能会提示注释不符合标准。

开发目录中的 [edge-gestures.json](edge-gestures.json) 是配置模板，执行构建时会复制到 `bin\Release`。运行 Release 版本时，应修改：

```text
bin\Release\edge-gestures.json
```

也可以指定其他配置文件：

```powershell
.\bin\Release\EdgeGestureCore.exe --config D:\Config\edge-gestures.json
```

### 区域参数

| 参数 | 默认值 | 说明 |
| --- | ---: | --- |
| `leftEdgeEnabled` | `true` | 启用左边缘 |
| `rightEdgeEnabled` | `true` | 启用右边缘 |
| `leftTopCornerEnabled` | `true` | 启用左上角 |
| `rightTopCornerEnabled` | `true` | 启用右上角 |
| `edgeWidth` | `0.10` | 左右边缘宽度，占触控板宽度的 10% |
| `topCornerWidth` | `0.20` | 每个上角区域宽度，占触控板宽度的 20% |
| `topCornerHeight` | `0.22` | 上角区域高度，占触控板高度的 22% |

### 边缘滑动参数

| 参数 | 默认值 | 说明 |
| --- | ---: | --- |
| `activationDistance` | `0.03` | 累计纵向移动 3% 后确认手势 |
| `verticalDominance` | `1.35` | 确认前，纵向位移至少为横向位移的 1.35 倍 |
| `horizontalCancelDistance` | `0.025` | 横向滑入超过 2.5% 且以横向为主时取消候选 |
| `lateralTolerance` | `0.04` | 候选阶段允许的横向偏移 |
| `deadZone` | `0.0005` | 忽略极小的纵向抖动 |
| `brightnessSensitivity` | `100.0` | 滑过完整触控板高度对应的亮度变化量 |
| `brightnessStepPercent` | `2.0` | 每累计 2 个亮度百分点执行一次相对增亮/变暗 |
| `volumeSensitivity` | `0.5` | 滑过完整触控板高度对应 50% 音量变化；内部按约 2% 累计为系统音量键 |
| `leftDirection` | `1` | `1` 表示向上增加，`-1` 表示反向 |
| `rightDirection` | `1` | `1` 表示向上增加，`-1` 表示反向 |
| `brightnessThrottleMs` | `50` | WMI 亮度写入最小间隔 |

### 双击参数

| 参数 | 默认值 | 说明 |
| --- | ---: | --- |
| `intervalMs` | `350` | 两次点击允许的最大间隔 |
| `maxMove` | `0.035` | 单次点击允许的最大归一化移动距离 |

### 三指拖动参数

| 参数 | 默认值 | 说明 |
| --- | ---: | --- |
| `enabled` | `true` | 启用三指拖动 |
| `startThreshold` | `0.012` | 三指稳定移动超过该距离后按下鼠标按钮 |
| `stopThreshold` | `0.003` | 用于确认手指仍在有效移动的较短距离阈值 |
| `releaseDelayMs` | `500` | 手指数短暂变化时的释放延迟，允许抬手换位继续拖动 |
| `allowReleaseAndRestart` | `true` | 释放延迟内重新放回三指时继续当前拖动 |
| `contactQuarantineMs` | `40` | 新触点进入移动计算前的观察时间，避免落指跳点 |
| `inputTimeoutMs` | `800` | 超过该时间未收到触点报告时强制释放 |
| `speed` | `1.0` | 光标速度倍率 |
| `acceleration` | `0.35` | 光标加速度强度 |
| `cursorAveraging` | `1` | 对光标移动做 N 帧累计平均，`1` 表示不额外平滑 |
| `maxFrameMove` | `0.0` | 单帧最大允许移动距离，`0` 表示不限制 |
| `button` | `left` | 三指拖动时按住的鼠标按钮，可选 `left`、`right`、`middle` |

### 动作映射

`actions` 支持以下值：

| 值 | 动作 |
| --- | --- |
| `none` | 不执行动作 |
| `brightness` | 调节内置屏幕亮度 |
| `volume` | 调节默认输出设备主音量 |
| `ctrl-f12` | 发送 `Ctrl+F12` |
| `edge-ctrl-w` | Edge 位于前台时发送 `Ctrl+W` |

## 诊断

打开诊断控制台：

```powershell
.\bin\Release\EdgeGestureCore.exe --diagnostic
```

日志文件：

```text
%LOCALAPPDATA%\EdgeGestureCore\edge-gesture.log
```

日志包含触控板设备、Contact ID、归一化坐标、报告触点数、配置重载和系统动作错误。

可用测试命令：

```powershell
# 运行手势状态机自测
.\bin\Release\EdgeGestureCore.exe --self-test

# 使用程序实际采用的 WMI 路径将亮度设为 80，并读回验证
.\bin\Release\EdgeGestureCore.exe --brightness-test 80

# 通过静音键切换并立即恢复，测试 Windows 原生音量浮层
.\bin\Release\EdgeGestureCore.exe --volume-test

# 启动 1000 ms 后自动退出，适合启动检查
.\bin\Release\EdgeGestureCore.exe --diagnostic --exit-after-ms 1000
```

查看全部参数：

```powershell
.\bin\Release\EdgeGestureCore.exe --help
```

## 构建

需要安装带 x64 C++ 工具链的 Visual Studio Build Tools 和 Windows 11 SDK。

```powershell
.\build.ps1 -Configuration Release
```

构建输出：

```text
bin\Release\EdgeGestureCore.exe
bin\Release\edge-gestures.json
```

当前 Release 使用静态 MSVC 运行库，因此目标机器不需要额外安装 VC++ Redistributable。

## 实现概览

- 注册 Digitizer Page `0x0D`、Touch Pad Usage `0x05` 的 Raw Input。
- 按设备缓存 HID preparsed data、逻辑坐标范围和 link collection。
- 支持单个报告中的多个触点以及跨报告的 Contact Count 组帧。
- 使用 `WH_MOUSE_LL` 在候选阶段暂时阻止鼠标事件。
- 候选失败时回放缓存按钮事件，确认后丢弃原生事件。
- 所有注入事件携带专用 `dwExtraInfo` 标记，避免被自身重复拦截。
- 三指拖动使用 Contact ID 连续性、新触点观察期、累计移动阈值和延迟释放来减少误触，并允许短暂抬手换位。
- 亮度按相对步长累计，通过 Windows `WmiMonitorBrightnessMethods::WmiSetBrightness` 写入内置屏幕。
- 音量通过 `SendInput` 注入 `VK_VOLUME_UP`/`VK_VOLUME_DOWN`，由 Windows 调节并显示原生浮层。

## 已知限制

- 仅针对 Windows 11 和 Precision Touchpad 验证。
- 亮度控制通常只适用于内置显示屏，不控制普通外接显示器。
- Windows 没有公开的 `VK_BRIGHTNESS_UP`/`VK_BRIGHTNESS_DOWN`。实体 Fn 亮度键使用 HID Consumer Control 用法，`SendInput` 不能可靠模拟，因此亮度手势不保证显示与实体 Fn 键相同的 OEM/System OSD。
- 首版没有 GUI、托盘菜单和开机自启管理。
- `WH_MOUSE_LL` 无法区分触控板生成的鼠标事件和外接鼠标事件。手势候选的短暂时间窗内，外接鼠标事件也可能被延迟或丢弃。
- Windows 原生三指 Shell 手势必须由用户手动关闭。
- 强制终止进程无法保证执行清理代码；三指拖动测试期间应避免直接结束进程。

## 相关接口

- [Windows Precision Touchpad HID](https://learn.microsoft.com/windows-hardware/design/component-guidelines/touchpad-windows-precision-touchpad-collection)
- [Raw Input](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-registerrawinputdevices)
- [Windows Virtual-Key Codes](https://learn.microsoft.com/windows/win32/inputdev/virtual-key-codes)
- [WmiSetBrightness](https://learn.microsoft.com/windows/win32/wmicoreprov/wmisetbrightness-method-in-class-wmimonitorbrightnessmethods)
