#pragma once

/*
 * yeller.h — scaffolding for the Yeller sketch: includes, board config,
 * shared types, globals and the small web portal page.
 *
 * Keep this file next to yeller.ino. You do not need to edit it.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <time.h>
#include <vector>
#include <algorithm>

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#ifndef YELLER_VERSION
#define YELLER_VERSION "0.1.0"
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
/*  The original prebuilt image is the ST7789 (dual-USB) build and is  */
/*  the default here. For a single Micro-USB board, add                */
/*  #define YELLER_PANEL_ILI9341 above this block (Arduino IDE), or    */
/*  set it as a build flag (PlatformIO's cyd_micro_usb environment).   */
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
  uint16_t focus = 15;  // minutes
  bool done = false;
};

enum View { V_NOW, V_TODAY, V_DONE };
enum LedState { LED_IDLE, LED_OK, LED_SOON, LED_OVER };

/* ------------------------------------------------------------------ */
/*  Globals                                                           */
/* ------------------------------------------------------------------ */

static LGFX tft;
static WebServer server(80);
static DNSServer dns;
static Preferences prefs;

static std::vector<Task> tasks;
static String  currentId;
static int     remaining = 0;  // seconds left for current task
static int     total     = 0;  // total seconds for current task
static uint8_t streak    = 0;
static View    view      = V_NOW;

static String  ssid;
static String  pass;
static String  mode = "local";     // "local" or "ha"
static String  haUrl;
static String  haToken;
static String  haEntity = "todo.yeller";

static bool     apMode      = false;
static bool     webStarted  = false;
static uint32_t lastSave    = 0;
static uint32_t lastTick    = 0;
static uint32_t lastHaSync  = 0;
static uint32_t rebootAt    = 0;
static bool     haOk        = false;
static bool     haChanged   = false;
static String   haError;
static LedState ledDrawn    = (LedState)-1;
static String   toastMsg;
static uint32_t toastUntil  = 0;

/* CYD onboard RGB LED (active LOW) */
static const int PIN_LED_R = 4;
static const int PIN_LED_G = 16;
static const int PIN_LED_B = 17;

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
/*  The page served by the device. Kept here so the sketch stays small. */
/* ------------------------------------------------------------------ */

static const char PORTAL_HTML[] PROGMEM = R"rawliteral(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#ffd23f">
<link rel="icon" href="data:,">
<title>Yeller</title>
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
  .pill{font-size:.72rem;font-weight:700;background:var(--sun);padding:3px 8px;border-radius:999px;white-space:nowrap}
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
  .split>*{flex:1}
  .tiny{font-size:.78rem;color:var(--muted);margin-top:10px}
  .danger{color:var(--bad)}
  .ok{color:var(--ok)}
  .top{display:flex;justify-content:space-between;gap:10px;align-items:flex-start;flex-wrap:wrap}
</style>
</head>
<body>
<div class="wrap">
  <div class="top">
    <div>
      <h1><span>Yeller</span></h1>
      <p class="sub">One thing at a time. Edit the list right here.</p>
    </div>
    <div class="status" id="status">Loading…</div>
  </div>

  <div class="card">
    <h2>Add a task</h2>
    <form id="addForm" class="row" style="align-items:flex-end">
      <div style="flex:3;min-width:180px">
        <label for="title">Task</label>
        <input id="title" maxlength="80" placeholder="e.g. Reply to Sam" required>
      </div>
      <div style="flex:1;min-width:110px">
        <label for="focus">Minutes</label>
        <input id="focus" type="number" min="1" max="180" value="15">
      </div>
      <div><button type="submit">Add</button></div>
    </form>
  </div>

  <div class="card">
    <h2>Today's list</h2>
    <ul id="list"></ul>
    <p class="tiny" id="empty" style="display:none">Nothing here yet. Add one thing you want to get done.</p>
  </div>

  <div class="card">
    <h2>Where tasks live</h2>
    <div class="split">
      <button type="button" class="ghost" data-mode="local">On this device</button>
      <button type="button" class="ghost" data-mode="ha">Home Assistant</button>
    </div>
    <div id="haFields" style="margin-top:12px">
      <div class="field"><label for="haUrl">Home Assistant URL</label><input type="text" id="haUrl" placeholder="http://homeassistant.local:8123"></div>
      <div class="field"><label for="haToken">Long-lived access token</label><input type="password" id="haToken" placeholder="leave blank to keep current"></div>
      <div class="field"><label for="haEntity">Todo entity</label><input type="text" id="haEntity" placeholder="todo.yeller"></div>
      <div class="row">
        <button type="button" id="saveHa" class="green">Save</button>
        <button type="button" id="syncHa" class="ghost">Sync now</button>
      </div>
    </div>
    <p class="tiny" id="modeNote"></p>
  </div>

  <div class="card">
    <h2>Wi-Fi</h2>
    <p class="hint" id="wifiNow"></p>
    <div class="field"><label for="ssid">Network name</label><input type="text" id="ssid" placeholder="your 2.4GHz network" autocomplete="off"></div>
    <div class="field"><label for="pass">Password</label><input type="password" id="pass" placeholder="leave blank if the network is open" autocomplete="off"></div>
    <button type="button" id="saveWifi" class="green">Save and restart</button>
    <p class="tiny">Yeller only understands 2.4&nbsp;GHz networks. After it restarts, reconnect to the same network and open <b>yeller.local</b>.</p>
  </div>

  <div class="card">
    <h2>Device</h2>
    <div class="row">
      <button type="button" id="reset" class="ghost">Reset demo tasks</button>
      <span class="tiny">Version <span id="version"></span></span>
    </div>
  </div>
