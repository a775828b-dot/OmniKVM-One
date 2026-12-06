/**
 * OmniKVM-One Rev 3.0 — ESP32-S3-WROOM-1-N16R8 All-in-One Firmware
 *
 * New in Rev 3.0:
 *   - Onboard W25Q16 SPI Flash Programmer! ESP32-S3 cuts MS2130 power (GPIO17),
 *     switches SN74CBTLV3257 (GPIO18) to connect W25Q16 to ESP32 SPI (GPIO35..38),
 *     erases & programs ms2130.bin with JEDEC ID check + CRC32 readback, then powers MS2130 ON!
 *   - Direct Native USB-OTG HID (Keyboard + 15-bit Absolute Mouse) to Target B USB-C (no SL2.1A needed).
 *   - Non-polarized PhotoMOS ATX Power/Reset + EL357N PWR_LED Sense.
 *   - Software-switched RTL8152B RJ45 (0mA airgap default; turn ON for B internet or iVentoy PXE OS install!).
 */

#include <Arduino.h>
#include <SPI.h>
#include <USB.h>
#include <USBHID.h>
#include <USBHIDKeyboard.h>

#ifndef OMNIKVM_FW_VERSION
#define OMNIKVM_FW_VERSION "3.0.0"
#endif

// ---------------------------------------------------------------------------
// Rev 3.0 Pin Map — Synchronized with docs/hardware_spec.md
// ---------------------------------------------------------------------------
static constexpr int PIN_ATX_PWR_CTRL  = 4;   // Active HIGH -> TLP172A PhotoMOS (Power SW)
static constexpr int PIN_ATX_RST_CTRL  = 5;   // Active HIGH -> TLP172A PhotoMOS (Reset SW)
static constexpr int PIN_ATX_PWR_SENSE = 6;   // Active LOW  <- EL357N Optocoupler (PWR_LED)
static constexpr int PIN_FAN_PWM       = 7;   // 25kHz 3.3V PWM -> J_FAN_4P Pin 4 (5V Slim PWM Fan)
static constexpr int PIN_VBUS_B_SENSE  = 8;   // HIGH = Target B USB plugged in (10k/10k divider -> 2.5V)
static constexpr int PIN_FAN_TACH      = 9;   // Open-collector RPM Tach <- J_FAN_4P Pin 3 (2 pulses/rev)
static constexpr int PIN_LED_VID       = 10;  // Cyan LED: MS2130 Powered & Active
static constexpr int PIN_LED_ATX       = 11;  // Blue LED: Target B Powered On
static constexpr int PIN_LED_NET       = 12;  // Purple LED: RTL8152B Shared Network Enabled
static constexpr int PIN_NET_PWR_EN    = 16;  // HIGH -> S8050 -> AO3401A ON (RTL8152B powered), LOW = 0mA OFF
static constexpr int PIN_MS_PWR_EN     = 17;  // HIGH -> S8050 -> AO3401A ON (MS2130 powered), LOW = OFF
static constexpr int PIN_FLASH_MUX_SEL = 18;  // LOW = W25Q16->MS2130, HIGH = W25Q16->ESP32-S3
// Octal-PSRAM safe SPI pins (GPIO35/36/37 reserved internally by N16R8 Octal PSRAM!)
static constexpr int PIN_SPI_CS        = 13;
static constexpr int PIN_SPI_CLK       = 14;
static constexpr int PIN_SPI_MOSI      = 21;
static constexpr int PIN_SPI_MISO      = 38;
static constexpr int PIN_BTN_BOOT      = 0;

// ---------------------------------------------------------------------------
// Composite HID 15-bit Absolute Mouse (Report ID 2)
// ---------------------------------------------------------------------------
static const uint8_t ABS_MOUSE_REPORT_DESC[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, 0x02,
    0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01,
    0x95, 0x05, 0x75, 0x01, 0x81, 0x02,
    0x95, 0x01, 0x75, 0x03, 0x81, 0x01,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xFF, 0x7F,
    0x75, 0x10, 0x95, 0x02, 0x81, 0x02,
    0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
    0xC0, 0xC0
};

