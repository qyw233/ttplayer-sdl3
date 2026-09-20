# Windows CPU / DX11 性能验证

日期：2026-09-19。使用现有 MinGW i686 工具链、SDL 3.2.10、Release / `-O3`。
第一轮改动未修改 SDL 依赖源码；第二轮的 Windows SDL 补丁见下文。
Linux/X11 的渲染和窗口管理路径保持原样。

## 改动

- Windows 联动窗口通过 `BeginDeferWindowPos` / `DeferWindowPos` / `EndDeferWindowPos`
  批量移动，避免 SDL 移动主窗口时递归提交附属窗口、应用随后再次提交的重复工作。
  原生窗口消息仍交给 SDL 处理，批量提交失败时回退到 SDL。
- Windows 左/上边交互缩放使用一次 `SetWindowPos` 同时改变位置和大小，保持对边固定。
- CPU layered 模式不因 `EXPOSED` 重绘相同内容。已发布位图由 Windows 保留；
  控件、动画、尺寸变化和重新显示仍按原有规则标记重绘。
- Windows 原生窗口区域将相同行区间纵向合并，再使用 `ExtCreateRegion` 一次构造。
  不安装 SDL compositor shape，消除 SDL 的旧遮罩缩放、重复 GDI 区域构造与 shape 纹理。
  全透明像素被区域排除，部分透明度仍由实际画面 alpha 表达。
- CPU 缓冲区溢出时按比例扩容，只扩展不足的维度，不再随每次跨越 64 像素边界重建。
  重建后无论分配器是否复用 renderer 地址，都恢复混合状态。
- Windows 首帧前不扫描皮肤目录；首次循环切换时再扫描。Windows 字体路径缓存包含
  查找失败的结果，避免每个字号都扫描不存在的回退字体。

## 拖动对照

同一台机器、插电状态、Classic 皮肤、四窗口可见。旧 exe 与新 exe 交替测试两轮，
每轮使用 `TTPLAYER_WIN_PERF_TEST=60`。没有同时运行其他窗口测试。

指标为探针记录的 `active_ms / 60`，包含鼠标定位、事件、窗口移动、绘制与呈现，
排除每步主动等待的 8 ms。不等同于用户主循环的实际 FPS，也不是电池模式测量。

| 后端 | 旧版两轮（ms/步） | 新版两轮（ms/步） | 平均降幅 |
|---|---|---|---|
| CPU | 14.900、14.214 | 6.502、5.923 | 57.3% |
| DX11 | 15.464、15.711 | 12.098、13.280 | 18.6% |

CPU 两轮纯拖动的窗口重绘计数均从 228 降至 0。DX11 保留必要的 exposure 重绘，
没有通过忽略所有暴露事件来提高指标。

## 启动对照

使用 `TTPLAYER_WIN_STARTUP_TEST=timing`，单轮完整探针进程用时：

| 后端 | 旧版 | 新版 |
|---|---|---|
| CPU | 2.051 s | 0.899 s |
| DX11 | 4.742 s | 3.484 s |

此指标包含进程启动和退出；探针使用旧显示顺序，因此不能作为正常启动首帧延迟。
两份 exe 所在磁盘不同，驱动和文件缓存也有波动，仅作辅助参考。
当前仍串行创建四个独立 DX11 renderer，没有改造为共享设备或 DirectComposition。

## 验证

- Windows Release 构建通过。
- CTest：`skin_parser_test`、`windows_platform_test` 通过。
- 新的平台测试逐像素核对空区域、矩形、孔洞、部分透明与变化行区间；验证移除区域，
  以及 CPU 扩容、缓存纹理可用性和重复呈现不修改 straight-alpha 像素。
- CPU / DX11：UI、交互缩放、磁吸联动、隐藏/恢复测试通过。
- Classic、韩国小熊、机神飞翔、Simple Gloss 四套皮肤在 CPU / DX11 下加载、
  切换与缩放 smoke 均通过（每后端 4/4）。
