# TTPlayer SDL3 皮肤系统

不依赖 Qt，仅使用 SDL3 + SDL3_ttf + libzip + pugixml + stb_image 的
千千静听经典位图皮肤复刻界面。

## 已实现

- 经典四窗口：主窗口、均衡器、播放列表、歌词窗口
- `.skn`（ZIP）与 RAR 包装皮肤的加载
- 旧版 Skin.xml 清洗/解析：GB18030、裸 `&`、未加引号属性、重复属性、
  大小写不匹配、`</skin>` 后垃圾内容
- BMP/PNG/JPG/GIF/ICO 解码，`#FF00FF` 透明色替换
- 按钮 4 态精灵图、滑块、LED 时间、工具栏 7 组、皮肤滚动条
- 播放列表/歌词窗口 `resize_rect` 九宫格拉伸/平铺
- 主窗口拖动时吸附窗口联动；子窗口拖动脱离与回吸
- 窗口/屏幕边缘磁吸：12px 吸引阈值 + 与窗口绑定的对称死区（贴住后
  鼠标双向各 12px 窗口不动，释放即跟手），有限线段判定杜绝延长线吸附
- `.skn.xml` 侧车布局恢复
- 键盘 `N`/`P` 或 `F5`/`F6` 循环切换皮肤，`Esc` 退出
- 四个窗口在任务栏**共用一栏**，且辅助窗口以 owner/transient 关系绑定到
  主窗口（对应原版 Qt 的 `setTransientParent`）：窗口管理器保证辅助窗口
  **始终位于主窗口之上**（组合式皮肤如"机神飞翔"的均衡器不会被主窗盖住）、
  整组一起隐藏/恢复/最小化；X11 下为 `WM_TRANSIENT_FOR`，子窗口同时保留
  SDL 的 utility 窗口类型
- 子窗口隐藏后再显示**保持原位**（`WindowStateStore` 记录几何与可见性；
  暂不跨进程持久化）
- 渲染后端可选：默认自动（有 GPU 就用 GPU），可强制 CPU-only 渲染
- 事件驱动主循环：空闲时只按帧率唤醒（约 60 次/秒），不再 1ms 轮询

未实现（按约定）：音频播放、迷你模式、音乐窗、桌面歌词、托盘。

## 构建

依赖：`libsdl3-dev libsdl3-ttf-dev libzip-dev libpugixml-dev libstb-dev`

```bash
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j
```

> 注意：`-DCMAKE_BUILD_TYPE` 不填默认是无优化构建，皮肤解码/缩放会明显变慢。

### Windows 32 位（MinGW-w64）

工程自带 PowerShell 构建脚本，默认使用当前项目约定的 WinLibs i686 GCC
16.2.0，统一构建静态依赖和主程序，不读取 Qt 子工程：

```powershell
powershell -ExecutionPolicy Bypass -File .\build-win32\build.ps1
```

产物位于 `build-win32\app\TTPlayerSDL3.exe`。依赖完整且编译器未变化时会
直接复用；需要从头重建依赖时增加 `-CleanDependencies`，需要同时构建测试时
增加 `-BuildTests`。也可用 `-ToolchainRoot` 指定另一套 i686 WinLibs 根目录。

## 运行

```bash
./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
```

或设置 `TTPLAYER_SKIN=/path/to/skin.skn`。

### 渲染后端

```bash
./build-release/TTPlayerSDL3 --skin ... --cpu            # 强制 CPU-only 渲染
./build-release/TTPlayerSDL3 --skin ... --renderer software
./build-release/TTPlayerSDL3 --skin ... --renderer auto  # 默认：SDL 自选，优先 GPU
TTPLAYER_RENDERER=software ./build-release/TTPlayerSDL3 --skin ...
```

`--renderer` 也接受任意 SDL 渲染驱动名（`opengl`/`opengles2`/`vulkan`/…）；
名字无效时会打印可用列表并回退到自动选择。启动日志会打印实际使用的后端。

注意：
- `--renderer gpu` 会被 SDL 拒绝（`The GPU API doesn't support transparent windows`），
  皮肤窗口必须透明，程序会打印原因并回退到自动选择。
- **Linux/X11 的窗口 shape 只修改原生 `ShapeInput` 输入区域**，不再交给 SDL
  参与 `SDL_RenderPresent`。CPU 和 GPU 共用皮肤 alpha 遮罩，透明留白不会拦截
  鼠标，同时不会重画或覆盖滑块、LED、文字与按钮 hover 状态。播放列表和歌词
  窗口缩放时，输入遮罩会按画面相同的九宫格规则同步重建。
