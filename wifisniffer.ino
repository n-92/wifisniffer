/*
 * WiFi Sniffer - Portrait UK Edition
 * Theme: Dark | Layout: Compact | Time: UK (GMT/BST)
 */

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <vector>
#include <SPI.h>
#include <SD.h>

// --- BOARD & LVGL HEADERS ---
#include <esp_display_panel.hpp> 
#include "lvgl_v8_port.h"
#include "waveshare_sd_card.h"

using namespace esp_panel::drivers;
using namespace esp_panel::board;

// ================= USER CONFIGURATION =================
const char* ssid     = "YOUR_SSID";
const char* password = "YOUR_WIFI_PASS";

#define LOG_FILENAME "/scan_log.csv"
#define MAX_DEVICES 50
#define CHANNEL_HOP_MS 500

// ================= GLOBALS =================
Board *board = nullptr;

struct DeviceInfo {
    String mac;
    int rssi;
    int channel;
    unsigned long last_seen;
};

std::vector<DeviceInfo> device_list;
QueueHandle_t packetQueue;
SemaphoreHandle_t listMutex;

// UI Objects
lv_obj_t * table_devices;
lv_obj_t * label_status;
lv_obj_t * label_clock;

// State Flags
bool sd_available = false;
bool time_synced = false;

// ================= HELPER FUNCTIONS =================

void syncTime() {
    Serial.println("Connecting to WiFi for Time...");
    
    lvgl_port_lock(-1);
    if(label_status) lv_label_set_text(label_status, "STATUS: SYNCING UK TIME...");
    lvgl_port_unlock();

    WiFi.begin(ssid, password);
    int retries = 0;
    while (WiFi.status() != WL_CONNECTED && retries < 15) {
        delay(500);
        Serial.print(".");
        retries++;
    }

    if (WiFi.status() == WL_CONNECTED) {
        // --- UK TIMEZONE MAGIC ---
        // This string handles GMT (Winter) and BST (Summer) automatically
        configTime(0, 0, "pool.ntp.org", "time.nist.gov");
        setenv("TZ", "GMT0BST,M3.5.0/1,M10.5.0", 1); 
        tzset();
        
        struct tm timeinfo;
        if (getLocalTime(&timeinfo)) {
            Serial.println("\nTime Synced!");
            time_synced = true;
        }
        WiFi.disconnect(true);
        WiFi.mode(WIFI_OFF);
        delay(200);
    } else {
        Serial.println("\nWiFi Failed. Using Uptime.");
    }
}

void log_to_sd(DeviceInfo dev) {
    if (!sd_available) return;

    char timeString[25];
    struct tm timeinfo;
    if (time_synced && getLocalTime(&timeinfo)) {
        strftime(timeString, 25, "%Y-%m-%d %H:%M:%S", &timeinfo);
    } else {
        sprintf(timeString, "UPTIME_%lu", millis()/1000);
    }

    String logEntry = String(timeString) + "," + dev.mac + "," + String(dev.rssi) + "," + String(dev.channel) + "\n";
    appendFile(SD, LOG_FILENAME, logEntry.c_str()); 
}

// ================= SNIFFER CORE =================
void IRAM_ATTR wifi_sniffer_cb(void *buf, wifi_promiscuous_pkt_type_t type) {
    if (type != WIFI_PKT_MGMT) return;
    wifi_promiscuous_pkt_t *p = (wifi_promiscuous_pkt_t*)buf;
    
    if (p->payload[0] == 0x40) { // Probe Request
        DeviceInfo dev;
        dev.rssi = p->rx_ctrl.rssi;
        dev.channel = p->rx_ctrl.channel;
        dev.last_seen = millis();
        char macStr[18];
        snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X",
                 p->payload[10], p->payload[11], p->payload[12], 
                 p->payload[13], p->payload[14], p->payload[15]);
        dev.mac = String(macStr);
        xQueueSendFromISR(packetQueue, &dev, NULL);
    }
}

