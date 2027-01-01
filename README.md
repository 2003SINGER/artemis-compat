# artemis-compat · X55

Linux integration fork of [SIRENA-Core/artemis-compat](https://github.com/SIRENA-Core/artemis-compat). Each change below can be reviewed independently against the same upstream snapshot.

用 `x55/main` 测试六项改动组合后的行为。要复现原版，请切回 `main`（`f5b0c73`）。[原版说明与接入指南](README.upstream.md) · [许可证](LICENSE)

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
