  #include <ESP8266WiFi.h>
  #include <ESP8266WebServer.h>
  #include <EEPROM.h>
  #include <ArduinoOTA.h>
  #include <Wire.h>

#define SDA_PIN 0          // GPIO0
#define SCL_PIN 2          // GPIO2
#define INA226_ADDR 0x40   // A0, A1 до GND
#define INA226_REG_BUS_VOLTAGE 0x02

unsigned long lastSensorRead = 0;
const unsigned long SENSOR_INTERVAL = 500; // мс

  #define EEPROM_SIZE 128
  #define RELAY_PIN 3

  String ip = "";

  float voltage_1 = 0.0;
  float voltage_2 = 0.0;
  float voltage_total = 0.0;
  bool charging = true;

  const char* PASSWORD = "";
  const String  PROGRAMIN_PASSWORD = "";


  char defaultSsid[32] = "CHARGER";
  // char defaultPassword[32] = "12345678";

  ESP8266WebServer server(80);

  struct Config {
    char ssid[32];
    char password[32];
  };

  Config config;

  unsigned long buttonPressTime = 0;

  void saveConfig() {
    EEPROM.put(0, config);
    EEPROM.commit();
  }

  void loadConfig() {

    EEPROM.begin(EEPROM_SIZE);
    EEPROM.get(0, config);

    // рядки завжди закриваємо нулем, щоб strlen не вийшов за межі масиву
    config.ssid[sizeof(config.ssid) - 1] = 0;
    config.password[sizeof(config.password) - 1] = 0;

    // порожня (0x00) або ще не записана (0xFF) пам'ять
    if (config.ssid[0] == 0 || (uint8_t)config.ssid[0] == 0xFF) {
      config.ssid[0] = 0;
      config.password[0] = 0;
    }
  }

  void startServer(){
    server.on("/", handleRoot);
    server.on("/config", handleConfigPage);
    server.on("/data", handleData);

    // {charging: true, pass: "charger-2026-12"}
    server.on("/chargingOnOff", handleChargingOnOff);

    server.on("/save", []() {

      String s = server.arg("s");
      String p = server.arg("p");

      s.toCharArray(config.ssid, 32);
      p.toCharArray(config.password, 32);

      saveConfig();

      server.send(200, "text/html", "Saved. Rebooting...");

      delay(1000);
      ESP.restart();
    });

    server.begin();
  }

  void startAP() {
    WiFi.softAP(defaultSsid);
    startServer();
  }

  void connectWiFi() {

    WiFi.mode(WIFI_AP_STA);  

    if (strlen(config.ssid) == 0) {
      startAP();
      return;
    }
    // WiFi.mode(WIFI_STA);  
    WiFi.begin(config.ssid, config.password);

    int timeout = 20;

    while (WiFi.status() != WL_CONNECTED && timeout--) {
      delay(500);
    }

    if (WiFi.status() == WL_CONNECTED) {
      ip = WiFi.localIP().toString();
      startServer();
    }
    else {
      // WiFi.mode(WIFI_AP);  
      startAP();
    }
  }

bool readINA226Voltage(float &voltage) {
  Wire.beginTransmission(INA226_ADDR);
  Wire.write(INA226_REG_BUS_VOLTAGE);
  if (Wire.endTransmission() != 0) {
    return false;  // датчик не відповів
  }

  if (Wire.requestFrom((uint8_t)INA226_ADDR, (uint8_t)2) != 2) {
    return false;
  }

  uint16_t raw = (Wire.read() << 8) | Wire.read();
  voltage = raw * 0.00125f;  // 1.25 мВ на одиницю
  return true;
}

  void setup() {

    pinMode(RELAY_PIN, OUTPUT);
    digitalWrite(RELAY_PIN, HIGH); 


    loadConfig();

    connectWiFi();
    ArduinoOTA.setHostname("Charger-Device"); 
    // Пароль, який запитає Arduino IDE перед завантаженням прошивки
    ArduinoOTA.setPassword(PROGRAMIN_PASSWORD); 
    ArduinoOTA.begin();

    Wire.begin(SDA_PIN, SCL_PIN);
  }


  void loop() {
    ArduinoOTA.handle();

    server.handleClient();

    if (millis() - lastSensorRead >= SENSOR_INTERVAL) {
    lastSensorRead = millis();

    float v;
    if (readINA226Voltage(v)) {
      voltage_total = v;
    } else {
      voltage_total = 0.0;  // або залиште попереднє значення
    }

    // voltage_1 датчика немає, тому лишається 0.0
    voltage_2 = voltage_total - voltage_1;
  }

  }



  

