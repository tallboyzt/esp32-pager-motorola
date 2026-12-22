/*--------------------------------------------------------------------
   esp32pager — ESP32-C3 POCSAG 寻呼发射机 (网页控制)

   硬件: ESP32-C3 SuperMini (4MB flash)
         TX_PIN=GPIO20 → 传给传呼机的数据输入
         SLEEP_PIN=GPIO3 → 心搏检测 (ENABLE_SLEEP=false 时不用)
   联网: 首次启动/AP 模式: 热点 "ESP32pager" / 密码 12345678,
         http://192.168.4.1/ 配 WiFi (最多存 5 个, NVS "wifimem", index0 最新)
         STA 模式: http://esp32pager.local/ (mDNS) 或 IP
   
   网页路由:
     /            POCSAG 编码器页面 (型号 / 消息 / 地址码 / 波特率 / 反相 / 重复次数)
     /pocsag?...  发送并保存设置:
                    model=numeric|english|chinese (网页「型号」下拉框)
                    或直接 data_type=0..3 & function_code=0..3 (覆盖用)
     /upgrade     OTA 页 (ElegantOTA: /ota/start /ota/upload /ota/metadata)
     /wifiscan /wifisave /resetconfig /blink7 /testwifilost   无线配置 / 调试
   
   型号 → 编码映射 (在 /pocsag 处理里):
     数字型 numeric → data_type=1 (4 位 BCD)    + function_code=0
     英文型 english → data_type=0 (7 位 ASCII)  + function_code=3
     中文型 chinese → data_type=3 (GB2312+SO/SI) + function_code=3
   默认「中文型」——K1 中文机实测: 只有 fc=3 的 7 位文本模式任何内容都能
   显示 (中文/英文/纯数字, 用 SO/SI 切状态)。
   
   发送: loop() 里 WebsiteDelivered && TransmitPocsag →
         txPOCSAGMessage(cap, msg, baud, function_code, data_type,
                         inverted, repeat)  (在 pocsag_tx.h)
--------------------------------------------------------------------*/

#include <WiFi.h>
#include <ESPmDNS.h>
#include "esp_wifi.h"
#include <esp_sleep.h>
#include <driver/gpio.h>
#include <Preferences.h>

#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>

#define ELEGANTOTA_USE_ASYNC_WEBSERVER 1
#include <ElegantOTA.h>

//esp32pager Libraries
#include "pocsag_website.h"
#include "ota_website.h"
#include "settings.h"
#include "pocsag_tx.h"

AsyncWebServer server(80);

/*--------------------------------------------------------------------
  WiFi memory (NVS / Preferences)
  Stores up to WIFI_MEM_MAX_NETWORKS SSID+password pairs.
  Index 0 = newest. Tried first on boot.
--------------------------------------------------------------------*/
static Preferences wifiMem;
static bool hasSavedWiFi = false;

static void loadWiFiMemory() {
  wifiMem.begin("wifimem", false);
  hasSavedWiFi = (wifiMem.getInt("count", 0) > 0);
  wifiMem.end();
}

static int wifiMemoryCount() {
  wifiMem.begin("wifimem", true);
  int count = wifiMem.getInt("count", 0);
  wifiMem.end();
  return count;
}

static String wifiMemorySSID(int i) {
  wifiMem.begin("wifimem", true);
  String s = wifiMem.getString(("ssid" + String(i)).c_str(), "");
  wifiMem.end();
  return s;
}

static String wifiMemoryPass(int i) {
  wifiMem.begin("wifimem", true);
  String p = wifiMem.getString(("pass" + String(i)).c_str(), "");
  wifiMem.end();
  return p;
}

// Add/update a network at the front (newest). Returns true on success.
static bool wifiMemoryAdd(String ssid, String pass) {
  if (ssid.length() == 0) return false;
  wifiMem.begin("wifimem", false);
  int count = wifiMem.getInt("count", 0);

  // duplicate: update password only
  for (int i = 0; i < count; ++i) {
    if (wifiMem.getString(("ssid" + String(i)).c_str(), "") == ssid) {
      wifiMem.putString(("pass" + String(i)).c_str(), pass);
      wifiMem.end();
      return true;
    }
  }

  // shift down (drop oldest at count-1 if full)
  int maxIdx = count;
  if (maxIdx >= WIFI_MEM_MAX_NETWORKS) maxIdx = WIFI_MEM_MAX_NETWORKS - 1;
  for (int i = maxIdx; i > 0; --i) {
    wifiMem.putString(("ssid" + String(i)).c_str(),
                      wifiMem.getString(("ssid" + String(i - 1)).c_str(), ""));
    wifiMem.putString(("pass" + String(i)).c_str(),
                      wifiMem.getString(("pass" + String(i - 1)).c_str(), ""));
  }
  wifiMem.putString("ssid0", ssid);
  wifiMem.putString("pass0", pass);
  wifiMem.putInt("count", maxIdx + 1);
  wifiMem.end();
  return true;
}

