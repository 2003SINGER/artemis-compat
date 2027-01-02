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

可用 `--icon 图标.png` 指定本地图片。[构建器](tools/macos/portable.py) 会拒绝覆盖已有应用。启动器按自身位置找 `Game/<包名>` 和 `Save/`，自动创建存档目录。移动时保留原包旁的编号补丁和视频。应用采用本地签名，动态链接构建机的 FFmpeg，换 Mac 需核对 `otool -L` 显示的依赖。外层 `Patches/` 仍属设计方案。

- 《野良与皇女与流浪猫之心 2》HARUKAZE 版使用 `root.pfs`。已验证片头、标题、Start、点击推进和中文对白。移动到带空格的中文路径后，重启成功读取 `Save/system.dat`。剧情存档跨端互读未验收。
- Kissrim 使用原生 `artemis-mac` 和原目录的 `Kissrim.pfs`、`.000`、`.040`。Windows 模式优先使用 `system.ini` 中的 Windows 画布，实测 1920×1080。窗口可缩放，点击和渲染共用逻辑坐标。Mac 正式构建加 `-DARTC_AUDIO_BACKEND=APPLE` 启用 AudioUnit。默认桌面测试构建只有静音音频接口。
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