class AbsoluteMouseHID : public USBHIDDevice {
public:
    AbsoluteMouseHID() {
        static bool added = false;
        if (!added) { added = true; hid_.addDevice(this, sizeof(ABS_MOUSE_REPORT_DESC)); }
    }
    void begin() { hid_.begin(); }
    uint16_t _onGetDescriptor(uint8_t* dst) override {
        memcpy(dst, ABS_MOUSE_REPORT_DESC, sizeof(ABS_MOUSE_REPORT_DESC));
        return sizeof(ABS_MOUSE_REPORT_DESC);
    }
    bool send(uint8_t buttons, uint16_t x, uint16_t y, int8_t wheel) {
        if (x > 32767) x = 32767;
        if (y > 32767) y = 32767;
        uint8_t r[6] = {
            (uint8_t)(buttons & 0x1F),
            (uint8_t)(x & 0xFF), (uint8_t)(x >> 8),
            (uint8_t)(y & 0xFF), (uint8_t)(y >> 8),
            (uint8_t)wheel
        };
        return hid_.SendReport(2, r, sizeof(r));
    }
private:
    USBHID hid_;
};

static USBHIDKeyboard Keyboard;
static AbsoluteMouseHID AbsMouse;
static SPIClass FlashSPI(HSPI);

static bool g_ms_powered   = true;
static bool g_flash_mode   = false;
static bool g_net_enabled  = false;
static uint8_t g_fan_duty  = 35;  // Default quiet 35% PWM (0..100%)
static volatile uint32_t g_fan_pulses = 0;
static uint32_t g_fan_rpm  = 0;
static String g_rx_line;

static void IRAM_ATTR onFanTachPulse() { g_fan_pulses++; }

static void setFanDuty(uint8_t pct) {
    if (pct > 100) pct = 100;
    g_fan_duty = pct;
    ledcWrite(0, (uint32_t)pct * 255 / 100);
}

// ---------------------------------------------------------------------------
// Onboard W25Q16 SPI Flash Programmer (Zero External Programmer Needed!)
// ---------------------------------------------------------------------------
static void releaseFlashBusToMS2130() {
    FlashSPI.end();
    pinMode(PIN_SPI_CS, INPUT);
    pinMode(PIN_SPI_CLK, INPUT);
    pinMode(PIN_SPI_MOSI, INPUT);
    pinMode(PIN_SPI_MISO, INPUT);
    digitalWrite(PIN_FLASH_MUX_SEL, LOW);   // Route W25Q16 back to MS2130
    g_flash_mode = false;
}

static void w25qWaitBusy() {
    uint32_t t0 = millis();
    while (millis() - t0 < 5000) {
        digitalWrite(PIN_SPI_CS, LOW);
        FlashSPI.transfer(0x05); // Read Status Register-1
        uint8_t sr = FlashSPI.transfer(0x00);
        digitalWrite(PIN_SPI_CS, HIGH);
        if ((sr & 0x01) == 0) break;
        delay(1);
    }
}

static void w25qWriteEnable() {
    digitalWrite(PIN_SPI_CS, LOW);
    FlashSPI.transfer(0x06);
    digitalWrite(PIN_SPI_CS, HIGH);
}

static uint32_t w25qReadJedecId() {
    digitalWrite(PIN_SPI_CS, LOW);
    FlashSPI.transfer(0x9F);
    uint8_t m = FlashSPI.transfer(0x00);
    uint8_t t = FlashSPI.transfer(0x00);
    uint8_t c = FlashSPI.transfer(0x00);
    digitalWrite(PIN_SPI_CS, HIGH);
    return ((uint32_t)m << 16) | ((uint32_t)t << 8) | c;
}

static void w25qEraseSector4K(uint32_t addr) {
    w25qWriteEnable();
    digitalWrite(PIN_SPI_CS, LOW);
    FlashSPI.transfer(0x20);
    FlashSPI.transfer((addr >> 16) & 0xFF);
    FlashSPI.transfer((addr >> 8) & 0xFF);
    FlashSPI.transfer(addr & 0xFF);
    digitalWrite(PIN_SPI_CS, HIGH);
    w25qWaitBusy();
}

static void w25qWritePage256(uint32_t addr, const uint8_t* data, size_t len) {
    if (len > 256) len = 256;
    w25qWriteEnable();
    digitalWrite(PIN_SPI_CS, LOW);
    FlashSPI.transfer(0x02);
    FlashSPI.transfer((addr >> 16) & 0xFF);
    FlashSPI.transfer((addr >> 8) & 0xFF);
    FlashSPI.transfer(addr & 0xFF);
    for (size_t i = 0; i < len; i++) FlashSPI.transfer(data[i]);
    digitalWrite(PIN_SPI_CS, HIGH);
    w25qWaitBusy();
}

