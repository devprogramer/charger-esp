#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <EEPROM.h>
#include <ArduinoOTA.h>
#include <Wire.h>

/* ================================================================
   НАЛАШТУВАННЯ
   ================================================================ */

#define SDA_PIN 0          // GPIO0
#define SCL_PIN 2          // GPIO2
#define INA226_ADDR 0x40   // A0, A1 до GND
#define INA226_REG_BUS_VOLTAGE 0x02

#define EEPROM_SIZE 128
#define RELAY_PIN 3

const unsigned long SENSOR_INTERVAL = 500;                // мс

// значення за замовчуванням (поки нічого не збережено в EEPROM)
const float DEFAULT_MIN_VOLTAGE  = 26.2;   // нижче цього зарядка вмикається сама
const float DEFAULT_FULL_VOLTAGE = 29.2;   // повний заряд, старт балансування
const uint32_t DEFAULT_BALANCE_MIN = 10;   // хвилин

// допустимі межі для налаштувань з вебморди
const float LIMIT_V_LOW  = 10.0;
const float LIMIT_V_HIGH = 40.0;
const float MIN_V_GAP    = 0.5;            // мінімальна різниця між верхньою і нижньою межею
const uint32_t LIMIT_BAL_MIN_MINUTES = 1;
const uint32_t LIMIT_BAL_MAX_MINUTES = 240;

const char* PASSWORD = "";
const char* PROGRAMIN_PASSWORD = "";

char defaultSsid[32] = "CHARGER";

/* ================================================================
   СТАН
   ================================================================ */

String ip = "";

float voltage_1 = 0.0;
float voltage_2 = 0.0;
float voltage_total = 0.0;

// поточні (змінні) параметри
float minVoltage  = DEFAULT_MIN_VOLTAGE;
float fullVoltage = DEFAULT_FULL_VOLTAGE;
unsigned long balanceTimeMs = DEFAULT_BALANCE_MIN * 60UL * 1000UL;

bool charging = true;
bool balancing = false;
bool sensorOk = false;

unsigned long lastSensorRead = 0;
unsigned long balanceStart = 0;

ESP8266WebServer server(80);

struct Config {
  char ssid[32];
  char password[32];
};

Config config;

// параметри зарядки лежать в EEPROM одразу після Config
struct Settings {
  uint32_t magic;
  float minV;
  float fullV;
  uint32_t balMin;
};

const uint32_t SETTINGS_MAGIC = 0xC4A29E01;
const int SETTINGS_ADDR = sizeof(Config);   // 64

unsigned long balanceLeftSec() {
  if (!balancing) return 0;
  unsigned long passed = millis() - balanceStart;
  if (passed >= balanceTimeMs) return 0;
  return (balanceTimeMs - passed) / 1000;
}

bool manualAllowed() {
  if (!sensorOk) return true;   // датчика немає: не блокуємо ручне керування
  return voltage_total > minVoltage && voltage_total < fullVoltage;
}

/* ================================================================
   EEPROM
   ================================================================ */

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

bool settingsValid(float minV, float fullV, uint32_t balMin) {
  if (isnan(minV) || isnan(fullV)) return false;
  if (minV < LIMIT_V_LOW || minV > LIMIT_V_HIGH) return false;
  if (fullV < LIMIT_V_LOW || fullV > LIMIT_V_HIGH) return false;
  if (fullV - minV < MIN_V_GAP) return false;
  if (balMin < LIMIT_BAL_MIN_MINUTES || balMin > LIMIT_BAL_MAX_MINUTES) return false;
  return true;
}

void saveSettings() {
  Settings s;
  s.magic  = SETTINGS_MAGIC;
  s.minV   = minVoltage;
  s.fullV  = fullVoltage;
  s.balMin = balanceTimeMs / 60000UL;
  EEPROM.put(SETTINGS_ADDR, s);
  EEPROM.commit();
}

// викликати після loadConfig() (там стартує EEPROM)
void loadSettings() {
  Settings s;
  EEPROM.get(SETTINGS_ADDR, s);

  if (s.magic == SETTINGS_MAGIC && settingsValid(s.minV, s.fullV, s.balMin)) {
    minVoltage = s.minV;
    fullVoltage = s.fullV;
    balanceTimeMs = (unsigned long)s.balMin * 60UL * 1000UL;
  }
  // інакше лишаються значення за замовчуванням
}