- Windows CPU 模式使用 `UpdateLayeredWindow` 保留已显示的位图，纯移动不重新绘制；
  缩放缓冲区按比例扩容，减少纹理缓存重建。Windows 加速模式使用原生窗口区域，
  合并相同的扫描行后一次提交，避免 SDL 重复缩放遮罩与额外合成遮罩纹理。
- Windows 联动拖动批量提交窗口位置；交互缩放同时提交位置和尺寸。皮肤目录在首次
  切换皮肤时才扫描，字体路径按字体族缓存。这些优化不改变 Linux/X11 路径。
- Windows 纯拖动独立于 16 ms 重绘节拍，按最新指针位置合并提交，最高 250 次/秒；
  缩放仍和重绘保持同一节拍。Windows 构建脚本自动应用 SDL 3.2.10 的局部补丁，
  在 DWM 可用、DX11 批量纯移动时省去 SDL 主动添加的重绘请求；实际窗口损伤、
  缩放、重新显示及跨屏变化仍按原逻辑处理。使用未打补丁的 SDL 仍可正常运行。
- macOS 的原生输入区域接口尚未实现，加速渲染器仍沿用 SDL shape 回退。

Windows CPU/DX11 的测量方法、结果和回归范围见
[Windows 性能验证](docs/WINDOWS_PERFORMANCE.md)。

Windows CPU/DX11 的频谱按同色行批量绘制，模糊波形按原有图层顺序批量提交；
不减少采样点或动画更新。CPU 的透明像素转换使用运行时检测的 SSE2 加速，
结果与原 SDL 转换逐字节一致，不支持 SSE2 时继续使用原算法。

## 测试与验证

```bash
./build-release/skin_parser_test
./build-release/skin_scan /path/to/Skin          # 解析全量皮肤
TTPLAYER_SMOKE_DIR=/path/to/Skin ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
TTPLAYER_SMOKE_DIR=/path/to/Skin TTPLAYER_RESIZE_SMOKE=1 ./build-release/TTPlayerSDL3 --skin ...
TTPLAYER_UI_TEST=1     ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
TTPLAYER_SNAP_TEST=1   ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
TTPLAYER_RESIZE_TEST=1 ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
TTPLAYER_STATE_TEST=1  ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn  # 隐藏/显示保位
TTPLAYER_TASKBAR_TEST=1 ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn # 子窗不进任务栏
TTPLAYER_SKIN_CYCLE_TEST=5 ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn  # 连续切皮肤
TTPLAYER_SCREENSHOT_DIR=/tmp/shots ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
```

`SNAP_TEST` / `RESIZE_TEST` / `STATE_TEST` 会移动真实鼠标指针并挪动窗口。

实测：`build/Skin` 678 个皮肤和原版 `TTPlayerv5.7.9/Skin` 71 个皮肤均可加载、
应用、渲染（smoke test 678/678、71/71）。

## 调试

```bash
# 缩放/拖动/光标/菜单详细日志（每个开关只在启动时读一次）
TTPLAYER_RESIZE_DEBUG=1 ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
TTPLAYER_DRAG_DEBUG=1   ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
TTPLAYER_CURSOR_DEBUG=1 ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
TTPLAYER_MENU_DEBUG=1   ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
TTPLAYER_SHAPE_DEBUG=1  ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn

# 切换皮肤时在主窗左上角显示皮肤名（2.5 秒淡出）
TTPLAYER_SKIN_HUD=1 ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn
TTPLAYER_DEBUG=1    ./build-release/TTPlayerSDL3 --skin /path/to/Classic.skn   # 同时开启 HUD
```

### 性能度量钩子

```bash
TTPLAYER_FORCE_PLAY=1      # 启动即播放（可视化动画跑起来），便于测 CPU
TTPLAYER_VISUAL_MODE=0..3  # 0 频谱 / 1 示波器 / 2 封面 / 3 无可视化
TTPLAYER_STRESS_REPAINT=1  # 每帧强制四窗口全量重绘，测单帧重绘成本
TTPLAYER_NO_TEXT_CACHE=1   # 关闭文本纹理缓存（A/B 对照）
TTPLAYER_LEGACY_VISUAL_DIRTY=1  # 恢复"可视化无条件重绘"旧行为（A/B 对照）
TTPLAYER_NO_SHAPE=1        # 不安装原生/SDL 输入 shape（A/B 对照）
```
