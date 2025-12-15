# Wifi Sniffer based on Waveshare ESP32-S3-Touch-LCD-4.3
A portable, real-time WiFi Probe Request sniffer featuring a "Cyberpunk" themed UI, accurate NTP timestamps, and microSD card CSV logging.

Built specifically for the **Waveshare ESP32-S3-Touch-LCD-4.3**, leveraging its high-resolution RGB interface and IO Expander architecture.

![How it looks!](display.jpg)

## 🛠 Hardware Requirements

* **Board:** [Waveshare ESP32-S3-Touch-LCD-4.3](https://www.waveshare.com/wiki/ESP32-S3-Touch-LCD-4.3) (480x800 resolution).
* **Storage:** MicroSD Card (Formatted FAT32).
* **Power:** USB-C (Supports portable power banks).

## Software Dependencies
| Library  	|   Version	| 
|---	|---	|
|   [ESP3](https://github.com/espressif/arduino-esp32)	|  3.3.4 	|  
| [LVGL](https://github.com/lvgl/lvgl) 	|  8.4.0 	| 
|   [ESP32_Display_Panel](https://github.com/esp-arduino-libs/ESP32_Display_Panel)	|  1.0.0 	|  
|   [ESP32_IO_Expander](https://github.com/esp-arduino-libs/ESP32_IO_Expander/)	|  1.0.1 	|  

## 📸 Features

* **Promiscuous Mode Sniffing:** Captures 802.11 Probe Requests from nearby devices (Smartphones, IoT) without connecting to them.
* **Live Dashboard:** Displays MAC Address, RSSI (Signal Strength), Channel, and "Time Since Last Seen" in a smooth LVGL table.
* **SD Card Logger:** Automatically mounts the microSD card and saves all data to `scan_log.csv` for later analysis.
* **Smart Time Sync:** Connects to WiFi at boot to fetch the atomic time (NTP) for accurate UK (GMT/BST) timestamps, then switches to "Stealth Mode" (Sniffer) automatically.
* **Portrait UI:** Optimized for handheld usage with a compact, high-contrast Dark Theme.
* **Stability:** Uses a thread-safe architecture (Mutex + Queues) to prevent crashes during high-traffic scans.


## 🚀 Installation & Setup

1.  **Clone the Repository:**
    Clone the entire repository and put all the files in a folder with name `wifisniffer` if it doesn't already exist. 
	
2.  **Configure WiFi:**
    Open `WiFi_Sniffer_Portrait_UK.ino` and edit the top section:
    ```cpp
    const char* ssid     = "YOUR_HOME_WIFI";      // For Time Sync only
    const char* password = "YOUR_WIFI_PASSWORD";
    ```
3.  **Prepare the Files:**
    Ensure these files are in your sketch folder:
    * `WiFi_Sniffer_Portrait_UK.ino` (The main code)
    * `lvgl_v8_port.h` & `.cpp` (Display drivers)
    * `waveshare_sd_card.h` & `.cpp` (SD helpers)
    * `esp_panel_board_custom_conf.h` (Screen timing config)

4.  **Critical Config Check:**
    Open `lvgl_v8_port.h` and ensure these settings are active to prevent screen blinking:
    ```cpp
    #define LVGL_PORT_AVOID_TEARING_MODE      (0)   // 0 = Stable Partial Refresh
    #define LVGL_PORT_ROTATION_DEGREE         (90)  // Rotates Touch Input to Portrait
    ```

5.  **Upload:**
    * Select Board: `ESP32S3 Dev Module`
    * PSRAM: `OPI PSRAM`
    * Flash Mode: `QIO 80MHz`
    * Upload!

## Technical Highlights

### The "IO Expander" Challenge
On this specific Waveshare board, the SD Card's **Chip Select (CS)** pin is not connected to the ESP32 directly. It is hidden behind a **CH422G IO Expander**. Standard `SD.begin()` fails because it cannot "wake up" the card.

**Our Solution:** We retrieve the initialized expander object from the Board driver and manually toggle the pin:
```cpp
// Retrieve the internal expander instance
auto expander = static_cast<esp_expander::CH422G*>(board->getIO_Expander()->getBase());
// Manually pull Pin 4 LOW to enable SD Card
expander->digitalWrite(SD_CS, LOW);