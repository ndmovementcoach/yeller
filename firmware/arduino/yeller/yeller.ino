/*
 * Yeller — a cheap yellow screen that remembers for you.
 *
 * Board : ESP32-2432S028R ("Cheap Yellow Display", CYD)
 * Frame : Arduino ESP32 core 2.x / 3.x
 * Libs  : LovyanGFX and ArduinoJson 7 (install both from Library Manager)
 *
 * Open this folder in the Arduino IDE and press Upload.
 * Keep yeller.h beside this file.
 *
 * What v1 does
 *   - shows one task at a time, with a countdown and a progress bar
 *   - touch: Done / +5 min / Skip, plus Now / Today / Done tabs
 *   - the onboard RGB LED glows green -> amber -> red as the block runs out
 *   - serves a small phone-friendly page at http://yeller.local
 *     (or http://192.168.4.1 when the board makes its own Wi-Fi)
 *   - optional Home Assistant todo list sync over REST
 *
 * No PIR, no buzzer, no extra parts.
 *
 * MIT licensed. See README.md for the wiring-free build guide.
 */

#include "yeller.h"

/* ------------------------------------------------------------------ */
/*  Small helpers                                                     */
/* ------------------------------------------------------------------ */

static String makeId() {
  // short unique-ish id (good enough for a local task list)
  uint32_t r = (uint32_t)esp_random();
  char buf[12];
  snprintf(buf, sizeof(buf), "%08lx", (unsigned long)r);
  return String(buf);
}

static String nowClock() {
  struct tm t;
  if (!getLocalTime(&t, 50)) return "--:--";
  char buf[8];
  strftime(buf, sizeof(buf), "%H:%M", &t);
  return String(buf);
}

static void toast(const String& msg, uint32_t ms = 1500) {
  toastMsg = msg;
  toastUntil = millis() + ms;
}

static Task* findTask(const String& id) {
  for (auto& t : tasks) if (t.id == id) return &t;
  return nullptr;
}

static Task* currentTask() {
  if (currentId.length() == 0) return nullptr;
  return findTask(currentId);
}

static Task* nextOpen() {
  for (auto& t : tasks) if (!t.done) return &t;
  return nullptr;
}

static int openCount() {
  int n = 0; for (auto& t : tasks) if (!t.done) n++; return n;
}
static int doneCount() {
  int n = 0; for (auto& t : tasks) if (t.done) n++; return n;
}

static void ensureCurrent() {
  Task* c = currentTask();
  if (c && !c->done) return;
  Task* n = nextOpen();
  if (n) {
    currentId = n->id;
    total = (int)n->focus * 60;
    remaining = total;
  } else {
    currentId = "";
    total = 0;
    remaining = 0;
  }
}

/* ------------------------------------------------------------------ */
/*  Storage (NVS)                                                     */
/* ------------------------------------------------------------------ */

static void saveState() {
  JsonDocument doc;
  doc["mode"] = mode;
  doc["ssid"] = ssid;
  doc["pass"] = pass;
  doc["haUrl"] = haUrl;
  doc["haToken"] = haToken;
  doc["haEntity"] = haEntity;
  doc["currentId"] = currentId;
  doc["remaining"] = remaining;
  doc["total"] = total;
  doc["streak"] = streak;
  JsonArray arr = doc["tasks"].to<JsonArray>();
  for (auto& t : tasks) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = t.id;
    o["title"] = t.title;
    o["focus"] = t.focus;
    o["done"] = t.done;
  }
  String out;
  serializeJson(doc, out);
  prefs.putString("state", out);
  lastSave = millis();
}

static void loadState() {
  String raw = prefs.getString("state", "");
  if (raw.length() == 0) return;
  JsonDocument doc;
  if (deserializeJson(doc, raw)) return;
  mode = doc["mode"] | "local";
  ssid = doc["ssid"] | "";
  pass = doc["pass"] | "";
  haUrl = doc["haUrl"] | "";
  haToken = doc["haToken"] | "";
  haEntity = doc["haEntity"] | "todo.yeller";
  currentId = doc["currentId"] | "";
  remaining = doc["remaining"] | 0;
  total = doc["total"] | 0;
  streak = doc["streak"] | 0;
  tasks.clear();
  JsonArray arr = doc["tasks"].as<JsonArray>();
  for (JsonObject o : arr) {
    Task t;
    t.id = o["id"] | makeId();
    t.title = o["title"] | "Task";
    t.focus = o["focus"] | 15;
    t.done = o["done"] | false;
    tasks.push_back(t);
  }
  ensureCurrent();
}

