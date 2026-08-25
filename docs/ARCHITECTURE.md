# 架构说明

```text
Application
 └─ WindowManager
     ├─ FontManager            SDL3_ttf + 字体回退
     ├─ DockManager            多窗口吸附/联动
     ├─ MainWindowSurface      主窗口
     ├─ EqualizerWindowSurface 均衡器
     ├─ PlaylistWindowSurface  播放列表（可缩放）
     └─ LyricWindowSurface     歌词（可缩放）

SkinLoader
 ├─ ZipArchive / loadSkinDirectory
 ├─ decodeXmlBytes (UTF-8 -> GB18030 -> ACP)
 ├─ XmlSanitizer (legacy XML 修复)
 ├─ SkinParser (Skin.xml + Lyric/PlayList/Visual + .skn.xml)
 ├─ decodeImage (BMP/PNG/JPG/GIF/ICO)
 └─ SpriteSheet (4 态按钮、滑块、滚动条按钮)
```

## 关键决策

- `SDL_SetRenderLogicalPresentation(STRETCH)` 保持皮肤逻辑坐标。
- 窗口尺寸变化后不立即改 logical presentation，等待
  `SDL_EVENT_WINDOW_RESIZED` 或显式 `syncToWindow()`，避免 X11
  异步 resize 造成首帧错位。
- 拖动期间用 `SDL_CaptureMouse` + 全局鼠标坐标 + 逻辑几何，
  不逐窗口 `SDL_SyncWindow`，避免多窗口联动发卡。
- 九宫格先按 Qt 参考实现手工切片渲染，`resize_tile` 控制 stretch/tile。
- 所有平台差异集中：main 入口、字体查找、RAR fallback、
  系统路径/编码分支。
