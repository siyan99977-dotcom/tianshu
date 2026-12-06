# 神羽·天枢 / Shenyu Tianshu

> 全时域状态监管与运行态调优的 Root 模块 · 神羽系列子项目

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-APatch%20%7C%20KernelSU%20%7C%20Magisk-2ea44f.svg)]()
[![Android](https://img.shields.io/badge/Android-12%2B-3ddc84.svg)]()

天枢是北斗第一星。这个模块做两件事：**看清机器的状态**，以及**让物理按键做你让它做的事**。

---

## 功能

### 状态监管

| 领域 | 采集内容 |
|---|---|
| CPU | 逐核实时频率 / 上限 / 占用率、调频器、loadavg |
| 温度 | CPU 集群、GPU、DDR、机身、电池、峰值（按 thermal_zone 前缀归类） |
| 内存 | 物理占用、ZRAM 压缩率、可用、缓存、进程数 |
| 电池 | 电量、状态、电压、电流、实时功率、健康度、循环次数 |
| 网络 | wlan / rmnet 上下行速率、累计流量 |
| 存储 | /data 用量与占比 |
| 进程 | 差分算法计算的 CPU 占用 Top N（内核心线程已过滤） |
| 告警 | 超阈值事件留痕，120 秒去重 |

采样间隔可配，默认 5 秒。

### 物理按键映射

直接读 `/dev/input/event*` 的原始事件流，识别五种手势：

| 手势 | 说明 |
|---|---|
| `tap` | 单击 |
| `double` | 双击 |
| `triple` | 三击 |
| `hold` | 长按（>600ms） |
| `combo` | 双键组合（260ms 内同时按下） |

命中后执行任意命令，或在界面里从**内置应用列表**直接选择目标 App。

示例配置（`/data/adb/tianshu/keys.conf`）：

```ini
# 双击音量上 → 打开微信
double:VOLUMEUP = am start -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -p com.tencent.mm

# 长按音量下 → 截图
hold:VOLUMEDOWN = screencap -p /sdcard/DCIM/Screenshots/$(date +%s).png

# 音量上 + 音量下 → 回桌面
combo:VOLUMEUP+VOLUMEDOWN = input keyevent 3
```

**只监听，不拦截** —— 按键照常工作，映射是顺带触发的。

### 模块管理

- APatch / Magisk 模块的启用、停用、卸载、扫描
- LSPosed 模块的启用与**作用域图形化配置**（内置 500+ 应用列表，勾选即生效）
- 作用域写入前自动备份 `modules_config.db`

### 面板

- 深色 / 浅色跟随系统，卡片为液态玻璃材质
- 横屏三列 / 竖屏单列自适应，也可在设置里锁定横屏
- 无外部依赖，纯静态页面

---

## 安装

需要 **APatch** / **KernelSU** / **Magisk** 之一，以及 Android 12+。

1. 下载 [Releases](https://github.com/siyan99977-dotcom/tianshu/releases) 里的 zip
2. 在模块管理器中刷入
3. 重启

模块页面（WebUI）在管理器里点开即可。

---

## 架构

```
tianshu-core      sh       采样守护，写 state.json / history.csv / events.log
tianshu-ctrl      C        本地控制服务，127.0.0.1:47190，面板操作通道
tianshu-key       C        物理按键守护，poll 多路 evdev
tianshu-db        C        静态编译的 SQLite CLI（JSON 输出），读写 LSPosed 配置
tianshu-mods      sh       模块管理（APatch CLI + LSPosed db）
tianshu-keys      sh       按键配置管理
tianshu           sh       命令行面板
webroot/          html     面板（原生 JS，无框架）
```

### 为什么有本地控制服务

面板需要执行操作（启停模块、写 LSPosed 配置），但不同管理器对 `ksu.exec` 的支持不一致。`tianshu-ctrl` 提供一个统一的 HTTP 通道：

- **只绑回环地址**，外网不可达
- **动作白名单**：只有 `mods` / `keys` / `panel` 三类
- **参数校验**：`mods` 走严格字符集，`keys` 走宽松校验（需要写 shell 命令）
- **全程 `execv` 直调**，不经过 shell 拼接，无注入面

面板优先走这条通道，不可用时自动回退到 `ksu.exec`。

### 为什么自带 SQLite

LSPosed 的作用域存在 `/data/adb/lspd/config/modules_config.db`，而 Android 系统通常不带 `sqlite3`。模块内置一个静态编译的 SQLite CLI（`tianshu-db`），输出 JSON，供 shell 层直接调用。

---

## 构建

需要 `gcc`（交叉编译到 aarch64，静态链接）与 `libsqlite3-dev`。

```bash
make            # 产出 bin/tianshu-db bin/tianshu-ctrl bin/tianshu-key
make package    # 打包成可刷入的 zip
```

三个二进制均为静态链接，不依赖目标系统的 libc。

---

## 数据位置

```
/data/adb/tianshu/state.json     最新快照
/data/adb/tianshu/history.csv    长趋势
/data/adb/tianshu/events.log     告警事件
/data/adb/tianshu/keys.conf      按键映射
/data/adb/tianshu/config.conf    采样与阈值配置
```

卸载时全部清理。

---

## 兼容性

- 已在 NX769J（骁龙 8 Gen3 / Android 14 / APatch）实测
- 温度 zone 命名各家不同，按 `cpuss-* / gpuss-* / ddr / skin-*` 归类；某项显示 0 表示该机型没有这个 zone
- 按键监听从 `/proc/bus/input/devices` 自动发现，跳过触摸屏（`INPUT_PROP_DIRECT`）
- LSPosed 配置改动需重启生效（守护进程有缓存）

---

## 许可

[MIT](LICENSE) © 2026 siyan

内嵌字体为 [霞鹜文楷 Screen](https://github.com/lxgw/LxgwWenKai)（SIL Open Font License 1.1），已按界面字符子集化。