static void seedDemo() {
  tasks.clear();
  const char* names[] = {"Take meds", "Reply to Sam's email", "10-minute walk outside", "Start the washing"};
  const uint16_t mins[] = {5, 15, 10, 5};
  for (int i = 0; i < 4; i++) {
    Task t; t.id = makeId(); t.title = names[i]; t.focus = mins[i]; t.done = false;
    tasks.push_back(t);
  }
  streak = 0;
  currentId = tasks.front().id;
  total = tasks.front().focus * 60;
  remaining = total;
  view = V_NOW;
  saveState();
}

/* ------------------------------------------------------------------ */
/*  Task operations                                                   */
/* ------------------------------------------------------------------ */

static void selectTask(const String& id) {
  Task* t = findTask(id);
  if (!t || t->done) return;
  currentId = t->id;
  total = (int)t->focus * 60;
  remaining = total;
  view = V_NOW;
  saveState();
}

static void markDone(const String& id) {
  Task* t = findTask(id);
  if (!t || t->done) return;
  t->done = true;
  streak++;

  Task* next = nullptr;
  for (auto& c : tasks) { if (!c.done) { next = &c; break; } }
  if (next) {
    currentId = next->id;
    total = (int)next->focus * 60;
    remaining = total;
  } else {
    currentId = "";
    total = 0;
    remaining = 0;
  }
  view = V_NOW;
  saveState();

  // Tell Home Assistant after the screen has already moved on, so the button
  // never feels stuck. A failed update is harmless: the next sync re-reads.
  if (mode == "ha" && haEntity.length() && haToken.length()) {
    haUpdateItem(t->id, "completed");
  }
}

static void skipTask(const String& id) {
  Task* t = findTask(id);
  if (!t || t->done) return;
  // move to end of open list
  Task copy = *t;
  for (size_t i = 0; i < tasks.size(); i++) {
    if (tasks[i].id == id) { tasks.erase(tasks.begin() + i); break; }
  }
  tasks.push_back(copy);
  ensureCurrent();
  view = V_NOW;
  saveState();
}

static void snoozeCurrent(int minutes) {
  Task* c = currentTask();
  if (!c) return;
  remaining += minutes * 60;
  total = max(total, remaining);
  saveState();
}

static void addTask(const String& title, uint16_t focus) {
  String t = title;
  t.trim();
  if (t.length() == 0) return;
  if (t.length() > 80) t = t.substring(0, 80);
  if (focus < 1) focus = 1;
  if (focus > 180) focus = 180;
  Task task;
  task.id = makeId();
  task.title = t;
  task.focus = focus;
  task.done = false;
  tasks.push_back(task);
  if (currentId.length() == 0) {
    currentId = task.id;
    total = (int)task.focus * 60;
    remaining = total;
  }
  saveState();
}
/* ------------------------------------------------------------------ */
/*  Home Assistant (optional)                                         */
/* ------------------------------------------------------------------ */

static String haBase() {
  String u = haUrl;
  u.trim();
  while (u.endsWith("/")) u.remove(u.length() - 1);
  return u;
}

static bool haConfigured() {
  return mode == "ha" && haUrl.length() > 0 && haToken.length() > 0 && haEntity.length() > 0;
}

static bool httpRequest(const String& method, const String& url, const String& body, String& out, String& err) {
  HTTPClient http;
  WiFiClientSecure client;
  client.setInsecure(); // v1: keep it simple; LAN/self-signed friendly
  client.setTimeout(8000);
  http.setTimeout(8000);
  if (!http.begin(client, url)) { err = "connect failed"; return false; }
  http.addHeader("Authorization", "Bearer " + haToken);
  http.addHeader("Content-Type", "application/json");
  int code;
  if (method == "GET") code = http.GET();
  else code = http.sendRequest(method.c_str(), (uint8_t*)body.c_str(), body.length());
  if (code <= 0) { err = http.errorToString(code); http.end(); return false; }
  out = http.getString();
  http.end();
  if (code < 200 || code >= 300) { err = "HTTP " + String(code); return false; }
  return true;
}

