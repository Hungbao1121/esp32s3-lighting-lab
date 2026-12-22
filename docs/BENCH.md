# 三塊板子的編譯、燒錄與除錯紀錄

[回首頁](../README.md) · [接線圖](wiring.pdf) · [重做實驗的步驟](SETUP.md)

## 我怎麼確認燒錄成功

有一次我在 VS Code 看到 `Project build complete`，接著按 Flash 又失敗。往下看才發現，程式已經編譯完成，卡在 Windows 拒絕開啟 COM7。後來同一個問題也出現在 GUI 連 COM3 的時候。

我把兩件事分開檢查。Build 先看有沒有產生對應板子的映像檔。Flash 再看序列埠是否開得起來、資料是否寫進板子、寫完後有沒有通過校驗。要讓 GUI 接手同一個埠時，我會先用 `Ctrl+]` 離開 Monitor。

下面摘錄自開發期間保存的 ESP-IDF 終端輸出。我只保留和編譯、寫入、校驗有關的行，省略電腦路徑、硬體識別碼和進度訊息。A、B 當時還沒加 BOOT 測試功能，所以檔名是 `A_Lamp` 和 `B_Sensor`。COM 編號也和後來錄影時不同。

### A_Lamp

```text
Successfully created ESP32-S3 image.
A_Lamp.bin binary size 0xc3a60 bytes. Smallest app partition is 0x100000 bytes. 0x3c5a0 bytes (24%) free.

Connected to ESP32-S3 on COM3:
Wrote 801376 bytes (520602 compressed) at 0x00010000 in 12.5 seconds (511.8 kbit/s).
Hash of data verified.
Hard resetting via RTS pin...
```

### B_Sensor

```text
Successfully created ESP32-S3 image.
B_Sensor.bin binary size 0xce1b0 bytes. Smallest app partition is 0x100000 bytes. 0x31e50 bytes (19%) free.

Connected to ESP32-S3 on COM6:
Wrote 844208 bytes (543433 compressed) at 0x00010000 in 12.9 seconds (523.5 kbit/s).
Hash of data verified.
Hard resetting via RTS pin...
```

### C_Gateway

```text
Successfully created ESP32-S3 image.
C_Gateway.bin binary size 0xc82c0 bytes. Smallest app partition is 0x100000 bytes. 0x37d40 bytes (22%) free.

Connected to ESP32-S3 on com7:
Wrote 819904 bytes (531391 compressed) at 0x00010000 in 12.3 seconds (532.5 kbit/s).
Hash of data verified.
Hard resetting via RTS pin...
```

## GUI 上的兩種失敗

![錄影中的命令紀錄，包含 317 和 319](history.png)

看同一個畫面裡的兩筆紀錄，檢查方向就不同。

- **#317**　我送出 OFF，C 收到 ON 和 ADC 1557。回覆有送達，所以我會先看 LED 是否真的熄滅、環境光有沒有照到感測器，以及門檻是否適合。
- **#319**　我送出 ON，C 看到的是 UNKNOWN 和 NA。這一筆沒有讀值能拿來跟門檻比，所以我去查 B 的 `RESULT`。當時的 [A 板輸出](a-319.png)和 [B 板輸出](b-319.png)都保留了相同的命令 ID。

錄影時 GUI 使用 C 的 COM3，另外用 VS Code 分別監看 A 的 COM6 和 B 的 COM7。因此 GUI 的 A、B 旁聽功能沒有開啟。板子是否上線由 C 回報，B 端本地的 ADC 則從 Monitor 與 LCD 核對。

## 校正光敏電阻

初次測試時，開燈的 ADC 約 1707、1717，關燈約 1213、1232。原本的門檻設成 1753，開燈的兩筆也被判成暗。我把 B 板 [settings.h](../firmware/B_Sensor_Keys/main/settings.h) 的 `LIGHT_THRESHOLD` 改成 1470，重新編譯、燒錄 B 板。再試一次時，開燈 1690、關燈 1218，兩筆判斷都正確。

當時 GUI 的參考線還停在 1753。修改 GUI 的參考線只會影響畫面，實際判斷亮暗的地方在 B 板的 [sense.c](../firmware/B_Sensor_Keys/main/sense.c)。現在的整理版把 GUI 預設參考線也設為 1470。

## 版本

這份程式以 A、B 的 BOOT 版與 C 閘道器為基礎，另外移除本機固定路徑，改用 [configure.py](../tools/configure.py) 產生三板共用的無線設定。上述實機紀錄來自開發與展示過程。整理後的程式已通過電腦端邏輯測試，尚未用新設定重新燒錄三板。