static void wifiMemoryErase() {
  wifiMem.begin("wifimem", false);
  wifiMem.clear();
  wifiMem.end();
}

/*--------------------------------------------------------------------
  POCSAG settings persistence (NVS / Preferences)
  so cap/baud/etc. survive reboot (needed for the WiFi-loss alert)
--------------------------------------------------------------------*/

static Preferences pocsagPrefs;

static void savePocsagSettings() {
  pocsagPrefs.begin("pocsag", false);
  pocsagPrefs.putString("cap", cap);
  pocsagPrefs.putString("baud", baud);
  pocsagPrefs.putString("fc", function_code);
  pocsagPrefs.putString("dt", data_type);
  pocsagPrefs.putString("inv", inverted);
  pocsagPrefs.putString("rep", repeat);
  pocsagPrefs.putString("model", pager_model);
  pocsagPrefs.end();
}

static void loadPocsagSettings() {
  pocsagPrefs.begin("pocsag", true);
  cap = pocsagPrefs.getString("cap", cap);
  baud = pocsagPrefs.getString("baud", baud);
  function_code = pocsagPrefs.getString("fc", function_code);
  data_type = pocsagPrefs.getString("dt", data_type);
  inverted = pocsagPrefs.getString("inv", inverted);
  repeat = pocsagPrefs.getString("rep", repeat);
  pager_model = pocsagPrefs.getString("model", pager_model);
  pocsagPrefs.end();
}

/*--------------------------------------------------------------------
  WiFi mode helpers
--------------------------------------------------------------------*/

// Access Point mode ("ESP32pager"/12345678), used for provisioning
static void setWiFiAPmode() {
  WiFi.disconnect(true);
  delay(500);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(APssid, APpassword);
  WiFi.softAPsetHostname(APhostname);
  IPAddress APIP = WiFi.softAPIP();
  Serial.print("AP SSID: ");
  Serial.println(APssid);
  Serial.print("AP Password: ");
  Serial.println(APpassword);
  Serial.print("AP Hostname: ");
  Serial.println(APhostname);
  Serial.print("AP IP Address: ");
  Serial.println(APIP);
}

// Station mode: try each saved network (newest first) within a time budget
// keepAP=true: AP+STA 并存，重试时保留配网热点（AP 模式回退后的自动重连用）
static bool wifiMemoryConnect(bool keepAP = false) {
  int count = wifiMemoryCount();
  if (count <= 0) return false;

  if (keepAP) {
    WiFi.mode(WIFI_AP_STA);   // 热点保持在线，同时尝试连 STA
  } else {
    WiFi.mode(WIFI_STA);
  }
  WiFi.setHostname(hostname);

  unsigned long start = millis();
  bool connected = false;

  for (int i = 0; i < count && !connected; ++i) {
    if (millis() - start > WIFI_CONNECT_TIMEOUT_MS) break;

    String s = wifiMemorySSID(i);
    String p = wifiMemoryPass(i);
    if (s.length() == 0) continue;

    Serial.printf("Trying WiFi: %s\n", s.c_str());
    WiFi.begin(s.c_str(), p.c_str());

    unsigned long netStart = millis();
    while (WiFi.status() != WL_CONNECTED &&
           (millis() - netStart) < 5000 &&
           (millis() - start) <= WIFI_CONNECT_TIMEOUT_MS) {
      delay(200);
    }
    connected = (WiFi.status() == WL_CONNECTED);
  }

#ifdef DEBUG_SSID
  // 个人调试默认 WiFi：仅当 settings.h 定义了 DEBUG_SSID 时启用（工作区调试版）；
  // 发布版不定义 DEBUG_SSID → 本块被预处理排除，固件不含任何 WiFi 凭据。
  if (!connected && DEBUG_SSID[0]) {
    Serial.printf("Trying debug WiFi: %s\n", DEBUG_SSID);
    WiFi.begin(DEBUG_SSID, DEBUG_PASS);
    unsigned long dbgStart = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - dbgStart) < 5000) {
      delay(200);
    }
    connected = (WiFi.status() == WL_CONNECTED);
  }
