#pragma once

/*
 * yeller.h — scaffolding for the Yeller sketch: includes, board config,
 * shared types, globals and the small phone setup page.
 *
 * Keep this file next to yeller.ino. You do not need to edit it.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <time.h>
#include <vector>
#include <algorithm>
#include "qrcodegen.h"

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#ifndef YELLER_VERSION
#define YELLER_VERSION "0.2.5"
#endif

// ESP32 Arduino core 3.x (IDF 5) renamed the host constants.
#ifndef HSPI_HOST
#define HSPI_HOST SPI2_HOST
#endif
#ifndef VSPI_HOST
#define VSPI_HOST SPI3_HOST
#endif

/* ------------------------------------------------------------------ */
/*  Board: ESP32-2432S028x "Cheap Yellow Display" (CYD)                */
/*                                                                     */
/*  Two hardware variants exist:                                       */
/*   - single Micro-USB port   -> ILI9341 panel                        */
/*   - dual USB-C + Micro-USB  -> ST7789 panel                         */
/*                                                                     */
/*  The default build is the ST7789 (dual-USB) board. For a single     */
/*  Micro-USB board, add #define YELLER_PANEL_ILI9341 above this       */
/*  block (Arduino IDE), or set it as a build flag (PlatformIO's       */
/*  cyd_micro_usb environment).                                        */
/* ------------------------------------------------------------------ */

#if defined(YELLER_PANEL_ILI9341) && defined(YELLER_PANEL_ST7789)
#error "Define only one of YELLER_PANEL_ILI9341 or YELLER_PANEL_ST7789"
#endif
#if !defined(YELLER_PANEL_ILI9341) && !defined(YELLER_PANEL_ST7789)
#define YELLER_PANEL_ST7789
#endif