/* ================================================================
   ЗАГАЛЬНИЙ ШАБЛОН
   HTML_HEAD       - doctype, <head>, спільні стилі (стиль ще не закритий)
   <css сторінки>  - додаткові стилі конкретної сторінки
   HTML_BODY_OPEN  - закриває <style>, відкриває <body> і контейнер
   <вміст>         - внутрощі сторінки
   </div> <script>js сторінки</script> </body></html>
   ================================================================ */

const char HTML_HEAD[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="uk"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Зарядний пристрій</title>
<style>
:root{--bg:#161a22;--panel:#1e242f;--line:#2f3745;--ink:#eef1f5;--dim:#8d97a8;--amber:#ffb703;--red:#ff6b5e;--green:#5fd38d}
*{box-sizing:border-box}
html,body{margin:0}
body{background:var(--bg);color:var(--ink);font-family:system-ui,-apple-system,"Segoe UI",Roboto,Arial,sans-serif;min-height:100vh;display:flex;justify-content:center;padding:20px 16px 32px}
.app{width:100%;max-width:420px}
.top{display:flex;align-items:center;justify-content:space-between;margin-bottom:28px}
h1{font-size:18px;font-weight:600;margin:0}
label{display:block;font-size:14px;color:var(--dim);margin-bottom:6px}
input[type=text],input[type=password]{width:100%;font:inherit;font-size:16px;padding:12px;border-radius:10px;border:1px solid var(--line);background:var(--bg);color:var(--ink)}
.btn{width:100%;font:inherit;font-size:16px;font-weight:600;padding:13px;border-radius:12px;border:2px solid var(--amber);background:var(--amber);color:#2a1d00;cursor:pointer}
.btn:active{opacity:.9}
.btn.ghost{background:transparent;border-color:var(--line);color:var(--ink)}
.msg{min-height:20px;margin:10px 0 0;font-size:14px;color:var(--red);text-align:center}
.link{display:block;margin-top:24px;text-align:center;color:var(--dim);font-size:15px}
.link:hover{color:var(--ink)}
:focus-visible{outline:3px solid #7db4ff;outline-offset:2px}
)rawliteral";

const char HTML_BODY_OPEN[] PROGMEM = R"rawliteral(</style></head><body><div class="app">)rawliteral";

/* Відправка сторінки частинами, щоб не збирати великий String в RAM.
   css та js можна передати nullptr. */
void sendPage(PGM_P css, PGM_P body, PGM_P js = nullptr) {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, F("text/html; charset=utf-8"), "");
  server.sendContent_P(HTML_HEAD);
  if (css) server.sendContent_P(css);
  server.sendContent_P(HTML_BODY_OPEN);
  server.sendContent_P(body);
  server.sendContent_P(PSTR("</div>"));
  if (js) {
    server.sendContent_P(PSTR("<script>"));
    server.sendContent_P(js);
    server.sendContent_P(PSTR("</script>"));
  }
  server.sendContent_P(PSTR("</body></html>"));
  server.sendContent("");  // завершення відповіді
}

/* ================================================================
   ГОЛОВНА СТОРІНКА  "/"
   ================================================================ */

const char INDEX_CSS[] PROGMEM = R"rawliteral(
.status{font-size:13px;color:var(--dim);display:flex;align-items:center;gap:8px}
.dot{width:9px;height:9px;border-radius:50%;background:var(--dim)}
.dot.ok{background:var(--green)}
.dot.err{background:var(--red)}
.hero{text-align:center;margin-bottom:28px}
.battery{position:relative;width:168px;height:80px;margin:0 auto 20px;border:4px solid var(--dim);border-radius:14px;padding:5px;transition:border-color .3s}
.battery::after{content:"";position:absolute;right:-14px;top:22px;width:9px;height:26px;background:var(--dim);border-radius:0 5px 5px 0;transition:background .3s}
.fill{position:relative;height:100%;border-radius:6px;background:var(--panel);overflow:hidden}
.fill::before{content:"";position:absolute;top:0;bottom:0;left:0;width:0;background:repeating-linear-gradient(115deg,var(--amber) 0 14px,#ffd35c 14px 28px);background-size:200% 100%}
.bolt{position:absolute;inset:0;display:flex;align-items:center;justify-content:center;font-size:34px;opacity:.35;filter:grayscale(1);transition:opacity .3s}
.on .battery{border-color:var(--amber)}
.on .battery::after{background:var(--amber)}
.on .fill::before{animation:charge 2.2s ease-in-out infinite,stripes 1s linear infinite}
.on .bolt{opacity:1;filter:none;animation:pulse 1.1s ease-in-out infinite}
@keyframes charge{0%{width:8%}100%{width:100%}}
@keyframes stripes{to{background-position:56px 0}}
@keyframes pulse{50%{transform:scale(1.18)}}
.total{font-size:52px;font-weight:700;line-height:1;letter-spacing:-1px;font-variant-numeric:tabular-nums}
.total small{font-size:22px;font-weight:500;color:var(--dim);margin-left:4px}
.total-label{margin-top:8px;font-size:14px;color:var(--dim)}
.cells{display:grid;grid-template-columns:1fr 1fr;border:1px solid var(--line);border-radius:14px;margin-bottom:24px}
.cell{padding:16px 18px}
.cell+.cell{border-left:1px solid var(--line)}
.cell .label{font-size:14px;color:var(--dim);margin-bottom:6px}
.cell .val{font-size:28px;font-weight:600;font-variant-numeric:tabular-nums}
.cell .val small{font-size:15px;font-weight:500;color:var(--dim);margin-left:3px}
.toggle{width:100%;border:2px solid var(--line);background:var(--panel);color:var(--ink);font:inherit;font-size:18px;font-weight:600;padding:16px;border-radius:14px;cursor:pointer;transition:background .2s,border-color .2s,color .2s}
.toggle:hover{border-color:var(--dim)}
.toggle:disabled{opacity:.6;cursor:wait}
.on .toggle{background:var(--amber);border-color:var(--amber);color:#2a1d00}
.modal{position:fixed;inset:0;background:rgba(10,12,16,.75);display:flex;align-items:center;justify-content:center;padding:16px}
.modal[hidden]{display:none}
.box{width:100%;max-width:340px;background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:22px}
.box h2{margin:0 0 14px;font-size:18px}
.box .perr{min-height:20px;margin:8px 0 12px;font-size:14px;color:var(--red)}
.box .row{display:flex;gap:10px;justify-content:flex-end}
.box .btn{width:auto;padding:10px 18px;font-size:15px}
@media (prefers-reduced-motion:reduce){.on .fill::before{animation:none;width:100%}.on .bolt{animation:none}}
)rawliteral";

const char INDEX_BODY[] PROGMEM = R"rawliteral(
<div class="top">
  <h1>Зарядний пристрій</h1>
  <div class="status"><span class="dot" id="dot"></span><span id="st">з'єднання…</span></div>
</div>
<div class="hero">
  <div class="battery"><div class="fill"><div class="bolt">⚡</div></div></div>
  <div class="total"><span id="vt">--</span><small>В</small></div>
  <div class="total-label">Загальна напруга</div>
</div>
<div class="cells">
  <div class="cell"><div class="label">Акумулятор 1</div><div class="val"><span id="v1">--</span><small>В</small></div></div>
  <div class="cell"><div class="label">Акумулятор 2</div><div class="val"><span id="v2">--</span><small>В</small></div></div>
</div>
<button class="toggle" id="btn" type="button">Зарядка: OFF</button>
<p class="msg" id="msg"></p>
<a class="link" href="/config">Налаштування WiFi</a>

<div class="modal" id="modal" hidden>
  <form class="box" id="pf">
    <h2>Введіть пароль</h2>
    <input id="pw" type="password" autocomplete="current-password" aria-label="Пароль">
    <p class="perr" id="perr"></p>
    <div class="row">
      <button type="button" class="btn ghost" id="pc">Скасувати</button>
      <button type="submit" class="btn">Підтвердити</button>
    </div>
  </form>
</div>
)rawliteral";

const char INDEX_JS[] PROGMEM = R"rawliteral(
(function(){
  var $=function(id){return document.getElementById(id);};
  var charging=false,busy=false;

  function setCharging(v){
    charging=(v===true||v===1||v==="1"||v==="true");
    document.querySelector('.app').classList.toggle('on',charging);
    $('btn').textContent=charging?'Зарядка: ON':'Зарядка: OFF';
  }
  function setOnline(ok){
    $('dot').className='dot '+(ok?'ok':'err');
    $('st').textContent=ok?"на зв'язку":"немає зв'язку";
  }

  function load(){
    fetch('/data').then(function(r){return r.json();}).then(function(d){
      $('v1').textContent=d.voltage_1;
      $('v2').textContent=d.voltage_2;
      $('vt').textContent=d.voltage_total;
      if(!busy)setCharging(d.charging);
      setOnline(true);
    }).catch(function(){
      setOnline(false);
    }).then(function(){
      setTimeout(load,3000);
    });
  }

  function getPass(){try{return localStorage.getItem('pass');}catch(e){return null;}}
  function savePass(p){try{localStorage.setItem('pass',p);}catch(e){}}
  function clearPass(){try{localStorage.removeItem('pass');}catch(e){}}

  function askPass(wrong,cb){
    var modal=$('modal'),pw=$('pw');
    $('perr').textContent=wrong?'Невірний пароль. Спробуйте ще раз.':'';
    pw.value='';
    modal.hidden=false;
    pw.focus();
    $('pf').onsubmit=function(e){
      e.preventDefault();
      if(!pw.value)return;
      modal.hidden=true;
      cb(pw.value);
    };
    $('pc').onclick=function(){modal.hidden=true;cb(null);};
  }

  function send(pass){
    busy=true;
    $('btn').disabled=true;
    $('msg').textContent='';
    fetch('/chargingOnOff',{
      method:'POST',
      headers:{'Content-Type':'application/x-www-form-urlencoded'},
      body:'charging='+(!charging)+'&pass='+encodeURIComponent(pass)
    }).then(function(r){
      if(r.status===401){
        clearPass();
        askPass(true,function(np){if(np!==null)send(np);});
        return;
      }
      if(!r.ok)throw new Error('http '+r.status);
      return r.json().then(function(d){
        savePass(pass);
        setCharging(d.charging);
      });
    }).catch(function(){
      $('msg').textContent='Не вдалося надіслати команду';
    }).then(function(){
      busy=false;
      $('btn').disabled=false;
    });
  }

  $('btn').onclick=function(){
    var p=getPass();
    if(p){send(p);}
    else{askPass(false,function(np){if(np!==null)send(np);});}
  };

  load();
})();
)rawliteral";

/* ================================================================
   СТОРІНКА НАЛАШТУВАННЯ WIFI  "/config"
   ================================================================ */

const char CONFIG_CSS[] PROGMEM = R"rawliteral(
form{display:flex;flex-direction:column;gap:18px}
.r{display:flex;align-items:center;gap:8px}
.r input{width:18px;height:18px;margin:0;cursor:pointer}
.r label{margin:0;color:var(--ink);cursor:pointer}
)rawliteral";

const char CONFIG_BODY[] PROGMEM = R"rawliteral(
<div class="top"><h1>Налаштування WiFi</h1></div>
<form action="/save">
  <div>
    <label for="ssid">Назва мережі (SSID)</label>
    <input type="text" id="ssid" name="s" placeholder="Назва мережі" autocomplete="off" required>
  </div>
  <div>
    <label for="pass">Пароль</label>
    <input type="password" id="pass" name="p" placeholder="Пароль" autocomplete="off">
  </div>
  <div class="r">
    <input type="checkbox" id="sp">
    <label for="sp">Показати пароль</label>
  </div>
  <button class="btn" type="submit">Зберегти</button>
</form>
<a class="link" href="/">На головну</a>
)rawliteral";