#endif

  if (connected) {
    Serial.println();
    Serial.println("WiFi connected.");
    Serial.print("IP address: ");
    Serial.println(WiFi.localIP());
    if (MDNS.begin("esp32pager")) {
      MDNS.addService("http", "tcp", 80);
      Serial.println("mDNS: http://esp32pager.local/");
    } else {
      Serial.println("mDNS failed to start.");
    }
    return true;
  }
  Serial.println("No saved WiFi network connected.");
  return false;
}

/*--------------------------------------------------------------------
  Utility functions
--------------------------------------------------------------------*/

static String htmlEscape(const String &input) {
  String output;
  output.reserve(input.length() + 16);
  for (size_t i = 0; i < input.length(); ++i) {
    char c = input[i];
    switch (c) {
      case '&': output += "&amp;"; break;
      case '<': output += "&lt;"; break;
      case '>': output += "&gt;"; break;
      case '"': output += "&quot;"; break;
      case '\'': output += "&#39;"; break;
      default:  output += c; break;
    }
  }
  return output;
}

// Sleep mode ISR
static unsigned long lastISRTime = 0;
static void IRAM_ATTR heartbeatISR(void *arg) {
  unsigned long now = micros();
  if (now - lastISRTime > ISR_CHECK_INTERVAL_US) {
    beatCount++;
    lastHeartbeatTime = millis();
    lastISRTime = now;
  }
}