/* ================================================================
   ДАТЧИК INA226
   ================================================================ */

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

/* ================================================================
   ЗАГАЛЬНИЙ ШАБЛОН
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
input[type=text],input[type=password],input[type=number]{width:100%;font:inherit;font-size:16px;padding:12px;border-radius:10px;border:1px solid var(--line);background:var(--bg);color:var(--ink)}
.btn{width:100%;font:inherit;font-size:16px;font-weight:600;padding:13px;border-radius:12px;border:2px solid var(--amber);background:var(--amber);color:#2a1d00;cursor:pointer}
.btn:active{opacity:.9}
.btn:disabled{opacity:.6;cursor:wait}
.btn.ghost{background:transparent;border-color:var(--line);color:var(--ink)}
.msg{min-height:20px;margin:10px 0 0;font-size:14px;color:var(--red);text-align:center}
.msg.ok{color:var(--green)}
.link{display:block;margin-top:24px;text-align:center;color:var(--dim);font-size:15px}
.link:hover{color:var(--ink)}
:focus-visible{outline:3px solid #7db4ff;outline-offset:2px}
)rawliteral";

const char HTML_BODY_OPEN[] PROGMEM = R"rawliteral(</style></head><body><div class="app">)rawliteral";

/* Відправка PROGMEM-рядка маленькими порціями, щоб не переповнити буфер TCP */
void sendChunked(PGM_P p) {
  const size_t CHUNK = 512;
  size_t len = strlen_P(p);
  char buf[CHUNK];
  while (len > 0) {
    size_t n = len > CHUNK ? CHUNK : len;
    memcpy_P(buf, p, n);
    server.sendContent(buf, n);
    p += n;
    len -= n;
    yield();
  }
}

