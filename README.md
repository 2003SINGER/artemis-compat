# artemis-compat · X55 / macOS

Linux integration fork of [SIRENA-Core/artemis-compat](https://github.com/SIRENA-Core/artemis-compat). Each change below can be reviewed independently against the same upstream snapshot.

用 `x55/main` 测试六项改动组合后的行为。要复现原版，请切回 `main`（`f5b0c73`）。[原版说明与接入指南](README.upstream.md) · [许可证](LICENSE)

同一目录约定 · [yuris-kernel](https://github.com/2003SINGER/yuris-kernel/blob/dev/portable-launcher/README.md) · [krkrsdl2](https://github.com/2003SINGER/krkrsdl2/blob/dev/portable-kag/README.md) · [artemis-compat](https://github.com/2003SINGER/artemis-compat/blob/dev/macos-portable/README.md)

## Windows 从这里开始 · Artemis

`docs/portable-games` 在 `x55/main` 基础上补充接入说明。Windows 端先确认宿主接受游戏目录还是具体的 PFS 包，再跟踪从宿主参数到存档读写的实际路径。以下仅演示 [macOS 宿主](src/host/mac_main.mm) 已有的接口，`ROOT` 指向单作目录。

```sh
artemis-mac "$ROOT/Game/root.pfs" --save-dir "$ROOT/Save"
```

`--os windows` 选择游戏脚本看到的平台，无法据此判断 Windows 宿主支持哪些命令行参数。PC 端先用独立测试档验证保存和重载，再把实际支持的参数接入启动器。需要覆盖包内文件时，在资源查找层验证同名文件的优先级和缺失回退，保持原 PFS 完整。

## macOS 单作启动器

`dev/macos-portable` 复用 Cocoa 宿主。准备 Xcode 命令行工具、CMake、Python 3、pkg-config 和 FFmpeg。下面的 `ROOT` 是包含 `Game/` 的游戏目录。`BUILD` 放在仓库外。

```sh
cmake -S . -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DARTC_BUILD_TESTS=ON -DARTC_BUILD_MAC_HOST=ON
cmake --build "$BUILD" -j6
ctest --test-dir "$BUILD" --output-on-failure
python3 tools/macos/portable.py "$ROOT" "$BUILD/artemis-mac" --id mygame --pack root.pfs
"$ROOT/$(basename "$ROOT").app/Contents/MacOS/Launcher" --check-paths
```

可用 `--icon 图标.png` 指定本地图片。[构建器](tools/macos/portable.py) 会拒绝覆盖已有应用。正常模式下，启动器按自身位置找 `Game/<包名>` 和 `Save/`，自动创建存档目录。启动器只接受 `--diagnostic`、`--check-paths`、`--help`/`-h`（忽略 `-psn_*`），不再转发任意引擎参数；开发用引擎参数请直接运行 `artemis-mac`。诊断模式使用 `<root>/Save-test`，见下文“诊断模式与 Launcher 参数”。移动时保留原包旁的编号补丁和视频。应用采用本地签名，动态链接构建机的 FFmpeg，换 Mac 需核对 `otool -L` 显示的依赖。外层 `Patches/` 仍属设计方案。

- 《野良与皇女与流浪猫之心 2》HARUKAZE 版使用 `root.pfs`。片头、标题、Start、点击推进和中文对白可运行；正文背景/CG 至今不显示，已确认是提供的原包缺少全部 `image/` 资源，不能靠换运行时或改路径修复（见下文）。标题样式与 KR 版不同：两者是不同发行版，未取得 Windows 原版截图前不把 KR 当标准答案。移动到带空格的中文路径后，重启成功读取 `Save/system.dat`。剧情存档跨端互读未验收。
- Kissrim 使用原生 `artemis-mac` 和原目录的 `Kissrim.pfs`、`.000`、`.040`。Windows 模式优先使用 `system.ini` 中的 Windows 画布，实测 1920×1080。窗口可缩放，点击和渲染共用逻辑坐标。Mac 正式构建加 `-DARTC_AUDIO_BACKEND=APPLE` 启用 AudioUnit。默认桌面测试构建只有静音音频接口。标题/正文、点击和标题按钮悬停已用隐藏窗口实测；本轮修复了悬停闪烁（见下文）。
- `--loose-first` 是可选的本地资源优先模式。仅用于可信游戏目录，同名脚本也能覆盖包内版本。没有同名文件时依次读编号补丁和基础包。未开启时保留旧顺序。只读游戏目录，存档单独写到 `Save/`。Windows 版生成的系统档在本次测试中未被兼容引擎识别，跨端测试请使用副本。
- 这份样本的原生签名 App 已通过离屏实测，覆盖简中选择、重启读取语言设置、标题、Start、姓名输入、确认和首段中文正文。未验收手动存读档、全路线与实际听感。初始化时仍记录缺少 `authentication` 函数的 Lua 异常，脚本回调中断后引擎继续执行。未实现或验证 Steamworks 服务，不能据此判断授权状态或推断其他发行版本的兼容性。

### macOS 后台测试

直接运行宿主并指定 `--headless --frames N`。离屏模式不创建窗口，不发送系统输入事件。Apple 音频仍按时解码并将输出清零，让等待音效的脚本可以继续。测试使用新的输出目录，避免玩家存档或历史截图被覆盖。

```sh
mkdir -p "$RUN"
"$BUILD/artemis-mac" "$ROOT/Game/root.pfs" --os windows \
  --headless --frames 600 --save-dir "$RUN/Save" \
  --snapshot "$RUN/frame.png@590" > "$RUN/run.log" 2>&1
```

按实际包名替换 `root.pfs`。可用 `--tap x,y@frame` 在引擎内点击，`--test-input 文本` 依次提供测试输入框答案。未提供答案或遇到交互确认框时，测试报错退出。帧数和截图完成只证明测试跑完，仍需核对画面和日志。

### 诊断模式与 Launcher 参数

Artemis 与同批其它引擎共用同一套约定：

- 引擎：`--diagnostic` 必须和 `--test-save-dir DIR` 一起给（也支持 `--test-save-dir=DIR`）。只给其中之一、空值、重复给 test-save-dir 或未知参数，都会在启动前以退出码 2 报错；不会创建目录或打开包。诊断模式绝不显示或激活窗口：不带 `--headless` 时自动走 hidden（`NSApplicationActivationPolicyProhibited`，从不 order/activate，静音，绝不 `NSAlert`）；可与 `--headless --frames N` 组合。诊断模式不强制 `--frames`：给 `--frames N` 按帧退出，否则持续运行到被终止。`--hidden` 的旧语义保持（仍需 `--frames`，且与 `--headless` 互斥）。
- 诊断时 `--test-save-dir` 是唯一存档目录，读写都指向它；同时出现的普通 `--save-dir` 只解析不使用、不创建；stderr 会打印 `artemis-mac: diagnostic mode: hidden|headless test-save-dir=…`（若普通 `--save-dir` 不同，附 ignored 说明），日志另有 `hidden window state … visible=no key=no appActive=no`。
- Launcher（[Portable.swift](tools/macos/Portable.swift)）：只接受 `--diagnostic`、`--check-paths`、`--help`/`-h`，顺序任意；忽略 macOS 的 `-psn_*`。未知旗标和多余位置参数只向 stderr 打印错误+用法并以 2 退出，且发生在任何目录创建、`NSAlert`、exec 之前。`--help`/`-h` 打印用法并以 0 退出；`--check-paths` 只打印最终 argv 并以 0 退出，不创建目录；`--diagnostic --check-paths` 打印 Save-test 版 argv。诊断时 argv 的 `--save-dir` 与 `--test-save-dir` 都指向 `<root>/Save-test`（正常 `Save` 不出现在 argv 中），启动前只创建/检查 `Save-test`，不创建/写 `Save`。诊断/check-paths 下的运行期错误也只写 stderr（退出码 1），不弹窗。正常模式保留原有 `Save` 创建与错误弹窗。

```sh
"$ROOT/$(basename "$ROOT").app/Contents/MacOS/Launcher" --check-paths
"$ROOT/$(basename "$ROOT").app/Contents/MacOS/Launcher" --diagnostic --check-paths
"$ROOT/$(basename "$ROOT").app/Contents/MacOS/Launcher" --diagnostic   # 持续隐藏运行，终止信号退出
"$BUILD/artemis-mac" "$ROOT/Game/root.pfs" --os windows \
  --save-dir /path/to/normal-save --diagnostic --test-save-dir "$RUN/Save-test" --frames 180
```

本轮实测（2027-01，HARUKAZE/Kissrim 两个正式 App 已换新运行时与 Launcher 并重签）：

- `ctest` 46/46；新增 `mac_diagnostic_requires_test_save_dir`、`mac_test_save_dir_requires_diagnostic`、`mac_test_save_dir_equals_requires_diagnostic`（保留上一轮的 hidden/exercise 校验）。引擎的 `--diagnostic` 单独、`--test-save-dir` 单独、`=DIR` 单独、缺值、重复、未知参数均退出 2；传入的不存在目录未被创建。
- Kissrim 引擎 `--diagnostic --test-save-dir X --frames 300 --tap 960,485@140`（另给预置测试档的普通 `--save-dir Y`）：Y 的 `system.dat` 哈希与 mtime 不变，X 新写入 `system.dat`，日志恢复来源为 X；隐藏状态日志为 `visible=no key=no appActive=no`。`--diagnostic --test-save-dir=X --headless --frames 180` 正常退出 0；不带 frames 的 `--diagnostic` 可持续运行，被终止后无残留。
- Launcher：`--bogus`、`--diagnostic --bogus`、位置参数、`--headless`、`--frames`、`--help --bogus` 均只向 stderr 输出错误+用法、退出 2，无 stdout、无 `Save-test` 创建、无残留 `artemis-mac` 进程；`--help`/`-h` 退出 0；普通与 `--diagnostic --check-paths` 都只打印 argv、不创建目录；`-psn_*` 被忽略。诊断 argv 中 `--save-dir` 与 `--test-save-dir` 均为 `Save-test`，不再出现普通 `Save`。
- 临时 App 副本（`Game` 符号链接、独立根目录）及正式 App 短跑 `Launcher --diagnostic`：CGWindowList 对该 PID 的 `onscreen_windows=0`，`target_active=false`，前台应用不变；HARUKAZE 在 `Save-test/system.dat` 写入而根目录不产生 `Save`，Kissrim 仅创建空的 `Save-test`；带预置普通 `Save` 的副本再跑诊断，`Save` 哈希/mtime 不变。正式 App 的用户 `Save/system.dat` mtime 保持 16:16 / 16:19。
- 未验证：遵守不抢焦点，未启动正常可见模式 App 复测其窗口/弹窗（代码路径保持原样，Launcher 正常模式的 NSAlert 仍在）；诊断持续运行用 SIGTERM 结束，未验收优雅退出；`--diagnostic --frames N` 有界退出的窗口/存档路径已测，但正常模式人工交互未重测。

### 2027-01 macOS 回归：HARUKAZE 背景/CG 与 Kissrim 悬停

证据文件保存在 `games/Data/artemis/`（`hover-before/`、`hover-after/`、`hover-click/`、`hover-exercise/`、`path-*`、`shipped-*`、`apptest-*`），不提交 Git。正式 App 的默认启动不启用诊断。

#### HARUKAZE：背景和 CG 缺失是原包缺资源，不是运行时旧或路径问题

- 正式 App 的原运行时为 02:21 构建（2,020,416 B，落后于当前源码）；已替换为当前源码的 APPLE 音频构建（签名后 2,082,944 B），但换运行时不能补出资源。原运行时备份在 `games/TEMP/artemis/retired-app/`。
- 提供的 `Game/` 与原始 `games/Data/原包/野良与皇女与流浪猫之心2-HARUKAZE.zip` 都只有 10 个文件（EXE、4 个 movie、`root.pfs`、`root.pfs_ext/root.pfs`）。`root.pfs` 共 1,496,100,912 B、文件表 28,849 条：ogg 28,604、ast 136、lua 52、**png 44（全部在 `pa\ja\` 的 UI）**、sli 3、asb 3、iet 2、tbl 2、otf 1、ipt 1、ini 1。`image/` 前缀条目为 0，`bg_076` 为 0；所有条目 off+size 的最大值等于文件长度，没有截断。`root.pfs_ext/root.pfs` 只有一条 `script\k1_03.ast`（中文引号修正，比基础包多 2 B），不含任何图片；目录中也没有 `.000/.040`。`PackManager::OpenChain` 只加载基础包和 `<base>.000`…`.063`，不会读取 `root.pfs_ext/`。
- 引擎链路：`lyc {file=:bg/bg_076_04_0}` → `LuaEngine::ResolvePackPath`（`src/script/lua_engine.cpp:1552`；`system/table/list_android.tbl` 定义 `image_path="image/"`、`mpath.image.bg="bg"`）→ `TagLyCreate`（`src/script/lua_tags_layer.cpp:54`）→ `Compositor::LoadImage`（`src/render/compositor.cpp:1361`）→ `PackManager::Read`（`src/pack/pack_manager.cpp:72`）→ `lyc: image not found: image/bg/bg_076_04_0`（`compositor.cpp:1374`）。失败发生在 PFS 查找，尚未进入解码、纹理、图层、shader 或合成；包内已有的 UI 图片能正常加载显示，说明后续渲染链路可用。`StageInt` 在本作取 WINDOWS=1280×720（`system.ini` 的 WINDOWS/ANDROID/SWITCH 相同），不是缩放/可见性导致。
- 标题结论：HARUKAZE 是 Artemis/PF8（iMel 引擎，`FLIOFLOPRAN_t.exe` 5.28 MB；标题素材 `pa\ja\title\{base1,base2,btn,char,logo}.png` 在包内）；KR 版是 KiriKiri XP3（`bgimage.xp3`/`evimage.xp3`/`fgimage.xp3` 等，书想工作室），是不同发行版，不是同一资源集。未取得 Windows 原版标题截图，**标题样式未与原版核对**，本轮不改成 KR 样式。
- 验收边界：更新后的 HARUKAZE App 已实测片头、标题、Start、点击推进、中文对白和独立 Save 启动；正文背景/CG 在补上含 `image/bg`、`image/ev`、`image/fg` 等资源的完整 `root.pfs`（或补丁包）前**无法**验收。换用完整包后按同样步骤复测即可。

#### Kissrim：悬停闪烁是 `NSOpenGLView` 无条件 `flushBuffer` 交换陈旧缓冲

- 根因：`Engine::Tick` 的 T2-2 重绘门控只在 revision/动画变化时 `Present()`，但 `ArctView` 的 `tick:` 每次定时器回调都无条件 `flushBuffer`。双缓冲下，没有新绘制时交换会把上一帧（甚至更早的画面）换到前台；一次悬停（`btn_over` → `lyprop clip`/`btn.cursor`）通常只产生一次状态变化，随后静止帧在两张缓冲间按 30 Hz 交替，表现就是按钮高亮/普通态高速闪烁。与授权逻辑、shader 无关；未改它们，也没有加防抖或禁用悬停动画。
- 修复（`src/host/mac_main.mm`）：`Tick` 用 `DrawNow()` 记录 `presented_this_tick`；`tick:` 只在 `presented_this_tick` 为真时 `flushBuffer`。新增 `drawRect:`/`presentNow`、`reshape`、`update`、`viewDidChangeBackingProperties` 和 `windowDidDeminiaturize:`，在窗口曝光、缩放、恢复时立即重绘并请求下一次重绘，避免门控留下旧画面。显式设置 `wantsBestResolutionOpenGLSurface=YES`，与 Present 的 backing-pixel 视口一致（本机 Retina 2× 下默认已是 YES，显式设置保证旧系统一致）。`LuaEngine` 新增只读悬停诊断接口（`HoverId/MouseX/MouseY/HoverOverCount/HoverOutCount`）。
- 诊断工具（默认关闭，仅测试用）：`--hidden` 创建真实 `NSOpenGLView` 但从不 order/激活（`NSApplicationActivationPolicyProhibited`），不产生可见窗口或焦点变化；隐藏运行静音、不弹原生对话框（需要输入的 `[dialog]` 用 `--test-input` 或使有界运行失败退出）。`--hover x,y@frame` 通过内部事件队列注入一次指针移动（与 `mouseMoved` 同一 `Pointer → DrainInput → SetMousePoint → HoverMove` 路径）。`ARTC_HOVER_PROBE=1` 每帧记录 hover/hit/rev/layers/over/out/presents/flushes/front hash，`ARTC_HOVER_PROBE_DIR` 保存首次出现的前台缓冲区域 PNG。`--exercise-view N` 在隐藏窗口内触发真实 AppKit expose、90% 缩放、恢复。正式 App 的 Info.plist/Launcher 参数未改变。
- 修复前（600 帧，指针固定在 Start 按钮中心，帧 1801–2400）：`hover=500.d.1.0 hit=500.d.1.0` 恒定，`over=1 out=0`，`rev=1213 layers=21` 不变；`presents` 停在 806，`flushes` 每帧 +1（1801→2400）；前台按钮区域 hash 在 `5286d48c…` 与 `900fdb6f…` 每帧交替。像素核对：前者对应标题第 1 行（高亮 `clip_a`）Start 图，后者对应第 0 行（普通）Start 图，差异 46,948 px。即同一悬停状态在两张图间 30 Hz 闪烁，而 hover 事件没有抖动。
- 修复后（同一输入，600 帧）：`presents=805 flushes=805`，仅首帧 `presented=1`，之后 `presented=0`；600 帧前台 hash 全为 `5286d48c…`；`over=1 out=0` 仍不变。另测悬停 Load（`500.d.3.0`）599 帧：单一 hash `675a5bab…`，`presents==flushes`（跨点击/正文的 999 条 probe 记录全部一致），normal 与 hovered 场景在 (47,939)–(763,1030) 共 61,784 px 变化，证明悬停高亮本身正常显示。
- 点击/正文（正式 App 运行时，隐藏模式，`--test-input 测试`）：`click: hit='500.d.1.0' registered=yes` → `exec title_click` → 姓名输入 `accepted=1 len=6` → 正文快照非黑（1920×1080，97% 非黑，背景和人物在画面中）。全程 App 自报 `visible=no key=no appActive=no`，运行前后前台应用不变；独立 Save 副本与用户 `Save/` 均未被覆盖。
- 重绘/缩放（`--exercise-view 2000`，隐藏窗口）：expose 使 `presents/flushes` 各 +2；90% 缩放后 region 590×196→528×176、hash 变化；恢复后回 590×196 且 hash 回到原值；全程 `presents==flushes`。最小化/恢复的真实 AppKit 事件未在隐藏窗口触发，列为未验证。
- 交叉回归：`ctest` 43/43 通过（新增 `mac_hidden_requires_frame_limit`、`mac_exercise_view_requires_hidden`，既有 mac 选项测试保留；`mac_test_input_requires_headless` 的报错仍包含该子串）。

#### 中文路径 vs 纯 ASCII 路径（受控实验）

同一运行时、同一 `Game/`（符号链接，不复制/不修改原包）、各自独立 Save，隐藏或离屏运行：

- HARUKAZE：中文原路径 `games/野良与皇女与流浪猫之心2-HARUKAZE/Game/root.pfs` vs ASCII 别名 `games/TEMP/artemis/path-ascii/nora/Game/root.pfs`；各 2300 帧、同一组 taps、独立空 Save。两者均 exit 0，产生**相同顺序的 17 条** `lyc: image not found`（10×bg/white、5×bg/black、1×image/sys/manual、1×bg/bg_076_04_0）；2300 帧快照逐像素相同（diff bbox 为空）；日志仅周期性 tween 诊断坐标因实时步进有差异。
- Kissrim：ASCII 原路径 `games/Kissrim/Game/Kissrim.pfs` vs 中文别名 `games/TEMP/artemis/基斯里姆-中文路径/Game/Kissrim.pfs`；隐藏窗口、悬停 Load、同一测试档副本的独立 Save、各 2000 帧。两者各 200 条 probe 记录，全部 `front=675a5bab…`、`presents==flushes`、`over=1 out=0`，hover 行为一致，且都记录 `visible=no key=no appActive=no`。
- 结论：外层路径中的中文/UTF-8 字符不影响 PF8 资源查找或缓冲交换。包内资源名不依赖外层路径；`NormalizeLookupKey`（`src/util/byteutil.h:53`）把 `\` 归一为 `/`、只对 ASCII A–Z 做小写化，`Find` 另有 Shift_JIS 回退；不做 NFC/NFD 归一化。HARUKAZE 的缺失资源在归一化后的文件表里根本没有 `image/` 条目（`bg_076` 也为 0），不是大小写、路径分隔符或 NFC/NFD 造成；Kissrim 的闪烁来自未绘制时的缓冲交换，与资源名或路径编码无关。本实验只改变外层目录，不改 Game 内资源名；所测目录名均为 NFC（CJK 表意文字在 NFD 下不变），未单独构造组合字符目录。

#### 未验证项

- 未取得 HARUKAZE 完整 image 资源包，背景/CG 不能验收；未取得 Windows 原版截图，HARUKAZE 标题样式未与原版核对（已确认与 KR 是不同发行版）。
- 遵守“不抢焦点”，未启动可见窗口做人工交互：真实鼠标/键盘/手柄/触屏、从最小化恢复、被其他窗口遮挡后的曝光、可听音频和完整游戏流程未人工验收；隐藏窗口的等价 `draw + present + flushBuffer`、点击、姓名输入、标题/正文和缩放路径已验证。
- 未改授权逻辑，Steamworks 授权行为不在本轮范围；未验证 Kissrim 全路线与手动存读档。

## 便携游戏目录

每款游戏独立一个目录。以下是三端共用的目标布局，只放实际用到的启动器和补丁层。

```text
游戏名/
├── Game/              原版完整目录，保留原 EXE、插件和资源的相对位置
├── Save/              玩家存档，升级和回滚时保留
├── Patches/           可选，按游戏版本维护
│   ├── common/        多端共用
│   ├── windows/       Windows
│   ├── macos/         macOS
│   └── linux/x55/     X55 专用
├── 游戏名.exe          Windows 便携启动器（规划）
├── 游戏名.app          macOS 启动器
└── 游戏名.sh           X55 启动脚本
```

**Windows 接入**　已有相同版本的原版时，把完整原版放在 `Game/`，只需另外部署对应运行时、启动器和适用补丁。首次迁移先备份旧档，在副本上验证读写。直接打开 `Game/` 里的原 EXE 仍遵循原存档规则。不同运行时互读验证通过后再共用 `Save/`，否则分子目录隔离。避免多端同时写档。

### 谁加载补丁

**以下是约定，自动加载尚未实现。** 三端启动器都可以调度补丁。以启动器自身所在目录为根（macOS 取 .app 的父目录），用绝对路径逐项传参，支持中文和空格。Windows 可从 `GetModuleFileNameW` 取得启动器路径，避免依赖快捷方式的工作目录。

1. 启动器检查游戏版本、引擎构建和所需能力。按明确列出的补丁及顺序选择 `common`，再选当前平台，最后选设备。X55 依次使用 `common → linux → linux/x55`，普通 Linux 跳过最后一层。只加载声明的文件，禁止路径越界和自动执行目录里的程序。
2. 引擎通过已有参数或资源查找接口读取选中的文件。同一资源由后层覆盖前层，同层冲突要明确顺序。未覆盖的资源回到 `Game/`。缺少必需补丁、版本不符或宿主无法加载时，报出具体原因并停止。可选项跳过时记录原因。
3. 每款游戏记录可复现的组合，包括原版版本、引擎提交、补丁版本和顺序。启动日志列出实际生效的层和存档路径。排错时先用测试档禁用全部补丁，再逐层启用。回滚时恢复匹配的运行时和补丁组合，保留玩家档。

**从 X55 迁移**　逐条检查现有脚本。编译依赖、缺失的引擎接口和通用读档修复进引擎仓库，重新构建对应平台。单作脚本或资源修正放该作补丁层，按键和性能参数留在启动器。先验证共用修正，再为确实有差异的平台加覆盖。仓库只提交代码、说明和可分发的测试样例。

**验收**　从其他工作目录启动，检查标题、对话推进、存档、退出重开和读档。再把整个目录移到带空格的中文路径重复测试，核对 `Game/` 没有新增写入。跨端验证用存档副本做 A 存 → B 读写 → A 再读。

## 单项审查

下表链接指向各自的单提交分支。每条都直接从原版分出，可以单独取用。组合版合并了共用的测试文件和构建配置。早期的 `review/*` 分支仅供追溯。

| 独立分支 | 行为与验证重点 |
|---|---|
| [candidate/save](https://github.com/2003SINGER/artemis-compat/tree/candidate/save) | V2 检查点允许脚本省略 onSave 或 onLoad。BOWS 和旧格式仍需要 onLoad。 |
| [candidate/index](https://github.com/2003SINGER/artemis-compat/tree/candidate/index) | 求值点分路径中的变量下标，支持 `$$` 间接引用。 |
| [candidate/multiline](https://github.com/2003SINGER/artemis-compat/tree/candidate/multiline) | 解析跨行 IET 标签和等号两侧带空白的属性。 |
| [pr/iet-indented-lua-close](https://github.com/2003SINGER/artemis-compat/tree/pr/iet-indented-lua-close) | 识别缩进后的 `[/lua]`，保留后续标签。 |
| [pr/filtertag-resolve-attrs](https://github.com/2003SINGER/artemis-compat/tree/pr/filtertag-resolve-attrs) | 在应用 FilterTag 属性前解析变量引用。 |
| [pr/lua-random-16bit](https://github.com/2003SINGER/artemis-compat/tree/pr/lua-random-16bit) | 将 `e:random()` 限定在 0–65535。范围测试无法验证原引擎的分布或随机序列。 |

## 复现组合测试

按原版说明准备依赖，在仓库根目录执行。

```sh
cmake -S . -B build -DARTC_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build -j2 --output-on-failure
```

WSL Linux 上的组合提交 `87f0fa6` 通过 38/38 项 CTest。启动跳转与旧脚本变量默认值的实验留在本地。此处未验证 X55 真机的正文显示、菜单布局和完整存读档流程。

## 便携运行与测试

`Game → common → platform → device` 的有序资源覆盖层、显式存档目录、Unicode/空格绝对路径和多实例隔离由引擎侧 `PortableLayout` / `EngineContext::OpenPortable` 提供；`artc drive --portable-root` 可直接用于 WSL/桌面回归。

接口、日志与验证见 [docs/portable-runtime.md](docs/portable-runtime.md)；Mac 宿主接入约定见 [docs/mac-portable-integration.md](docs/mac-portable-integration.md)。`docs/art3m1s-core-diff.md` 记录与 art3m1s-core 的 12 领域能力差分（仅设计参考，MPL-2.0 代码未复制/链接）。

本轮 WSL/X55 回归结果与未解决项见 [docs/verification-20270102.md](docs/verification-20270102.md)；可独立上游的提交拆分见 [docs/upstream-pr-candidates.md](docs/upstream-pr-candidates.md)。

### feat/portable-runtime 合并记录（2027-01-02）

`dev/macos-portable` 已合并 `feat/portable-runtime`（tag `mac-validation-20270102`，合并前 tip `ecb0bb8`）。合并同时保留：

- 新分支的引擎侧能力：有序资源覆盖层、`HostVfs`、读写历史（`aread_compat.dat`）、统一启动队列、HLSL→ESSL 完整翻译、字体缓存与 SDL2 音频等。
- 本分支的 macOS 交付：`artemis-mac` 宿主、便携 App 构建器、严格参数 Launcher、诊断/`Save-test` 模式、悬停修复与 `e:convertEncoding` 等。

冲突处理要点：

- `EngineContext`：采用新分支的统一启动流程（`BootFramework` 在命令边界处理排队 tag，并在首个 wait 处停止，交由宿主帧循环继续）；保留 macOS 宿主使用的两参数签名，`scheduled_boot` 仅作源码兼容。旧的 scheduled-boot 测试保留并通过，Kissrim/HARUKAZE 的隐藏诊断启动与截图已验证。
- `PackManager` / `HostVfs`：以新分支的 overlay → pack → loose 解析及只读保护为基底；把 `loose_first` 加入 `HostVfs::Provider`，并在 overlay 之后、pack 之前优先 loose 文件，保持 HARUKAZE/Kissrim 的 `--loose-first` 本地资源覆盖与符号链接限制。`Stat`/`List`/`ReadRange` 等查询遵循同一顺序。
- `e:convertEncoding`：保留本分支支持 CP932/UTF-8/UTF-16、非法输入返回 nil 的实现（新分支原实现仅覆盖 CP932/UTF-8）；补充空 `from` 时的 UTF-8/CP932 自动探测，以兼容新分支的回归测试。
- HLSL：采用新分支的完整翻译器；双 UV effect 用例改为校验新翻译器的等价输出（out 变量声明、`texture2D` 采样与 `gl_FragColor` 赋值），不再依赖旧版字符串形态。

合并后在 macOS 上以 `ARTC_BUILD_MAC_HOST=ON`、`ARTC_BUILD_TESTS=ON` 重建：**ctest 51/51 通过**（合并前 46 项，新增 5 项并保留全部既有测试）。新 `artemis-mac` 对 HARUKAZE、Kissrim 各做 300 帧隐藏诊断：exit 0、0 个屏幕窗口、普通 `--save-dir` 未创建，仅测试存档目录收到写入；第 300 帧隐藏截图与合并前运行时逐字节相同。正式 HARUKAZE 与 Kissrim App 已于 2027-01-02 19:41 替换为合并后的 `artemis-mac` 并重签（旧运行时备份在 `games/TEMP/artemis/retired-app/*-before-feat-merge-20270102`）。