static uint32_t w25qComputeCrc32(uint32_t total_len) {
    uint32_t crc = 0xFFFFFFFF;
    digitalWrite(PIN_SPI_CS, LOW);
    FlashSPI.transfer(0x03); // Read Data
    FlashSPI.transfer(0x00); FlashSPI.transfer(0x00); FlashSPI.transfer(0x00);
    for (uint32_t i = 0; i < total_len; i++) {
        uint8_t b = FlashSPI.transfer(0x00);
        crc ^= b;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320 & (-(int32_t)(crc & 1)));
    }
    digitalWrite(PIN_SPI_CS, HIGH);
    return ~crc;
}

static uint32_t beginMsFlashMode() {
    // 1. Cut MS2130 power (LOW -> S8050 OFF -> AO3401A OFF) so its SPI pins cannot interfere
    g_ms_powered = false;
    digitalWrite(PIN_MS_PWR_EN, LOW);
    delay(120);
    // 2. Flip SN74CBTLV3257 bus mux to ESP32-S3 SPI
    digitalWrite(PIN_FLASH_MUX_SEL, HIGH);
    delay(10);
    pinMode(PIN_SPI_CS, OUTPUT);
    digitalWrite(PIN_SPI_CS, HIGH);
    FlashSPI.begin(PIN_SPI_CLK, PIN_SPI_MISO, PIN_SPI_MOSI, -1);
    FlashSPI.beginTransaction(SPISettings(8000000, MSBFIRST, SPI_MODE0));
    g_flash_mode = true;
    return w25qReadJedecId();
}

static void endMsFlashModeAndBoot() {
    if (g_flash_mode) {
        FlashSPI.endTransaction();
        releaseFlashBusToMS2130();
    }
    delay(30);
    g_ms_powered = true;
    digitalWrite(PIN_MS_PWR_EN, HIGH); // Fresh power-on boot of MS2130!
}

// ---------------------------------------------------------------------------
// Helpers & Hardware Control
// ---------------------------------------------------------------------------
static void updateLEDs() {
    digitalWrite(PIN_LED_VID, (g_ms_powered && !g_flash_mode) ? HIGH : LOW);
    digitalWrite(PIN_LED_ATX, (digitalRead(PIN_ATX_PWR_SENSE) == LOW) ? HIGH : LOW);
    digitalWrite(PIN_LED_NET, g_net_enabled ? HIGH : LOW);
}

static int extractInt(const String& line, const char* key, int def_val) {
    String pat = String("\"") + key + "\":";
    int idx = line.indexOf(pat);
    if (idx < 0) return def_val;
    idx += pat.length();
    while (idx < (int)line.length() && (line[idx] == ' ' || line[idx] == '"')) idx++;
    return line.substring(idx).toInt();
}

static String extractStr(const String& line, const char* key) {
    String pat = String("\"") + key + "\":\"";
    int idx = line.indexOf(pat);
    if (idx < 0) return "";
    idx += pat.length();
    int end = line.indexOf('"', idx);
    return (end < 0) ? "" : line.substring(idx, end);
}

static bool extractBool(const String& line, const char* key, bool def_val) {
    String pat = String("\"") + key + "\":";
    int idx = line.indexOf(pat);
    if (idx < 0) return def_val;
    String rest = line.substring(idx + pat.length());
    rest.trim();
    if (rest.startsWith("true")) return true;
    if (rest.startsWith("false")) return false;
    return def_val;
}

static size_t hexToBytes(const String& hex, uint8_t* out, size_t max_len) {
    size_t n = 0;
    for (size_t i = 0; i + 1 < hex.length() && n < max_len; i += 2) {
        char buf[3] = { hex[i], hex[i + 1], 0 };
        out[n++] = (uint8_t)strtoul(buf, nullptr, 16);
    }
    return n;
}

static void sendStatus() {
    bool pwr_on = (digitalRead(PIN_ATX_PWR_SENSE) == LOW);
    bool vbus_b = (digitalRead(PIN_VBUS_B_SENSE) == HIGH);
    Serial.printf(
        "{\"ok\":true,\"fw\":\"%s\",\"board\":\"OmniKVM-One-Rev3\",\"target_power\":%s,\"vbus_b\":%s,\"ms2130_powered\":%s,\"ms_flash_mode\":%s,\"net_enabled\":%s,\"fan_duty\":%u,\"fan_rpm\":%lu}\n",
        OMNIKVM_FW_VERSION,
        pwr_on ? "true" : "false",
        vbus_b ? "true" : "false",
        g_ms_powered ? "true" : "false",
        g_flash_mode ? "true" : "false",
        g_net_enabled ? "true" : "false",
        (unsigned)g_fan_duty,
        (unsigned long)g_fan_rpm
    );
}

