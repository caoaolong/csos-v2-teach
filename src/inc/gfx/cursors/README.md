# 光标点阵资源

本目录的头文件由 [csos-png2c](../../../../csos-tools/csos-png2c) 从
`C:\Windows\Cursors` 下的系统光标转换而来，统一为：

- 尺寸：32×32
- 编码：`xrgb`（`0x00RRGGBB`，`0x00000000` 表示透明）
- 数组：`CURSOR_<NAME>[32 * 32]`（`uint32_t`）
- 附带宏：`CURSOR_<NAME>_WIDTH/HEIGHT/FORMAT/HOTSPOT_X/HOTSPOT_Y`

使用时按需包含对应头文件，例如：

```c
#include <gfx/cursors/hand.h>

/* CURSOR_HAND / CURSOR_HAND_WIDTH / CURSOR_HAND_HEIGHT /
 * CURSOR_HAND_HOTSPOT_X / CURSOR_HAND_HOTSPOT_Y */
```

> 注意：数组是 `static const`，头文件只应被“真正用到”的源文件包含，
> 避免每个编译单元都复制一份点阵。

## 资源表

| 头文件 | 数组 | 用途 | 源文件 | 热点 |
| ------ | ---- | ---- | ------ | ---- |
| `arrow.h` | `CURSOR_ARROW` | 默认箭头 | `aero_arrow.cur#4` | (0,0) |
| `ibeam.h` | `CURSOR_IBEAM` | 文本输入 | `beam_r.cur#4` | (15,16) |
| `hand.h` | `CURSOR_HAND` | 链接/手型 | `aero_link.cur#4` | (6,0) |
| `wait.h` | `CURSOR_WAIT` | 忙/沙漏 | `busy_r.cur#4` | (16,16) |
| `cross.h` | `CURSOR_CROSS` | 十字 | `cross_r.cur#4` | (15,16) |
| `move.h` | `CURSOR_MOVE` | 移动 | `aero_move.cur#4` | (11,11) |
| `ns.h` | `CURSOR_NS` | 上下缩放 | `aero_ns.cur#4` | (4,11) |
| `ew.h` | `CURSOR_EW` | 左右缩放 | `aero_ew.cur#4` | (11,4) |
| `nesw.h` | `CURSOR_NESW` | 左下-右上缩放 | `aero_nesw.cur#4` | (8,8) |
| `nwse.h` | `CURSOR_NWSE` | 左上-右下缩放 | `aero_nwse.cur#4` | (8,8) |
| `no.h` | `CURSOR_NO` | 禁止 | `aero_unavail.cur#4` | (8,8) |
| `help.h` | `CURSOR_HELP` | 帮助 | `aero_helpsel.cur#4` | (0,0) |
| `up.h` | `CURSOR_UP` | 候选/向上 | `aero_up.cur#4` | (4,0) |
| `pen.h` | `CURSOR_PEN` | 画笔 | `aero_pen.cur#4` | (0,0) |

## 形状选用（compositor `cursor.c`）

`cursor_pick()` 按指针位置选形，`cursor_update()` 在每轮输入末尾检查、
变化时原地重画（先按旧形状恢复，再按新形状绘制，不碰其它像素）：

| 形状 | 上下文 |
| ---- | ------ |
| `ARROW` | 默认：桌面、标题栏空白 |
| `IBEAM` | 窗口客户区（文本） |
| `HAND` | 可点击按钮：标题栏三钮、任务栏启动钮/窗口标签 |
| `MOVE` | 拖拽窗口中（`g_dragwin >= 0`） |

绘制原点 = 指针坐标 − 热点坐标，有符号裁剪，允许形状伸出屏外。
其它 10 个点阵（`wait`/`cross`/`ns`/`ew`/…）已转好待用：
在 `cursor.h` 追加枚举、在 `cursor.c` 形状表登记一行即可。

## 重新生成

```powershell
cd D:\project\csos-tools\csos-png2c
node dist/cli.js C:\Windows\Cursors\aero_arrow.cur `
  -o D:\project\csos-v2-teach\src\inc\gfx\cursors\arrow.h `
  -n CURSOR_ARROW --index 4 -f xrgb
```

`--index 4` 取 `.cur` 内 32×32 的那一档；其它文件同理。
