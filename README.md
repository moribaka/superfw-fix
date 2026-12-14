# SuperFW fix for SuperChis

Thanks to [David Guillen Fandos](https://github.com/davidgfnet/superfw) for SuperFW and [ChisBread](https://github.com/ChisBread/SuperChis) for SuperChis.

I used AI throughout the development of this fork. The coding style of my changes is very poor. To keep the upstream SuperFW codebase clean and maintainable, I plan to maintain this fork independently and have no plans to submit these changes upstream.

[Download firmware](https://github.com/moribaka/superfw-fix/releases/tag/superchis-v0.24) · [中文](#简体中文)

Choose one SuperChis firmware file. All three use [SuperFW v0.24](https://github.com/davidgfnet/superfw/releases/tag/v0.24), Hack Enhanced 2 and NOR Compatibility Mode. The compatibility setting relaxes sequential NOR read timing.

| Interface | Firmware | Build |
| --- | --- | --- |
| Original | `SuperChis-Classic.fw` | 24000016 |
| XMB | `SuperChis-XMB.fw` | 24000017 |
| Orbit | `SuperChis-Orbit.fw` | 24000018 |

<details>
<summary>Preview XMB and Orbit (mGBA screenshots)</summary>

| XMB · 24000017 | Orbit · 24000018 |
| --- | --- |
| ![XMB · Game list](docs/previews/xmb-games.png) | ![Orbit · Game list](docs/previews/orbit-games.png) |
| ![XMB · Settings](docs/previews/xmb-system.png) | ![Orbit · Settings](docs/previews/orbit-system.png) |

</details>

Export your current save to the TF card. Copy one firmware file to the card. On the firmware information page, press Down+B+Start, open the file, then press L+R+Up. Restart after the update completes.

### Game compatibility since R88-B

- Fire Emblem, The Last Promise v1.6 (Chinese, `952ff323`) supports the in-game menu on TF and NOR. The Radiant Dawn + Path of Radiance hack 5.9.8 final 3 (`f365e95f`) supports it on NOR only.
- Diablo v0.9.7.8 supports native saves on TF and NOR. The in-game menu is available on NOR only. The v0.9.4 build retains its existing save support without an in-game menu.
- Monomyth v1.0 (English) and v1.2 (Simplified Chinese) restore newly created save states across stack changes. Older states remain readable.

### NOR updates

Only some games need rewriting. To use the menu changes above, rewrite the affected Fire Emblem games. Rewrite Diablo v0.9.7.8 for the save fix. For games that need updated RTC patches, reinstall the affected game with RTC enabled and refresh any cached standard scan result. Switching interfaces or toggling NOR Compatibility Mode alone requires no rewrite.

### Test coverage

Pokémon Resolute 2.83 (English, `bec87edd5b2a`) passed startup, hotkey menu entry and return, native save and cold reload, save state write and restore, and RTC settings recovery on all three builds in mGBA with simulated TF, R88-B NOR and existing newer NOR images. The R88-B image works as installed. The clock did not advance during 1,080 observed frames. Hardware testing is pending. Other game results above come from earlier migration tests.

### Build

Use devkitARM, GNU Make, Python 3 and a host C++20 compiler. Run one command from the repository root. The chosen directory will contain `superfw.fw`.

```sh
make BOARD=chis VERSION_SLUG_WORD=24000016
make -C XMB BOARD=chis VERSION_SLUG_WORD=24000017
make -C Orbit BOARD=chis VERSION_SLUG_WORD=24000018
```

See [source history](UPSTREAM_BASE.md) and [R88-B compatibility notes](https://github.com/moribaka/superfw-fix/releases/tag/r88-b).

## 简体中文

感谢 [David Guillen Fandos](https://github.com/davidgfnet/superfw) 开发 SuperFW，感谢 [ChisBread](https://github.com/ChisBread/SuperChis) 开发 SuperChis。

我全程使用 AI 开发这个分支，新增和修改的代码风格很差。为了避免给 SuperFW 主线的维护带来负担，我会独立维护这个分支，不考虑将这些改动合入上游主线。

[下载固件](https://github.com/moribaka/superfw-fix/releases/tag/superchis-v0.24)

三个版本均基于 [SuperFW v0.24](https://github.com/davidgfnet/superfw/releases/tag/v0.24)，提供 Hack 增强 2 和 NOR兼容模式。兼容模式会放宽 NOR 连续读取时序。

| 界面 | 固件 | 构建号 |
| --- | --- | --- |
| 原版主线 | `SuperChis-Classic.fw` | 24000016 |
| XMB | `SuperChis-XMB.fw` | 24000017 |
| Orbit | `SuperChis-Orbit.fw` | 24000018 |

<details>
<summary>展开查看 XMB 和 Orbit 界面预览（mGBA 截图）</summary>

| XMB · 24000017 | Orbit · 24000018 |
| --- | --- |
| ![XMB · 游戏列表](docs/previews/xmb-games.png) | ![Orbit · 游戏列表](docs/previews/orbit-games.png) |
| ![XMB · 系统设置](docs/previews/xmb-system.png) | ![Orbit · 系统设置](docs/previews/orbit-system.png) |

</details>

将当前游戏进度转存至 TF，选择一个固件复制到卡上。在固件信息页按 Down+B+Start 启用升级，打开固件后按 L+R+Up 开始更新，完成后重启。

### 相对 R88-B 的游戏兼容变化

- 《火焰纹章 烈火之剑 最后的承诺》V1.6 汉化版（`952ff323`）支持 TF 和 NOR 快捷菜单。《火焰纹章 圣魔之光石 晓之女神＋苍炎的勇者》5.9.8 完结版 3（`f365e95f`）仅 NOR 支持快捷菜单。
- Diablo v0.9.7.8 支持 TF 和 NOR 原生存档，仅 NOR 支持快捷菜单。v0.9.4 沿用原有存档适配，无快捷菜单。
- Monomyth v1.0 英文版和 v1.2 简中正式版修复跨栈恢复新即时档的问题，旧即时档仍可读取。

### NOR 重刷范围

仅部分游戏需重刷。上述两款火纹要使用新增菜单、Diablo v0.9.7.8 要应用存档修复时，重刷对应游戏。需要新版 RTC 补丁的游戏，开启 RTC 后重新烧入，普通扫描已有缓存时重新生成对应记录。单独切换界面或开关 NOR兼容模式无需重刷。

### 验证范围

《宝可梦 绿宝石 Resolute》2.83 英文版（`bec87edd5b2a`）在三个版本的 mGBA 模拟 TF、R88-B 旧 NOR 和已有新版 NOR 镜像上，均通过启动进入游戏、热键菜单往返、普通存档写入和冷启动读取、即时档保存恢复、RTC 设置恢复。R88-B 旧镜像可沿用。观察 1080 帧期间时钟未前进，实卡待验收。其余游戏沿用迁移阶段的测试结果。

### 构建

使用 devkitARM、GNU Make、Python 3 和宿主机 C++20 编译器。在仓库根目录执行上方对应命令，依次为主线、XMB、Orbit。固件输出到各自目录的 `superfw.fw`。

参见[源码基底](UPSTREAM_BASE.md)和 [R88-B 兼容说明](https://github.com/moribaka/superfw-fix/releases/tag/r88-b)。
