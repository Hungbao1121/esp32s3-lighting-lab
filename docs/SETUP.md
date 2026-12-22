# 從乾淨目錄啟動三板系統

[回首頁](../README.md) · [兩頁接線圖](wiring.pdf) · [六項實驗](DEMOS.md)

## 1　設備與環境

| 項目 | 使用方式 |
|---|---|
| 板子 | 3 塊 ESP32-S3，A、B 的 BOOT 為按下接地的 GPIO0。三條 USB 資料線方便分別燒錄及旁聽 |
| 光源 | A 板 GPIO18 串 220 Ω 電阻、LED 正極，LED 負極接 A GND |
| 感測 | B 板 3V3 接光敏電阻，另一端與 GPIO4、10 kΩ 電阻相接，10 kΩ 另一端接 B GND。讓 LED 對準感測器 |
| LCD | B 板 ILI9341，320 × 240，SPI。CS 10、RST 8、DC 9、MOSI 11、SCK 12，MISO 不用。供電與背光按模組規格核對，詳見接線圖 |
| 原展示環境 | Windows、ESP-IDF v6.1.1、目標 `esp32s3`。VS Code 與 Espressif ESP-IDF 擴充套件可選。v6.1.1 指 ESP-IDF 框架版本 |
| 韌體設定 | 各專案的 `sdkconfig.defaults` 保留 UART 115200、主工作堆疊 7168。CMake 最低 3.22 |
| GUI 建議環境 | Python 3.10 以上，建議 3.12，含 Tkinter。整理版指定 pySerial 3.5。GUI 不需要編譯器 |

先斷電接線，再接 USB。A、B、C 各自供電，板間通訊走無線。電腦經 C 控制，無須手機熱點。COM 編號依實機調整。

## 2　準備電腦與網路設定

安裝 [ESP-IDF 開發環境](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/get-started/)，優先選用與展示相同的版本。將專案放在可寫入的短路徑。下列命令都從包含 `README.md` 的根目錄開始。

先在一般 Windows PowerShell 建立 GUI 專用環境，避免變更 ESP-IDF 的 Python 套件。`python -m tkinter` 打開測試視窗後將它關閉。

```powershell
python --version
python -m tkinter
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r gui\requirements.txt
.\.venv\Scripts\python.exe tools\configure.py
.\.venv\Scripts\python.exe -m serial.tools.list_ports -v
```

`configure.py` 一次為三板產生相同的 `main/lighting_config.h`，含隨機 SSID 與密碼。C 建立 WPA2 SoftAP，A、B 使用靜態位址加入。三份相同時再次執行會保留原設定，有缺漏或不一致時會停止。備份這三份檔案到私人位置。換電腦只想更新單板時，先還原同一套設定。**若產生新的設定，三板必須一起換用，否則連不上。**

## 3　燒錄三板

開啟 **ESP-IDF PowerShell**，切到專案根目錄，執行 `idf.py --version`。下方的埠號是展示範例。先用拔插方式確認板子，再改成你的埠號。第一次建立目標時才需要 `set-target`，它會重建該專案的建置設定。已設定好時直接從 `build` 開始。每次先確認上一步成功。

```powershell
Push-Location .\firmware\C_Gateway
idf.py set-target esp32s3
idf.py build
idf.py -p COM3 flash
Pop-Location
```

```powershell
Push-Location .\firmware\A_Lamp_Keys
idf.py set-target esp32s3
idf.py build
idf.py -p COM6 flash
Pop-Location
```

```powershell
Push-Location .\firmware\B_Sensor_Keys
idf.py set-target esp32s3
idf.py build
idf.py -p COM7 flash
Pop-Location
```

用 VS Code 時，分別開啟含各自根目錄 `CMakeLists.txt` 的板子資料夾。選 ESP32-S3、UART 和對應埠，依序 Build、Flash。使用這份整理版無須舊的 Prepare.cmd。

## 4　開啟控制台

在一般 PowerShell 回到專案根目錄。先關掉占用同一 COM 埠的監控程式，ESP-IDF Monitor 可按 `Ctrl+]` 結束。

```powershell
.\.venv\Scripts\python.exe .\gui\lighting_gui.py
```

1. 選 C 的埠並按「連線」。A、B 的埠按「旁聽」可另外觀察按鍵、量測與重傳紀錄。
2. 等三板都上線且按鈕可用。放開 BOOT，開燈、關燈各一次，檢查 LED、LCD 與 GUI 同筆命令是否一致。
3. 校正後再依[實驗表](DEMOS.md)測試。GUI 預設在 `gui/logs/` 留下紀錄，命令編號在 `gui/last_id.txt`。同時只使用一個控制程式。

## 5　校正與常見問題

- **燈亮卻判為暗**　先固定距離及環境光，分別量多筆開燈與關燈讀值。若兩群分離，取「最高關燈值」和「最低開燈值」的中點試驗。若有重疊，先調整方向、遮光、距離與接線。影片中關燈 1453 距門檻 1470 只有 17，換教室就可能影響結果。
- **改門檻**　在 [settings.h](../firmware/B_Sensor_Keys/main/settings.h) 修改 `LIGHT_THRESHOLD`，只重建並燒錄 B。`ADC >= 門檻` 判為亮。GUI 的 `--threshold 1470` 只改參考線。旁聽到 B 板的門檻時優先顯示板上值。`USE_ILI9341` 預設 1，無螢幕時可改成 0 後重建 B。
- **固定 4095**　檢查 GPIO4 是否接到分壓中點、10 kΩ 是否接地，先排除量測飽和。
- **PermissionError / Access denied**　關閉相同埠的 Monitor、GUI 或序列測試程式，再重新選埠。
- **C 已連線，A 或 B 離線**　先查板別與供電，再核對三份網路設定是否一致。旁聽埠可顯示本機狀態，無法替代板間的 UDP。