static String taskSignature(const std::vector<Task>& list) {
  String s;
  for (auto& t : list) { s += t.id; s += '|'; s += t.title; s += t.done ? '1' : '0'; s += ';'; }
  return s;
}

static bool haFetchItems(const String& entity, String& err) {
  String url = haBase() + "/api/services/todo/get_items?return_response";
  String body = String("{\"entity_id\":\"") + entity + "\"}";
  String resp;
  if (!httpRequest("POST", url, body, resp, err)) return false;
  JsonDocument doc;
  DeserializationError de = deserializeJson(doc, resp);
  if (de) { err = "bad json"; return false; }
  JsonObject svc = doc["service_response"].as<JsonObject>();
  JsonArray items;
  // response is keyed by entity_id
  for (JsonPair kv : svc) {
    if (kv.value()["items"].is<JsonArray>()) { items = kv.value()["items"].as<JsonArray>(); break; }
  }
  if (items.isNull()) { err = "no items"; return false; }

  String before = taskSignature(tasks);
  std::vector<Task> next;
  for (JsonObject it : items) {
    String status = it["status"] | "needs_action";
    if (status == "completed") continue; // keep the screen focused on open items
    Task t;
    String defId = String("ha_") + makeId();
    t.id = it["uid"] | defId;
    t.title = it["summary"] | "Task";
    t.focus = 15;
    t.done = false;
    next.push_back(t);
  }
  // if HA returns nothing open, keep list empty (honest)
  tasks = next;
  bool kept = false;
  for (auto& t : tasks) { if (t.id == currentId) { kept = true; break; } }
  if (!kept) {
    currentId = tasks.empty() ? "" : tasks.front().id;
    total = tasks.empty() ? 0 : tasks.front().focus * 60;
    remaining = total;
  }
  haChanged = (taskSignature(tasks) != before);
  return true;
}

bool haUpdateItem(const String& item, const char* status) {
  if (!haConfigured()) return false;
  String url = haBase() + "/api/services/todo/update_item";
  JsonDocument doc;
  doc["entity_id"] = haEntity;
  doc["item"] = item;
  doc["status"] = status;
  String body; serializeJson(doc, body);
  String resp, err;
  return httpRequest("POST", url, body, resp, err);
}

static void haSync() {
  if (!haConfigured()) return;
  if (WiFi.status() != WL_CONNECTED) { haOk = false; haError = "no wifi"; return; }
  String err;
  if (haFetchItems(haEntity, err)) {
    haOk = true;
    haError = "";
    if (haChanged) saveState();
  } else {
    haOk = false;
    haError = err;
  }
  lastHaSync = millis();
}

/* ------------------------------------------------------------------ */
/*  Display                                                           */
/* ------------------------------------------------------------------ */

static void drawTopBar() {
  tft.fillRect(0, 0, 320, 28, C_SUN);
  tft.setTextColor(C_INK, C_SUN);
  tft.setTextDatum(lgfx::textdatum_t::middle_left);
  tft.setFont(&fonts::Font2);
  tft.drawString("YELLER", 10, 14);
  tft.setTextDatum(lgfx::textdatum_t::middle_right);
  String right = nowClock();
  if (WiFi.status() == WL_CONNECTED) right += "  WiFi";
  else if (apMode) right += "  AP";
  tft.drawString(right, 310, 14);
}

static void drawTabs() {
  const char* names[3] = {"Now", "Today", "Done"};
  int w = 106; int y = 28; int h = 28;
  for (int i = 0; i < 3; i++) {
    bool active = ((int)view == i);
    uint16_t bg = active ? C_BG : 0xEF5D;
    tft.fillRect(i * w, y, w, h, bg);
    tft.drawRect(i * w, y, w, h, C_LINE);
    if (active) tft.fillRect(i * w + 10, y + h - 3, w - 20, 3, C_SUNDEEP);
    tft.setTextColor(C_INK, bg);
    tft.setTextDatum(lgfx::textdatum_t::middle_center);
    tft.setFont(&fonts::Font2);
    tft.drawString(names[i], i * w + w / 2, y + h / 2 - (active ? 1 : 0));
  }
}

