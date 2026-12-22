# ESP32-S3 三板通訊測試

我在電腦上按下開燈，桌上的 LED 亮了，GUI 卻顯示逾時。這時候該查控制板、感測器，還是回傳的那一段？

這是我們嵌入式設計課的團隊專題。我們用三塊 ESP32-S3 做了一套照明系統，刻意讓其中一塊板子少回一個封包，測試能不能從紀錄找出通訊停在哪一步。

![實驗桌上的三塊 ESP32-S3、LCD、LED 和電腦控制台](docs/bench.jpg)

我實際接了 LED、光敏電阻和 LCD，在 VS Code 用 ESP-IDF v6.1.1 分別編譯、燒錄三塊板子的韌體。測試時，我用 Python GUI 開關燈，再從 ESP-IDF Monitor 找出同一筆命令，比對每塊板子做了什麼。

[編譯與燒錄紀錄](docs/BENCH.md) · [硬體接線圖](docs/wiring.pdf) · [Python GUI](gui/lighting_gui.py) · [六段實測影片與操作方法](docs/DEMOS.md)

## 第 319 筆開燈指令

電腦透過 USB UART 把命令交給 C 板。C 板架設 Wi-Fi，透過 UDP 請 A 板開燈，再請 B 板量光。這次我按住 B 板的 BOOT，讓它量完光後跳過回傳。

![GUI 的第 319 筆命令顯示 B 回覆逾時](docs/gui-319.png)

我先看 A 板。`GPIO18=ON` 表示程式已經把輸出設為開，下一行 `TX DONE` 是 A 送出的執行確認。

![A 板送出第 319 筆 DONE](docs/a-319.png)

接著看 B 板。同一筆 `319` 的 ADC 是 **1669**，高於當時的門檻 **1470**，所以 B 確實量到了光。關鍵在 `DROP RESULT` 這一行，B 的程式把這筆回覆擋下來了。

![B 板的第 319 筆紀錄顯示 DROP RESULT 和本地量測值 1669](docs/b-319.png)

C 等了 2.198 秒，最後顯示 `RESULT_TIMEOUT`。**只看 GUI，能知道 C 少收到哪個回覆。再看 B 板的紀錄，才知道這次是 B 沒有送出。**

## 重傳時，會不會操作兩次？

第 334 筆我改成按住 A 板的 BOOT 再關燈，讓 A 只略過第一次 `DONE`。C 重送同一筆命令。光看 LED 看不出關燈動作做了幾次，所以我比對了 GPIO 的累計寫入次數。

```text
[A] APPLY last_id=334 GPIO18=OFF writes=139 rx_ms=7308367
[A] RESEND last_id=334 GPIO18=OFF writes=139 rx_ms=7309377
```

兩次都是 `139`。A 收到重複命令後只補送確認，沒有再寫一次 GPIO。[查看當時的 Monitor 畫面](docs/a-334.png) · [查看 A 板的判斷程式](firmware/A_Lamp_Keys/main/lamp.c)

## 六個實驗

影片放在 [Releases 的 v1.0.0](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/tag/v1.0.0)。下表的連結提供 MP4 下載。

| 影片 | 我做的操作 | 觀察結果 |
|---|---|---|
| [Demo 01](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-01.mp4) | 正常開燈再關燈 | ADC 從 1685 降到 1453，兩次都符合預期 |
| [Demo 02](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-02.mp4) | 遮住感測器再開燈 | B 回報暗，C 收到結果，判定 `MISMATCH` |
| [Demo 03](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-03.mp4) | 按住 B 的 BOOT，再關燈 | 少了 `READY`，C 沒送關燈指令，燈保持亮著 |
| [Demo 04](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-04.mp4) | 按住 A 的 BOOT，再開燈 | 少了 `DONE`，燈亮了，C 仍等不到執行確認 |
| [Demo 05](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-05.mp4) | 按住 B 的 BOOT，再開燈 | 少了 `RESULT`，B 有量測值，C 沒收到 |
| [Demo 06](https://github.com/Hungbao1121/esp32s3-lighting-lab/releases/download/v1.0.0/demo-06.mp4) | 按住 A 的 BOOT，再關燈 | 第一次 `DONE` 沒送，C 重傳後成功，GPIO 只寫一次 |

[安裝與燒錄](docs/SETUP.md) · [通訊協定](docs/PROTOCOL.md) · [A 光源](firmware/A_Lamp_Keys) · [B 感測器](firmware/B_Sensor_Keys) · [C 閘道器](firmware/C_Gateway)
