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
- Kissrim 使用 `Kissrim.pfs` 和原有 `.000`、`.040`。实验参数 `--scheduled-boot` 通过帧循环执行首个 IET，使初始化子程序先返回。`--zero-if-unset g.win32x64` 只在变量缺失时补零。两项默认关闭，可传给构建器或 Mac 宿主。Mac 已实测加载 21 个 PC 效果文件，未验证全部效果的视觉一致性。X55 的 batch4 宿主与此构建有差异。
- 原生宿主已补齐 `e:convertEncoding`。这份样本在原生宿主的 `steam.lua:35` 请求退出。独立核对 EXE 和两个 DLL 的 CRC-32 均符合配置。宿主缺少 `file_crc` 及 Steamworks 原生调用支持，不能将空返回值视为成功。此结果不能判断 Windows 版是否需要预先打开 Steam。

### 使用本机 CrossOver 运行 Windows 版

对于把存档写到 EXE 旁 `savedata/` 的可信版本，可用单独的 [CrossOver 启动器](tools/macos/CrossOver.swift)。它直接启动 Windows EXE，不使用原生兼容引擎。需要安装可用的 `/Applications/CrossOver.app`。本机用 CrossOver 26.3 和现有 Kissrim 游戏目录，未手动启动 Steam 即进入语言选择，生成了 `Save/saveg.dat`、`Save/system.dat`。尚未验证剧情、手动存读档及其他版本。

```sh
python3 tools/macos/crossover.py "$ROOT" Kissrim.exe --id kissrim
```

`ROOT` 指单作目录。可追加 `--icns 本地图标.icns`。已有同名 App 时构建器会停止。每款游戏使用独立的 `--id`。首次启动在 `~/Library/Caches/local.portable.<id>.cx/Bottles/` 创建专用容器。启动器在容器内重建到 `Game/` 各项的链接，把 `savedata/` 指向同级 `Save/`，不复制游戏包。原先的 `Game/savedata/` 不会自动导入。只适用于已核对存档路径的游戏。软链接不能隔离不可信的程序。移动时保留 App、Game 和 Save，关闭游戏后再清理容器。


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