static void drawButton(int x, int y, int w, int h, uint16_t bg, const char* label, uint16_t fg = C_INK) {
  tft.fillRoundRect(x, y, w, h, 8, bg);
  tft.drawRoundRect(x, y, w, h, 8, C_LINE);
  tft.setTextColor(fg, bg);
  tft.setTextDatum(lgfx::textdatum_t::middle_center);
  tft.setFont(&fonts::Font2);
  tft.drawString(label, x + w / 2, y + h / 2);
}

static void drawProgress(int x, int y, int w, int h, float pct, uint16_t fill) {
  if (pct < 0) pct = 0; if (pct > 1) pct = 1;
  tft.drawRoundRect(x, y, w, h, h/2, C_LINE);
  int inner = (int)((w - 4) * pct);
  if (inner > 0) tft.fillRoundRect(x + 2, y + 2, inner, h - 4, h/2 - 2, fill);
}

static String fmtMMSS(int sec) {
  if (sec < 0) sec = 0;
  int m = sec / 60; int s = sec % 60;
  char buf[8]; snprintf(buf, sizeof(buf), "%02d:%02d", m, s);
  return String(buf);
}

static void drawNow() {
  tft.fillRect(0, 56, 320, 184, C_BG);
  Task* c = currentTask();
  if (!c) {
    tft.setTextColor(C_MUTED, C_BG);
    tft.setTextDatum(lgfx::textdatum_t::middle_center);
    tft.setFont(&fonts::Font4);
    tft.drawString("All clear", 160, 110);
    tft.setFont(&fonts::Font2);
    tft.drawString("Add a task from the web page.", 160, 140);
    drawButton(90, 170, 140, 40, C_SUN, "Refresh");
    return;
  }

  // title
  tft.setTextColor(C_INK, C_BG);
  tft.setTextDatum(lgfx::textdatum_t::top_left);
  tft.setFont(&fonts::Font4);
  String title = c->title;
  if (title.length() > 22) title = title.substring(0, 21) + "...";
  tft.drawString(title, 14, 66);

  // timer
  tft.setTextDatum(lgfx::textdatum_t::top_left);
  tft.setTextColor(remaining <= 0 ? C_RED : C_INK, C_BG);
  tft.setFont(&fonts::Font7);
  tft.drawString(fmtMMSS(remaining), 14, 96);

  // progress bar
  float pct = (total > 0) ? (float)remaining / (float)total : 0;
  uint16_t fill = (remaining <= 0) ? C_RED : (remaining <= 120 ? C_SUNDEEP : C_GREEN);
  drawProgress(14, 160, 292, 14, pct, fill);

  // buttons
  drawButton(10, 186, 96, 44, C_GREEN, "Done", C_WHITE);
  drawButton(114, 186, 96, 44, C_SUN, "+5 min");
  drawButton(218, 186, 92, 44, 0xEF5D, "Skip");

  // streak / status
  tft.setTextDatum(lgfx::textdatum_t::bottom_left);
  tft.setFont(&fonts::Font2);
  tft.setTextColor(C_MUTED, C_BG);
  String foot = String("streak ") + String((int)streak);
  if (mode == "ha") { foot += haOk ? "  HA ok" : "  HA offline"; }
  tft.drawString(foot, 14, 184);
}

static void drawNowDynamic() {
  // update timer/progress without full redraw
  if (view != V_NOW) return;
  Task* c = currentTask();
  if (!c) return;
  tft.fillRect(14, 96, 200, 54, C_BG);
  tft.setTextDatum(lgfx::textdatum_t::top_left);
  tft.setTextColor(remaining <= 0 ? C_RED : C_INK, C_BG);
  tft.setFont(&fonts::Font7);
  tft.drawString(fmtMMSS(remaining), 14, 96);
  float pct = (total > 0) ? (float)remaining / (float)total : 0;
  uint16_t fill = (remaining <= 0) ? C_RED : (remaining <= 120 ? C_SUNDEEP : C_GREEN);
  // clear and redraw bar area
  tft.fillRect(14, 160, 292, 14, C_BG);
  drawProgress(14, 160, 292, 14, pct, fill);
}