static void handleLine(const String& line) {
    String cmd = extractStr(line, "cmd");
    if (cmd == "ping") {
        Serial.println("{\"ok\":true,\"pong\":true,\"fw\":\"" OMNIKVM_FW_VERSION "\"}");
    } else if (cmd == "status") {
        sendStatus();
    } else if (cmd == "mouse_abs") {
        AbsMouse.send(
            (uint8_t)constrain(extractInt(line, "buttons", 0), 0, 31),
            (uint16_t)constrain(extractInt(line, "x", 16384), 0, 32767),
            (uint16_t)constrain(extractInt(line, "y", 16384), 0, 32767),
            (int8_t)constrain(extractInt(line, "wheel", 0), -127, 127)
        );
        Serial.println("{\"ok\":true}");
    } else if (cmd == "mouse_click") {
        uint16_t x = (uint16_t)constrain(extractInt(line, "x", 16384), 0, 32767);
        uint16_t y = (uint16_t)constrain(extractInt(line, "y", 16384), 0, 32767);
        uint8_t mask = (1 << (constrain(extractInt(line, "button", 1), 1, 5) - 1));
        bool dbl = extractBool(line, "double", false);
        AbsMouse.send(0, x, y, 0); delay(8);
        AbsMouse.send(mask, x, y, 0); delay(35);
        AbsMouse.send(0, x, y, 0);
        if (dbl) { delay(55); AbsMouse.send(mask, x, y, 0); delay(35); AbsMouse.send(0, x, y, 0); }
        Serial.println("{\"ok\":true}");
    } else if (cmd == "key_report") {
        KeyReport rep = {0};
        rep.modifiers = (uint8_t)constrain(extractInt(line, "mod", 0), 0, 255);
        int arr_idx = line.indexOf("\"keys\":[");
        if (arr_idx >= 0) {
            int start = arr_idx + 8, end = line.indexOf(']', start);
            if (end > start) {
                String body = line.substring(start, end);
                int k = 0, pos = 0;
                while (k < 6 && pos < (int)body.length()) {
                    int comma = body.indexOf(',', pos);
                    if (comma < 0) comma = body.length();
                    rep.keys[k++] = (uint8_t)body.substring(pos, comma).toInt();
                    pos = comma + 1;
                }
            }
        }
        Keyboard.sendReport(&rep);
        Serial.println("{\"ok\":true}");
    } else if (cmd == "key_release") {
        Keyboard.releaseAll();
        Serial.println("{\"ok\":true}");
    } else if (cmd == "atx") {
        String act = extractStr(line, "action");
        if (act == "power") { digitalWrite(PIN_ATX_PWR_CTRL, HIGH); delay(300); digitalWrite(PIN_ATX_PWR_CTRL, LOW); Serial.println("{\"ok\":true,\"atx\":\"power\"}"); }
        else if (act == "force_off") { digitalWrite(PIN_ATX_PWR_CTRL, HIGH); delay(5000); digitalWrite(PIN_ATX_PWR_CTRL, LOW); Serial.println("{\"ok\":true,\"atx\":\"force_off\"}"); }
        else if (act == "reset") { digitalWrite(PIN_ATX_RST_CTRL, HIGH); delay(300); digitalWrite(PIN_ATX_RST_CTRL, LOW); Serial.println("{\"ok\":true,\"atx\":\"reset\"}"); }
        else { Serial.println("{\"ok\":false,\"error\":\"unknown atx action\"}"); }
    } else if (cmd == "net") {
        g_net_enabled = extractBool(line, "enabled", false);
        digitalWrite(PIN_NET_PWR_EN, g_net_enabled ? HIGH : LOW);
        updateLEDs();
        sendStatus();
    } else if (cmd == "fan") {
        int duty = constrain(extractInt(line, "duty", 35), 0, 100);
        setFanDuty((uint8_t)duty);
        sendStatus();
    } else if (cmd == "ms_power") {
        bool en = extractBool(line, "enabled", true);
        if (g_flash_mode) releaseFlashBusToMS2130();
        g_ms_powered = en;
        digitalWrite(PIN_MS_PWR_EN, en ? HIGH : LOW);
        updateLEDs();
        sendStatus();
    } else if (cmd == "ms_flash_begin") {
        uint32_t jedec = beginMsFlashMode();
        updateLEDs();
        Serial.printf("{\"ok\":true,\"jedec_id\":\"0x%06lX\"}\n", (unsigned long)jedec);
    } else if (cmd == "ms_flash_erase") {
        if (!g_flash_mode) { Serial.println("{\"ok\":false,\"error\":\"not in flash mode\"}"); return; }
        uint32_t addr = (uint32_t)extractInt(line, "addr", 0);
        w25qEraseSector4K(addr);
        Serial.printf("{\"ok\":true,\"erased\":%lu}\n", (unsigned long)addr);
    } else if (cmd == "ms_flash_write") {
        if (!g_flash_mode) { Serial.println("{\"ok\":false,\"error\":\"not in flash mode\"}"); return; }
        uint32_t addr = (uint32_t)extractInt(line, "addr", 0);
        String hex = extractStr(line, "hex");
        uint8_t buf[256];
        size_t n = hexToBytes(hex, buf, sizeof(buf));
        w25qWritePage256(addr, buf, n);
        Serial.printf("{\"ok\":true,\"written\":%u}\n", (unsigned)n);
    } else if (cmd == "ms_flash_verify") {
        if (!g_flash_mode) { Serial.println("{\"ok\":false,\"error\":\"not in flash mode\"}"); return; }
        uint32_t length = (uint32_t)extractInt(line, "len", 0);
        uint32_t crc = w25qComputeCrc32(length);
        Serial.printf("{\"ok\":true,\"crc32\":\"0x%08lX\"}\n", (unsigned long)crc);
    } else if (cmd == "ms_flash_end") {
        endMsFlashModeAndBoot();
        updateLEDs();
        sendStatus();
    } else {
        Serial.println("{\"ok\":false,\"error\":\"unknown command\"}");
    }
}

