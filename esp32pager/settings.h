// esp32pager by Hardcore Corey Harding
// Board used is ESP32 C3 SuperMini
// Choose LOLIN C3 Mini in Arduino Board Manager for ESP32 C3 SuperMini
//   or XAIO_ESP32C3 for XIAO ESP32 C3

//ESP32 Hardware Settings
#define SLEEP_PIN 3 //ESP32 pin that listens for the signal that pager is on
#define TX_PIN 20   //ESP32 pin that outputs the pocsag signal to the pager
//The pagers radio board is typically removed or modified and replaced with esp32
//For Motorola Bravo Plus (POCSAG 512)
//Pin3 //Pin4 is connected to the ESP32 C3 TX_PIN defined above
//Pin7 (heartbeat when pager is on) is connected to the ESP32 C3 SLEEP_PIN defined above

//Put the ESP32 to sleep when pager is turned off
#define ENABLE_SLEEP false   // Set to false to disable sleep mode (keep awake for bench testing)
#define SLEEP_TIMEOUT 5000  // value in mS before sleeping
#define LOOP_CHECK_INTERVAL_MS 1000 // value in mS to check for pulse
#define ISR_CHECK_INTERVAL_US 900000 // value in uS for isr interval

//Networking
#define WIFI_POWER_DEFINE WIFI_POWER_8_5dBm // 8.5dBm, set the TX Power of WiFi chip (Default 20dBm)
const char* hostname = "esp32pager";
#define WiFiFallbackCount 10 // # of times to try to connect to the network above before ESP32 creates its own access point
//Set to zero above to disable fallback to AP mode

//AP MODE // Access esp32pager at http://192.168.4.1 when in AP Mode
//First boot (no saved WiFi) starts AP mode with this SSID/password
const char* APssid     = "ESP32 PAGER";
const char* APpassword = "1234567"; // Minimum 8 characters
const char* APhostname = "esp32pager";

//WiFi memory (Preferences/NVS)
#define WIFI_MEM_MAX_NETWORKS 5  // max saved WiFi networks
#define WIFI_CONNECT_TIMEOUT_MS 10000 // per-boot total connect attempt budget
#define WIFI_AP_FALLBACK_MS 120000    // WiFi 断网超过该时间(ms)仍连不上 → 自动开热点配网；0=关闭(无限重连)

//POCSAG Defaults
String msg = "13800138000"; // message (numeric, alpha, or Chinese)
String cap = "1234567"; //7 digits  (Motorola Bravo Plus capcode)
String baud = "512"; //512,1200,2400 (Bravo Plus = POCSAG 512)
String function_code = "3"; //0,1,2,3 (K1 pager: 3 = 7-bit text mode, 1 = numeric nibbles)
String data_type = "3"; // Alphanumeric(0), Numeric(1), Tone(2), Chinese GB2312(3) + SO/SI mixed
String pager_model = "chinese"; // numeric | english | chinese — 网页「型号」选项，自动设置 data_type+function_code
String inverted = "0";
String repeat = "1"; //# Of times to send transmission

//esp32pager Version
#define VERSION_MAJOR 2
#define VERSION_MINOR 1
#define VERSION_PATCH 0

//Initializing Variables
bool TransmitPocsag = false;
bool WebsiteDelivered = false;
// /blink7 diagnostic (non-blocking: toggled in loop())
bool blink7Active = false;
int blink7Remaining = 0;
unsigned long blink7NextToggle = 0;
//Sleep Mode
volatile unsigned long lastHeartbeatTime = 0;
volatile int beatCount = 0;
unsigned long lastLoopCheck = 0;
const unsigned long LOOP_CHECK_INTERVAL = LOOP_CHECK_INTERVAL_MS;  // ms
bool WiFiFallback = false;