/*--------------------------------------------------------------------
  WiFi configuration page (AP mode)
--------------------------------------------------------------------*/
static String wifiConfigPage() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>ESP32pager 配网</title>
<style>
:root{
  --font-size-title:28px;
  --font-size-label:20px;
  --font-size-small-label:16px;
  --color-forground:#676767;
  --color-background:#e5e5e5;
  --color-notification:#363636;
  --color-border:#5c5c5c;
  --color-normal:#FFFFFF;
  --color-error:#910000;
  --color-selected-background:#FF8800;
  --color-selected-forground:#000000;
}
html,body{margin:0;padding:0;font-family:'Arial',sans-serif;background:var(--color-background);}
.container{max-width:900px;margin:0 auto;padding:20px 16px;}
header{display:flex;align-items:center;padding:8px 20px 18px;font-size:var(--font-size-title);font-weight:400;color:var(--color-selected-forground);}
.card{border:2px solid var(--color-border);border-radius:5px;margin:8px 0;padding:10px;background:#f1f1f1;}
.card p{font-size:var(--font-size-small-label);color:var(--color-forground);margin:6px 5px 10px;}
.card label{display:block;font-size:var(--font-size-label);font-weight:500;color:var(--color-selected-forground);margin:8px 0 6px;padding:0 5px;}
input,select{
  width:100%;box-sizing:border-box;font-size:var(--font-size-small-label);
  color:var(--color-selected-forground);border:2px solid var(--color-border);
  border-radius:5px;padding:8px;background:var(--color-normal);
}
input:focus,select:focus{outline:none;border-color:var(--color-selected-background);}
select#netlist{min-height:120px;}
.netlist{display:flex;flex-direction:column;gap:4px;margin:8px 0;}
.btn.net{width:100%;justify-content:flex-start;text-align:left;margin:0;padding:9px 12px;font-size:var(--font-size-small-label);}
.btn{
  display:inline-flex;justify-content:center;align-items:center;
  background:var(--color-normal);color:var(--color-selected-forground);
  font-size:var(--font-size-label);font-weight:500;
  border:2px solid var(--color-border);border-radius:5px;
  padding:10px 20px;cursor:pointer;text-decoration:none;user-select:none;margin:6px 4px 2px 0;
}
.btn:hover{background:var(--color-selected-background);color:var(--color-selected-forground);}
.btn:active{background:var(--color-selected-forground);color:var(--color-selected-background);}
.btn.danger{background:var(--color-error);border-color:var(--color-error);color:#fff;}
.btn.danger:hover{background:#b30000;color:#fff;}
#status{font-size:var(--font-size-small-label);color:var(--color-notification);padding:6px 5px;}
</style>
</head>
<body>
<div class="container">
  <header>ESP32pager 配网</header>

  <div class="card">
    <p>配置并连接成功后，请用浏览器访问 <b>http://esp32pager.local/</b> 发送寻呼消息。</p>
  </div>

  <div class="card">
    <p>此设备处于配网模式。请扫描并选择要连接的 Wi-Fi。</p>
    <button class="btn" onclick="scan()">扫描 Wi-Fi</button>
    <div id="netlist" class="netlist"></div>
    <div id="status"></div>
  </div>

  <div class="card">
    <label for="ssid">Wi-Fi 名称 (SSID)</label>
    <input id="ssid" placeholder="输入或选择 Wi-Fi 名称">
    <label for="pass">Wi-Fi 密码</label>
    <input id="pass" type="password" placeholder="输入 Wi-Fi 密码">
    <button class="btn" onclick="save()">保存并连接</button>
  </div>

  <div class="card">
    <button class="btn danger" onclick="reset()">清除已保存的 Wi-Fi（恢复配网模式）</button>
  </div>
</div>
<script>
const esc = s => s.replace(/\\/g,'\\\\').replace(/'/g,"\\'");
async function scan() {
  const st = document.getElementById('status');
  st.textContent = '扫描中...';
  try {
    const r = await fetch('/wifiscan');
    const nets = await r.json();
    const el = document.getElementById('netlist');
    el.innerHTML = '';
    if (!nets.length) {
      st.textContent = '未发现 Wi-Fi，请重试。';
      return;
    }
    nets.forEach(n => {
      const b = document.createElement('button');
      b.className = 'btn net';
      b.textContent = n.ssid + ' (' + n.rssi + ' dBm)';
      b.onclick = () => { document.getElementById('ssid').value = n.ssid; st.textContent = '已选择: ' + n.ssid; };
      el.appendChild(b);
    });
    st.textContent = '找到 ' + nets.length + ' 个 Wi-Fi，点击即可选择。';
  } catch(e) {
    st.textContent = '扫描失败。';
  }
}
async function save() {
  const ssid = document.getElementById('ssid').value.trim();
  const pass = document.getElementById('pass').value;
  if (!ssid) { alert('请输入 Wi-Fi 名称'); return; }
  const st = document.getElementById('status');
  st.textContent = '正在保存并连接 "' + ssid + '"...';
  try {
    await fetch('/wifisave?ssid=' + encodeURIComponent(ssid) + '&pass=' + encodeURIComponent(pass));
  } catch(e) {}
  st.textContent = '已保存。正在重启并连接...';
}
async function reset() {
  if (!confirm('确定清除所有已保存的 Wi-Fi 吗？')) return;
  await fetch('/resetconfig');
  document.getElementById('status').textContent = '已清除，正在重启...';
}
</script>
</body>
</html>
)rawliteral";
  return html;
}


/*--------------------------------------------------------------------
  Setup
--------------------------------------------------------------------*/

void setup() {
  setCpuFrequencyMhz(80);

  Serial.begin(115200);
  delay(100);

  // Sleep mode setup
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
  pinMode(SLEEP_PIN, INPUT_PULLUP);
  if (ENABLE_SLEEP) {
    gpio_install_isr_service(0);
    gpio_isr_handler_add((gpio_num_t)SLEEP_PIN, heartbeatISR, NULL);
    esp_sleep_enable_gpio_wakeup();
    gpio_wakeup_enable((gpio_num_t)SLEEP_PIN, GPIO_INTR_LOW_LEVEL);
    Serial.println("GPIO wakeup enabled.");
  } else {
    Serial.println("Sleep mode disabled");
  }

  // Reduce WiFi current spikes
  WiFi.setTxPower(WIFI_POWER_DEFINE);

  // First boot (no saved WiFi) -> AP mode; else try saved networks
  loadWiFiMemory();
  bool connected = false;
  if (hasSavedWiFi) {
    connected = wifiMemoryConnect();
  }
  if (!connected) {
    setWiFiAPmode();
  }

  // Restore the user's POCSAG settings (cap/baud/etc.) from NVS
  loadPocsagSettings();

  #include "tx_setup.h"

  /*--------------------------------------------------------------------
    Root page: POCSAG encoder (STA) or WiFi config (AP)
  ------------------------------------------------------------------*/
  server.on("/", AsyncWebRequestMethod::HTTP_GET,
    [](AsyncWebServerRequest *request) {
      if (WiFi.getMode() == WIFI_AP) {
        request->send(200, "text/html", wifiConfigPage());
        return;
      }

      String html = String(pocsag_index_html);
      html.replace("{{MSG}}", htmlEscape(msg));
      html.replace("{{CAP}}", htmlEscape(cap));
      html.replace("{{BAUD_512}}", baud == "512" ? "selected" : "");
      html.replace("{{BAUD_1200}}", baud == "1200" ? "selected" : "");
      html.replace("{{BAUD_2400}}", baud == "2400" ? "selected" : "");
      html.replace("{{FC_0}}", function_code == "0" ? "selected" : "");
      html.replace("{{FC_1}}", function_code == "1" ? "selected" : "");
      html.replace("{{FC_2}}", function_code == "2" ? "selected" : "");
      html.replace("{{FC_3}}", function_code == "3" ? "selected" : "");
      html.replace("{{DT_0}}", data_type == "0" ? "selected" : "");
      html.replace("{{DT_1}}", data_type == "1" ? "selected" : "");
      html.replace("{{DT_2}}", data_type == "2" ? "selected" : "");
      html.replace("{{DT_3}}", data_type == "3" ? "selected" : "");
      html.replace("{{MODEL_NUMERIC}}", pager_model == "numeric" ? "selected" : "");
      html.replace("{{MODEL_ENGLISH}}", pager_model == "english" ? "selected" : "");
      html.replace("{{MODEL_CHINESE}}", pager_model == "chinese" ? "selected" : "");
      html.replace("{{INVERTED}}", inverted == "1" ? "checked" : "");
      html.replace("{{REPEAT}}", htmlEscape(repeat));
      request->send(200, "text/html", html);
    }
  );

  /*--------------------------------------------------------------------
    POCSAG send route
  ------------------------------------------------------------------*/
  server.on("/pocsag", AsyncWebRequestMethod::HTTP_GET,
    [](AsyncWebServerRequest *request) {
      if (request->hasParam("msg")) {
        msg = request->getParam("msg")->value();
      }
      if (request->hasParam("cap")) {
        cap = request->getParam("cap")->value();
      }
      if (request->hasParam("baud")) {
        baud = request->getParam("baud")->value();
      }
      if (request->hasParam("function_code")) {
        function_code = request->getParam("function_code")->value();
      }
      if (request->hasParam("data_type")) {
        data_type = request->getParam("data_type")->value();
      }
      // 型号 (pager model) → 编码模式:
      //   numeric → 4-bit BCD numeric,  function 0
      //   english → 7-bit ASCII text,   function 3
      //   chinese → GB2312 + SO/SI,     function 3
      if (request->hasParam("model")) {
        pager_model = request->getParam("model")->value();
        if (pager_model == "numeric") {
          data_type = "1"; function_code = "0";
        } else if (pager_model == "english") {
          data_type = "0"; function_code = "3";
        } else {
          pager_model = "chinese";
          data_type = "3"; function_code = "3";
        }
      } else if (!request->hasParam("data_type") &&
                 !request->hasParam("function_code")) {
        // Older simplified form without a model: Chinese text default.
        data_type = "3"; function_code = "3";
      }
      if (request->hasParam("inverted")) {
        inverted = request->getParam("inverted")->value();
      }
      if (request->hasParam("repeat")) {
        repeat = request->getParam("repeat")->value();
      }

      // Persist the settings so they survive reboot
      savePocsagSettings();

      const char *dtName =
        data_type == "0" ? "字母数字" :
        data_type == "1" ? "数字" :
        data_type == "2" ? "提示音" :
        data_type == "3" ? "中文" : "字母数字";

      String html = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>发送成功 - POCSAG</title>
<style>
  :root{
    --font-size-title:28px;
    --font-size-label:20px;
    --font-size-small-label:16px;
    --color-forground:#676767;
    --color-background:#e5e5e5;
    --color-notification:#363636;
    --color-border:#5c5c5c;
    --color-normal:#FFFFFF;
    --color-error:#910000;
    --color-selected-background:#FF8800;
    --color-selected-forground:#000000;
  }
  html,body{margin:0;padding:0;font-family:'Arial',sans-serif;background:var(--color-background);}
  .container{max-width:900px;margin:0 auto;padding:20px 16px;}
  header{display:flex;align-items:center;padding:8px 20px 18px;font-size:var(--font-size-title);font-weight:400;color:var(--color-selected-forground);}
  .card{border:2px solid var(--color-border);border-radius:5px;margin:8px 0;padding:14px;background:#f1f1f1;}
  .card .hint{font-size:var(--font-size-small-label);font-weight:400;color:var(--color-forground);padding:6px 5px 2px;}
  .ok{font-size:var(--font-size-label);font-weight:600;color:var(--color-selected-forground);padding:0 5px 4px;}
  .row{display:flex;font-size:var(--font-size-small-label);color:var(--color-selected-forground);padding:4px 5px;}
  .row .k{width:150px;color:var(--color-forground);flex-shrink:0;}
  .btn{
    display:inline-flex;justify-content:center;align-items:center;
    background:var(--color-normal);color:var(--color-selected-forground);
    font-size:var(--font-size-label);font-weight:500;
    border:2px solid var(--color-border);border-radius:5px;
    padding:10px 20px;cursor:pointer;text-decoration:none;user-select:none;
  }
  .btn:hover{background:var(--color-selected-background);color:var(--color-selected-forground);}
  .btn.full{width:100%;box-sizing:border-box;}
  .btn+.btn{margin-top:8px;}
</style>
</head>
<body>
  <div class="container">
    <header>POCSAG 编码器</header>

    <div class="card">
      <div class="ok">&#10003; 发送成功</div>
      <div class="hint">POCSAG 帧已发送给寻呼机</div>
    </div>

    <div class="card">
      <div class="row"><span class="k">消息</span><span>)rawliteral" + htmlEscape(msg) + R"rawliteral(</span></div>
      <div class="row"><span class="k">地址码</span><span>)rawliteral" + htmlEscape(cap) + R"rawliteral(</span></div>
      <div class="row"><span class="k">波特率</span><span>)rawliteral" + htmlEscape(baud) + R"rawliteral(</span></div>
      <div class="row"><span class="k">型号</span><span>)rawliteral" + htmlEscape(pager_model) + R"rawliteral(</span></div>
      <div class="row"><span class="k">功能码</span><span>)rawliteral" + htmlEscape(function_code) + R"rawliteral(</span></div>
      <div class="row"><span class="k">数据类型</span><span>)rawliteral" + dtName + R"rawliteral(</span></div>
      <div class="row"><span class="k">反相</span><span>)rawliteral" + htmlEscape(inverted) + R"rawliteral(</span></div>
      <div class="row"><span class="k">重复次数</span><span>)rawliteral" + htmlEscape(repeat) + R"rawliteral(</span></div>
    </div>

    <div class="card">
      <a class="btn full" href="/pocsag">再发送一次</a>
    </div>
    <div class="card">
      <a class="btn full" href="/">返回编码器</a>
    </div>
  </div>
</body>
</html>
)rawliteral";

      request->send(200, "text/html", html);

      WebsiteDelivered = true;
      TransmitPocsag = true;

      Serial.println("---------------");
      Serial.println("POCSAG FRAME");
      Serial.print("MESSAGE: ");
      Serial.println(msg);
      Serial.print("CAPCODE: ");
      Serial.println(cap);
      Serial.print("BAUD RATE: ");
      Serial.println(baud);
      Serial.print("FUNCTION CODE: ");
      Serial.println(function_code);
      Serial.print("DATA TYPE: ");
      Serial.println(data_type);
      Serial.print("INVERTED: ");
      Serial.println(inverted);
      Serial.print("TIMES TO REPEAT: ");
      Serial.println(repeat);
      Serial.println("---------------");
    }
  );

  /*--------------------------------------------------------------------
    WiFi scan (AP mode) -> JSON list
  ------------------------------------------------------------------*/
  server.on("/wifiscan", AsyncWebRequestMethod::HTTP_GET,
    [](AsyncWebServerRequest *request) {
      int n = WiFi.scanNetworks(false, true);  // synchronous scan
      if (n < 0) n = 0;
      String json = "[";
      bool first = true;
      for (int i = 0; i < n; ++i) {
        String ssid = WiFi.SSID(i);
        if (ssid.length() == 0) continue;      // skip hidden networks
        if (!first) json += ",";
        json += "{\"ssid\":\"" + htmlEscape(ssid) +
                "\",\"rssi\":" + String(WiFi.RSSI(i)) + "}";
        first = false;
      }
      json += "]";
      WiFi.scanDelete();
      request->send(200, "application/json", json);
    }
  );

  /*--------------------------------------------------------------------
    WiFi save (AP mode) -> save + reconnect
  ------------------------------------------------------------------*/
  server.on("/wifisave", AsyncWebRequestMethod::HTTP_GET,
    [](AsyncWebServerRequest *request) {
      String ssid = request->hasParam("ssid")
                    ? request->getParam("ssid")->value() : "";
      String pass = request->hasParam("pass")
                    ? request->getParam("pass")->value() : "";
      if (ssid.length() == 0) {
        request->send(400, "text/plain", "missing ssid");
        return;
      }
      wifiMemoryAdd(ssid, pass);
      Serial.printf("Saved WiFi: %s\n", ssid.c_str());
      request->send(200, "text/plain", "saved");
      delay(300);
      ESP.restart();
    }
  );

  /*--------------------------------------------------------------------
    WiFi reset -> erase saved networks, back to AP mode
  ------------------------------------------------------------------*/
  server.on("/resetconfig", AsyncWebRequestMethod::HTTP_GET,
    [](AsyncWebServerRequest *request) {
      wifiMemoryErase();
      request->send(200, "text/plain", "erased");
      delay(300);
      ESP.restart();
    }
  );

  /*--------------------------------------------------------------------
    /blink7 diagnostic (non-blocking: toggled in loop())
  ------------------------------------------------------------------*/
  server.on("/blink7", AsyncWebRequestMethod::HTTP_GET,
    [](AsyncWebServerRequest *request) {
      gpio_reset_pin((gpio_num_t)TX_PIN);
      gpio_set_direction((gpio_num_t)TX_PIN, GPIO_MODE_OUTPUT);
      blink7Remaining = 10;
      blink7NextToggle = millis() + 500;
      blink7Active = true;
      request->send(200, "text/plain",
          "blink7 armed: GPIO" + String(TX_PIN) + " will toggle 10 times at 1 Hz");
    }
  );

  /*--------------------------------------------------------------------
    /upgrade  OTA page (FMO style, uses ElegantOTA backend)
  ------------------------------------------------------------------*/
  server.on("/upgrade", AsyncWebRequestMethod::HTTP_GET,
    [](AsyncWebServerRequest *request) {
      AsyncWebServerResponse *response =
          request->beginResponse_P(200, "text/html", ota_index_html);
      request->send(response);
    }
  );

  /*--------------------------------------------------------------------
    /testwifilost  diagnostic: force a WiFi disconnect to test the
    "9999" pager alert (simulates a real WiFi loss)
  ------------------------------------------------------------------*/
  server.on("/testwifilost", AsyncWebRequestMethod::HTTP_GET,
    [](AsyncWebServerRequest *request) {
      request->send(200, "text/plain", "Disconnecting WiFi...");
      delay(50);
      WiFi.disconnect();
      Serial.println("testwifilost: WiFi disconnected.");
    }
  );

  server.begin();
  Serial.println("HTTP server started.");
  ElegantOTA.begin(&server);
  Serial.println("OTA enabled: /upgrade");
  Serial.println("POCSAG page: /");
}

/*--------------------------------------------------------------------
  Main loop
--------------------------------------------------------------------*/

void loop() {
  ElegantOTA.loop();
  unsigned long now = millis();

  /*--------------------------------------------------------------
    WiFi-loss alert: when WiFi disconnects, send "9999" to the pager.
    3-second debounce avoids false alerts from brief glitches.
  --------------------------------------------------------------*/
  {
    static bool wifiWasConnected = false;
    static unsigned long wifiLostSince = 0;
    bool nowConnected = (WiFi.status() == WL_CONNECTED);
    if (nowConnected) {
      wifiWasConnected = true;
      wifiLostSince = 0;
    } else if (wifiWasConnected) {
      if (wifiLostSince == 0) wifiLostSince = now;
      if (now - wifiLostSince >= 3000) {
        wifiWasConnected = false;
        wifiLostSince = 0;
        Serial.println("WiFi lost! Sending '9999' alert to pager...");
        msg = "9999";
        TransmitPocsag = true;
        WebsiteDelivered = true;
      }
    }
  }

  /*--------------------------------------------------------------
    Auto-reconnect: if WiFi is down, wait 5s (so the "9999" alert fires
    first), then retry the saved networks. Blocking wifiMemoryConnect
    uses delay(200), so the scheduler and async web server keep running.
  --------------------------------------------------------------*/
  static unsigned long lastReconnect = 0;
  static unsigned long wifiLostStart = 0;
  static bool apFallbackActive = false;
  if (WiFi.status() != WL_CONNECTED && hasSavedWiFi) {
    if (apFallbackActive) {
      // 已在 AP 配网模式：每 10 秒尝试连回已保存的 WiFi；连上则关 AP 回 STA
      if (lastReconnect == 0) {
        lastReconnect = now;
      } else if (now - lastReconnect >= 10000) {
        lastReconnect = now;
        Serial.println("AP mode: retrying saved WiFi...");
        if (wifiMemoryConnect(true)) {
          apFallbackActive = false;
          wifiLostStart = 0;
          WiFi.softAPdisconnect(true);
          WiFi.mode(WIFI_STA);
          Serial.println("WiFi reconnected, AP provisioning closed.");
        }
        // 失败：AP 保持开启（AP+STA），留待下一次重试；配网页照常可用
      }
    } else {
      // 断网初期：每 5 秒重连；超时自动进 AP（原有行为）
      if (lastReconnect == 0) {
        lastReconnect = now;  // start the 5s countdown on the disconnect
      } else if (now - lastReconnect >= 5000) {
        lastReconnect = now;
        Serial.println("WiFi down, reconnecting...");
        bool ok = wifiMemoryConnect();
        Serial.println(ok ? "WiFi reconnected." : "WiFi reconnect failed, will retry.");
      }
      // WiFi 断网太久仍连不上 → 自动切到 AP 配网（WIFI_AP_FALLBACK_MS，0=关闭）
      if (WIFI_AP_FALLBACK_MS > 0) {
        if (wifiLostStart == 0) {
          wifiLostStart = now;  // remember when the outage started
        } else if (now - wifiLostStart >= WIFI_AP_FALLBACK_MS) {
          apFallbackActive = true;
          Serial.println("WiFi down too long, switching to AP provisioning...");
          setWiFiAPmode();
        }
      }
    }
  } else {
    lastReconnect = 0;  // connected or no saved WiFi: reset the countdown
    wifiLostStart = 0;
  }

  // Sleep mode
  if (ENABLE_SLEEP && (now - lastLoopCheck >= LOOP_CHECK_INTERVAL)) {
    lastLoopCheck = now;
    unsigned long timeSinceLastBeat = now - lastHeartbeatTime;
    if (timeSinceLastBeat > SLEEP_TIMEOUT) {
      Serial.println("ESP32 entering light sleep (GPIO wakeup only)...");
      server.end();
      Serial.println("HTTP server stopped.");
      WiFi.disconnect(true);
      WiFi.mode(WIFI_OFF);
      Serial.println("WiFi disconnected and powered off.");
      Serial.flush();
      delay(100);
      esp_light_sleep_start();

      Serial.println("Woke from light sleep, rebooting ESP32...");
      Serial.flush();
      delay(100);
      ESP.restart();
    }
  }

  /*--------------------------------------------------------------
    /blink7 diagnostic (non-blocking, 1 Hz)
  --------------------------------------------------------------*/
  if (blink7Active) {
    if (now >= blink7NextToggle) {
      gpio_set_level((gpio_num_t)TX_PIN, (blink7Remaining % 2) ? 1 : 0);
      blink7Remaining--;
      blink7NextToggle = now + 500;
      if (blink7Remaining <= 0) {
        blink7Active = false;
        gpio_set_level((gpio_num_t)TX_PIN, 1);
      }
    }
  }

  /*--------------------------------------------------------------
    POCSAG transmission
  --------------------------------------------------------------*/
  if (WebsiteDelivered) {
    WebsiteDelivered = false;

    if (TransmitPocsag) {
      TransmitPocsag = false;

      // Disable sleep-related interrupts during transmission
      if (ENABLE_SLEEP) {
        gpio_isr_handler_remove((gpio_num_t)SLEEP_PIN);
      }

      bool success = txPOCSAGMessage(
          static_cast<long>(cap.toInt()),
          msg.c_str(),
          baud.toInt(),
          function_code.toInt(),
          data_type.toInt(),
          inverted.toInt(),
          repeat.toInt()
      );

      if (success) {
        Serial.println("POCSAG transmission complete.");
      } else {
        Serial.println("POCSAG transmission failed.");
      }

      // Re-enable sleep after transmission
      if (ENABLE_SLEEP) {
        gpio_isr_handler_add((gpio_num_t)SLEEP_PIN, heartbeatISR, NULL);
      }
    }
  }
}