</div>

<script>
const $ = (s) => document.querySelector(s);
let state = null;

async function api(path, body) {
  const opts = body ? {method:'POST', headers:{'Content-Type':'application/x-www-form-urlencoded'}, body: new URLSearchParams(body)} : {};
  const r = await fetch(path, opts);
  return r.json();
}

function fmtClock(sec){
  sec = Math.max(0, sec|0);
  const m = String(Math.floor(sec/60)).padStart(2,'0');
  const s = String(sec%60).padStart(2,'0');
  return m + ':' + s;
}

function esc(s){ return String(s).replace(/[&<>"]/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c])); }

function render(){
  if(!state) return;
  const modeLabel = state.mode === 'ha' ? 'Home Assistant' : 'on-device tasks';
  const net = state.apMode ? ('own Wi-Fi ' + state.ip) : (state.ssid ? ('Wi-Fi ' + state.ssid) : 'Wi-Fi');
  $("#status").innerHTML = 'Clock <b>' + esc(state.clock) + '</b> · ' + net + ' · ' + modeLabel;

  const list = $("#list");
  list.innerHTML = '';
  const open = state.tasks.filter(t => !t.done);
  $("#empty").style.display = open.length ? 'none' : 'block';
  for(const t of open){
    const li = document.createElement('li');
    const now = t.id === state.currentId;
    li.innerHTML = '<div class="title">'+esc(t.title)+(now?' <span class="pill">now</span>':'')+'</div>'
      + '<button class="green" data-done="'+esc(t.id)+'">Done</button>'
      + '<button class="ghost" data-skip="'+esc(t.id)+'">Skip</button>';
    list.appendChild(li);
  }

  $("#haUrl").value = state.haUrl || '';
  $("#haEntity").value = state.haEntity || '';
  $("#version").textContent = state.version || '';

  document.querySelectorAll('[data-mode]').forEach(b => {
    b.style.outline = (b.dataset.mode === state.mode) ? '2px solid #d8a900' : 'none';
  });
  $("#haFields").style.display = state.mode === 'ha' ? 'block' : 'none';

  const cur = state.tasks.find(t => t.id === state.currentId);
  $("#modeNote").textContent = state.mode === 'ha'
    ? 'Yeller mirrors a Home Assistant todo list and marks items complete there.'
    : (cur ? 'Now: ' + cur.title + ' - ' + fmtClock(state.remaining) + ' left' : 'No task on the screen.');

  $("#wifiNow").textContent = state.apMode
    ? 'Yeller is making its own network. Give it yours and it will use that instead.'
    : 'Connected to ' + (state.ssid || 'Wi-Fi') + '.';
}

async function refresh(){
  try { state = await api('/api/state'); render(); }
  catch(e){ $("#status").innerHTML = '<span class="danger">Can\'t reach the device.</span>'; }
}

$("#addForm").addEventListener('submit', async (e) => {
  e.preventDefault();
  const title = $("#title").value.trim();
  const focus = parseInt($("#focus").value || '15', 10);
  if(!title) return;
  await api('/api/add', {title, focus: String(focus)});
  $("#title").value = '';
  refresh();
});

$("#list").addEventListener('click', async (e) => {
  const done = e.target.closest('[data-done]');
  const skip = e.target.closest('[data-skip]');
  if(done){ await api('/api/done', {id: done.dataset.done}); refresh(); }
  else if(skip){ await api('/api/skip', {id: skip.dataset.skip}); refresh(); }
});

document.querySelectorAll('[data-mode]').forEach(btn => {
  btn.addEventListener('click', async () => {
    await api('/api/settings', {mode: btn.dataset.mode});
    refresh();
  });
});

$("#saveHa").addEventListener('click', async () => {
  const body = { haUrl: $("#haUrl").value.trim(), haEntity: $("#haEntity").value.trim(), mode: 'ha' };
  const tok = $("#haToken").value;
  if(tok) body.haToken = tok;
  await api('/api/settings', body);
  $("#haToken").value = '';
  refresh();
});

$("#syncHa").addEventListener('click', async () => {
  $("#status").textContent = 'Syncing...';
  await api('/api/ha/sync', {});
  refresh();
});

$("#saveWifi").addEventListener('click', async () => {
  const ssid = $("#ssid").value.trim();
  if (!ssid) { alert('Type the network name first.'); return; }
  await api('/api/settings', { ssid, pass: $("#pass").value });
  $("#status").textContent = 'Saved. Yeller is restarting and will join ' + ssid + '...';
  try { await api('/api/reboot', {}); } catch (e) {}
});

$("#reset").addEventListener('click', async () => {
  if (!confirm('Replace the list with the demo tasks?')) return;
  await api('/api/reset', {});
  refresh();
});

refresh();
setInterval(refresh, 4000);
</script>
</body>
</html>)rawliteral";

/* forward declarations (also keeps Arduino's auto-prototypes happy) */
static void render();
static void updateLed();
static void drawNowDynamic();
bool haUpdateItem(const String& item, const char* status);
