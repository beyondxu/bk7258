# BK7258 单芯片打印

两种板型共用 `bluetooth/dm_gatt_server` 的蓝牙广播、DN20 打印协议和整页任务。
从该工程目录构建，每次切换只改 `PRINTER_SINGLE_BK`。

| 构建命令 | 烧录文件 | 启动标记 |
| --- | --- | --- |
| `make bk7258 PRINTER_SINGLE_BK=1` | `bk7258-single-bk-all-app.bin` | `[BK_SINGLE]` |
| `make bk7258 PRINTER_SINGLE_BK=0` | `bk7258-hc32-all-app.bin` | `[BK_HC32]` |

两个带型号的 BIN 都在 `build/bk7258/dm_gatt_server/package/`。构建结束看
`printer firmware` 所示路径。

单芯片版使用 `bluetooth/dm_gatt_server/ap/app_bluetooth/gatt/printer/tph_single_bk.c`
接收渲染后的 100 字节列数据并直接输出 A、D、S、CE。两个 2 µs 间隔是代码目标，
在喷头端用 S1 下降沿触发，测 S↓→D↓ 和 D↓→S↑。喷墨列按字车步数定位，
打印较慢。GPIO0 保留给 ADC_OC1，GPIO1 保留给 TSR。单芯片板使用 GPIO16
作为走纸 MS3，并跳过双芯片板的 GPIO14 电源锁存和 GPIO9 蜂鸣器设置。

上电看 `[BK_SINGLE] init motor=0 head=0` 以及 DN20 广播日志。
用现有 App 发送小覆盖率的三色测试图，核对 `[BK_SINGLE_SCAN] columns=1180/1180`
和最终 `[PAGE_RESULT]`。首次上机核对供电、光耦和打印原点。

`wifi/provisioning/with_ble` 仍可单独构建旧版串口试喷和配网工程。