void scanTask(void * pvParameters) {
    DeviceInfo receivedDev;
    int current_channel = 1;
    while(1) {
        for(int k=0; k<10; k++) {
            if (xQueueReceive(packetQueue, &receivedDev, 10) == pdTRUE) {
                bool is_new = false;
                if (xSemaphoreTake(listMutex, 10)) {
                    bool found = false;
                    for (int i = 0; i < device_list.size(); i++) {
                        if (device_list[i].mac == receivedDev.mac) {
                            device_list[i].rssi = receivedDev.rssi;
                            device_list[i].last_seen = millis();
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        is_new = true;
                        if (device_list.size() >= MAX_DEVICES) device_list.erase(device_list.begin());
                        device_list.push_back(receivedDev);
                    }
                    xSemaphoreGive(listMutex);
                }
                if (is_new) log_to_sd(receivedDev);
            }
        }
        
        static unsigned long last_hop = 0;
        if (millis() - last_hop > CHANNEL_HOP_MS) {
            last_hop = millis();
            current_channel++;
            if (current_channel > 13) current_channel = 1;
            esp_wifi_set_channel(current_channel, WIFI_SECOND_CHAN_NONE);
        }
        vTaskDelay(10);
    }
}

void ui_update_cb(lv_timer_t * timer) {
    if (xSemaphoreTake(listMutex, 10) == pdTRUE) {
        
        // 1. Update Clock
        struct tm timeinfo;
        if (time_synced && getLocalTime(&timeinfo)) {
            lv_label_set_text_fmt(label_clock, "%02d:%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
        } else {
            unsigned long s = millis() / 1000;
            lv_label_set_text_fmt(label_clock, "%02d:%02d:%02d", (s/3600)%24, (s/60)%60, s%60);
        }

        // 2. Update Status
        if (sd_available) {
            lv_label_set_text_fmt(label_status, "SD: ON | DEVICES: %d", device_list.size());
            lv_obj_set_style_text_color(label_status, lv_color_hex(0x00FF00), 0);
        } else {
            lv_label_set_text_fmt(label_status, "SD: -- | DEVICES: %d", device_list.size());
            lv_obj_set_style_text_color(label_status, lv_color_hex(0xFF0000), 0);
        }
        
        // 3. Update Table
        lv_table_set_row_cnt(table_devices, device_list.size() + 1);
        for (int i = 0; i < device_list.size(); i++) {
            int row = i + 1;
            lv_table_set_cell_value(table_devices, row, 0, device_list[i].mac.c_str());
            
            char rssi_str[10]; sprintf(rssi_str, "%d", device_list[i].rssi);
            lv_table_set_cell_value(table_devices, row, 1, rssi_str);
            
            char chan_str[5]; sprintf(chan_str, "%d", device_list[i].channel);
            lv_table_set_cell_value(table_devices, row, 2, chan_str);
            
            char time_str[20];
            int seconds_ago = (millis() - device_list[i].last_seen) / 1000;
            if (seconds_ago < 5) sprintf(time_str, "NOW");
            else sprintf(time_str, "%ds", seconds_ago);
            lv_table_set_cell_value(table_devices, row, 3, time_str);
        }
        xSemaphoreGive(listMutex);
    }
}

// ================= SETUP =================
void setup() {
    Serial.begin(115200);

    board = new Board();
    board->init();
    board->begin();

    // Init LVGL
    lvgl_port_init(board->getLCD(), board->getTouch());

    // --- ROTATE SCREEN 90 DEGREES ---
    lv_disp_set_rotation(NULL, LV_DISP_ROT_90);

    // Enable SD
    auto expander = static_cast<esp_expander::CH422G*>(board->getIO_Expander()->getBase());
    expander->digitalWrite(SD_CS, LOW); 

    SPI.setHwCs(false);
    SPI.begin(SD_CLK, SD_MISO, SD_MOSI, SD_SS); 
    if (SD.begin(SD_SS)) {
        Serial.println("SD Mounted");
        sd_available = true;
        if (!SD.exists(LOG_FILENAME)) writeFile(SD, LOG_FILENAME, "TIME,MAC,RSSI,CH\n");
    }

    // --- BUILD UI (COMPACT) ---
    lvgl_port_lock(-1);
    
    lv_obj_t * scr = lv_scr_act();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_text_color(scr, lv_color_white(), 0);

    // 1. Clock (Top Center, Very Top)
    label_clock = lv_label_create(scr);
    lv_label_set_text(label_clock, "00:00:00");
    lv_obj_set_style_text_font(label_clock, &lv_font_montserrat_30, 0); 
    lv_obj_set_style_text_color(label_clock, lv_color_hex(0x00FFFF), 0);
    lv_obj_align(label_clock, LV_ALIGN_TOP_MID, 0, 5); // 5px padding from top

    // 2. Status Label (Snapped directly below Clock)
    label_status = lv_label_create(scr);
    lv_label_set_text(label_status, "BOOTING...");
    lv_obj_set_style_text_font(label_status, &lv_font_montserrat_14, 0);
    // Align: Outside Bottom Middle of Clock, moved down 2 pixels
    lv_obj_align_to(label_status, label_clock, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);

    // 3. Device Table (Snapped directly below Status)
    table_devices = lv_table_create(scr);
    
    // Size: Width 460px. Height: Fill remaining screen (~720px)
    lv_obj_set_size(table_devices, 460, 720);
    
    // Align: Outside Bottom Middle of Status, moved down 5 pixels
    lv_obj_align_to(table_devices, label_status, LV_ALIGN_OUT_BOTTOM_MID, 0, 5);
    
    // --- DARK TABLE STYLING ---
    lv_obj_set_style_bg_color(table_devices, lv_color_hex(0x000000), LV_PART_MAIN);
    lv_obj_set_style_border_width(table_devices, 0, LV_PART_MAIN);

    // Cells: Dark Grey BG, White Text
    lv_obj_set_style_bg_color(table_devices, lv_color_hex(0x111111), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(table_devices, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_text_color(table_devices, lv_color_hex(0xFFFFFF), LV_PART_ITEMS);
    lv_obj_set_style_border_color(table_devices, lv_color_hex(0x333333), LV_PART_ITEMS);
    lv_obj_set_style_border_width(table_devices, 1, LV_PART_ITEMS);

    // Columns
    lv_table_set_col_cnt(table_devices, 4);
    lv_table_set_col_width(table_devices, 0, 220); // MAC
    lv_table_set_col_width(table_devices, 1, 80);  // RSSI
    lv_table_set_col_width(table_devices, 2, 60);  // CH
    lv_table_set_col_width(table_devices, 3, 100); // TIME
    
    lv_table_set_cell_value(table_devices, 0, 0, "MAC");
    lv_table_set_cell_value(table_devices, 0, 1, "dBm");
    lv_table_set_cell_value(table_devices, 0, 2, "CH");
    lv_table_set_cell_value(table_devices, 0, 3, "TIME");
    
    lvgl_port_unlock();

    // Start Tasks
    syncTime();
    listMutex = xSemaphoreCreateMutex();
    packetQueue = xQueueCreate(20, sizeof(DeviceInfo));

    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_promiscuous(true);
    esp_wifi_set_promiscuous_rx_cb(&wifi_sniffer_cb);

    lv_timer_create(ui_update_cb, 500, NULL);
    xTaskCreatePinnedToCore(scanTask, "Scan", 10000, NULL, 1, NULL, 0);
}

void loop() {
    delay(1000);
}