void sendPage(PGM_P css, PGM_P body, PGM_P js = nullptr) {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, F("text/html; charset=utf-8"), "");
  sendChunked(HTML_HEAD);
  if (css) sendChunked(css);
  sendChunked(HTML_BODY_OPEN);
  sendChunked(body);
  server.sendContent_P(PSTR("</div>"));
  if (js) {
    server.sendContent_P(PSTR("<script>"));
    sendChunked(js);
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
.soc{margin:18px auto 0;max-width:260px}
.soc-top{display:flex;justify-content:space-between;align-items:baseline;margin-bottom:6px}
.soc-top span:first-child{font-size:14px;color:var(--dim)}
.soc-val{font-size:22px;font-weight:700;font-variant-numeric:tabular-nums}
.soc-bar{height:8px;border-radius:4px;background:var(--line);overflow:hidden}
.soc-bar i{display:block;height:100%;width:0;background:var(--green);border-radius:4px;transition:width .6s ease,background .3s}
.soc-bar i.low{background:var(--red)}
.soc-bar i.mid{background:var(--amber)}
.cells{display:grid;grid-template-columns:1fr 1fr;border:1px solid var(--line);border-radius:14px;margin-bottom:24px}
.cell{padding:16px 18px}
.cell+.cell{border-left:1px solid var(--line)}
.cell .label{font-size:14px;color:var(--dim);margin-bottom:6px}
.cell .val{font-size:28px;font-weight:600;font-variant-numeric:tabular-nums}
.cell .val small{font-size:15px;font-weight:500;color:var(--dim);margin-left:3px}
.bal{display:none;align-items:center;gap:16px;border:1px solid var(--green);border-radius:14px;padding:16px 18px;margin-bottom:24px;background:var(--panel);animation:glow 2s ease-in-out infinite}
.show-bal .bal{display:flex}
.ring{position:relative;width:84px;height:84px;flex:none}
.ring svg{width:84px;height:84px;transform:rotate(-90deg)}
.ring circle{fill:none;stroke-width:6}
.ring .bg{stroke:var(--line)}
.ring .fg{stroke:var(--green);stroke-linecap:round;stroke-dasharray:213.63;stroke-dashoffset:0;transition:stroke-dashoffset 1s linear}
.ring .t{position:absolute;inset:0;display:flex;align-items:center;justify-content:center;font-size:18px;font-weight:700;font-variant-numeric:tabular-nums}
.bal-info{flex:1;min-width:0}
.bal-title{font-size:16px;font-weight:600;color:var(--green);margin-bottom:4px}
.bal-sub{font-size:13px;color:var(--dim);margin-bottom:12px;line-height:1.35}
.viz{display:flex;gap:5px;align-items:flex-end;height:34px}
.viz i{flex:1;border-radius:3px;background:var(--green);height:30%;animation:eq 1.8s ease-in-out infinite}
.viz i:nth-child(1){animation-delay:0s}
.viz i:nth-child(2){animation-delay:-.25s}
.viz i:nth-child(3){animation-delay:-.5s}
.viz i:nth-child(4){animation-delay:-.75s}
.viz i:nth-child(5){animation-delay:-1s}
.viz i:nth-child(6){animation-delay:-1.25s}
.viz i:nth-child(7){animation-delay:-1.5s}
.viz i:nth-child(8){animation-delay:-1.75s}
@keyframes eq{0%,100%{height:25%;opacity:.5}50%{height:100%;opacity:1}}
@keyframes glow{50%{box-shadow:0 0 18px rgba(95,211,141,.25)}}
.toggle{width:100%;border:2px solid var(--line);background:var(--panel);color:var(--ink);font:inherit;font-size:18px;font-weight:600;padding:16px;border-radius:14px;cursor:pointer;transition:background .2s,border-color .2s,color .2s}
.toggle:hover{border-color:var(--dim)}
.toggle:disabled{opacity:.6;cursor:wait}
.on .toggle{background:var(--amber);border-color:var(--amber);color:#2a1d00}
.set{margin-top:28px;border:1px solid var(--line);border-radius:14px;padding:18px;background:var(--panel)}
.set h2{margin:0 0 16px;font-size:16px;font-weight:600}
.fld{margin-bottom:14px}
.modal{position:fixed;inset:0;background:rgba(10,12,16,.75);display:flex;align-items:center;justify-content:center;padding:16px}
.modal[hidden]{display:none}
.box{width:100%;max-width:340px;background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:22px}
.box h2{margin:0 0 14px;font-size:18px}
.box .perr{min-height:20px;margin:8px 0 12px;font-size:14px;color:var(--red)}
.box .row{display:flex;gap:10px;justify-content:flex-end}
.box .btn{width:auto;padding:10px 18px;font-size:15px}
@media (prefers-reduced-motion:reduce){.on .fill::before{animation:none;width:100%}.on .bolt{animation:none}.bal,.viz i{animation:none}}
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
  <div class="soc">
    <div class="soc-top"><span>Заряд (LiFePO4)</span><span class="soc-val"><span id="pc">--</span>%</span></div>
    <div class="soc-bar"><i id="pb"></i></div>
  </div>
</div>
<div class="cells">
  <div class="cell"><div class="label">Акумулятор 1</div><div class="val"><span id="v1">--</span><small>В</small></div></div>
  <div class="cell"><div class="label">Акумулятор 2</div><div class="val"><span id="v2">--</span><small>В</small></div></div>
</div>
<div class="bal" id="bal">
  <div class="ring">
    <svg viewBox="0 0 84 84"><circle class="bg" cx="42" cy="42" r="34"/><circle class="fg" id="rf" cx="42" cy="42" r="34"/></svg>
    <div class="t" id="bt">10:00</div>
  </div>
  <div class="bal-info">
    <div class="bal-title">Балансування</div>
    <div class="bal-sub">Повний заряд досягнуто. Зарядка вимкнеться після завершення таймера.</div>
    <div class="viz"><i></i><i></i><i></i><i></i><i></i><i></i><i></i><i></i></div>
  </div>
</div>
<button class="toggle" id="btn" type="button">Зарядка: OFF</button>
<p class="msg" id="msg"></p>

<div class="set">
  <h2>Параметри зарядки</h2>
  <div class="fld">
    <label for="smin">Нижня межа, В (нижче — зарядка вмикається сама)</label>
    <input id="smin" type="number" inputmode="decimal" step="0.1" min="10" max="40" placeholder="--">
  </div>
  <div class="fld">
    <label for="sfull">Верхня межа, В (повний заряд, старт балансування)</label>
    <input id="sfull" type="number" inputmode="decimal" step="0.1" min="10" max="40" placeholder="--">
  </div>
  <div class="fld">
    <label for="sbal">Час балансування, хв</label>
    <input id="sbal" type="number" inputmode="numeric" step="1" min="1" max="240" placeholder="--">
  </div>
  <button class="btn" id="sbtn" type="button">Зберегти параметри</button>
  <p class="msg" id="smsg"></p>
</div>

<a class="link" href="/config">Налаштування WiFi</a>

<div class="modal" id="modal" hidden>
  <form class="box" id="pf">
    <h2>Введіть пароль</h2>
    <input id="pw" type="password" autocomplete="current-password" aria-label="Пароль">
    <p class="perr" id="perr"></p>
    <div class="row">
      <button type="button" class="btn ghost" id="pcancel">Скасувати</button>
      <button type="submit" class="btn">Підтвердити</button>
    </div>
  </form>
</div>
)rawliteral";

const char INDEX_JS[] PROGMEM = R"rawliteral(
(function(){
  var $=function(id){return document.getElementById(id);};
  var charging=false,busy=false,setBusy=false,filled=false;

  /* ---- відсоток заряду LiFePO4 ---- */
  var CELLS=8;
  var SOC=[[2.50,0],[3.00,5],[3.20,10],[3.22,20],[3.25,30],[3.26,40],[3.27,50],
           [3.30,60],[3.32,70],[3.35,80],[3.40,90],[3.50,95],[3.65,100]];

  function calcSoc(vt){
    var c=vt/CELLS;
    if(c<=SOC[0][0])return 0;
    for(var i=1;i<SOC.length;i++){
      if(c<=SOC[i][0]){
        var a=SOC[i-1],b=SOC[i];
        return a[1]+(b[1]-a[1])*(c-a[0])/(b[0]-a[0]);
      }
    }
    return 100;
  }
  function setSoc(vt){
    if(!(vt>0)){
      $('pc').textContent='--';
      $('pb').style.width='0';
      return;
    }
    var p=Math.round(calcSoc(vt));
    $('pc').textContent=p;
    var bar=$('pb');
    bar.style.width=p+'%';
    bar.className=p<20?'low':(p<50?'mid':'');
  }

  /* ---- балансування ---- */
  var balLeft=0,balTotal=600,balOn=false;

  function renderBal(){
    var m=Math.floor(balLeft/60),s=balLeft%60;
    $('bt').textContent=m+':'+(s<10?'0':'')+s;
    $('rf').style.strokeDashoffset=213.63*(1-balLeft/balTotal);
  }
  function setBal(on,left,total){
    balOn=on;
    if(total)balTotal=+total;
    balLeft=+left||0;
    document.querySelector('.app').classList.toggle('show-bal',on);
    renderBal();
  }
  setInterval(function(){
    if(balOn&&balLeft>0){balLeft--;renderBal();}
  },1000);

  /* ---- стан ---- */
  function setCharging(v){
    charging=(v===true||v===1||v==="1"||v==="true");
    document.querySelector('.app').classList.toggle('on',charging);
    $('btn').textContent=charging?'Зарядка: ON':'Зарядка: OFF';
  }
  function setOnline(ok){
    $('dot').className='dot '+(ok?'ok':'err');
    $('st').textContent=ok?"на зв'язку":"немає зв'язку";
  }

  /* ---- поля параметрів ---- */
  function fillSettings(vmin,vmax,balSec){
    $('smin').value=parseFloat(vmin);
    $('sfull').value=parseFloat(vmax);
    $('sbal').value=Math.round(parseFloat(balSec)/60);
  }

  function load(){
    fetch('/data').then(function(r){return r.json();}).then(function(d){
      $('v1').textContent=d.voltage_1;
      $('v2').textContent=d.voltage_2;
      $('vt').textContent=d.voltage_total;
      setSoc(parseFloat(d.voltage_total));
      if(!busy)setCharging(d.charging);
      setBal(d.balancing===true,d.balance_left,d.balance_total);
      if(!filled){
        // поля заповнюємо лише один раз, щоб не затирати те, що користувач редагує
        fillSettings(d.v_min,d.v_max,d.balance_total);
        filled=true;
      }
      if(!busy){
        var ok=(d.manual_allowed===true);
        $('btn').disabled=!ok;
        $('msg').textContent=ok?'':'Ручне керування доступне при '+parseFloat(d.v_min)+'–'+parseFloat(d.v_max)+' В';
      }
      setOnline(true);
    }).catch(function(){
      setOnline(false);
    }).then(function(){
      setTimeout(load,3000);
    });
  }

  /* ---- пароль ---- */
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
    $('pcancel').onclick=function(){modal.hidden=true;cb(null);};
  }

  /* ---- спільна відправка команди з паролем ----
     cb(status, data): 200 = успіх, null = скасовано користувачем,
     0 = помилка мережі, інше = HTTP-код помилки */
  function authPost(url,params,cb){
    function go(pass){
      fetch(url,{
        method:'POST',
        headers:{'Content-Type':'application/x-www-form-urlencoded'},
        body:params+'&pass='+encodeURIComponent(pass)
      }).then(function(r){
        if(r.status===401){
          clearPass();
          askPass(true,function(np){if(np!==null)go(np);else cb(null);});
          return;
        }
        return r.json().then(function(d){return d;},function(){return null;}).then(function(d){
          if(r.ok)savePass(pass);
          cb(r.ok?200:r.status,d);
        });
      }).catch(function(){
        cb(0,null);
      });
    }
    var p=getPass();
    if(p)go(p);
    else askPass(false,function(np){if(np!==null)go(np);else cb(null);});
  }

  /* ---- вмикання/вимикання зарядки ---- */
  $('btn').onclick=function(){
    busy=true;
    $('btn').disabled=true;
    $('msg').textContent='';
    authPost('/chargingOnOff','charging='+(!charging),function(st,d){
      if(st===200){
        setCharging(d.charging);
        setBal(false,0);
      }else if(st===409){
        $('msg').textContent='Напруга поза межами: керування недоступне';
      }else if(st!==null){
        $('msg').textContent='Не вдалося надіслати команду';
      }
      busy=false;
      $('btn').disabled=false;
    });
  };

  /* ---- збереження параметрів ---- */
  function smsg(text,ok){
    var m=$('smsg');
    m.textContent=text;
    m.className=ok?'msg ok':'msg';
  }

  $('sbtn').onclick=function(){
    if(setBusy)return;
    var vmin=$('smin').value.replace(',','.'),
        vfull=$('sfull').value.replace(',','.'),
        bal=$('sbal').value;
    if(vmin===''||vfull===''||bal===''){
      smsg('Заповніть усі поля',false);
      return;
    }
    setBusy=true;
    $('sbtn').disabled=true;
    smsg('',false);
    authPost('/settings',
      'min='+encodeURIComponent(vmin)+'&full='+encodeURIComponent(vfull)+'&bal='+encodeURIComponent(bal),
      function(st,d){
        if(st===200){
          fillSettings(d.v_min,d.v_max,d.balance_total);
          setBal(d.balancing===true,d.balance_left,d.balance_total);
          smsg('Збережено',true);
        }else if(st===400){
          smsg((d&&d.error)?d.error:'Невірні значення',false);
        }else if(st!==null){
          smsg('Не вдалося зберегти',false);
        }
        setBusy=false;
        $('sbtn').disabled=false;
      });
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

  if (!manualAllowed()) {
    server.send(409, "application/json", "{\"error\":\"voltage out of range\"}");
    return;
  }

  charging = (c == "true");
  balancing = false;   // ручне перемикання скидає балансування
  digitalWrite(RELAY_PIN, charging ? HIGH : LOW);

  String data = "{\"charging\":";
  data += charging ? "true" : "false";
  data += "}";
  server.send(200, "application/json", data);
}

String settingsJson() {
  String data = "{";
  data += "\"v_min\":\"" + String(minVoltage, 2) + "\",";
  data += "\"v_max\":\"" + String(fullVoltage, 2) + "\",";
  data += "\"balance_total\":" + String(balanceTimeMs / 1000) + ",";
  data += "\"balancing\":" + String(balancing ? "true" : "false") + ",";
  data += "\"balance_left\":" + String(balanceLeftSec());
  data += "}";
  return data;
}

void handleSettings() {
  if (server.arg("pass") != PASSWORD) {
    server.send(401, "application/json", "{\"error\":\"wrong password\"}");
    return;
  }

  String sMin  = server.arg("min");
  String sFull = server.arg("full");
  String sBal  = server.arg("bal");
  sMin.replace(',', '.');
  sFull.replace(',', '.');
  sMin.trim();
  sFull.trim();
  sBal.trim();

  if (sMin.length() == 0 || sFull.length() == 0 || sBal.length() == 0) {
    server.send(400, "application/json; charset=utf-8", "{\"error\":\"Заповніть усі поля\"}");
    return;
  }

  float newMin  = sMin.toFloat();
  float newFull = sFull.toFloat();
  long  newBal  = sBal.toInt();

  if (newMin < LIMIT_V_LOW || newMin > LIMIT_V_HIGH ||
      newFull < LIMIT_V_LOW || newFull > LIMIT_V_HIGH) {
    server.send(400, "application/json; charset=utf-8", "{\"error\":\"Напруга має бути від 10 до 40 В\"}");
    return;
  }
  if (newFull - newMin < MIN_V_GAP) {
    server.send(400, "application/json; charset=utf-8", "{\"error\":\"Верхня межа має бути більшою за нижню мінімум на 0.5 В\"}");
    return;
  }
  if (newBal < (long)LIMIT_BAL_MIN_MINUTES || newBal > (long)LIMIT_BAL_MAX_MINUTES) {
    server.send(400, "application/json; charset=utf-8", "{\"error\":\"Час балансування: від 1 до 240 хвилин\"}");
    return;
  }

  minVoltage = newMin;
  fullVoltage = newFull;
  balanceTimeMs = (unsigned long)newBal * 60UL * 1000UL;
  saveSettings();

  server.send(200, "application/json", settingsJson());
}

void handleData() {
  String data = "{";
  data += "\"voltage_1\":\""  + String(voltage_1)  + "\",";
  data += "\"voltage_2\":\""  + String(voltage_2)  + "\",";
  data += "\"voltage_total\":\"" + String(voltage_total) + "\",";
  data += "\"charging\":" + String(charging ? "true" : "false") + ",";
  data += "\"balancing\":" + String(balancing ? "true" : "false") + ",";
  data += "\"balance_left\":" + String(balanceLeftSec()) + ",";
  data += "\"manual_allowed\":" + String(manualAllowed() ? "true" : "false") + ",";
  data += "\"v_min\":\"" + String(minVoltage, 2) + "\",";
  data += "\"v_max\":\"" + String(fullVoltage, 2) + "\",";
  data += "\"balance_total\":" + String(balanceTimeMs / 1000);
  data += "}";

  server.send(200, "application/json", data);
}

/* ================================================================
   WIFI ТА СЕРВЕР
   ================================================================ */

void startServer() {
  server.on("/", handleRoot);
  server.on("/config", handleConfigPage);
  server.on("/data", handleData);
  server.on("/chargingOnOff", handleChargingOnOff);
  server.on("/settings", handleSettings);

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

  WiFi.begin(config.ssid, config.password);

  int timeout = 20;
  while (WiFi.status() != WL_CONNECTED && timeout--) {
    delay(500);
  }

  if (WiFi.status() == WL_CONNECTED) {
    ip = WiFi.localIP().toString();
    startServer();
  } else {
    startAP();
  }
}

/* ================================================================
   SETUP / LOOP
   ================================================================ */

void setup() {
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH);

  Wire.begin(SDA_PIN, SCL_PIN);

  loadConfig();      // тут стартує EEPROM
  loadSettings();    // межі напруги і час балансування
  connectWiFi();

  ArduinoOTA.setHostname("Charger-Device");
  ArduinoOTA.setPassword(PROGRAMIN_PASSWORD);
  ArduinoOTA.begin();
}

void loop() {
  ArduinoOTA.handle();
  server.handleClient();

  if (millis() - lastSensorRead >= SENSOR_INTERVAL) {
    lastSensorRead = millis();

    float v = 0.0;
    sensorOk = readINA226Voltage(v);

    voltage_total = sensorOk ? v : 0.0;
    voltage_2 = voltage_total - voltage_1;

    if (charging) {
      // досягли повного заряду: запускаємо таймер (лише раз)
      if (!balancing && sensorOk && voltage_total >= fullVoltage) {
        balancing = true;
        balanceStart = millis();
      }

      // таймер вийшов: вимикаємо реле незалежно від напруги
      if (balancing && millis() - balanceStart >= balanceTimeMs) {
        balancing = false;
        charging = false;
        digitalWrite(RELAY_PIN, LOW);
      }
    }
    else if (sensorOk && voltage_total <= minVoltage) {
      // напруга просіла: вмикаємо зарядку незалежно від причини вимкнення
      charging = true;
      digitalWrite(RELAY_PIN, HIGH);
    }
  }
}