const char CONFIG_JS[] PROGMEM = R"rawliteral(
document.getElementById('sp').onchange=function(){
  document.getElementById('pass').type=this.checked?'text':'password';
};
)rawliteral";

/* ================================================================
   ОБРОБНИКИ
   ================================================================ */

void handleRoot()       { sendPage(INDEX_CSS,  INDEX_BODY,  INDEX_JS);  }
void handleConfigPage() { sendPage(CONFIG_CSS, CONFIG_BODY, CONFIG_JS); }


  void handleChargingOnOff() {
    if (server.arg("pass") != PASSWORD) {
      server.send(401, "application/json", "{\"error\":\"wrong password\"}");
      return;
    }

    String c = server.arg("charging");
    if (c != "true" && c != "false") {
      server.send(400, "application/json", "{\"error\":\"charging must be true or false\"}");
      return;
    }

    charging = (c == "true");
    digitalWrite(RELAY_PIN, charging ? HIGH : LOW);

    String data = "{\"charging\":";
    data += charging ? "true" : "false";
    data += "}";
    server.send(200, "application/json", data);
  }


  void handleData() {

    String data = "{";
      data += "\"voltage_1\":\""  + String(voltage_1)  + "\",";
      data += "\"voltage_2\":\""  + String(voltage_2)  + "\",";
      data += "\"voltage_total\":\"" + String(voltage_total) + "\",";   // <- додай кому
      data += "\"charging\":" + String(charging ? "true" : "false");   // <- нормальний bool
      data += "}";

    server.send(200, "application/json", data);
  }


  