class LGFX : public lgfx::LGFX_Device {
#if defined(YELLER_PANEL_ILI9341)
  lgfx::Panel_ILI9341 _panel;
#else
  lgfx::Panel_ST7789 _panel;
#endif
  lgfx::Bus_SPI       _bus;
  lgfx::Light_PWM     _light;
  lgfx::Touch_XPT2046 _touch;

public:
  LGFX(void) {
    { auto cfg = _bus.config();
      cfg.spi_host = HSPI_HOST;   // SPI2
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read  = 16000000;
      cfg.spi_3wire  = false;
      cfg.use_lock   = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = 14;
      cfg.pin_mosi = 13;
      cfg.pin_miso = 12;
      cfg.pin_dc   = 2;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    { auto cfg = _panel.config();
      cfg.pin_cs   = 15;
      cfg.pin_rst  = -1;
      cfg.pin_busy = -1;
      cfg.memory_width  = 240;
      cfg.memory_height = 320;
      cfg.panel_width   = 240;
      cfg.panel_height  = 320;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
#if defined(YELLER_PANEL_ILI9341)
      // The ILI9341 CYD panel is fitted 180 degrees out relative to the
      // ST7789 variant; LovyanGFX's CYD preset uses the same correction.
      cfg.offset_rotation = 2;
#else
      cfg.offset_rotation = 0;
#endif
      cfg.dummy_read_pixel = 8;
      cfg.dummy_read_bits  = 1;
      cfg.readable = true;
      cfg.invert = false;
      cfg.rgb_order = false;
      cfg.dlen_16bit = false;
      cfg.bus_shared = false; // touch uses a different SPI host
      _panel.config(cfg);
    }
    { auto cfg = _light.config();
      cfg.pin_bl = 21;
      cfg.invert = false;
      cfg.freq   = 44100;
      cfg.pwm_channel = 7;
      _light.config(cfg);
      _panel.setLight(&_light);
    }
    { auto cfg = _touch.config();
#if defined(YELLER_PANEL_ILI9341)
      // Matches LovyanGFX's CYD preset: XPT2046 on software SPI with the
      // Y axis inverted, so touch lines up with the ILI9341 panel.
      cfg.x_min      = 300;
      cfg.x_max      = 3900;
      cfg.y_min      = 3700;
      cfg.y_max      = 200;
      cfg.pin_int    = -1;
      cfg.bus_shared = false;
      cfg.offset_rotation = 0;
      cfg.spi_host = -1;  // -1: software SPI for XPT2046
      cfg.freq = 1000000;
      cfg.pin_sclk = 25;
      cfg.pin_mosi = 32;
      cfg.pin_miso = 39;
      cfg.pin_cs   = 33;
#else
      cfg.x_min      = 200;
      cfg.x_max      = 3700;
      cfg.y_min      = 240;
      cfg.y_max      = 3800;
      cfg.pin_int    = 36;
      cfg.bus_shared = false;
      cfg.offset_rotation = 0;
      cfg.spi_host = VSPI_HOST;  // SPI3
      cfg.freq = 1000000;
      cfg.pin_sclk = 25;
      cfg.pin_mosi = 32;
      cfg.pin_miso = 39;
      cfg.pin_cs   = 33;
#endif
      _touch.config(cfg);
      _panel.setTouch(&_touch);
    }
    setPanel(&_panel);
  }
};

/* ------------------------------------------------------------------ */
/*  Types                                                             */
/* ------------------------------------------------------------------ */

struct Task {
  String id;
  String title;
  uint16_t due = 0;     // minutes past local midnight; 0 = any time
  uint32_t doneDay = 0; // epoch day this task was last completed
};

enum View { V_NOW, V_TODAY, V_DONE, V_CONNECT };
enum LedState { LED_IDLE, LED_OK, LED_SOON, LED_OVER };

/* ------------------------------------------------------------------ */
/*  Globals                                                           */
/* ------------------------------------------------------------------ */

static LGFX tft;
static WebServer server(80);
static DNSServer dns;
static Preferences prefs;

static std::vector<Task> tasks;
static View    view = V_NOW;
static String  currentId;
static String  deferredId;
static uint32_t deferredDay = 0;
static uint32_t today       = 0;

static String  ssid;
static String  pass;
static String  tzMode     = "sydney"; // sydney | utc | manual
static int     tzOffset   = 600;      // minutes east of UTC, for manual mode
static bool     clock24    = true;

static uint8_t  dispBright    = 220;  // normal backlight 0-255
static uint8_t  ledBright     = 255;  // normal LED brightness 0-255 (255=max)
static String   nightMode     = "schedule"; // off | schedule | ldr
static uint16_t nightStart    = 22 * 60;    // minutes past midnight
static uint16_t nightEnd      = 7 * 60;     // minutes past midnight
static uint8_t  nightDisp     = 0;          // 0=off, else backlight brightness
static uint8_t  nightLed      = 3;          // LED brightness when dark
static uint16_t ldrThreshold  = 120;        // raw ADC; >= means dark (board-dependent)
static bool     ldrDark       = false;
static int      ldrRaw        = 0;
static uint32_t lastLdr       = 0;
static uint32_t wakeUntil     = 0;
static uint16_t wakeSec       = 30;         // seconds to stay awake after touch/PIR
static bool     pirEnabled    = false;
static bool     displayOff    = false;

static bool     apMode      = false;
static bool     webStarted  = false;
static uint32_t lastSave    = 0;
static uint32_t lastTick    = 0;
static uint32_t rebootAt    = 0;
static bool     connectQr   = false; // when true, SETUP shows "join Yeller" QR in AP mode
static LedState ledDrawn    = (LedState)-1;
static uint8_t  ledLevelDrawn = 255;
static String   toastMsg;
static uint32_t toastUntil  = 0;

/* CYD onboard RGB LED (active LOW) */
static const int PIN_LED_R = 4;
static const int PIN_LED_G = 16;
static const int PIN_LED_B = 17;
/* Front LDR (R21) */
static const int PIN_LDR   = 34;
/* Optional PIR motion sensor (IO22 / P3) */
static const int PIN_PIR   = 22;

/* Palette */
static const uint16_t C_BG      = 0xFFF3; // warm paper
static const uint16_t C_INK     = 0x18E3;
static const uint16_t C_MUTED   = 0x7BEF;
static const uint16_t C_SUN     = 0xFEA0; // yellow
static const uint16_t C_SUNDEEP = 0xF4C0; // amber
static const uint16_t C_GREEN   = 0x3666;
static const uint16_t C_RED     = 0xD986;
static const uint16_t C_WHITE   = 0xFFFF;
static const uint16_t C_LINE    = 0xDEDB;

/* ------------------------------------------------------------------ */
/*  The phone page served by the device.                              */
/* ------------------------------------------------------------------ */

static const char PORTAL_HTML[] PROGMEM = R"rawliteral(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#ffd23f">
<link rel="icon" href="data:,">
<title>Yeller — setup</title>
<style>
  :root{--sun:#ffd23f;--paper:#fff8e8;--ink:#1a1815;--muted:#6a655c;--line:#e7dcc2;--ok:#4aa06a;--bad:#d0614a;}
  *{box-sizing:border-box} body{margin:0;font:16px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:var(--paper);color:var(--ink);}
  .wrap{max-width:760px;margin:0 auto;padding:18px 14px 40px}
  h1{margin:0;font-size:2rem;letter-spacing:-.02em} h1 span{background:linear-gradient(transparent 55%,var(--sun) 55%)}
  .sub{color:var(--muted);margin:4px 0 16px}
  .card{background:#fff;border:1px solid var(--line);border-radius:16px;padding:14px;margin:12px 0;box-shadow:0 4px 14px rgba(26,24,21,.05)}
  .card h2{font-size:1rem;margin:0 0 10px}
  .status{font-size:.9rem;color:var(--muted);margin-bottom:10px}
  .status b{color:var(--ink)}
  ul{list-style:none;padding:0;margin:0}
  li{display:flex;align-items:center;gap:8px;padding:10px 0;border-top:1px solid var(--line)}
  li:first-child{border-top:0}
  .title{flex:1;min-width:0;word-break:break-word}
  .title.done{text-decoration:line-through;color:var(--muted)}
  .time{font-size:.78rem;font-weight:800;background:var(--sun);padding:3px 7px;border-radius:8px;white-space:nowrap}
  .time.late{background:#f8d9d2;color:#9b3a25}
  .pill{font-size:.72rem;font-weight:700;background:#eef3e9;padding:3px 8px;border-radius:999px;white-space:nowrap}
  button{font:inherit;font-weight:700;border:1px solid #d8cfae;background:#fff7d6;color:var(--ink);padding:8px 12px;border-radius:10px;cursor:pointer}
  button:hover{filter:brightness(.98)}
  button.green{background:#eaf6ee;border-color:#b9dcc6}
  button.ghost{background:#fff}
  .row{display:flex;gap:8px;flex-wrap:wrap;align-items:center}
  input,select{font:inherit;padding:9px 10px;border-radius:10px;border:1px solid #d8cfae;background:#fff;width:100%}
  label{font-size:.85rem;font-weight:700;display:block;margin:8px 0 4px}
  .field{margin:8px 0}
  .hint{font-size:.82rem;color:var(--muted);margin:6px 0 0}
  .split{display:flex;gap:8px;flex-wrap:wrap}
  .split>*{flex:1;min-width:120px}
  .tiny{font-size:.78rem;color:var(--muted);margin-top:10px}
  .danger{color:var(--bad)}
  .ok{color:var(--ok)}
  .top{display:flex;justify-content:space-between;gap:10px;align-items:flex-start;flex-wrap:wrap}
  details.card{padding:0;overflow:hidden}
  details.card > summary{padding:14px;cursor:pointer;font-size:1rem;font-weight:800;list-style:none;display:flex;align-items:center;justify-content:space-between;gap:10px}
  details.card > summary::-webkit-details-marker{display:none}
  details.card > summary::after{content:'▾';color:var(--muted);font-size:.9rem;transition:transform .15s ease}
  details.card:not([open]) > summary::after{transform:rotate(-90deg)}
  details.card .card-body{padding:0 14px 14px}
  details.card .card-body > :first-child{margin-top:0}
</style>
</head>
<body>
<div class="wrap">
  <div class="top">
    <div>
      <h1><span>Yeller</span></h1>
      <p class="sub">Tiny reminders where you'll see them. Edit the list here.</p>
    </div>
    <div class="status" id="status">Loading…</div>
  </div>

  <details class="card" id="wifiCard" open>
    <summary>Wi-Fi</summary>
    <div class="card-body">
      <p class="hint" id="wifiNow"></p>
      <div class="row" style="margin:8px 0 4px">
        <button type="button" id="scanWifi" class="ghost">Scan networks</button>
        <span class="tiny" id="scanStatus"></span>
      </div>
      <ul id="scanList" style="margin:6px 0 8px"></ul>
      <div class="field"><label for="ssid">Network name</label><input type="text" id="ssid" placeholder="your 2.4GHz network" autocomplete="off"></div>
      <div class="field"><label for="pass">Password</label><input type="password" id="pass" placeholder="leave blank if the network is open" autocomplete="off"></div>
      <button type="button" id="saveWifi" class="green">Save and restart</button>
      <p class="tiny">2.4&nbsp;GHz only. After it restarts, tap <b>SETUP</b> on the screen for the QR/address. If the clock is wrong, connect Wi-Fi first so it can sync the time.</p>
    </div>
  </details>

  <details class="card" id="addCard" open>
    <summary>Add a reminder</summary>
    <div class="card-body">
      <form id="addForm" class="row" style="align-items:flex-end">
        <div style="flex:3;min-width:180px">
          <label for="title">What to do</label>
          <input id="title" maxlength="80" placeholder="e.g. Take meds" required>
        </div>
        <div style="flex:1;min-width:110px">
          <label for="due">When (optional)</label>
          <input id="due" type="time">
        </div>
        <div><button type="submit">Add</button></div>
      </form>
      <p class="hint">Leave the time blank for an “any time” reminder. Timed ones turn amber near the time and red when late.</p>
    </div>
  </details>

  <details class="card" id="todayCard" open>
    <summary>Today</summary>
    <div class="card-body">
      <ul id="list"></ul>
      <p class="tiny" id="empty" style="display:none">Nothing left today. Add a reminder above, or enjoy the quiet.</p>
      <p class="tiny" id="nowNote"></p>
    </div>
  </details>

  <details class="card" id="doneCard" style="display:none">
    <summary>Done today</summary>
    <div class="card-body">
      <ul id="doneList"></ul>
      <p class="tiny">This list clears itself at midnight.</p>
    </div>
  </details>

  <details class="card" id="timeCard">
    <summary>Time</summary>
    <div class="card-body">
      <div class="field">
        <label for="tzMode">Time zone</label>
        <select id="tzMode">
          <option value="sydney">Australia/Sydney (automatic daylight saving)</option>
          <option value="utc">UTC</option>
          <option value="manual">Manual UTC offset</option>
        </select>
      </div>
      <div class="field" id="manualTz" style="display:none">
        <label for="tzOffset">Hours east of UTC (e.g. 10, or 9.5)</label>
        <input id="tzOffset" type="number" min="-12" max="14" step="0.5" value="10">
      </div>
      <div class="field">
        <label><input type="checkbox" id="clock24" checked> Use 24-hour clock</label>
      </div>
      <button type="button" id="saveTz" class="green">Save time settings</button>
      <p class="tiny">The screen clock and reminder times use this. Changing time zone restarts the device.</p>
    </div>
  </details>

  <details class="card" id="displayCard">
    <summary>Display &amp; LED</summary>
    <div class="card-body">
      <p class="hint" id="lightNow"></p>
      <div class="split">
        <div class="field"><label for="dispBright">Screen brightness (0-255)</label><input id="dispBright" type="number" min="0" max="255" value="220"></div>
        <div class="field"><label for="ledBright">LED brightness (0-255, 255=max)</label><input id="ledBright" type="number" min="0" max="255" value="255"></div>
      </div>
      <div class="field">
        <label for="nightMode">Dark / night mode</label>
        <select id="nightMode">
          <option value="schedule">Schedule (use times below)</option>
          <option value="ldr">Light sensor (LDR) with schedule fallback</option>
          <option value="off">Off</option>
        </select>
      </div>
      <div class="split">
        <div class="field"><label for="nightStart">Night starts</label><input id="nightStart" type="time" value="22:00"></div>
        <div class="field"><label for="nightEnd">Night ends</label><input id="nightEnd" type="time" value="07:00"></div>
      </div>
      <div class="split">
        <div class="field"><label for="nightDisp">Screen when dark (0=off)</label><input id="nightDisp" type="number" min="0" max="255" value="0"></div>
        <div class="field"><label for="nightLed">LED when dark (0=off, 3=dim)</label><input id="nightLed" type="number" min="0" max="255" value="3"></div>
      </div>
      <div class="split">
        <div class="field"><label for="ldrThreshold">LDR dark threshold (raw)</label><input id="ldrThreshold" type="number" min="0" max="4095" value="120"></div>
        <div class="field" style="display:flex;align-items:flex-end"><button type="button" id="calLdr" class="ghost">Use current LDR reading</button></div>
      </div>
      <div class="split">
        <div class="field"><label><input type="checkbox" id="pirEnabled"> Wake on PIR motion (IO22)</label></div>
        <div class="field"><label for="wakeSec">Wake duration (seconds)</label><input id="wakeSec" type="number" min="5" max="600" value="30"></div>
      </div>
      <button type="button" id="saveDisplay" class="green">Save display &amp; LED</button>
      <p class="tiny">Touch the screen (or PIR motion, if enabled) wakes it during night mode. LDR readings vary by board/backlight; cover the sensor and press “Use current LDR reading” to calibrate.</p>
    </div>
  </details>

  <details class="card" id="deviceCard">
    <summary>Device</summary>
    <div class="card-body">
      <div class="row">
        <button type="button" id="reset" class="ghost">Reset demo reminders</button>
        <a class="ghost" href="/debug" style="text-decoration:none;padding:8px 12px;border:1px solid #d8cfae;border-radius:10px;font-weight:700">Debug page</a>
        <span class="tiny">Version <span id="version"></span></span>
      </div>
    </div>
  </details>
</div>

<script>
const $ = (s) => document.querySelector(s);
let state = null;

async function api(path, body) {
  const opts = body ? {method:'POST', headers:{'Content-Type':'application/x-www-form-urlencoded'}, body: new URLSearchParams(body)} : {};
  const r = await fetch(path, opts);
  return r.json();
}

function esc(s){ return String(s).replace(/[&<>"]/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c])); }
function hhmm(m){ m=Math.max(0,m|0); return String(Math.floor(m/60)).padStart(2,'0')+':'+String(m%60).padStart(2,'0'); }
function minutes(v){ const p=v.split(':'); return p.length===2 ? ((parseInt(p[0],10)||0)*60 + (parseInt(p[1],10)||0)) : 0; }
function setIfIdle(id, val){
  const el=$(id); if(!el) return;
  if(document.activeElement===el) return;
  if(el.dataset.dirty==='1') return;
  if(el.type==='checkbox') el.checked=!!val; else el.value=String(val);
}
function markDirty(id){ const el=$(id); if(el) el.dataset.dirty='1'; }
function clearDirty(ids){ ids.forEach(id=>{ const el=$(id); if(el) el.dataset.dirty=''; }); }
let wifiCardInit = false;

function row(t, nowId){
  const late = t.due && t.due <= state.now;
  const cls = late ? 'time late' : 'time';
  return '<li><span class="'+cls+'">'+(t.due?hhmm(t.due):'any')+'</span>'
    + '<span class="title'+((t.due&&late)?'':'')+'">'+esc(t.title)+(t.id===nowId?' <span class="pill">now</span>':'')+'</span>'
    + '<button class="green" data-done="'+esc(t.id)+'">Done</button>'
    + '<button class="ghost" data-later="'+esc(t.id)+'">Later</button></li>';
}

function render(){
  if(!state) return;
  const net = state.apMode ? ('own network · '+state.ip) : ('Wi-Fi · '+(state.ssid||'')+' · '+state.ip);
  const night = state.isNight ? ' · <span class="ok">night mode active</span>' : '';
  $('#status').innerHTML = 'Clock <b>'+esc(state.clock)+'</b> · '+net+'<br>'+esc(state.tzLabel)+night;

  const open = state.tasks.filter(t => !t.doneToday).sort((a,b)=>(a.due||1440)-(b.due||1440));
  const done = state.tasks.filter(t => t.doneToday);
  $('#list').innerHTML = open.map(t=>row(t,state.currentId)).join('');
  $('#empty').style.display = open.length ? 'none' : 'block';
  $('#doneList').innerHTML = done.map(t=>'<li><span class="time">'+ (t.due?hhmm(t.due):'any') +'</span><span class="title done">'+esc(t.title)+'</span></li>').join('');
  $('#doneCard').style.display = done.length ? 'block' : 'none';

  if(!wifiCardInit){
    const wifiCard = $('#wifiCard');
    if(wifiCard) wifiCard.open = (state.wifi !== 'connected');
    wifiCardInit = true;
  }

  const cur = state.tasks.find(t=>t.id===state.currentId);
  $('#nowNote').textContent = cur
    ? 'On screen: '+cur.title+' · '+(cur.due?('due '+hhmm(cur.due)):'any time')+' · '+state.doneCount+' done today.'
    : 'All done for today.';

  setIfIdle('#tzMode', state.tzMode || 'sydney');
  setIfIdle('#tzOffset', String((state.tzOffset ?? 600)/60));
  setIfIdle('#clock24', state.clock24 !== false);
  $('#manualTz').style.display = ($('#tzMode').value==='manual') ? 'block' : 'none';

  setIfIdle('#dispBright', state.dispBright ?? 220);
  setIfIdle('#ledBright', state.ledBright ?? 255);
  setIfIdle('#nightMode', state.nightMode || 'schedule');
  setIfIdle('#nightStart', hhmm(state.nightStart ?? 1320));
  setIfIdle('#nightEnd', hhmm(state.nightEnd ?? 420));
  setIfIdle('#nightDisp', state.nightDisp ?? 0);
  setIfIdle('#nightLed', state.nightLed ?? 3);
  setIfIdle('#ldrThreshold', state.ldrThreshold ?? 120);
  setIfIdle('#pirEnabled', !!state.pirEnabled);
  setIfIdle('#wakeSec', state.wakeSec ?? 30);
  const ldr = 'Light sensor: '+(state.ldrRaw ?? 0)+' raw · '+(state.ldrDark ? 'dark' : 'bright')+' (threshold '+(state.ldrThreshold ?? 120)+') · wake '+(state.wakeSec ?? 30)+'s' + (state.pirEnabled ? ' · PIR on' : '');
  $('#lightNow').textContent = ldr;

  $('#version').textContent = state.version || '';
}

async function refresh(){
  try { state = await api('/api/state'); render(); }
  catch(e){ $('#status').innerHTML = '<span class="danger">Can\'t reach the device.</span>'; }
}

$('#addForm').addEventListener('submit', async (e) => {
  e.preventDefault();
  const title = $('#title').value.trim();
  if(!title) return;
  await api('/api/add', {title, due: String(minutes($('#due').value))});
  $('#title').value=''; $('#due').value='';
  refresh();
});

$('#list').addEventListener('click', async (e) => {
  const done = e.target.closest('[data-done]');
  const later = e.target.closest('[data-later]');
  if(done){ await api('/api/done', {id: done.dataset.done}); refresh(); }
  else if(later){ await api('/api/later', {id: later.dataset.later}); refresh(); }
});

['tzMode','tzOffset','clock24','dispBright','ledBright','nightMode','nightStart','nightEnd','nightDisp','nightLed','ldrThreshold','ssid','pass'].forEach(id=>{
  const el=$('#'+id); if(!el) return;
  const ev = (el.type==='checkbox'||el.tagName==='SELECT') ? 'change' : 'input';
  el.addEventListener(ev, ()=>markDirty('#'+id));
});
$('#tzMode').addEventListener('change', ()=>{ $('#manualTz').style.display = $('#tzMode').value==='manual' ? 'block' : 'none'; });

$('#saveTz').addEventListener('click', async () => {
  const mode = $('#tzMode').value;
  const body = {tzMode: mode, clock24: $('#clock24').checked ? '1':'0'};
  if(mode==='manual') body.tzOffset = String(Math.round(parseFloat($('#tzOffset').value||'0')*60));
  const tzChanged = !state || state.tzMode !== mode || (mode==='manual' && Math.round(parseFloat($('#tzOffset').value||'0')*60) !== (state.tzOffset||0));
  await api('/api/settings', body);
  clearDirty(['#tzMode','#tzOffset','#clock24']);
  if (tzChanged) {
    $('#status').textContent = 'Saved. Restarting…';
    try { await api('/api/reboot', {}); } catch(e) {}
  } else {
    $('#status').textContent = 'Time settings saved.';
    refresh();
  }
});

$('#saveDisplay').addEventListener('click', async () => {
  const body = {
    dispBright: $('#dispBright').value,
    ledBright: $('#ledBright').value,
    nightMode: $('#nightMode').value,
    nightStart: String(minutes($('#nightStart').value)),
    nightEnd: String(minutes($('#nightEnd').value)),
    nightDisp: $('#nightDisp').value,
    nightLed: $('#nightLed').value,
    ldrThreshold: $('#ldrThreshold').value,
    pirEnabled: $('#pirEnabled').checked ? '1':'0',
    wakeSec: $('#wakeSec').value
  };
  await api('/api/settings', body);
  clearDirty(['#dispBright','#ledBright','#nightMode','#nightStart','#nightEnd','#nightDisp','#nightLed','#ldrThreshold','#pirEnabled','#wakeSec']);
  $('#status').textContent = 'Display & LED settings saved.';
  refresh();
});

$('#calLdr').addEventListener('click', async () => {
  if(!state) await refresh();
  if(state && typeof state.ldrRaw === 'number') {
    // Set threshold slightly above current covered/dark reading? User should cover sensor then press.
    const suggested = Math.max(10, Math.min(4095, Math.round(state.ldrRaw * 0.8)));
    $('#ldrThreshold').value = String(suggested);
    markDirty('#ldrThreshold');
    $('#lightNow').textContent = 'Light sensor: '+state.ldrRaw+' raw now. Suggested dark threshold '+suggested+' (saved only when you press Save).';
  }
});

$('#scanWifi').addEventListener('click', async () => {
  $('#scanStatus').textContent = 'Scanning…';
  $('#scanList').innerHTML = '';
  try {
    const r = await api('/api/scan');
    const nets = r.networks || [];
    $('#scanStatus').textContent = nets.length ? (nets.length + ' networks') : 'No networks found.';
    $('#scanList').innerHTML = nets.map(n => '<li><span class="title">'+esc(n.ssid)+'</span>'
      + '<span class="pill">'+(n.secure?'secured':'open')+' '+n.rssi+'dBm</span>'
      + '<button class="ghost" data-ssid="'+esc(n.ssid)+'">Use</button></li>').join('');
  } catch(e) {
    $('#scanStatus').innerHTML = '<span class="danger">Scan failed.</span>';
  }
});

$('#scanList').addEventListener('click', (e) => {
  const b = e.target.closest('[data-ssid]');
  if(!b) return;
  $('#ssid').value = b.dataset.ssid;
  $('#pass').focus();
});

$('#saveWifi').addEventListener('click', async () => {
  const ssid = $('#ssid').value.trim();
  if (!ssid) { alert('Type the network name first.'); return; }
  await api('/api/settings', { ssid, pass: $('#pass').value });
  $('#status').textContent = 'Saved. Restarting and joining '+ssid+'…';
  try { await api('/api/reboot', {}); } catch (e) {}
});

$('#reset').addEventListener('click', async () => {
  if (!confirm('Replace the list with the demo reminders?')) return;
  await api('/api/reset', {});
  refresh();
});

refresh();
setInterval(refresh, 4000);
</script>
</body>
</html>)rawliteral";

/* Live sensor / wake debug page, linked from the Device card. */
static const char DEBUG_HTML[] PROGMEM = R"rawliteral(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#ffd23f">
<link rel="icon" href="data:,">
<title>Yeller — debug</title>
<style>
  :root{--sun:#ffd23f;--paper:#fff8e8;--ink:#1a1815;--muted:#6a655c;--line:#e7dcc2;--ok:#4aa06a;--bad:#d0614a;}
  *{box-sizing:border-box} body{margin:0;font:16px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:var(--paper);color:var(--ink)}
  .wrap{max-width:640px;margin:0 auto;padding:18px 14px 40px}
  h1{margin:0;font-size:1.8rem} .sub{color:var(--muted);margin:4px 0 16px}
  .card{background:#fff;border:1px solid var(--line);border-radius:16px;padding:14px;margin:12px 0}
  table{width:100%;border-collapse:collapse;font-variant-numeric:tabular-nums}
  th,td{text-align:left;padding:8px 6px;border-bottom:1px solid var(--line);font-size:.9rem}
  th{width:44%;color:var(--muted);font-weight:600}
  tr:last-child th,tr:last-child td{border-bottom:0}
  .hi{font-weight:800;color:var(--ok)} .lo{color:var(--muted)}
  a{color:var(--ink);font-weight:700}
</style>
</head>
<body>
<div class="wrap">
  <h1>Yeller debug</h1>
  <p class="sub">Live values from the board. Refreshes every second. <a href="/">Back to setup</a></p>
  <div class="card"><table><tbody id="rows"></tbody></table></div>
  <p class="sub">GPIO34 = front light sensor (R21). GPIO22 = optional PIR input. This page shows no Wi-Fi password.</p>
</div>
<script>
const rows = [
  ['Version', d=>d.version],
  ['Uptime', d=>d.uptimeSec+' s'],
  ['Free heap', d=>d.freeHeap+' bytes'],
  ['Wi-Fi', d=>d.wifi+(d.ssid?' · '+d.ssid:'')+(d.ip?' · '+d.ip:'')],
  ['Clock', d=>d.clock],
  ['LDR pin', d=>'GPIO'+d.ldrPin],
  ['LDR instant', d=>d.ldrRaw],
  ['LDR smoothed', d=>d.ldrSmooth],
  ['LDR threshold', d=>d.ldrThreshold],
  ['LDR dark', d=>d.ldrDark?'YES':'no'],
  ['Night mode', d=>d.nightMode+' · '+(d.isNight?'dark now':'not dark')],
  ['Screen brightness', d=>d.displayOff?'off':d.dispBright+' / 255 (night '+d.nightDisp+')'],
  ['PIR pin', d=>'GPIO'+d.pirPin],
  ['PIR enabled', d=>d.pirEnabled?'YES':'no'],
  ['PIR input', d=>d.pirState],
  ['Wake setting', d=>d.wakeSec+' s'],
  ['Wake remaining', d=>d.wakeRemainingSec+' s']
];
async function refresh(){
  try {
    const d = await (await fetch('/api/debug')).json();
    document.getElementById('rows').innerHTML = rows.map(([k,f])=>{
      const v = String(f(d));
      const cls = (k==='PIR input'&&v==='HIGH')||k==='LDR dark'&&v==='YES' ? ' class="hi"' : '';
      return '<tr><th>'+k+'</th><td'+cls+'>'+v.replace(/&/g,'&amp;').replace(/</g,'&lt;')+'</td></tr>';
    }).join('');
  } catch(e) {
    document.getElementById('rows').innerHTML = '<tr><th>Error</th><td>'+e+'</td></tr>';
  }
}
refresh(); setInterval(refresh, 1000);
</script>
</body>
</html>)rawliteral";

/* forward declarations (also keeps Arduino's auto-prototypes happy) */
static void render();
static void updateLed();
static void applyTimezone();
