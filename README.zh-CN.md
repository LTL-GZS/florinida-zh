# Florinida FR 简体中文汉化（0.1.1）

[Florinida FR](https://github.com/ItsMK1/florinida-fr) 是 LARP 的单人警察巡逻模组（C++ 插件 + 自研 ImGui/D3D12 HUD）。本仓库是它的简体中文版：**只替换界面文字这一层，不动任何玩法逻辑**，并用脚本自动重放，方便跟随上游更新。

- 词库 `i18n/zh-CN.json` 覆盖 **1251 处界面文案 / 1069 条译文**，覆盖率自检 0 条遗漏。
- 运行逻辑、调用链、存档格式、ini 键名与上游完全一致；关掉开关即等同原版。
- 上游代码为 GPL-3.0-only，本汉化同样按 GPL-3.0-only 分发。

## 安装

把汉化版的两个成品放进 LARP 的 mods 目录即可，路径与官方安装器一致：

```
<LARP 目录>\mods\Florinida FR.dll
<LARP 目录>\mods\FlorinidaHud.renderer
```

或者直接用仓库里自带的 `build.ps1` 重新编译一份（见下文），再把 `out\` 里这两个文件复制过去。注意本机需先装与上游相同的 mod 依赖（ViceHook 运行时）。

## 中文层怎么工作

```
模组源码里的 L"..."  →  ZW(L"...")  →  zh::tr() 查表  →  命中返回中文，未命中返回英文原文
```

- 新增 `i18n/zh.hpp`、`i18n/zh.cpp`、`i18n/zh-table.inc`（生成物）与词库 `i18n/zh-CN.json`。
- 插件里所有 `std::wstring` 文案在 `renderer/bridge.cpp` 已按 UTF-8 送进 ImGui，链路本身无损，唯一缺口是字体：`renderer/src/core/overlay_d3d12.cpp` 的 `LoadFonts` 现在优先加载微软雅黑（`msyh.ttc / msyhbd.ttc`），字形范围取 `GetGlyphRangesChineseSimplifiedCommon`（约 2500 常用汉字，纹理约 4 MB；全字库需 67 MB，已放弃），加载失败才回落原版 Segoe UI/Bahnschrift。
- 未翻译的字符串一律原样显示英文，不会出现空白或方框（除非系统缺少微软雅黑）。

## 开关

想对比原版或排查问题时，用环境变量关掉中文层：

```powershell
$env:FLORINIDA_ZH = "0"   # 也接受 off / no
```

不给该变量即为中文。

## 刻意不翻的部分

- `patrol/vehicle-names.inc` 的 333 条虚构车厂/车型名、`mdt.hpp` 的人名表 —— 属于专有名词，保持英文便于对照。
- ini 键名与站点键（`MotorPool`、`SiteNames`、`controlNames`、`FleetWheels`、`TKFR-station.ini` 等）—— 这些要跟配置文件逐字比对，翻译会直接破坏读取。
- dll 名、日志路径、`%02u:%02u`、`X, Y, Z`、`mph` 等纯格式片段。

## 目录

| 路径 | 说明 |
| --- | --- |
| `i18n/zh.hpp` `zh.cpp` | 语言层：`ZW` 宏、查表、环境变量开关 |
| `i18n/zh-CN.json` | 词库，1069 条 `英文: 中文` |
| `i18n/zh-table.inc` | 由词库生成的 C++ 表，**不要手改** |
| `i18n/zh-source.txt` `zh-todo.json` `zh-skip.txt` | 抽取索引、待译清单、跳过清单 |
| `i18n/parts/` | 分批翻译的中间件（`*-en.txt` 原文 / `*-zh.txt` 译文） |
| `scripts/zh-extract.py` | 扫描源码宽字面量 |
| `scripts/zh-gen.py` | 词库 → `zh-table.inc`（`--check` 只校验） |
| `scripts/zh-apply.py` | 给源码补 `ZW(...)`（`--apply` 才写盘） |
| `scripts/zh-scan.py` | 覆盖率自检：被包裹 ≠ 已翻译时报警 |
| `scripts/zh-batch.py` | 按文件导出/回收分批译文 |

## 自己构建

```powershell
# 需要 VS 2022 生成工具（MSVC x64 + Windows SDK）
.\build.ps1
```

产物在 `out\`：`Florinida FR.dll`、`FlorinidaHud.renderer`、`hud-test.exe`，以及打包脚本 `New-FlorinidaFRPackage.ps1` 生成的 `out\Florinida FR.zip`。CI（`.github/workflows/build.yml`）在每次 push 和打 tag 时做同一件事，tag 构建会把 zip 挂到 Release。

## 跟随上游更新

上游改了文案或加了功能后：

```powershell
.\一键汉化更新.bat
```

它会依次：拉取上游 → 重新抽取字符串 → 重放 `ZW(...)` 包装 → 校验词库同步 → 覆盖率自检 → 中文 README 不动 → 完整编译。新出现的英文条目会在自检里列出来，补进 `i18n/zh-CN.json` 后重跑一次即可。

## 许可

上游代码与本文汉化均为 **GPL-3.0-only**，详见 `LICENSE` 与 `CREDITS.md`。汉化不改变上游的署名与授权要求。