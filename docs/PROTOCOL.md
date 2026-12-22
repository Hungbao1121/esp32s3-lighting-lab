# 通訊設計與程式入口

[首頁](../README.md) · [重現步驟](SETUP.md) · [量測紀錄](DEMOS.md)

## 一筆命令的傳遞

電腦以 UART 115200、8N1 傳送 `REQ`。C 是 WPA2 SoftAP，使用頻道 6、網段 `192.168.4.0/24`，關閉 DHCP，最多兩個用戶端。C、A、B 的 UDP 端點分別為 `192.168.4.1:5000`、`192.168.4.2:5001`、`192.168.4.3:5002`。

| 階段 | C 要等到什麼 | 沒等到的後果 |
|---|---|---|
| 準備 | C 傳 `PREP` 給 B，等 `READY` | `READY_TIMEOUT`，不下達 `SET` |
| 心跳 | C 確認 A 最近的心跳夠新，必要時再等 | `FRESH_TIMEOUT`，停止本筆命令 |
| 執行 | C 傳 `SET` 給 A，等 `DONE` | `DONE_TIMEOUT`，無法確認 A 是否執行 |
| 驗證 | C 傳 `VERIFY` 給 B，等 `RESULT` | `RESULT_TIMEOUT`，C 沒拿到實測值 |

C 以 `STATE` 回報進度與結果。等候 READY、DONE、RESULT 的階段各在約 1 秒時重送一次原請求，約 2 秒時逾時。心跳等待另有 1.5 秒上限。實際進度也受節點上線、命令時效與佇列狀態影響。

## 怎麼模擬丟包

A、B 將 BOOT 接腳 GPIO0 作為上拉輸入，讀到持續低電位至少 100 ms 才視為按住。C 的 BOOT 未參與這些測試。A、B 在處理同一筆命令時記住所選模式，重傳仍沿用。程式在應用層略過指定回覆的送出，Wi-Fi 和心跳仍可正常工作。這些測試能驗證回覆缺失時的處理流程，不能用來估算真實無線丟包率。

- **B 板**在首次準備時選模式。OFF 時略過該筆 READY。ON 時照常 READY、照常量光，但略過有效 RESULT。感測失敗仍可回報 `SENSOR_ERROR`。
- **A 板**在處理有效 SET 時選模式。ON 時略過該筆所有 DONE。OFF 時只略過第一次 DONE。C 重傳相同 SET，A 辨識連線代號、命令 ID 和目標相符後只補回 DONE。這項去重保證限於程式保存的有效命令狀態。

## 想讀程式可以從這裡開始

| 要了解的行為 | 檔案 |
|---|---|
| C 如何決定是否能下命令、何時重試 | [gateway.c](../firmware/C_Gateway/main/gateway.c) 的 `gw_step` |
| A 如何分辨首次執行與重複請求 | [lamp.c](../firmware/A_Lamp_Keys/main/lamp.c) 的 `lamp_set` |
| B 如何取樣、比較門檻並回傳 | [main.c](../firmware/B_Sensor_Keys/main/main.c)、[sense.c](../firmware/B_Sensor_Keys/main/sense.c) |
| BOOT 如何控制回覆 | [key.h](../firmware/A_Lamp_Keys/main/key.h)、[A 的 omit_done](../firmware/A_Lamp_Keys/main/demo_policy.h)、[B 的 omit_b](../firmware/B_Sensor_Keys/main/demo_policy.h) |
| GUI 如何對應命令與回覆 | [protocol.py](../gui/protocol.py)、[observe.py](../gui/observe.py)、[lighting_gui.py](../gui/lighting_gui.py) |

## 不接板子的測試

從根目錄執行 `python tools/test_host.py`。它會先跑 GUI 協定與旁聽測試，再用原生 GCC 編譯三份單板測試與[模擬通訊測試](../tests/test.c)。測試替代 GPIO 與 ADC 並模擬時間經過，不需要 Wi-Fi 密碼。最後應印出 `All host logic tests passed.`。若只有 Python，可單跑 `python -m unittest discover -s gui -p "test_*.py"`。