static void drawList(bool doneList) {
  tft.fillRect(0, 56, 320, 184, C_BG);
  tft.setTextDatum(lgfx::textdatum_t::top_left);
  tft.setFont(&fonts::Font2);
  int y = 64;
  int shown = 0;
  for (auto& t : tasks) {
    if (t.done != doneList) continue;
    if (y > 200) { tft.setTextColor(C_MUTED, C_BG); tft.drawString("...", 14, y); break; }
    bool cur = (!doneList && t.id == currentId);
    if (cur) { tft.fillRoundRect(8, y - 4, 304, 24, 6, 0xFFEF); }
    tft.setTextColor(doneList ? C_MUTED : C_INK, cur ? 0xFFEF : C_BG);
    String line = String(doneList ? "[x] " : (cur ? "> " : "- ")) + t.title;
    if (line.length() > 28) line = line.substring(0, 27) + "...";
    tft.drawString(line, 14, y);
    y += 28;
    shown++;
  }
  if (shown == 0) {
    tft.setTextColor(C_MUTED, C_BG);
    tft.setTextDatum(lgfx::textdatum_t::middle_center);
    tft.drawString(doneList ? "Nothing done yet." : "No tasks left.", 160, 130);
  }
  if (!doneList) {
    tft.setTextColor(C_MUTED, C_BG);
    tft.setTextDatum(lgfx::textdatum_t::bottom_left);
    tft.drawString("Tap a task on the web page to focus it.", 10, 236);
  }
}

static void render() {
  tft.startWrite();
  drawTopBar();
  drawTabs();
  if (view == V_NOW) drawNow();
  else if (view == V_TODAY) drawList(false);
  else drawList(true);

  if (toastMsg.length() && (int32_t)(millis() - toastUntil) < 0) {
    tft.fillRoundRect(40, 100, 240, 36, 8, C_INK);
    tft.setTextColor(C_SUN, C_INK);
    tft.setTextDatum(lgfx::textdatum_t::middle_center);
    tft.setFont(&fonts::Font2);
    tft.drawString(toastMsg, 160, 118);
  }
  tft.endWrite();
}

static void updateLed() {
  Task* c = currentTask();
  LedState s = LED_IDLE;
  if (!c) s = LED_IDLE;
  else if (remaining <= 0) s = LED_OVER;
  else if (remaining <= 120) s = LED_SOON;
  else s = LED_OK;
  if (s == ledDrawn) return;
  ledDrawn = s;
  auto setc = [&](bool r, bool g, bool b){
    digitalWrite(PIN_LED_R, r ? LOW : HIGH);
    digitalWrite(PIN_LED_G, g ? LOW : HIGH);
    digitalWrite(PIN_LED_B, b ? LOW : HIGH);
  };
  switch (s) {
    case LED_OK:   setc(false, true, false); break;  // green
    case LED_SOON: setc(true, true, false);  break;  // amber
    case LED_OVER: setc(true, false, false); break;  // red
    default:       setc(true, true, true);   break;  // soft white
  }
}

/* ------------------------------------------------------------------ */
/*  Touch                                                             */
/* ------------------------------------------------------------------ */