void setup() {
    Serial.begin(115200);

    pinMode(PIN_ATX_PWR_CTRL, OUTPUT);
    pinMode(PIN_ATX_RST_CTRL, OUTPUT);
    pinMode(PIN_ATX_PWR_SENSE, INPUT_PULLUP);
    pinMode(PIN_VBUS_B_SENSE, INPUT);
    pinMode(PIN_NET_PWR_EN, OUTPUT);
    pinMode(PIN_MS_PWR_EN, OUTPUT);
    pinMode(PIN_FLASH_MUX_SEL, OUTPUT);
    pinMode(PIN_LED_VID, OUTPUT);
    pinMode(PIN_LED_ATX, OUTPUT);
    pinMode(PIN_LED_NET, OUTPUT);
    pinMode(PIN_BTN_BOOT, INPUT_PULLUP);
    ledcSetup(0, 100, 8);  // 100Hz low-side PWM via S8050 for 2-wire 5V A1 (4007) fan!
    ledcAttachPin(PIN_FAN_PWM, 0);
    setFanDuty(0);         // Default quiet OFF (or set 50..100 via {"cmd":"fan","duty":60})

    // Safe startup: ATX idle, RJ45 OFF (0mA), W25Q16 -> MS2130, MS2130 ON
    digitalWrite(PIN_ATX_PWR_CTRL, LOW);
    digitalWrite(PIN_ATX_RST_CTRL, LOW);
    digitalWrite(PIN_NET_PWR_EN, LOW);
    releaseFlashBusToMS2130();
    digitalWrite(PIN_MS_PWR_EN, HIGH);
    updateLEDs();

    USB.productName("OmniKVM-One HID Console");
    USB.manufacturerName("OmniKVM");
    Keyboard.begin();
    AbsMouse.begin();
    USB.begin();

    Serial.println("{\"event\":\"boot\",\"board\":\"OmniKVM-One-Rev3\",\"fw\":\"" OMNIKVM_FW_VERSION "\"}");
}

void loop() {
    while (Serial.available()) {
        char c = (char)Serial.read();
        if (c == '\n') {
            g_rx_line.trim();
            if (g_rx_line.length() > 0) handleLine(g_rx_line);
            g_rx_line = "";
        } else if (c != '\r' && g_rx_line.length() < 1024) {
            g_rx_line += c;
        }
    }

    static uint32_t last_poll = 0;
    static uint32_t last_rpm_ms = 0;
    if (millis() - last_poll > 200) {
        last_poll = millis();
        updateLEDs();
    }
    if (millis() - last_rpm_ms >= 1000) {
        uint32_t pulses = g_fan_pulses;
        g_fan_pulses = 0;
        last_rpm_ms = millis();
        g_fan_rpm = (pulses * 60) / 2;  // Standard 2 pulses per revolution
    }
}