- 初次 CPU 磁吸测试有一次 1 像素跟随断言失败，当时另有窗口测试运行；
  将窗口测试串行隔离后，旧版和新版均通过。没有修改或放宽原有断言。
- 对所有改动的源文件/头文件移除 include 展开后，以 Linux/X11 宏做预处理，
  去除注释和空白后与修改前一致。未在 Linux 上重新构建或运行。

## 复测

在仓库根目录的 PowerShell 中，例如：

```powershell
$env:TTPLAYER_WIN_PERF_TEST = '60'
& .\ttplayer-sdl3\build-win32\app\TTPlayerSDL3.exe --skin build/Skin/Classic.skn --cpu
& .\ttplayer-sdl3\build-win32\app\TTPlayerSDL3.exe --skin build/Skin/Classic.skn --renderer direct3d11
Remove-Item Env:TTPLAYER_WIN_PERF_TEST
```

探针会短暂移动鼠标，结束时恢复指针位置。应在同一电源状态下串行运行，避免测试期间操作鼠标。

## 第二轮：正常主循环与快速拖动（2026-09-20）

本轮基线是上面第一轮优化后的行为，不是 TTPlayer 5.7.9 原版。
笔记本没电关机后重新接电；系统报告主屏由先前电池模式的 40 Hz 变为 60 Hz。
下面数据全部在重新插电后采集，不与断电前测量混算。

### 实现

- Windows 纯拖动在内容帧期限检查前处理，最多每 4 ms 提交一次最新位置。
  事件积压时合并位置，避免逐条鼠标事件提交；输入暂时中断仍有轮询兜底。
  此上限以提交开始时间计，不在窗口操作耗时之外再强制等待 4 ms。
  缩放和内容绘制继续使用原来的 16 ms 节拍，非 Windows 主循环行为保持不变。
- DX11 批量移动仅在 DWM 合成开启时设置临时窗口属性。
  `cmake/PatchSDLWindowsMove.cmake` 给 SDL 3.2.10 Windows 消息处理加上显式 opt-in：
  可见、未最大化/最小化、尺寸和所属显示器不变、不涉及显示/隐藏/边框变化的纯移动，
  不再额外 `InvalidateRect`。原生位置通知、显示器检查、光标处理仍照常执行。
  不调用 `ValidateRect` 清除真实损伤，不忽略应用收到的所有 EXPOSED。
  操作完成后撤销属性；CPU 和其他 renderer 不启用此分支。
- `build-win32/build.ps1` 会自动应用补丁并增量重编/安装 SDL，包括依赖缓存命中时。
  应用仍兼容未修改的 SDL，只是不获得这部分 DX11 优化。

### 快速拖动对照

新增 `TTPLAYER_WIN_LOOP_TEST`，定时产生事件进入实际主循环，由主循环完成窗口移动。
`TTPLAYER_WIN_DRAG_SCALE=3` 每 8 ms 前进 6 像素，水平目标速度约 750 像素/秒，
往返覆盖 360×180 像素。每轮 240 个输入事件、Classic、四窗口可见。
旧逻辑通过同一二进制的 `TTPLAYER_LEGACY_DRAG_PACING=1` 和
`TTPLAYER_DISABLE_RETAINED_MOVE=1` 恢复，第二轮交换运行顺序。

| 后端 | 轮次 | 旧逻辑更新间隔中位数 / P95 | 新逻辑更新间隔中位数 / P95 |
|---|---|---|---|
| CPU | 1 | 16.068 / 17.690 ms | 8.545 / 12.766 ms |
| CPU | 2 | 16.239 / 17.775 ms | 8.148 / 12.623 ms |
| DX11 | 1 | 16.082 / 21.022 ms | 8.810 / 14.009 ms |
| DX11 | 2 | 19.349 / 31.031 ms | 8.239 / 13.066 ms |

这些数值是程序查询到的窗口位置更新间隔，不是屏幕实际 FPS，更不是鼠标到屏幕的端到端延迟。
探针另外记录最近输入到位置确认的延迟，但合并掉的旧输入不参与该统计，不能单独据此比较流畅度。
CPU 的输入确认 P95 没有呈现稳定下降，因此本轮明确的收益是更密集、较均匀的位置更新。
没有定量测量原版，也未测量多显示器/不同 DPI 之间拖动。