static bool inRect(int16_t x, int16_t y, int rx, int ry, int rw, int rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static void handleTouch(int16_t x, int16_t y) {
  // tabs
  if (y >= 28 && y < 56) {
    int idx = x / 106;
    if (idx < 0) idx = 0; if (idx > 2) idx = 2;
    view = (View)idx;
    render();
    return;
  }

  if (view != V_NOW) return;
  Task* c = currentTask();
  if (!c) {
    if (inRect(x, y, 90, 170, 140, 40)) { render(); }
    return;
  }
  if (inRect(x, y, 10, 186, 96, 44)) {
    String name = c->title;
    markDone(c->id);
    toast("Done: " + name, 1200);
    render();
  } else if (inRect(x, y, 114, 186, 96, 44)) {
    snoozeCurrent(5);
    toast("+5 minutes", 900);
    render();
  } else if (inRect(x, y, 218, 186, 92, 44)) {
    skipTask(c->id);
    toast("Skipped for now", 900);
    render();
  }
}

/* ------------------------------------------------------------------ */
/*  Web API                                                           */
/* ------------------------------------------------------------------ */

static void sendJson(const String& body) {
  server.send(200, "application/json; charset=utf-8", body);
}
static void sendOk() { sendJson("{\"ok\":true}"); }

static String stateJson() {
  JsonDocument doc;
  doc["version"] = YELLER_VERSION;
  doc["mode"] = mode;
  doc["wifi"] = (WiFi.status() == WL_CONNECTED) ? "connected" : (apMode ? "AP" : "off");
  doc["ssid"] = (WiFi.status() == WL_CONNECTED) ? WiFi.SSID() : ssid;
  doc["ip"] = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  doc["haOk"] = haOk;
  doc["haError"] = haError;
  doc["haUrl"] = haUrl;
  doc["haEntity"] = haEntity;
  doc["currentId"] = currentId;
  doc["remaining"] = remaining;
  doc["total"] = total;
  doc["streak"] = streak;
  doc["clock"] = nowClock();
  doc["apMode"] = apMode;
  JsonArray arr = doc["tasks"].to<JsonArray>();
  for (auto& t : tasks) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = t.id; o["title"] = t.title; o["focus"] = t.focus; o["done"] = t.done;
  }
  String out; serializeJson(doc, out); return out;
}

static void handleRoot() {
  server.send_P(200, "text/html; charset=utf-8", PORTAL_HTML);
}
static void handleState() { sendJson(stateJson()); }
static void handleHealth() { sendJson(String("{\"ok\":true,\"version\":\"") + YELLER_VERSION + "\"}"); }

static void handleAdd() {
  String title = server.arg("title");
  uint16_t focus = (uint16_t) constrain(server.arg("focus").toInt(), 1, 180);
  if (focus == 0) focus = 15;
  addTask(title, focus);
  render();
  sendJson(stateJson());
}

static void handleDone() {
  String id = server.arg("id");
  if (id.length()) { Task* t = findTask(id); String name = t ? t->title : String(""); markDone(id); if (name.length()) toast("Done: " + name, 1000); }
  render(); sendJson(stateJson());
}
static void handleSkip() {
  String id = server.arg("id");
  if (id.length()) skipTask(id);
  render(); sendJson(stateJson());
}
static void handleSnooze() {
  snoozeCurrent(5);
  render(); sendJson(stateJson());
}
static void handleReset() { seedDemo(); render(); sendJson(stateJson()); }
static void handleHaSync() { haSync(); render(); sendJson(stateJson()); }
static void handleReboot() { sendOk(); rebootAt = millis() + 600; }

static void handleSettings() {
  if (server.hasArg("mode")) {
    String m = server.arg("mode"); if (m == "ha" || m == "local") mode = m;
  }
  if (server.hasArg("ssid")) { ssid = server.arg("ssid"); ssid.trim(); }
  if (server.hasArg("pass")) { pass = server.arg("pass"); }
  if (server.hasArg("haUrl")) { haUrl = server.arg("haUrl"); haUrl.trim(); }
  if (server.hasArg("haToken")) { String tok = server.arg("haToken"); if (tok.length()) haToken = tok; }
  if (server.hasArg("haEntity")) { haEntity = server.arg("haEntity"); haEntity.trim(); }
  saveState();
  render();
  sendJson(stateJson());
}

static void startWeb() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/health", HTTP_GET, handleHealth);
  server.on("/api/add", HTTP_POST, handleAdd);
  server.on("/api/done", HTTP_POST, handleDone);
  server.on("/api/skip", HTTP_POST, handleSkip);
  server.on("/api/snooze", HTTP_POST, handleSnooze);
  server.on("/api/reset", HTTP_POST, handleReset);
  server.on("/api/settings", HTTP_POST, handleSettings);
  server.on("/api/ha/sync", HTTP_POST, handleHaSync);
  server.on("/api/reboot", HTTP_POST, handleReboot);
  server.onNotFound([]() {
    // captive portal: send people to the root page
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
    server.send(302, "text/plain", "");
  });
  server.begin();
  webStarted = true;
}

