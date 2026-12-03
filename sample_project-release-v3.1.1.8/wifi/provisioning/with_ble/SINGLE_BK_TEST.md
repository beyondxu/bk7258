# BK7258 单芯片喷墨试验

在原 `bluetooth/dm_gatt_server` 工程目录选择实际装板方案，每次切换只改 `PRINTER_SINGLE_BK`。

| 构建命令 | BK 烧录文件 | 启动标记 |
| --- | --- | --- |
| `make bk7258 PRINTER_SINGLE_BK=1` | `build/bk7258/dm_gatt_server/package/bk7258-single-bk-all-app.bin` | `[BK_SINGLE]` |
| `make bk7258 PRINTER_SINGLE_BK=0` | `build/bk7258/dm_gatt_server/package/bk7258-hc32-all-app.bin` | `[BK_HC32]` |

两个带型号的 BIN 都在同一个 `build/bk7258/dm_gatt_server/package`。
构建结束时的 `printer firmware` 会显示对应 BIN 的完整路径。

单芯片工程上电广播旧版 `XZ-xxxxxx` 配网服务 `0xFF00`，并等待串口喷墨命令。喷墨波形、地址扫描和零数据停止在
`ap/tph_single_bk.c`，沿用原来的电源和字车驱动。

1. 执行 `single_bk scope`。喷头电源保持关闭，GPIO38/S1 和 GPIO7/D1 输出 8 次波形。
   可用 S1 下降沿触发示波器。先在 BK 侧确认 D 上升、S 下降、D 下降、S 上升的先后。
2. 将喷头停在吸墨材料上方，执行 `single_bk spit`。这会给喷头上电，定点试喷 8 次，
   然后关闭喷头电源。用探头确认喷头端的 S↓→D↓ 和 D↓→S↑ 两段宽度。
3. 确认波形和出墨后，在老单芯片板原先试打印的起点执行 `single_bk print`。
   该命令打印原测试图的一趟品红／黄色块，沿用原工程的走纸和回程。

时序按供应商手绘图实现。每个点选中的 S 在两段期间持续为低，
S↓→D↓ 的目标为 2 µs，随后 D 为低继续采样，D↓→S↑ 的目标为 2 µs。
这两个值基于 480 MHz 的 DWT 周期计数，实际边沿宽度以示波器为准。