另用原有逐步工作量探针扩大三倍位移，120 步、DX11、同一次插电会话：

| 指标 | 关闭本轮 retained-move | 开启 |
|---|---|---|
| 重绘窗口次数 | 472 | 236 |
| 累计绘制/呈现耗时 | 699.611 ms | 443.265 ms |
| 每步总活动耗时 | 11.949 ms | 11.425 ms |

该场景仍存在真实/其他来源的绘制消息，并未达到纯移动零重绘；窗口移动本身耗时有波动，
因此不能把绘制次数减半表述为总性能翻倍。旧逐步探针不经过正常主循环，不用于验证拖动节拍。

### 复现与诊断开关

在仓库根目录运行，测试期间会短暂移动鼠标和窗口：

```powershell
$env:TTPLAYER_WIN_LOOP_TEST = '240'
$env:TTPLAYER_WIN_DRAG_SCALE = '3'
& .\ttplayer-sdl3\build-win32\app\TTPlayerSDL3.exe --skin build/Skin/Classic.skn --cpu
& .\ttplayer-sdl3\build-win32\app\TTPlayerSDL3.exe --skin build/Skin/Classic.skn --renderer direct3d11
Remove-Item Env:TTPLAYER_WIN_LOOP_TEST, Env:TTPLAYER_WIN_DRAG_SCALE
```

对照时再设置 `TTPLAYER_LEGACY_DRAG_PACING=1`、`TTPLAYER_DISABLE_RETAINED_MOVE=1`，
运行后删除这两个环境变量。普通启动不要保留这些测试开关。

需要单独构建 SDL 时，在 Windows SDL 构建/安装前执行：

```powershell
cmake -DSDL_SOURCE_DIR=build-win32/deps-src/SDL-release-3.2.10 -P cmake/PatchSDLWindowsMove.cmake
```

此命令的工作目录是 `ttplayer-sdl3`。补丁幂等；源文件上下文不匹配时直接报错，升级 SDL 时需重新审查。
本轮原始插电日志位于 `C:\Users\23664\AppData\Local\Temp\ttplayer-win-perf3-20260920-ac`。

### 本轮回归

- Windows 32 位 Release 编译通过；CTest 2/2 通过。
- Windows 平台测试增加 DX11 原生窗口检查：桌面实际像素在不重绘的移动后保持，
  已有损伤区域不被清除、仍产生 EXPOSED；缩放、重新显示及未启用属性的移动仍请求重绘。
  该检查确实使用了已打补丁的 SDL，没有走 stock SDL 的跳过分支。
- CPU / DX11 的 UI、缩放、磁吸联动、隐藏恢复测试全部通过。
- Classic、韩国小熊、机神飞翔、Simple Gloss：两后端各 4/4 加载及缩放 smoke 通过。
- 新拖动主循环两后端各两轮 240 事件快速往返通过，终点确认正常。
- 本轮修改的两个实现文件按 Linux/X11 宏预处理后，与本轮开始前一致；
  WindowManager 头文件只有注释调整，CMake 新链接项受 WIN32 条件约束。
  没有在 Linux 上构建或运行，也没有修改 Linux 的 SDL 源码。

## 第三轮：保留动态效果，降低 CPU / DX11 绘制开销（2026-09-20 晚）

按最新要求暂停 DX12/Vulkan 工作，不测试原版。本轮仅启用 Windows CPU/DX11
优化。工作区先前的现代后端草稿保留，不能据此视为已完成交付。

### 实现与效果一致性

- 频谱从每个频段逐条提交改为同色行批量提交，渐变公式仍用原函数；频段之间
  不重叠，峰值仍叠在各自的频段上，不减少频段、色带或峰值。
- 模糊波形仅合并同一图层内的点，保留图层顺序、全部采样点和原有透明度。
  动画计时、数据更新、拖动节拍和呈现次数没有调整。
