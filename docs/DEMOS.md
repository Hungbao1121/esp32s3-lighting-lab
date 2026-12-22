# 六項通訊實驗

[首頁](../README.md) · [接線與安裝](SETUP.md) · [封包流程](PROTOCOL.md)

先啟動 C 控制與 A、B 旁聽，讓 LED 對準光敏電阻。每次先確認三板上線、按鍵已放開、GUI 可送命令。第 3 到 6 項在板子正常運行時按住指定 BOOT 約半秒，再從 GUI 送出一筆命令，等最終結果出現才放開。開機或 RESET 時請放開 BOOT。下一筆先確認按鍵已恢復。

| 影片 | 如何操作 | 影片內的證據 | 驗證哪個問題 |
|---|---|---|---|
| [Demo 01](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-01.mp4) | 不遮光、不按 BOOT。先 ON 再 OFF | #298 開燈 1685、455 ms。#299 關燈 1453、420 ms。兩次均為 `OK` | 送出命令後，實際亮度是否符合預期？ |
| [Demo 02](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-02.mp4) | 先關燈，遮住 B 的光敏電阻，再 ON，維持遮光送 OFF | #321 目標 ON，B 回 OFF、1341，`MISMATCH`。關燈讀值 1338，`OK` | 封包有送達，實測卻和目標不同，能否分辨？ |
| [Demo 03](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-03.mp4) | 移開遮擋，先正常開燈。按 B 的 BOOT，再 OFF | #310 等待 2071 ms，`READY_TIMEOUT`。`SET` 未送出，LED 保持亮 | 感測端尚未就緒時，控制端會不會提前操作？ |
| [Demo 04](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-04.mp4) | 先正常關燈。按 A 的 BOOT，再 ON | #329 燈亮，A 略過兩次 `DONE`，C 經 2435 ms 顯示 `DONE_TIMEOUT` | 裝置可能已經執行，控制端卻沒收到執行確認 |
| [Demo 05](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-05.mp4) | 先正常關燈。按 B 的 BOOT，再 ON | #319 燈亮，B 本地 1669。C 經 2198 ms 顯示 `RESULT_TIMEOUT`，ADC 為 NA | 有執行確認，但量測結果遺失時，控制端能否保留「未知」？ |
| [Demo 06](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-06.mp4) | 先正常開燈。按 A 的 BOOT，再 OFF | #334 首次 `APPLY DROP`，重送 `RESEND ALLOW`，累計 GPIO 寫入數兩次都為 139。C 經 1481 ms 收到 OFF、1260，`OK` | 命令重送，能否只補回確認而避免第二次寫入？ |

命令 ID 來自各段獨立錄影，請對照同一筆 ID 的 A、B、C 記錄。表中耗時為 GUI 單筆觀察，包含其他階段。重做時應看狀態、命令與寫入次數，無須重現相同 ID、ADC 或毫秒數。

**結束檢查**　移除遮光物並放開兩顆 BOOT。正常 ON、OFF 各一次，確認兩次均為 `OK`，並將實驗結束狀態留在關燈。

## 第 319 筆實拍

![LED 亮起，B 板本地顯示亮，C 板未收到 RESULT](demo-05.jpg)

[實機除錯紀錄](BENCH.md) · [B 板如何略過 RESULT](../firmware/B_Sensor_Keys/main/demo_policy.h)