/* ------------------------------------------------------------------ */
/*  Wi-Fi                                                             */
/* ------------------------------------------------------------------ */

static void startAp() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP("Yeller");
  apMode = true;
  dns.start(53, "*", WiFi.softAPIP());
}

static void connectWifi() {
  if (ssid.length() == 0) { startAp(); return; }
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
    delay(250);
  }
  if (WiFi.status() == WL_CONNECTED) {
    apMode = false;
    MDNS.begin("yeller");
    // NTP (best effort)
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");
  } else {
    startAp();
  }
}

/* ------------------------------------------------------------------ */
/*  Setup / loop                                                      */
/* ------------------------------------------------------------------ */

void setup() {
  Serial.begin(115200);
  delay(200);

  pinMode(PIN_LED_R, OUTPUT);
  pinMode(PIN_LED_G, OUTPUT);
  pinMode(PIN_LED_B, OUTPUT);
  digitalWrite(PIN_LED_R, HIGH);
  digitalWrite(PIN_LED_G, HIGH);
  digitalWrite(PIN_LED_B, HIGH);

  tft.init();
  tft.setRotation(1); // landscape 320x240
  tft.setBrightness(220);
  tft.fillScreen(C_BG);
  tft.setTextColor(C_INK, C_BG);
  tft.setTextDatum(lgfx::textdatum_t::middle_center);
  tft.setFont(&fonts::Font4);
  tft.drawString("Yeller", 160, 100);
  tft.setFont(&fonts::Font2);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString("one thing at a time", 160, 130);

  prefs.begin("yeller", false);
  loadState();
  if (tasks.empty()) {
    // first boot: friendly demo list
    const char* names[] = {"Take meds", "Reply to Sam's email", "10-minute walk outside"};
    const uint16_t mins[] = {5, 15, 10};
    for (int i = 0; i < 3; i++) { Task t; t.id = makeId(); t.title = names[i]; t.focus = mins[i]; t.done = false; tasks.push_back(t); }
    currentId = tasks.front().id; total = tasks.front().focus * 60; remaining = total;
    saveState();
  }
  ensureCurrent();

  connectWifi();
  startWeb();
  updateLed();
  render();

  if (haConfigured()) haSync();
}

void loop() {
  if (rebootAt && millis() > rebootAt) {
    delay(50);
    ESP.restart();
  }

  if (webStarted) server.handleClient();
  if (apMode) dns.processNextRequest();

  // touch
  static bool wasDown = false;
  static uint32_t lastTouch = 0;
  int16_t x, y;
  bool down = tft.getTouch(&x, &y);
  if (down && !wasDown && millis() - lastTouch > 250) {
    handleTouch(x, y);
    lastTouch = millis();
  }
  wasDown = down;

  // 1s tick
  uint32_t now = millis();
  if (now - lastTick >= 1000) {
    lastTick += 1000;
    if ((int32_t)(now - lastTick) > 2000) lastTick = now; // catch up after stall
    Task* c = currentTask();
    if (c && remaining > 0) {
      remaining--;
      if (view == V_NOW) drawNowDynamic();
    } else if (c && remaining <= 0) {
      // overdue: keep drawing state/led (no beep in v1)
      if (view == V_NOW) drawNowDynamic();
    }
    updateLed();

    // refresh top bar clock once a minute
    static int lastMin = -1;
    struct tm t;
    if (getLocalTime(&t, 0)) {
      if (t.tm_min != lastMin) { lastMin = t.tm_min; drawTopBar(); }
    }
  }

  // periodic save (NVS wear friendly)
  if (now - lastSave > 600000) {
    saveState();
  }

  // periodic HA sync
  if (mode == "ha" && haConfigured() && now - lastHaSync > 60000) {
    haChanged = false;
    haSync();
    if (haChanged) render();
  }

  // toast expiry redraw
  static bool toastWas = false;
  bool toastOn = toastMsg.length() && (int32_t)(millis() - toastUntil) < 0;
  if (toastWas && !toastOn) { toastMsg = ""; render(); }
  toastWas = toastOn;

  delay(10);
}