- CPU 发布位图前的 ARGB8888 预乘转换改为 SSE2 每次处理 4 像素。
  整数除法结果与 SDL 3.2.10 完全一致；原始渲染像素只读，alpha 不变。
  运行时检测 SSE2，旧 CPU 自动回退，不提高整个程序的最低指令集要求。
  `UpdateLayeredWindow` 的尺寸参数、发布时机和透明命中测试均保持原样。

### 局部耗时

现有 i686 Release 工具链，插电、电量 100%，同一测试进程交替次序跑两轮。
下表取两轮平均。频谱/波形测试包含清屏、生成测试数据、绘制调用与
`SDL_FlushRenderer`；DX11 数据是提交和驱动开销，不是 GPU 完成时间。
均不含桌面呈现，不代表拖动 FPS 或整机加速比例。

| 局部工作 | 原路径 ms/帧 | 新路径 ms/帧 | 降幅 |
|---|---:|---:|---:|
| CPU 频谱 | 0.992 | 0.256 | 74% |
| CPU 模糊波形 | 0.910 | 0.377 | 59% |
| DX11 频谱提交 | 1.324 | 0.271 | 80% |
| DX11 模糊波形提交 | 1.712 | 0.382 | 78% |
| CPU 1024×768 透明转换 | 4.937 | 1.232 | 75% |

透明转换的尺寸是独立压力测试；Classic 小窗口的绝对节省小于该表。
纯静态拖动的系统窗口管理开销不因这两项修改而消失，收益主要在动画播放、
重绘及较大 CPU 窗口时释放主线程时间。

### 验证

- Windows 32 位 Release 编译通过。排除已暂停的 DX12/Vulkan 后，CTest 6/6 通过：
  皮肤解析、Windows 平台、透明转换、CPU/DX11 绘制对照、DX11 桌面透明动画。
- CPU/DX11 各 72 组原绘制路径与批量路径逐像素完全相同，覆盖频谱、8 层波形、
  半透明峰值、峰值位于频段内部、窄区域、1 像素高度、裁剪、0.75/1/1.25 倍缩放。
- 转换测试覆盖所有 256×256 颜色/alpha 组合、宽度 1/2/3/4/5/17/257、
  非对齐起始地址及不同行步长，检查输出、行填充和输入不被修改。强制原算法回退也通过。
- Classic 的 CPU/DX11 控件交互、交互缩放均通过。
- 两后端分别在频谱播放和波形播放中跑正常主循环的 240 事件快速拖动，
  `TTPLAYER_WIN_DRAG_SCALE=3`，360×180 像素往返，四项均 `ok=1`。
  此处是功能回归，未据此宣称比前一轮拖动更快。
- 本轮改动的 MainWindowSurface.cpp、WindowLayeredSurface.cpp 以 Linux/X11 宏
  预处理后与本轮前相同；新增实现和测试均受 Windows 条件约束。未在 Linux 运行。

原始日志、修改前源码及 exe：
`C:\Users\23664\AppData\Local\Temp\ttplayer-cpu-dx11-batch-20260920-213200`。
使用 `ctest.log` 及 `*.verified.log`；最初回归脚本没有正确删除环境变量，
误重复执行 UI 探针，其余同名 `*.out.log` / `*.err.log` 不作为缩放/拖动证据。
已改用每个子进程独立的环境字典，并要求日志包含对应探针的成功标记后重新验证。

### 复现

```powershell
ctest --test-dir ttplayer-sdl3/build-win32/app -E 'direct3d12|vulkan' --output-on-failure
```

`TTPLAYER_LEGACY_VISUAL_SUBMIT=1` 恢复逐条绘制，
`TTPLAYER_LEGACY_PREMULTIPLY=1` 恢复 SDL 透明转换，便于以后针对同一 exe 对照。
测试后用 `Remove-Item Env:TTPLAYER_LEGACY_VISUAL_SUBMIT, Env:TTPLAYER_LEGACY_PREMULTIPLY`
删除开关；不要仅设置为空字符串，因为 C/C++ 的 `getenv` 仍可能把它视为存在。
